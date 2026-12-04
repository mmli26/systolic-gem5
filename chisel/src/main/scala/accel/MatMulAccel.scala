package accel

import chisel3._
import chisel3.util._

/** Matrix-multiply accelerator: C = A * B for M x M int32 matrices (1 <= M <= 64),
  * computed by tiling onto an N x N output-stationary systolic array.
  *
  * Operation (after software writes addresses, M, and START):
  *   LOAD    read A and B from memory (row-major int32) into banked on-chip buffers
  *   COMPUTE for each N x N output tile: clear, stream K = M values through the array,
  *           drain, write the tile into the C buffer
  *   STORE   write C back to memory
  *   DONE    set STATUS.DONE (and INT_PENDING if enabled)
  *
  * Memory port: one 32-bit request per cycle (valid/ready) carrying a tag; responses
  * may return in any order and are matched by tag. The number of requests in flight
  * is limited by the OUTSTANDING register. All memory traffic is word-granular.
  *
  * On-chip buffers are banked so the array can read N values per cycle:
  *   A: bank (r mod N) holds row r      at index (r / N) * MAX_M + k
  *   B: bank (c mod N) holds column c   at index (c / N) * MAX_M + k   (k = row of B)
  *   C: bank (c mod N) holds column c   at index r * (MAX_M / N) + c / N
  */
class MatMulAccel(n: Int) extends Module {
  require(n >= 2 && isPow2(n) && n <= AccelParams.MAX_M, "array dimension must be a power of two in [2, 64]")
  import AccelParams._

  val io = IO(new Bundle {
    val mmio_addr  = Input(UInt(32.W))
    val mmio_wdata = Input(UInt(32.W))
    val mmio_we    = Input(Bool())
    val mmio_re    = Input(Bool())
    val mmio_rdata = Output(UInt(32.W))   // combinational for the address presented

    val mem_req_valid  = Output(Bool())
    val mem_req_ready  = Input(Bool())
    val mem_req_addr   = Output(UInt(32.W))
    val mem_req_write  = Output(Bool())
    val mem_req_wdata  = Output(UInt(32.W))
    val mem_req_tag    = Output(UInt(TAG_WIDTH.W))
    val mem_resp_valid = Input(Bool())
    val mem_resp_tag   = Input(UInt(TAG_WIDTH.W))
    val mem_resp_rdata = Input(UInt(32.W))

    val interrupt = Output(Bool())
    val busy      = Output(Bool())
  })

  val LOGN      = log2Ceil(n)
  val TMAX      = MAX_M / n                  // max tiles per dimension
  val BANK      = TMAX * MAX_M               // words per bank
  val OUT_W     = log2Ceil(MAX_OUTSTANDING + 1)

  // ---------------- registers ----------------
  val intEnable   = RegInit(false.B)
  val done        = RegInit(false.B)
  val intPending  = RegInit(false.B)
  val addrA       = RegInit(0.U(32.W))
  val addrB       = RegInit(0.U(32.W))
  val addrC       = RegInit(0.U(32.W))
  val m           = RegInit(n.U(7.W))
  val outLimit    = RegInit(8.U(OUT_W.W))
  val cycTotal    = RegInit(0.U(32.W))
  val cycLoad     = RegInit(0.U(32.W))
  val cycCompute  = RegInit(0.U(32.W))
  val cycStore    = RegInit(0.U(32.W))

  object S extends ChiselEnum { val Idle, Load, Compute, Store, Done = Value }
  val state = RegInit(S.Idle)
  val busy  = state =/= S.Idle
  io.busy := busy

  // ---------------- buffers ----------------
  val aBank = Seq.fill(n)(Mem(BANK, SInt(32.W)))
  val bBank = Seq.fill(n)(Mem(BANK, SInt(32.W)))
  val cBank = Seq.fill(n)(Mem(BANK, SInt(32.W)))

  val array = Module(new SystolicArray(n))

