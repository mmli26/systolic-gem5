from m5.objects.Device import DmaDevice
from m5.params import *
from m5.proxy import *


class MatMulAccelRTL(DmaDevice):
    """Chisel MatMulAccel RTL, Verilated and clocked inside gem5.

    The CPU programs the accelerator through the pio port (MMIO). Every memory request
    the RTL issues becomes a gem5 DMA transaction on the dma port.
    """

    type = "MatMulAccelRTL"
    cxx_header = "accel/matmul_accel_rtl.hh"
    cxx_class = "gem5::MatMulAccelRTL"

    pio_addr = Param.Addr("Base address of the MMIO registers")
    pio_size = Param.Addr(0x1000, "Size of the MMIO region")
    pio_latency = Param.Latency("2ns", "Latency of an MMIO access")
    array_dim = Param.Unsigned(4, "Systolic array dimension N (must be a Verilated variant)")
