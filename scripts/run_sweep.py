#!/usr/bin/env python3
"""Design-space sweep of the RTL-in-gem5 accelerator system.

Runs gem5 (in parallel) over matrix size M, array size N, outstanding-request limit and
DRAM type. Each run executes `test_matmul.elf bench <M> <limit>`, which times the CPU
baseline and the accelerator and verifies the result. Writes results/sweep.csv.

Usage: GEM5=<path to gem5.opt> scripts/run_sweep.py [--jobs 8] [--quick]
"""
import argparse
import csv
import itertools
import os
import re
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
GEM5 = os.environ.get("GEM5", os.path.expanduser("~/Code/tools/gem5/build/RISCV/gem5.opt"))
CONFIG = os.path.join(ROOT, "gem5/configs/accel_system.py")
ELF = os.path.join(ROOT, "sw/test_matmul.elf")


def points(quick):
    pts = set()
    ms = [8, 16, 32, 64]
    lims = [1, 2, 4, 8, 16, 32]
    if quick:
        ms, lims = [16, 64], [1, 8, 32]
    for m in ms:                                   # speedup vs problem size
        for n in (2, 4, 8):
            pts.add((m, n, 16, "ddr4", "minor"))
    for lim, n in itertools.product(lims, (2, 4, 8)):   # memory-level parallelism
        pts.add((64, n, lim, "ddr4", "minor"))
    for mem in ("ddr3", "ddr4", "lpddr3"):         # memory technology
        pts.add((64, 8, 16, mem, "minor"))
    for cpu in ("timing", "o3"):                   # CPU baseline sensitivity
        pts.add((64, 8, 16, "ddr4", cpu))
    return sorted(pts)


STATS = {
    "dram_bw_MBps": r"system\.mem_ctrl\.dram\.avgRdBW\s+([\d.]+)",
    "sim_ticks": r"simTicks\s+(\d+)",
    "accel_dma_reads": r"system\.accel\.dmaReads\s+(\d+)",
    "accel_dma_writes": r"system\.accel\.dmaWrites\s+(\d+)",
    "accel_rtl_cycles": r"system\.accel\.rtlCycles\s+(\d+)",
}


def run(pt):
    m, n, lim, mem, cpu = pt
    out = os.path.join(ROOT, "results/runs", f"M{m}_N{n}_L{lim}_{mem}_{cpu}")
    os.makedirs(out, exist_ok=True)
    cmd = [GEM5, "--outdir", out, CONFIG, ELF, "--cmd", f"bench {m} {lim}",
           "--array-dim", str(n), "--mem", mem, "--cpu", cpu]
    p = subprocess.run(cmd, capture_output=True, text=True)
    open(os.path.join(out, "stdout.txt"), "w").write(p.stdout + p.stderr)
    row = {"M": m, "N": n, "limit": lim, "mem": mem, "cpu": cpu, "exit": p.returncode}
    res = re.search(r"^RESULT,(.*)$", p.stdout, re.M)
    if res:
        for kv in res.group(1).split(","):
            if "=" in kv:
                k, v = kv.split("=")
                if k not in row:
                    row[k] = int(v)
            else:
                row["check"] = kv
    stats = open(os.path.join(out, "stats.txt")).read() if os.path.exists(os.path.join(out, "stats.txt")) else ""
    for k, rx in STATS.items():
        mm = re.search(rx, stats)
        row[k] = float(mm.group(1)) if mm else None
    print(f"  M={m:2d} N={n} limit={lim:2d} {mem:6s} {cpu:6s} -> "
          f"{row.get('check', 'NO RESULT')} exit={p.returncode} "
          f"cpu={row.get('cpu_cycles')} accel={row.get('accel_call_cycles')}", flush=True)
    return row


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--jobs", type=int, default=8)
    ap.add_argument("--quick", action="store_true")
    a = ap.parse_args()
    pts = points(a.quick)
    print(f"{len(pts)} design points, {a.jobs} parallel gem5 runs")
    with ThreadPoolExecutor(a.jobs) as ex:
        rows = list(ex.map(run, pts))
    keys = ["M", "N", "limit", "mem", "cpu", "cpu_cycles", "accel_call_cycles", "accel_total",
            "load", "compute", "store", "check", "exit"] + list(STATS)
    os.makedirs(os.path.join(ROOT, "results"), exist_ok=True)
    with open(os.path.join(ROOT, "results/sweep.csv"), "w", newline="") as f:
        w = csv.DictWriter(f, fieldnames=keys, extrasaction="ignore")
        w.writeheader()
        w.writerows(rows)
    bad = [r for r in rows if r.get("check") != "ok" or r["exit"] != 0]
    print(f"wrote results/sweep.csv; {len(rows) - len(bad)}/{len(rows)} runs verified ok")
    sys.exit(1 if bad else 0)


if __name__ == "__main__":
    main()
