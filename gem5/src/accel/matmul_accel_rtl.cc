#include "accel/matmul_accel_rtl.hh"

#include "base/logging.hh"
#include "base/trace.hh"
#include "debug/MatMulAccel.hh"
#include "mem/packet_access.hh"
#include "verilated.h"

#if __has_include("VMatMulAccel_N2.h")
#include "VMatMulAccel_N2.h"
#define HAVE_N2 1
#endif
#if __has_include("VMatMulAccel_N4.h")
#include "VMatMulAccel_N4.h"
#define HAVE_N4 1
#endif
#if __has_include("VMatMulAccel_N8.h")
#include "VMatMulAccel_N8.h"
#define HAVE_N8 1
#endif

// Legacy hook required by the Verilator runtime; each model uses its own
// VerilatedContext, so simulation time is not tracked through this function.
double sc_time_stamp() { return 0; }

namespace gem5
{

namespace
{

/** Adapter from the generic RtlPort interface to one Verilated class. */
template <class V>
class RtlAdapter : public RtlPort
{
    std::unique_ptr<VerilatedContext> ctx;
    std::unique_ptr<V> m;

  public:
    RtlAdapter() : ctx(new VerilatedContext), m(new V(ctx.get(), "accel")) {}
    ~RtlAdapter() override { m->final(); }

