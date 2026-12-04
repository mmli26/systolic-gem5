// End-to-end Verilator test for MatMulAccel.
// A C++ memory model services the accelerator's request port with random latency,
// random backpressure and out-of-order responses. Each trial picks a random matrix
// size M (1..64), random int32 data and a random outstanding-request limit, programs
// the accelerator over MMIO exactly like the driver does, and checks C == A*B and the
// status/counter registers. Trials run back-to-back without reset.
//
// Usage: sim_accel [trials] [seed] [+vcd]
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <string>
#include <vector>

#include "VMatMulAccel.h"
#include "verilated.h"
#if VM_TRACE
#include "verilated_vcd_c.h"
#endif

#include "../sw/accel_regs.h"

struct Pending { uint64_t due; uint16_t tag; uint32_t data; };

class Bench {
 public:
  VMatMulAccel top;
  std::vector<uint32_t> mem = std::vector<uint32_t>(1 << 16, 0);   // 256 KiB, word-addressed
  std::vector<Pending> inflight;
  std::mt19937 rng;
  uint64_t cyc = 0;
  int max_lat = 20;
  double ready_prob = 0.8;
#if VM_TRACE
  VerilatedVcdC* vcd = nullptr;
#endif

  explicit Bench(uint32_t seed) : rng(seed) {}

  void eval_dump() {
    top.eval();
#if VM_TRACE
    if (vcd) vcd->dump(2 * cyc + top.clock);
#endif
  }

  // One clock cycle. MMIO inputs must already be set by the caller.
  void step() {
    top.clock = 0;
    // memory response: deliver at most one due response, chosen at random (out of order)
    top.io_mem_resp_valid = 0;
    std::vector<size_t> due;
    for (size_t i = 0; i < inflight.size(); i++) if (inflight[i].due <= cyc) due.push_back(i);
    size_t pick = SIZE_MAX;
    if (!due.empty()) {
      pick = due[rng() % due.size()];
      top.io_mem_resp_valid = 1;
      top.io_mem_resp_tag = inflight[pick].tag;
      top.io_mem_resp_rdata = inflight[pick].data;
    }
    top.io_mem_req_ready = std::uniform_real_distribution<>(0, 1)(rng) < ready_prob;
    eval_dump();
    // sample the request port before the edge
    if (top.io_mem_req_valid && top.io_mem_req_ready) {
      uint32_t a = top.io_mem_req_addr;
      if (a & 3 || (a >> 2) >= mem.size()) { fprintf(stderr, "bad address %08x\n", a); exit(1); }
      uint64_t due_at = cyc + 1 + rng() % max_lat;
      if (top.io_mem_req_write) {
        mem[a >> 2] = top.io_mem_req_wdata;
        inflight.push_back({due_at, top.io_mem_req_tag, 0});
      } else {
        inflight.push_back({due_at, top.io_mem_req_tag, mem[a >> 2]});
      }
    }
    if (pick != SIZE_MAX) inflight.erase(inflight.begin() + pick);
    top.clock = 1;
    eval_dump();
    cyc++;
  }

  void mmio_write(uint32_t off, uint32_t v) {
    top.io_mmio_addr = off; top.io_mmio_wdata = v; top.io_mmio_we = 1; top.io_mmio_re = 0;
    step();
    top.io_mmio_we = 0;
  }
  uint32_t mmio_read(uint32_t off) {
    top.io_mmio_addr = off; top.io_mmio_re = 1; top.io_mmio_we = 0;
    top.clock = 0; top.eval();
    uint32_t v = top.io_mmio_rdata;
    top.io_mmio_re = 0;
    return v;
  }
};

static int fails = 0;
#define CHECK(cond, ...) do { if (!(cond)) { fails++; printf("  FAIL: " __VA_ARGS__); printf("\n"); } } while (0)

