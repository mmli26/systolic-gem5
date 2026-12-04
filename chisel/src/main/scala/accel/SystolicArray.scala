package accel

import chisel3._
import chisel3.util._

/** N x N output-stationary systolic array.
  *
  * Cycle k of a tile presents a_in(i) = A[row i][k] and b_in(j) = B[k][col j] (unskewed).
  * The array skews row i by i cycles and column j by j cycles, so A[i][k] and B[k][j]
  * meet in PE(i,j) at cycle k+i+j. After K + 2N - 2 cycles of input, PE(i,j) holds
  * sum_k A[i][k] * B[k][j]. Callers feed zeros once k >= K.
  */
class SystolicArray(n: Int) extends Module {
  val io = IO(new Bundle {
    val a_in  = Input(Vec(n, SInt(32.W)))
    val b_in  = Input(Vec(n, SInt(32.W)))
    val clear = Input(Bool())
    val acc   = Output(Vec(n, Vec(n, SInt(32.W))))
  })
  val pes = Seq.fill(n, n)(Module(new PE))
  for (i <- 0 until n; j <- 0 until n) {
    val pe = pes(i)(j)
    pe.io.in_a  := (if (j == 0) ShiftRegister(io.a_in(i), i, 0.S(32.W), true.B) else pes(i)(j - 1).io.out_a)
    pe.io.in_b  := (if (i == 0) ShiftRegister(io.b_in(j), j, 0.S(32.W), true.B) else pes(i - 1)(j).io.out_b)
    pe.io.clear := io.clear
    io.acc(i)(j) := pe.io.acc
  }
}