  // ---------------- MMIO ----------------
  val waddr = io.mmio_addr(7, 0)
  val start = WireDefault(false.B)
  when(io.mmio_we) {
    switch(waddr) {
      is(CTRL_OFFSET.U) {
        intEnable := io.mmio_wdata(CTRL_INT_ENABLE)
        start     := io.mmio_wdata(CTRL_START) && !busy
      }
      is(INT_CLEAR_OFFSET.U) {
        when(io.mmio_wdata(0)) { done := false.B; intPending := false.B }
      }
    }
    when(!busy) {
      switch(waddr) {
        is(MAT_A_OFFSET.U)    { addrA := io.mmio_wdata }
        is(MAT_B_OFFSET.U)    { addrB := io.mmio_wdata }
        is(MAT_C_OFFSET.U)    { addrC := io.mmio_wdata }
        is(MAT_SIZE_OFFSET.U) {
          val v = io.mmio_wdata
          m := Mux(v === 0.U, 1.U, Mux(v > MAX_M.U, MAX_M.U, v(6, 0)))
        }
        is(OUTSTANDING_OFFSET.U) {
          val v = io.mmio_wdata
          outLimit := Mux(v === 0.U, 1.U, Mux(v > MAX_OUTSTANDING.U, MAX_OUTSTANDING.U, v(OUT_W - 1, 0)))
        }
      }
    }
  }

  val status = Cat(intPending, busy, done)
  io.mmio_rdata := MuxLookup(io.mmio_addr(7, 0), 0.U)(Seq(
    CTRL_OFFSET.U           -> (intEnable.asUInt << CTRL_INT_ENABLE),
    STATUS_OFFSET.U         -> status,
    MAT_A_OFFSET.U          -> addrA,
    MAT_B_OFFSET.U          -> addrB,
    MAT_C_OFFSET.U          -> addrC,
    MAT_SIZE_OFFSET.U       -> m,
    CYCLE_COUNT_OFFSET.U    -> cycTotal,
    LOAD_CYCLES_OFFSET.U    -> cycLoad,
    COMPUTE_CYCLES_OFFSET.U -> cycCompute,
    STORE_CYCLES_OFFSET.U   -> cycStore,
    PARAMS_OFFSET.U         -> Cat(MAX_OUTSTANDING.U(8.W), n.U(8.W)),
    OUTSTANDING_OFFSET.U    -> outLimit
  ))
  io.interrupt := intPending && intEnable

  // ---------------- memory request bookkeeping ----------------
  val outstanding = RegInit(0.U(OUT_W.W))
  val canIssue    = outstanding < outLimit
  val reqFire     = io.mem_req_valid && io.mem_req_ready
  outstanding := outstanding + reqFire.asUInt - io.mem_resp_valid.asUInt

  io.mem_req_valid := false.B
  io.mem_req_addr  := 0.U
  io.mem_req_write := false.B
  io.mem_req_wdata := 0.U
  io.mem_req_tag   := 0.U

  val mm      = m * m                            // elements per matrix (<= 4096)
  val tiles   = (m +& (n - 1).U) >> LOGN         // tiles per dimension

  // ---------------- LOAD ----------------
  val ldMat   = RegInit(0.U(1.W))                // 0 = A, 1 = B
  val ldR     = RegInit(0.U(7.W))
  val ldC     = RegInit(0.U(7.W))
  val ldAddr  = RegInit(0.U(32.W))
  val ldIssuedAll = RegInit(false.B)
  val ldRecv  = RegInit(0.U(14.W))

  // ---------------- STORE ----------------
  val stR     = RegInit(0.U(7.W))
  val stC     = RegInit(0.U(7.W))
  val stAddr  = RegInit(0.U(32.W))
  val stIssuedAll = RegInit(false.B)
  val stAcked = RegInit(0.U(13.W))

  // ---------------- COMPUTE ----------------
  object CP extends ChiselEnum { val Clear, Feed, Write = Value }
  val cphase = RegInit(CP.Clear)
  val ti     = RegInit(0.U(7.W))
  val tj     = RegInit(0.U(7.W))
  val k      = RegInit(0.U(8.W))
  val wrow   = RegInit(0.U((LOGN + 1).W))

  // Read responses fill the A/B buffers (tag = {mat, r[5:0], c[5:0]})
  when(io.mem_resp_valid && state === S.Load) {
    val tMat = io.mem_resp_tag(12)
    val tR   = io.mem_resp_tag(11, 6)
    val tC   = io.mem_resp_tag(5, 0)
    val v    = io.mem_resp_rdata.asSInt
    for (b <- 0 until n) {
      when(!tMat && tR(LOGN - 1, 0) === b.U) { aBank(b)((tR >> LOGN) * MAX_M.U + tC) := v }
      when(tMat && tC(LOGN - 1, 0) === b.U)  { bBank(b)((tC >> LOGN) * MAX_M.U + tR) := v }
    }
    ldRecv := ldRecv + 1.U
  }
  when(io.mem_resp_valid && state === S.Store) {
    stAcked := stAcked + 1.U
  }

  // Array inputs default to zero
  array.io.clear := false.B
  for (i <- 0 until n) { array.io.a_in(i) := 0.S; array.io.b_in(i) := 0.S }

