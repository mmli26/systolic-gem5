#!/bin/bash
# Run the bare-metal program on the RTL-in-gem5 system.
#   scripts/run_gem5.sh [--cmd "test" | --cmd "bench 32 8"] [--array-dim 4] [--cpu minor] ...
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
GEM5="${GEM5:-$HOME/Code/tools/gem5/build/RISCV/gem5.opt}"
[ -x "$GEM5" ] || { echo "gem5 not found at $GEM5 (set GEM5=...)"; exit 1; }
make -s -C "$ROOT/sw"
exec "$GEM5" --outdir="$ROOT/m5out" "$ROOT/gem5/configs/accel_system.py" "$ROOT/sw/test_matmul.elf" "$@"
