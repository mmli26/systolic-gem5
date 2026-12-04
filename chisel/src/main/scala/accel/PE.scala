package accel

import chisel3._

/** Output-stationary processing element.
  * Each cycle: acc += in_a * in_b; operands are passed right (a) and down (b) through
  * registers. Accumulation is 32-bit two's complement (matches int32 C semantics).
  */
class PE extends Module {
  val io = IO(new Bundle {
    val in_a  = Input(SInt(32.W))
    val in_b  = Input(SInt(32.W))
    val out_a = Output(SInt(32.W))
    val out_b = Output(SInt(32.W))
    val clear = Input(Bool())
    val acc   = Output(SInt(32.W))
  })
  val acc = RegInit(0.S(32.W))
  when(io.clear) {
    acc := 0.S
  }.otherwise {
    acc := (acc + (io.in_a * io.in_b)(31, 0).asSInt)(31, 0).asSInt
  }
  io.out_a := RegNext(io.in_a, 0.S)
  io.out_b := RegNext(io.in_b, 0.S)
  io.acc   := acc
}