    void setClock(bool v) override { m->clock = v; }
    void setReset(bool v) override { m->reset = v; }
    void
    setMmio(uint32_t addr, uint32_t wdata, bool we, bool re) override
    {
        m->io_mmio_addr = addr;
        m->io_mmio_wdata = wdata;
        m->io_mmio_we = we;
        m->io_mmio_re = re;
    }
    uint32_t mmioRdata() override { return m->io_mmio_rdata; }
    void setMemReqReady(bool v) override { m->io_mem_req_ready = v; }
    bool memReqValid() override { return m->io_mem_req_valid; }
    uint32_t memReqAddr() override { return m->io_mem_req_addr; }
    bool memReqWrite() override { return m->io_mem_req_write; }
    uint32_t memReqWdata() override { return m->io_mem_req_wdata; }
    uint16_t memReqTag() override { return m->io_mem_req_tag; }
    void
    setMemResp(bool valid, uint16_t tag, uint32_t rdata) override
    {
        m->io_mem_resp_valid = valid;
        m->io_mem_resp_tag = tag;
        m->io_mem_resp_rdata = rdata;
    }
    bool busy() override { return m->io_busy; }
    bool interrupt() override { return m->io_interrupt; }
    void eval() override { m->eval(); }
};

std::unique_ptr<RtlPort>
makeRtl(unsigned n)
{
    switch (n) {
#ifdef HAVE_N2
      case 2: return std::make_unique<RtlAdapter<VMatMulAccel_N2>>();
#endif
#ifdef HAVE_N4
      case 4: return std::make_unique<RtlAdapter<VMatMulAccel_N4>>();
#endif
#ifdef HAVE_N8
      case 8: return std::make_unique<RtlAdapter<VMatMulAccel_N8>>();
#endif
      default:
        fatal("MatMulAccelRTL: no Verilated variant for array_dim=%u "
              "(run scripts/verilate_for_gem5.sh with SIZES including it)", n);
    }
}

} // anonymous namespace

MatMulAccelRTL::MatMulAccelRTL(const Params &p)
    : DmaDevice(p),
      rtl(makeRtl(p.array_dim)),
      pioAddr(p.pio_addr), pioSize(p.pio_size), pioDelay(p.pio_latency),
      tickEvent([this] { tick(); }, name() + ".tick"),
      stats(this)
{
    // Synchronous reset for a few cycles (not counted as simulated cycles).
    rtl->setMmio(0, 0, false, false);
    rtl->setMemResp(false, 0, 0);
    rtl->setMemReqReady(false);
    rtl->setReset(true);
    for (int i = 0; i < 5; i++) {
        rtl->setClock(false); rtl->eval();
        rtl->setClock(true);  rtl->eval();
    }
    rtl->setReset(false);
    rtl->setClock(false);
    rtl->eval();
}

MatMulAccelRTL::~MatMulAccelRTL() = default;

AddrRangeList
MatMulAccelRTL::getAddrRanges() const
{
    return { RangeSize(pioAddr, pioSize) };
}

Tick
MatMulAccelRTL::read(PacketPtr pkt)
{
    panic_if(pkt->getSize() != 4, "MatMulAccelRTL: only 32-bit MMIO accesses");
    // Preserve program order: a write still queued for the RTL must take effect before
    // this read observes register state. (In-order CPUs wait for the write response,
    // which is later than the next RTL edge, so this is normally a no-op.)
    while (!pendingWrites.empty()) {
        clockCycle();
        stats.orderingCycles++;
    }
    uint32_t off = pkt->getAddr() - pioAddr;
    rtl->setClock(false);
    rtl->setMmio(off, 0, false, true);
    rtl->eval();
    uint32_t v = rtl->mmioRdata();
    rtl->setMmio(0, 0, false, false);
    rtl->eval();
    DPRINTF(MatMulAccel, "MMIO read  [0x%02x] -> 0x%08x\n", off, v);
    stats.mmioReads++;
    pkt->setLE<uint32_t>(v);
    pkt->makeAtomicResponse();
    return pioDelay;
}

Tick
MatMulAccelRTL::write(PacketPtr pkt)
{
    panic_if(pkt->getSize() != 4, "MatMulAccelRTL: only 32-bit MMIO accesses");
    uint32_t off = pkt->getAddr() - pioAddr;
    uint32_t v = pkt->getLE<uint32_t>();
    DPRINTF(MatMulAccel, "MMIO write [0x%02x] <- 0x%08x\n", off, v);
    pendingWrites.push_back({off, v});
    stats.mmioWrites++;
    scheduleTick();
    pkt->makeAtomicResponse();
    return pioDelay;
}

bool
MatMulAccelRTL::hasWork()
{
    return rtl->busy() || !pendingWrites.empty() || !responses.empty() ||
           outstandingDma > 0;
}

void
MatMulAccelRTL::scheduleTick()
{
    if (tickEvent.scheduled())
        return;
    Tick when = clockEdge(Cycles(0));
    if (when <= lastCycleTick)
        when = clockEdge(Cycles(1));
    schedule(tickEvent, when);
}

void
MatMulAccelRTL::tick()
{
    lastCycleTick = curTick();
    clockCycle();
    if (hasWork())
        schedule(tickEvent, clockEdge(Cycles(1)));
}

void
MatMulAccelRTL::clockCycle()
{
    rtl->setClock(false);

    if (!pendingWrites.empty()) {
        auto w = pendingWrites.front();
        pendingWrites.pop_front();
        rtl->setMmio(w.addr, w.data, true, false);
    } else {
        rtl->setMmio(0, 0, false, false);
    }

    if (!responses.empty()) {
        auto r = responses.front();
        responses.pop_front();
        rtl->setMemResp(true, r.tag, r.data);
        if (!responses.empty())
            stats.respStallCycles++;
    } else {
        rtl->setMemResp(false, 0, 0);
    }

    rtl->setMemReqReady(true);
    rtl->eval();

    if (rtl->memReqValid()) {
        auto *r = new DmaReq{this, rtl->memReqTag(), rtl->memReqWrite(),
                             rtl->memReqWdata()};
        Addr addr = rtl->memReqAddr();
        auto *ev = new EventFunctionWrapper([r] { r->dev->dmaDone(r); },
                                            name() + ".dmaDone", true);
        outstandingDma++;
        if (r->write) {
            stats.dmaWrites++;
            dmaWrite(addr, 4, ev, reinterpret_cast<uint8_t *>(&r->data));
        } else {
            stats.dmaReads++;
            dmaRead(addr, 4, ev, reinterpret_cast<uint8_t *>(&r->data));
        }
    }

    rtl->setClock(true);
    rtl->eval();
    stats.rtlCycles++;
}

void
MatMulAccelRTL::dmaDone(DmaReq *r)
{
    outstandingDma--;
    responses.push_back({r->tag, r->write ? 0u : r->data});
    delete r;
    scheduleTick();
}

MatMulAccelRTL::AccelStats::AccelStats(statistics::Group *parent)
    : statistics::Group(parent),
      ADD_STAT(rtlCycles, statistics::units::Cycle::get(),
               "RTL clock cycles simulated (clock gated while idle)"),
      ADD_STAT(mmioReads, statistics::units::Count::get(), "MMIO reads"),
      ADD_STAT(mmioWrites, statistics::units::Count::get(), "MMIO writes"),
      ADD_STAT(dmaReads, statistics::units::Count::get(), "32-bit DMA reads issued"),
      ADD_STAT(dmaWrites, statistics::units::Count::get(), "32-bit DMA writes issued"),
      ADD_STAT(respStallCycles, statistics::units::Cycle::get(),
               "Cycles with more than one DMA response waiting for the RTL"),
      ADD_STAT(orderingCycles, statistics::units::Cycle::get(),
               "Extra RTL cycles run to apply a queued MMIO write before a read")
{
}

} // namespace gem5
