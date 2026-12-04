# gem5 system for the Verilated MatMulAccel RTL.
#
# RISC-V full-system mode, bare metal (no operating system): the program is loaded by
# RiscvBareMetal and talks to the host through semihosting (console, command line, exit).
#
#   CPU (timing/minor/o3) -> L1I/L1D -> L2 -> coherent system bus -> DRAM @ 0x80000000
#   MatMulAccelRTL: MMIO registers @ 0x20000000 on the system bus (uncacheable),
#                   DMA port -> 4 KiB I/O cache -> system bus (coherent with CPU caches)
#
# Example:
#   gem5.opt gem5/configs/accel_system.py sw/test_matmul.elf --cmd "test"
#   gem5.opt gem5/configs/accel_system.py sw/test_matmul.elf --cmd "bench 32 8" --array-dim 8
import argparse
import sys

import m5
from m5.objects import *
from m5.objects.RiscvCPU import RiscvMinorCPU, RiscvO3CPU, RiscvTimingSimpleCPU

ACCEL_BASE = 0x20000000

parser = argparse.ArgumentParser(description="MatMulAccel RTL co-simulation system")
parser.add_argument("binary", help="bare-metal RISC-V ELF")
parser.add_argument("--cmd", default="test", help="command line passed to the program")
parser.add_argument("--cpu", choices=["timing", "minor", "o3"], default="minor")
parser.add_argument("--array-dim", type=int, default=4, help="systolic array N (2, 4, 8)")
parser.add_argument("--mem", choices=["ddr3", "ddr4", "lpddr3"], default="ddr4")
parser.add_argument("--clock", default="1GHz", help="CPU and accelerator clock")
parser.add_argument("--no-l2", action="store_true")
args = parser.parse_args()

system = RiscvSystem()
system.mem_mode = "timing"
system.mem_ranges = [AddrRange(start=0x80000000, size="256MiB")]
system.cache_line_size = 64
system.voltage_domain = VoltageDomain(voltage="1V")
system.clk_domain = SrcClockDomain(clock=args.clock, voltage_domain=system.voltage_domain)

system.workload = RiscvBareMetal(
    bootloader=args.binary,
    semihosting=RiscvSemihosting(cmd_line=f"{args.binary} {args.cmd}"),
)

system.membus = SystemXBar()
# Unmapped addresses (e.g. wrong-path speculative fetches) get an error response
# instead of aborting the simulation, as in gem5's other full-system configs.
system.membus.badaddr_responder = BadAddr(warn_access="")
system.membus.default = system.membus.badaddr_responder.pio
system.iobus = IOXBar()
system.system_port = system.membus.cpu_side_ports

# Minimal HiFive platform (CLINT/PLIC/UART) so the CPU has its interrupt plumbing.
system.platform = HiFive()
system.platform.rtc = RiscvRTC(frequency="100MHz")
system.platform.clint.int_pin = system.platform.rtc.int_pin
system.platform.pci_host.internal_connect()
system.platform.pci_host.connect_upper_bus(system.iobus, True)
system.platform.attachOnChipIO(system.membus)
system.platform.attachOffChipIO(system.iobus)
system.platform.attachPlic()
system.platform.setNumCores(1)
system.bridge = Bridge(delay="50ns")
system.bridge.mem_side_port = system.iobus.cpu_side_ports
system.bridge.cpu_side_port = system.membus.mem_side_ports
system.bridge.ranges = system.platform._off_chip_ranges()

# ---- CPU and caches ----
cpu_cls = {"timing": RiscvTimingSimpleCPU, "minor": RiscvMinorCPU, "o3": RiscvO3CPU}[args.cpu]
system.cpu = cpu_cls(cpu_id=0)


def l1(size):
    return Cache(size=size, assoc=4, tag_latency=1, data_latency=1, response_latency=1,
                 mshrs=8, tgts_per_mshr=16)


system.cpu.icache = l1("32KiB")
system.cpu.dcache = l1("32KiB")
system.cpu.icache_port = system.cpu.icache.cpu_side
system.cpu.dcache_port = system.cpu.dcache.cpu_side
if args.no_l2:
    system.cpu.icache.mem_side = system.membus.cpu_side_ports
    system.cpu.dcache.mem_side = system.membus.cpu_side_ports
else:
    system.l2bus = L2XBar()
    system.l2 = Cache(size="512KiB", assoc=8, tag_latency=10, data_latency=10,
                      response_latency=10, mshrs=20, tgts_per_mshr=12)
    system.cpu.icache.mem_side = system.l2bus.cpu_side_ports
    system.cpu.dcache.mem_side = system.l2bus.cpu_side_ports
    system.l2.cpu_side = system.l2bus.mem_side_ports
    system.l2.mem_side = system.membus.cpu_side_ports

system.cpu.createInterruptController()
system.cpu.createThreads()

# ---- accelerator ----
system.accel = MatMulAccelRTL(pio_addr=ACCEL_BASE, pio_size=0x1000, array_dim=args.array_dim)
system.accel.pio = system.membus.mem_side_ports
# The DMA port goes through a small I/O cache. gem5's classic coherence protocol does
# not allow sub-line (4-byte) writes to pass a line held Modified by the CPU caches;
# the I/O cache performs the line-granular read-modify-write, as in gem5's FS configs.
system.iocache = Cache(size="4KiB", assoc=8, tag_latency=2, data_latency=2,
                       response_latency=2, mshrs=32, tgts_per_mshr=16,
                       addr_ranges=system.mem_ranges)
system.accel.dma = system.iocache.cpu_side
system.iocache.mem_side = system.membus.cpu_side_ports

uncacheable = [
    *system.platform._on_chip_ranges(),
    *system.platform._off_chip_ranges(),
    AddrRange(ACCEL_BASE, size=0x1000),
]
system.cpu.mmu.pma_checker = PMAChecker(uncacheable=uncacheable)

# ---- memory ----
dram = {"ddr3": DDR3_1600_8x8, "ddr4": DDR4_2400_8x8, "lpddr3": LPDDR3_1600_1x32}[args.mem]
system.mem_ctrl = MemCtrl()
system.mem_ctrl.dram = dram(range=system.mem_ranges[0])
system.mem_ctrl.port = system.membus.mem_side_ports

root = Root(full_system=True, system=system)
m5.instantiate()
print(f"cpu={args.cpu} array_dim={args.array_dim} mem={args.mem} cmd='{args.cmd}'", flush=True)
exit_event = m5.simulate()
print(f"Exiting @ tick {m5.curTick()} because {exit_event.getCause()} (code {exit_event.getCode()})")
sys.exit(exit_event.getCode())
