// ======================================================================
// \title  DmaChannel.hpp
// \author tumbar
// \brief  hpp file for DmaChannel helper class
// ======================================================================

#ifndef Samd21_DmaChannel_HPP
#define Samd21_DmaChannel_HPP

#include "fprime-samd/Drv/Types/PriorityEnumAc.hpp"
#include "fprime-samd/Drv/Types/TransactionTypeEnumAc.hpp"
#include "fprime-samd/Drv/Types/TriggerSourceEnumAc.hpp"
#include "fprime-samd/Drv/Types/WritebackSerializableAc.hpp"

namespace Samd21 {

//! The DMAC requires descriptors to be aligned to their 16-byte size (datasheet DMAC BASEADDR/WRBADDR)
static constexpr U32 DMAC_DESCRIPTOR_ALIGNMENT = 16;

struct DmacDescriptor {
    U16 btctrl;
    U16 btcnt;
    U32 srcaddr;
    U32 dstaddr;
    U32 descaddr;
};

class DmaChannel final {
  public:
    DmaChannel();

    //! Set the channel ID (called during initialization)
    void setChannelId(U8 channel_id) { m_channel_id = channel_id; }

    //! Queue a DMA transaction on this channel
    //! If channel is idle, starts immediately. If busy, appends to linked descriptor chain.
    //! Returns true if the append patched the write-back of a currently-executing
    //! tail node on a multi-node chain (the case that previously dropped the
    //! transaction); false for an idle start or a plain mid-chain append.
    bool queueTransaction(const Samd21::Dma::TriggerSource& trigger,
                          const Samd21::Dma::TransactionType& action,
                          const Samd21::Dma::Priority& priority,
                          DmacDescriptor* descriptor);

    //! Link the last descriptor back to the first to create a circular buffer
    //! The channel must have at least one linked descriptor already queued.
    //! Once called, the channel is marked as circular and descriptors will not be freed.
    void linkToFront();

    //! Suspend channel, read writeback, resume channel
    void readWriteback(Samd21::Dma::Writeback& result);

    //! Abort the active transaction and drop the queued chain by disabling the
    //! channel. Reports the beats remaining on the transaction that was executing
    //! (from the write-back) via \p remainingBeats, then marks the channel idle.
    //! Disabling raises no DMAC interrupt, so the caller must synthesize the
    //! completion reply itself. Asserts if the channel is idle or circular.
    void abort(U16& remainingBeats);

    //! Restart a channel that auto-disabled before `desc` was linked onto its chain: load
    //! `desc` as the new base descriptor and re-enable. Caller owns the bookkeeping and has
    //! selected nothing (CHID is set here). Interrupts must be disabled.
    void restart(const DmacDescriptor* desc);

    //! True when the hardware has the channel enabled (CHID is set here)
    bool isEnabled();

    //! Check if channel is busy
    bool isBusy() const { return m_busy; }

    //! Check if channel is in circular buffer mode
    bool isCircular() const { return m_circular; }

    //! Mark channel as idle (called from ISR on completion)
    void markIdle();

  private:
    //! Start transaction on idle channel with pre-configured descriptor
    void startTransaction(const Samd21::Dma::TriggerSource& trigger,
                          const Samd21::Dma::TransactionType& action,
                          const Samd21::Dma::Priority& priority,
                          DmacDescriptor* desc);

    //! Append descriptor to end of linked list on busy channel.
    //! Returns true if the DMA was executing the tail node (write-back patched).
    bool appendToChain(DmacDescriptor* desc);

    U8 m_channel_id;
    bool m_busy;
    bool m_circular;
};

}  // namespace Samd21

#endif