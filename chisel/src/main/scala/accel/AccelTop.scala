package accel

import chisel3._

/** Emits Verilog for MatMulAccel (already flat ports) as the Verilator top.
  * Usage: runMain accel.AccelTopDriver <N> <targetDir>
  */
object AccelTopDriver extends App {
  val n         = if (args.length > 0) args(0).toInt else 4
  val targetDir = if (args.length > 1) args(1) else "generated"
  emitVerilog(new MatMulAccel(n), Array("--target-dir", targetDir))
}