  // ---------------- FSM ----------------
  when(busy) { cycTotal := cycTotal + 1.U }

  switch(state) {
    is(S.Idle) {
      when(start) {
        state := S.Load
        done := false.B; intPending := false.B
        cycTotal := 0.U; cycLoad := 0.U; cycCompute := 0.U; cycStore := 0.U
        ldMat := 0.U; ldR := 0.U; ldC := 0.U; ldAddr := addrA
        ldIssuedAll := false.B; ldRecv := 0.U
      }
    }

    is(S.Load) {
      cycLoad := cycLoad + 1.U
      when(!ldIssuedAll && canIssue) {
        io.mem_req_valid := true.B
        io.mem_req_addr  := ldAddr
        io.mem_req_tag   := Cat(ldMat, ldR(5, 0), ldC(5, 0))
        when(io.mem_req_ready) {
          val lastC = ldC === m - 1.U
          val lastR = ldR === m - 1.U
          ldC    := Mux(lastC, 0.U, ldC + 1.U)
          ldAddr := ldAddr + 4.U
          when(lastC) {
            ldR := Mux(lastR, 0.U, ldR + 1.U)
            when(lastR) {
              when(ldMat === 0.U) { ldMat := 1.U; ldAddr := addrB }
                .otherwise        { ldIssuedAll := true.B }
            }
          }
        }
      }
      // all 2*M*M responses received (count includes one arriving this cycle)
      when(ldRecv + io.mem_resp_valid.asUInt === (mm << 1)) {
        state := S.Compute
        cphase := CP.Clear; ti := 0.U; tj := 0.U
      }
    }

    is(S.Compute) {
      cycCompute := cycCompute + 1.U
      switch(cphase) {
        is(CP.Clear) {
          array.io.clear := true.B
          k := 0.U
          cphase := CP.Feed
        }
        is(CP.Feed) {
          val kIn = k < m
          for (i <- 0 until n) {
            val row = (ti << LOGN) + i.U
            val col = (tj << LOGN) + i.U
            val av  = aBank(i)(ti * MAX_M.U + k(5, 0))
            val bv  = bBank(i)(tj * MAX_M.U + k(5, 0))
            array.io.a_in(i) := Mux(kIn && row < m, av, 0.S)
            array.io.b_in(i) := Mux(kIn && col < m, bv, 0.S)
          }
          k := k + 1.U
          when(k === m + (2 * n - 3).U) { cphase := CP.Write; wrow := 0.U }
        }
        is(CP.Write) {
          val accRow = array.io.acc(wrow(LOGN - 1, 0))
          val row    = (ti << LOGN) + wrow
          for (j <- 0 until n) {
            val col = (tj << LOGN) + j.U
            when(row < m && col < m) { cBank(j)(row * TMAX.U + tj) := accRow(j) }
          }
          wrow := wrow + 1.U
          when(wrow === (n - 1).U) {
            cphase := CP.Clear
            val lastJ = tj === tiles - 1.U
            tj := Mux(lastJ, 0.U, tj + 1.U)
            when(lastJ) {
              ti := ti + 1.U
              when(ti === tiles - 1.U) {
                state := S.Store
                stR := 0.U; stC := 0.U; stAddr := addrC
                stIssuedAll := false.B; stAcked := 0.U
              }
            }
          }
        }
      }
    }

    is(S.Store) {
      cycStore := cycStore + 1.U
      when(!stIssuedAll && canIssue) {
        val data = Wire(SInt(32.W))
        data := 0.S
        for (b <- 0 until n) {
          when(stC(LOGN - 1, 0) === b.U) { data := cBank(b)(stR * TMAX.U + (stC >> LOGN)) }
        }
        io.mem_req_valid := true.B
        io.mem_req_addr  := stAddr
        io.mem_req_write := true.B
        io.mem_req_wdata := data.asUInt
        io.mem_req_tag   := Cat(stR(5, 0), stC(5, 0))
        when(io.mem_req_ready) {
          val lastC = stC === m - 1.U
          stC    := Mux(lastC, 0.U, stC + 1.U)
          stAddr := stAddr + 4.U
          when(lastC) {
            stR := stR + 1.U
            when(stR === m - 1.U) { stIssuedAll := true.B }
          }
        }
      }
      when(stAcked + io.mem_resp_valid.asUInt === mm) { state := S.Done }
    }

    is(S.Done) {
      done := true.B
      when(intEnable) { intPending := true.B }
      state := S.Idle
    }
  }
}
