# Verilator end-to-end test of the Chisel accelerator.
#   make run [N=4] [TRIALS=200] [SEED=1]     generate RTL for an N x N array, build, run
#   make all-n                               run N = 2, 4, 8
N      ?= 4
TRIALS ?= 200
SEED   ?= 1
GEN    := generated/N$(N)
OBJ    := obj_dir/N$(N)
SBT    ?= sbt

.PHONY: rtl sim run all-n wave clean
rtl: $(GEN)/MatMulAccel.v
$(GEN)/MatMulAccel.v: $(wildcard ../chisel/src/main/scala/accel/*.scala)
	cd ../chisel && $(SBT) -batch "runMain accel.AccelTopDriver $(N) ../verilator/$(GEN)"

sim: $(OBJ)/sim_accel
$(OBJ)/sim_accel: $(GEN)/MatMulAccel.v sim_main.cpp ../sw/accel_regs.h
	@mkdir -p $(OBJ)
	verilator --cc --exe --build -j 0 -O2 --trace -Wno-fatal --top-module MatMulAccel \
	  -Mdir $(OBJ) $(GEN)/MatMulAccel.v sim_main.cpp -o sim_accel -CFLAGS "-O2 -std=c++17" >/dev/null

run: sim
	$(OBJ)/sim_accel $(TRIALS) $(SEED)

all-n:
	$(MAKE) run N=2 && $(MAKE) run N=4 && $(MAKE) run N=8

wave: sim
	$(OBJ)/sim_accel 3 $(SEED) +vcd && gtkwave accel_dump.vcd

clean:
	rm -rf obj_dir generated accel_dump.vcd
