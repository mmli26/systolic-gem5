# Systolic-Array Matrix-Multiply Accelerator: Chisel RTL Co-Simulated in gem5

An int32 matrix-multiply accelerator written in Chisel. Its Verilated RTL runs **inside
gem5** as a memory-mapped DMA device next to a RISC-V CPU. A bare-metal RISC-V program
drives it in gem5 full-system mode (no operating system). The project includes unit
tests, randomized end-to-end RTL tests, a correctness suite on the full gem5 system, and
a 31-point design-space sweep.

```
  RISC-V CPU (Minor / O3 / TimingSimple) ─ L1I/L1D ─ L2 ─┐
                                                          ├─ coherent system bus ─ DRAM
  MatMulAccelRTL (gem5 DmaDevice) ── DMA ── 4 KiB I/O $ ──┘
     │  MMIO @ 0x2000_0000 (uncacheable)
     └─ Verilated Chisel MatMulAccel (clocked by gem5, one eval per accelerator cycle)
```

## Design

**Systolic array (`chisel/.../SystolicArray.scala`, `PE.scala`).** An N×N
*output-stationary* array, with N ∈ {2, 4, 8} built and tested. Rows of A and columns of B
are skewed so that A[i][k] and B[k][j] meet in PE(i,j) at cycle k+i+j. Each PE does a 32-bit
multiply-accumulate per cycle; results wrap like C `int32_t`.

**Accelerator (`MatMulAccel.scala`).** Computes C = A·B for any M×M int32 matrices,
1 ≤ M ≤ 64. Larger matrices are tiled onto the array, and edge tiles are padded with zeros.
The FSM runs LOAD → COMPUTE → STORE → DONE:

* **LOAD:** reads A and B into banked on-chip buffers, so the array gets N operands per cycle.
* **COMPUTE:** for each output tile, clear, stream M values, drain 2N−2 cycles, write the tile out.
* **STORE:** writes C back to memory.

The memory port is a 32-bit request/response interface with tags. Responses may return
out of order. A software-programmable limit (1–32) caps outstanding requests. Hardware
counters report total, load, compute and store cycles.

**gem5 integration (`gem5/src/accel/`).** `MatMulAccelRTL` is a gem5 `DmaDevice` that holds a
Verilated instance of the Chisel RTL:

* CPU loads and stores to its MMIO range drive the RTL's register interface.
* The RTL is clocked once per gem5 cycle of its clock domain while it has work. When idle,
  the clock is gated (not simulated); that changes no architectural state.
* Each RTL memory request becomes a real gem5 DMA transaction. Completions return to the RTL
  as tagged responses.
* Three array sizes (N = 2, 4, 8) are compiled into one gem5 binary. A config parameter picks one.
* The DMA port goes through a 4 KiB I/O cache. gem5's classic coherence protocol requires
  this for sub-line writes to lines the CPU caches hold dirty.

**System config (`gem5/configs/accel_system.py`).** gem5 full-system mode with the
`RiscvBareMetal` workload and a HiFive platform. There is **no OS**: the program runs bare
metal and uses semihosting for console output, its command line, and its exit code. Options
choose the CPU model, array size, DRAM type and clock.

Register map: `sw/accel_regs.h`. Driver: `sw/accel_driver.h`.

## Verification

| Level | What | Result |
|-------|------|--------|
| Chisel unit (`sbt test`) | PE: 200 random MACs with 32-bit wrap, clear, forwarding. Array: random tiles for N ∈ {2,4,8} × K ∈ {1,3,8,17}, checked against a software multiply | 13 / 13 pass |
| RTL end-to-end (`verilator/`, `make all-n`) | Each trial programs the accelerator over MMIO and checks C = A·B plus the status/counter registers. Trials use random M (1–64, including edge sizes), random or full-range int32 data, random outstanding limit, and a memory model with random latency, backpressure and **out-of-order** responses. A guard word checks for writes past C. Trials run back-to-back without reset; the interrupt path is checked too | N=4: 200, N=2: 300, N=8: 300 trials, 0 failures |
| Test sensitivity | Two bugs injected into the RTL (drain one cycle short; B buffer transposed) | both detected |
| Full system (`scripts/run_gem5.sh --cmd test`) | Bare-metal program on gem5 runs 16 sizes (1–64) × 3 outstanding limits and compares each result with a CPU-computed reference | 48 / 48 correct for each of N = 2, 4, 8 |
| Sweep | Every design point in the sweep verifies its result | 31 / 31 correct |

## Measurements (gem5, 1 GHz CPU and accelerator, DDR4-2400, 32 KiB L1s, 512 KiB L2)

From `scripts/run_sweep.py`; raw data in `results/sweep.csv`.

* **CPU baseline:** the same bare-metal program running an i-k-j int32 matrix multiply
  (clang -O2, rv64im) on the CPU, with warm caches.
* **Accelerator time:** CPU cycles for the whole driver call (programming registers, run,
  polling for DONE).