int main(int argc, char** argv) {
  Verilated::commandArgs(argc, argv);
  int trials = argc > 1 && argv[1][0] != '+' ? atoi(argv[1]) : 200;
  uint32_t seed = argc > 2 && argv[2][0] != '+' ? (uint32_t)atoi(argv[2]) : 1;
  Bench b(seed);
#if VM_TRACE
  if (Verilated::commandArgsPlusMatch("vcd")[0]) {
    Verilated::traceEverOn(true);
    b.vcd = new VerilatedVcdC;
    b.top.trace(b.vcd, 99);
    b.vcd->open("accel_dump.vcd");
  }
#endif
  b.top.reset = 1;
  for (int i = 0; i < 5; i++) b.step();
  b.top.reset = 0;

  uint32_t params = b.mmio_read(REG_PARAMS);
  int n = params & 0xff, maxout = (params >> 8) & 0xff;
  printf("MatMulAccel N=%d MAX_OUTSTANDING=%d, %d trials, seed %u\n", n, maxout, trials, seed);
  CHECK(b.mmio_read(REG_STATUS) == 0, "status not idle after reset");

  std::uniform_int_distribution<int> small(-1000, 1000);
  for (int t = 0; t < trials; t++) {
    // Mix of edge sizes and random sizes; full-range values on some trials
    int M = t < 6 ? (int[]){1, 2, n - 1 > 0 ? n - 1 : 1, n, n + 1, 64}[t] : 1 + (int)(b.rng() % 64);
    bool full = (t % 3) == 2;
    int lim = 1 + (int)(b.rng() % maxout);
    b.max_lat = 1 + (int)(b.rng() % 40);
    b.ready_prob = 0.3 + 0.7 * std::uniform_real_distribution<>(0, 1)(b.rng);

    uint32_t A = 0x1000, B = A + 4 * 64 * 64, C = B + 4 * 64 * 64;
    std::vector<int32_t> a(M * M), bb(M * M), ref(M * M, 0);
    for (auto& x : a)  x = full ? (int32_t)b.rng() : small(b.rng);
    for (auto& x : bb) x = full ? (int32_t)b.rng() : small(b.rng);
    for (int i = 0; i < M; i++)
      for (int j = 0; j < M; j++) {
        uint32_t s = 0;
        for (int k = 0; k < M; k++) s += (uint32_t)a[i * M + k] * (uint32_t)bb[k * M + j];
        ref[i * M + j] = (int32_t)s;
      }
    for (int i = 0; i < M * M; i++) {
      b.mem[(A >> 2) + i] = a[i]; b.mem[(B >> 2) + i] = bb[i]; b.mem[(C >> 2) + i] = 0xDEADBEEF;
    }
    b.mem[(C >> 2) + M * M] = 0xCAFEF00D;   // guard word after C

    b.mmio_write(REG_MAT_A, A); b.mmio_write(REG_MAT_B, B); b.mmio_write(REG_MAT_C, C);
    b.mmio_write(REG_MAT_SIZE, M); b.mmio_write(REG_OUTSTANDING, lim);
    CHECK(b.mmio_read(REG_MAT_SIZE) == (uint32_t)M, "MAT_SIZE readback");
    CHECK(b.mmio_read(REG_OUTSTANDING) == (uint32_t)lim, "OUTSTANDING readback");
    b.mmio_write(REG_CTRL, CTRL_START);
    CHECK(b.mmio_read(REG_STATUS) & STATUS_BUSY, "not busy after START");

    uint64_t t0 = b.cyc, guard = 0;
    while (!(b.mmio_read(REG_STATUS) & STATUS_DONE)) {
      b.step();
      if (++guard > 5000000) { printf("  FAIL: timeout M=%d\n", M); return 1; }
    }
    uint64_t elapsed = b.cyc - t0;
    int bad = 0;
    for (int i = 0; i < M * M; i++) bad += (int32_t)b.mem[(C >> 2) + i] != ref[i];
    CHECK(bad == 0, "trial %d M=%d: %d/%d wrong elements", t, M, bad, M * M);
    CHECK(b.mem[(C >> 2) + M * M] == 0xCAFEF00D, "write past end of C (M=%d)", M);
    CHECK(b.inflight.empty(), "requests still in flight at DONE");
    uint32_t tot = b.mmio_read(REG_CYCLE_COUNT), ld = b.mmio_read(REG_LOAD_CYCLES),
             cp = b.mmio_read(REG_COMPUTE_CYCLES), st = b.mmio_read(REG_STORE_CYCLES);
    int tiles = (M + n - 1) / n;
    uint32_t cp_expect = (uint32_t)(tiles * tiles * (1 + (M + 2 * n - 2) + n));
    CHECK(cp == cp_expect, "compute cycles %u, expected %u (M=%d)", cp, cp_expect, M);
    CHECK(tot == ld + cp + st + 1, "cycle counters inconsistent: %u != %u+%u+%u+1", tot, ld, cp, st);
    CHECK(tot <= elapsed, "cycle count larger than elapsed time");
    b.mmio_write(REG_INT_CLEAR, 1);
    CHECK(b.mmio_read(REG_STATUS) == 0, "status not clear after INT_CLEAR");
    if (t < 6 || t % 50 == 0)
      printf("  trial %3d M=%2d limit=%2d lat<=%2d ready=%.2f: total=%u load=%u compute=%u store=%u %s\n",
             t, M, lim, b.max_lat, b.ready_prob, tot, ld, cp, st, bad ? "WRONG" : "ok");
  }

  // Interrupt path: enable, run a small job, check the interrupt line and INT_CLEAR
  b.mmio_write(REG_MAT_SIZE, 3);
  b.mmio_write(REG_CTRL, CTRL_START | CTRL_INT_ENABLE);
  while (!(b.mmio_read(REG_STATUS) & STATUS_DONE)) b.step();
  CHECK(b.top.io_interrupt == 1, "interrupt not raised");
  CHECK(b.mmio_read(REG_STATUS) & STATUS_INT_PENDING, "INT_PENDING not set");
  b.mmio_write(REG_INT_CLEAR, 1);
  CHECK(b.top.io_interrupt == 0, "interrupt not cleared");

#if VM_TRACE
  if (b.vcd) b.vcd->close();
#endif
  printf("%s: %d trials, %d check failures\n", fails ? "FAIL" : "PASS", trials, fails);
  return fails ? 1 : 0;
}
