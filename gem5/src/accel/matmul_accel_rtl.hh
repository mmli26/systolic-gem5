/*
 * MatMulAccelRTL: co-simulates the Verilated Chisel MatMulAccel inside gem5.
 *
 *  - MMIO: CPU loads/stores on the pio port drive the RTL's mmio_* signals.
 *  - Clock: the RTL is clocked once per cycle of this object's clock domain while it
 *    has work (busy, queued MMIO writes, outstanding or returned DMA). When idle the
 *    clock is gated (not simulated), which does not change any architectural state.
 *  - Memory: every RTL request (32-bit read or write with a tag) becomes a gem5 DMA
 *    transaction; completions are fed back to the RTL as tagged responses, at most one
 *    per cycle, in completion order.
 */
#ifndef __ACCEL_MATMUL_ACCEL_RTL_HH__
#define __ACCEL_MATMUL_ACCEL_RTL_HH__

#include <cstdint>
#include <deque>
#include <memory>

#include "base/statistics.hh"
#include "dev/dma_device.hh"
#include "params/MatMulAccelRTL.hh"
#include "sim/eventq.hh"

namespace gem5
{

/** Uniform view of one Verilated variant (the generated classes differ only by name). */
class RtlPort
{
  public:
    virtual ~RtlPort() = default;
    virtual void setClock(bool v) = 0;
    virtual void setReset(bool v) = 0;
    virtual void setMmio(uint32_t addr, uint32_t wdata, bool we, bool re) = 0;
    virtual uint32_t mmioRdata() = 0;
    virtual void setMemReqReady(bool v) = 0;
    virtual bool memReqValid() = 0;
    virtual uint32_t memReqAddr() = 0;
    virtual bool memReqWrite() = 0;
    virtual uint32_t memReqWdata() = 0;
    virtual uint16_t memReqTag() = 0;
    virtual void setMemResp(bool valid, uint16_t tag, uint32_t rdata) = 0;
    virtual bool busy() = 0;
    virtual bool interrupt() = 0;
    virtual void eval() = 0;
};

class MatMulAccelRTL : public DmaDevice
{
  public:
    PARAMS(MatMulAccelRTL);
    MatMulAccelRTL(const Params &p);
    ~MatMulAccelRTL() override;

    AddrRangeList getAddrRanges() const override;
    Tick read(PacketPtr pkt) override;
    Tick write(PacketPtr pkt) override;

  private:
    struct MmioWrite { uint32_t addr; uint32_t data; };
    struct Resp { uint16_t tag; uint32_t data; };
    struct DmaReq { MatMulAccelRTL *dev; uint16_t tag; bool write; uint32_t data; };

    void clockCycle();          // one RTL clock cycle
    void tick();                // tickEvent handler
    void scheduleTick();
    bool hasWork();
    void dmaDone(DmaReq *r);

    std::unique_ptr<RtlPort> rtl;
    const Addr pioAddr;
    const Addr pioSize;
    const Tick pioDelay;

    std::deque<MmioWrite> pendingWrites;
    std::deque<Resp> responses;
    unsigned outstandingDma = 0;
    Tick lastCycleTick = MaxTick;
    EventFunctionWrapper tickEvent;

    struct AccelStats : public statistics::Group
    {
        AccelStats(statistics::Group *parent);
        statistics::Scalar rtlCycles;
        statistics::Scalar mmioReads;
        statistics::Scalar mmioWrites;
        statistics::Scalar dmaReads;
        statistics::Scalar dmaWrites;
        statistics::Scalar respStallCycles;
        statistics::Scalar orderingCycles;
    } stats;
};

} // namespace gem5

#endif // __ACCEL_MATMUL_ACCEL_RTL_HH__