**Speedup vs. matrix size and array size** (Minor in-order CPU, outstanding limit 16):

| M | CPU cycles | N=2 | N=4 | N=8 |
|--:|-----------:|----:|----:|----:|
| 8  | 5,386     | 814 (6.6×)     | 677 (8.0×)     | 634 (8.5×) |
| 16 | 39,693    | 2,673 (14.8×)  | 1,770 (22.4×)  | 1,469 (27.0×) |
| 32 | 288,539   | 13,681 (21.1×) | 6,973 (41.4×)  | 5,081 (56.8×) |
| 64 | 2,205,194 | 88,888 (24.8×) | 37,417 (58.9×) | 23,786 (92.7×) |

The CPU baseline is a single scalar core, while the accelerator has N² multipliers. The
point is how the system behaves, not equal hardware cost. Against the out-of-order O3 CPU
(1,056,769 cycles for M=64), N=8 is 44.7× faster.

**Where the time goes, and memory-level parallelism** (M=64; accelerator cycles: load / compute / store):

| Outstanding limit | N=2 total | N=4 total | N=8 total | Load | Store |
|--:|--:|--:|--:|--:|--:|
| 1  | 134,439 | 82,983 | 69,351 | 41,750 | 22,032 |
| 2  | 110,639 | 59,183 | 45,551 | 25,882 | 14,100 |
| 4  | 99,885  | 48,429 | 34,797 | 18,713 | 10,515 |
| 8  | 96,784  | 45,328 | 31,696 | 16,648 | 9,479 |
| 16 | 88,552  | 37,096 | 23,464 | 11,029 | 6,866 |
| 32 | 86,828  | 35,372 | 21,740 | 9,494  | 6,677 |

Compute cycles are 70,656 (N=2), 19,200 (N=4) and 5,568 (N=8). They don't depend on the memory system.

**Findings**

1. **Small arrays are compute-bound; N=8 is memory-bound.** For N=8, load and store take 76% of
   the time at limit 16.
2. **More outstanding requests help up to the interface limit.** Going from 1 to 32 outstanding
   requests cuts N=8 runtime 3.2×. At 32, LOAD reaches 8,192 words in 9,494 cycles, 86% of
   the one-word-per-cycle ceiling of the 32-bit memory interface.
3. **The next win is a wider memory interface.** Cache-line-sized requests would lift that
   ceiling; a bigger array would not help, because compute is already only 24% of N=8's cycles.
4. **DRAM technology barely matters here** (DDR3 / DDR4 / LPDDR3 within 0.1%). The CPU has just
   written the matrices, so they are in its L2, and DMA reads are served by coherent snoops,
   not DRAM.

## Running it

Requirements: sbt + JDK 17, Verilator ≥ 5, clang/ld.lld with the RISC-V target, Python 3,
and gem5 (stable, built from source with SCons).

```bash
# 1. Chisel unit tests
cd chisel && sbt test

# 2. RTL end-to-end tests (N = 2, 4, 8)
cd verilator && make all-n

# 3. Verilate the RTL for gem5 and build gem5 with this project as an EXTRAS directory
scripts/verilate_for_gem5.sh
cd $GEM5_SRC && scons build/RISCV/gem5.opt -j8 EXTRAS=$PWD_OF_THIS_REPO/gem5/src
#   (on macOS with Homebrew Python: PYTHON_CONFIG=python3.12-config scons ...)

# 4. Full-system correctness test, then one benchmark point
GEM5=$GEM5_SRC/build/RISCV/gem5.opt scripts/run_gem5.sh --cmd test --array-dim 8
GEM5=... scripts/run_gem5.sh --cmd "bench 64 16" --array-dim 8 --cpu o3

# 5. Design-space sweep -> results/sweep.csv
GEM5=... scripts/run_sweep.py --jobs 8
```

## Layout

```
chisel/       PE, SystolicArray, MatMulAccel, AccelTopDriver (Verilog emit) + chiseltest specs
verilator/    sim_main.cpp: randomized end-to-end RTL test with out-of-order memory model
gem5/src/accel/   MatMulAccelRTL SimObject (Verilated RTL inside gem5), SConscript
gem5/configs/     accel_system.py: RISC-V bare-metal full-system configuration
sw/           bare-metal driver, register map, semihosting, crt0, test/benchmark program
scripts/      verilate_for_gem5.sh, run_gem5.sh, run_sweep.py
results/      sweep.csv (+ per-run gem5 output under results/runs/)
```

## Limitations

* No operating system: bare-metal full-system mode only, and the driver polls (no interrupt
  handler; the interrupt line exists and is tested at the RTL level).
* The memory interface moves 32 bits per request; that's the main bottleneck found by the sweep.
* On-chip buffers are behavioral `Mem`s sized for M ≤ 64. There are no synthesis, area or
  timing results.
* The accelerator clock equals the CPU clock (1 GHz). That's an assumption, not a measured
  frequency.
