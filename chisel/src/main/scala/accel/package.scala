package accel

/** Register map and limits shared by the RTL, the C++ harness and the gem5 model
  * (keep in sync with sw/accel_regs.h).
  */
object AccelParams {
  val MAX_M      = 64   // largest supported matrix dimension
  val TAG_WIDTH  = 16
  val MAX_OUTSTANDING = 32

  // MMIO register offsets (byte addresses, 32-bit registers)
  val CTRL_OFFSET          = 0x00 // W: bit0 START (self-clearing), bit2 INT_ENABLE
  val STATUS_OFFSET        = 0x04 // R: bit0 DONE, bit1 BUSY, bit2 INT_PENDING
  val MAT_A_OFFSET         = 0x08 // RW: byte address of A (row-major int32)
  val MAT_B_OFFSET         = 0x0C // RW: byte address of B
  val MAT_C_OFFSET         = 0x10 // RW: byte address of C
  val MAT_SIZE_OFFSET      = 0x14 // RW: M, 1..64
  val CYCLE_COUNT_OFFSET   = 0x18 // R: cycles from START to DONE
  val INT_CLEAR_OFFSET     = 0x1C // W: bit0 clears DONE/INT_PENDING
  val LOAD_CYCLES_OFFSET   = 0x20 // R
  val COMPUTE_CYCLES_OFFSET= 0x24 // R
  val STORE_CYCLES_OFFSET  = 0x28 // R
  val PARAMS_OFFSET        = 0x2C // R: [7:0] N (array dim), [15:8] MAX_OUTSTANDING
  val OUTSTANDING_OFFSET   = 0x30 // RW: outstanding-request limit, 1..MAX_OUTSTANDING

  val CTRL_START      = 0
  val CTRL_INT_ENABLE = 2
  val STATUS_DONE        = 0
  val STATUS_BUSY        = 1
  val STATUS_INT_PENDING = 2
}
