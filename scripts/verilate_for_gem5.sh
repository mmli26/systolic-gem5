#!/bin/bash
# Generate Verilog from Chisel for each array size and Verilate it into C++ that the
# gem5 build compiles (gem5/src/accel/verilated/). Each variant gets its own class prefix
# (VMatMulAccel_N<k>) so several array sizes can live in one gem5 binary.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
OUT="$ROOT/gem5/src/accel/verilated"
SIZES="${SIZES:-2 4 8}"
rm -rf "$OUT"; mkdir -p "$OUT"
for n in $SIZES; do
  gen="$ROOT/verilator/generated/N$n"
  if [ ! -f "$gen/MatMulAccel.v" ] || [ -n "$(find "$ROOT/chisel/src/main" -newer "$gen/MatMulAccel.v" -name '*.scala')" ]; then
    (cd "$ROOT/chisel" && sbt -batch "runMain accel.AccelTopDriver $n $gen")
  fi
  verilator --cc -O3 -Wno-fatal --top-module MatMulAccel --prefix "VMatMulAccel_N$n" \
    -Mdir "$OUT" "$gen/MatMulAccel.v"
done
rm -f "$OUT"/*.mk "$OUT"/*.d "$OUT"/*.dat
echo "Verilated variants: $SIZES -> $OUT"
ls "$OUT"
