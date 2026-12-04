package accel

import chisel3._
import chiseltest._
import org.scalatest.flatspec.AnyFlatSpec
import scala.util.Random

class PESpec extends AnyFlatSpec with ChiselScalatestTester {
  "PE" should "accumulate products, wrap at 32 bits, clear, and forward operands" in {
    test(new PE) { c =>
      val rnd = new Random(1)
      c.io.clear.poke(true.B); c.clock.step()
      c.io.clear.poke(false.B)
      var acc = 0
      for (_ <- 0 until 200) {
        val a = rnd.nextInt(); val b = rnd.nextInt()
        c.io.in_a.poke(a.S); c.io.in_b.poke(b.S)
        c.clock.step()
        acc = acc + a * b                       // Scala Int arithmetic wraps like int32
        c.io.acc.expect(acc.S)
        c.io.out_a.expect(a.S); c.io.out_b.expect(b.S)
      }
      c.io.clear.poke(true.B); c.clock.step()
      c.io.acc.expect(0.S)
    }
  }
}

class SystolicArraySpec extends AnyFlatSpec with ChiselScalatestTester {
  def runTile(n: Int, kLen: Int, seed: Int): Unit = {
    test(new SystolicArray(n)) { c =>
      val rnd = new Random(seed)
      val a = Array.fill(n, kLen)(rnd.nextInt(2001) - 1000)
      val b = Array.fill(kLen, n)(rnd.nextInt(2001) - 1000)
      c.io.clear.poke(true.B)
      for (i <- 0 until n) { c.io.a_in(i).poke(0.S); c.io.b_in(i).poke(0.S) }
      c.clock.step()
      c.io.clear.poke(false.B)
      // K cycles of data then 2N-2 cycles of zeros (same protocol as MatMulAccel)
      for (k <- 0 until kLen + 2 * n - 2) {
        for (i <- 0 until n) {
          c.io.a_in(i).poke((if (k < kLen) a(i)(k) else 0).S)
          c.io.b_in(i).poke((if (k < kLen) b(k)(i) else 0).S)
        }
        c.clock.step()
      }
      for (i <- 0 until n; j <- 0 until n) {
        val expect = (0 until kLen).map(k => a(i)(k) * b(k)(j)).sum
        c.io.acc(i)(j).expect(expect.S, s"C[$i][$j] n=$n K=$kLen")
      }
    }
  }

  for (n <- Seq(2, 4, 8); kLen <- Seq(1, 3, 8, 17))
    "SystolicArray" should s"compute an ${n}x$kLen * ${kLen}x$n tile" in runTile(n, kLen, n * 100 + kLen)
}
