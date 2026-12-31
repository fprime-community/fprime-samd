// ======================================================================
// \title  UsartDriver.cpp
// \author tumbar
// \brief  cpp file for UsartDriver component implementation class
// ======================================================================

#include "fprime-samd/Drv/UsartDriver/UsartDriver.hpp"
#include "Drv/ByteStreamDriverModel/ByteStreamStatusEnumAc.hpp"
#include "Fw/Types/Assert.hpp"
#include "Fw/Types/SuccessEnumAc.hpp"
#include "config/FwAssertArgTypeAliasAc.h"
#include "config/FwIndexTypeAliasAc.h"
#include "fprime-samd/Drv/Types/CriticalSection.hpp"
#include "fprime-samd/Drv/Types/PriorityEnumAc.hpp"
#include "fprime-samd/Drv/Types/Sercom.hpp"
#include "fprime-samd/Drv/Types/ThinBuffer.hpp"
#include "fprime-samd/Drv/UsartDriver/UsartDriverHardware.hpp"
#include "fprime-samd/Drv/UsartDriver/UsartDriver_DmaChannelEnumAc.hpp"
#include "samd-config/UsartDriverConfig.hpp"

namespace Samd21 {

// ----------------------------------------------------------------------
// Component construction and destruction
// ----------------------------------------------------------------------

UsartDriver::UsartDriver(const char* const compName)
    : UsartDriverComponentBase(compName),
      m_sercom(SercomKind::SERCOM_0),
      m_rx_data{nullptr, nullptr},
      m_rx_buffer_size(0),
      m_rx_allocator(nullptr),
      m_rx_allocation_id(0),
      m_active_rx(RxDmaBufferID::INVALID),
      m_configured(false),
      m_started(false),
      m_active_processed(0),
      m_tx_done_count(0),
      m_tx_returned_count(0),
      m_rx_done_count(0),
      m_rx_consumed_count(0),
      m_last_sched_rx_done(0),
      m_partial_pending(false),
      m_partial_rx_done(0),
      m_partial_filled(0),
      m_rxOverflows(0),
      m_rxOverruns(0),
      m_rxBytes(0),
      m_txBytes(0) {}

UsartDriver::~UsartDriver() = default;

void UsartDriver::configure(SercomKind sercom,
                            RxPinOut rx,
                            TxPinOut tx,
                            ClockMode clock,
                            CommunicationMode mode,
                            BaudRate baud_rate,
                            DataOrder data_order,
                            DataBits data_bits,
                            StopBits stop_bits,
                            Parity parity,
                            FwEnumStoreType allocationId,
                            Fw::MemAllocator& allocator,
                            U16 rxBufferSize) {
    FW_ASSERT(!this->m_configured, sercom.e);
    FW_ASSERT(rxBufferSize > 0, sercom.e);

    // Acquire the RX double buffer. The allocator lowers the size (to 0) when it
    // cannot supply the whole request, so check both the pointer and the size.
    const FwSizeType requested = rxMemorySize(rxBufferSize);
    FwSizeType size = requested;
    bool recoverable = false;
    U8* const rxMemory = static_cast<U8*>(allocator.allocate(allocationId, size, recoverable, alignof(U8)));
    FW_ASSERT(rxMemory != nullptr, sercom.e, static_cast<FwAssertArgType>(requested));
    FW_ASSERT(size >= requested, sercom.e, static_cast<FwAssertArgType>(size), static_cast<FwAssertArgType>(requested));

    // Store configuration
    m_sercom = sercom;
    this->m_rx_allocator = &allocator;
    this->m_rx_allocation_id = allocationId;
    this->m_rx_data[0] = rxMemory;
    this->m_rx_data[1] = rxMemory + rxBufferSize;
    this->m_rx_buffer_size = rxBufferSize;

    // Configure and enable the SERCOM USART peripheral.
    UsartHardware::UsartHal::configure(sercom, rx, tx, clock, mode, baud_rate, data_order, data_bits, stop_bits,
                                       parity);

    // Initialize the RX state
    this->m_active_rx = RxDmaBufferID::A;
    this->m_active_processed = 0;

    // No port calls past this point: configure() must stay safe to call before
    // init() (see the header). Anything that talks to other components goes in start().
    this->m_configured = true;
}

void UsartDriver::cleanup() {
    // Only configure() allocates, so there is nothing to return without it
    if (this->m_rx_allocator != nullptr) {
        this->m_rx_allocator->deallocate(this->m_rx_allocation_id, this->m_rx_data[0]);
        this->m_rx_allocator = nullptr;
        this->m_rx_data[0] = nullptr;
        this->m_rx_data[1] = nullptr;
    }
}

void UsartDriver::start() {
    FW_ASSERT(this->m_configured, this->m_sercom);
    FW_ASSERT(!this->m_started, this->m_sercom);

    // Queue the Rx buffer to get the DMA to start reading from the uart
    if (this->isConnected_dmaQueueOut_OutputPort(UsartDriver_DmaChannel::RX)) {
        // Send these buffers to the DMA
        this->dmaQueueRxSend(ThinBuffer(this->m_rx_data[0], this->m_rx_buffer_size));
        this->dmaQueueRxSend(ThinBuffer(this->m_rx_data[1], this->m_rx_buffer_size));
        this->dmaRxCircular_out(0);
    }

    // schedIn reads the RX DMA channel, so only enable it once the buffers are queued
    this->m_started = true;

    if (this->isConnected_ready_OutputPort(0)) {
        this->ready_out(0);
    }
}

// ----------------------------------------------------------------------
// Handler implementations for typed input ports
// ----------------------------------------------------------------------

void UsartDriver::schedIn_handler(FwIndexType portNum, U32 context) {
    // Before start() the RX DMA channel is empty: reading it would report a full
    // buffer of garbage, so wait for start() rather than configure()
    if (this->m_started) {
        // Check the SERCOM RX hardware overflow flag. This is a plain register
        // read (no channel suspend) and is safe to do at any RX rate; it tells us
        // whether the peripheral silently dropped any bytes since the last tick.
        if (UsartHardware::UsartHal::checkAndClearRxOverflow(this->m_sercom)) {
            this->m_rxOverflows++;
        }

        // High-RX watchdog. Reading the in-progress transfer suspends the RX DMA
        // channel (see DmaChannel::readWriteback), which risks a BUFOVF drop while
        // bytes are streaming in. If a full buffer completed since the previous tick,
        // RX is busy and full buffers are already delivered by their completion, so
        // skip the partial read; it only matters during idle, to extract a tail.
        const U32 rxDone = this->m_rx_done_count;
        const bool rxBusy = (rxDone != this->m_last_sched_rx_done);
        this->m_last_sched_rx_done = rxDone;

        if (!rxBusy) {
            // Interrupts stay off across the read so the fill level and the buffer
            // it belongs to (the completion count) come from the same moment.
            U32 partialRxDone;
            U16 filled;
            {
                CriticalSection cs;
                partialRxDone = this->m_rx_done_count;
                const auto currentRx = this->dmaRxRead_out(0);
                FW_ASSERT(currentRx.get_btcnt() <= this->m_rx_buffer_size, this->m_sercom,
                          static_cast<FwAssertArgType>(currentRx.get_btcnt()));
                // Absolute count of bytes filled in the current DMA buffer so far
                filled = static_cast<U16>(this->m_rx_buffer_size - currentRx.get_btcnt());
            }

            // Only wake activeIn if there is something new to drain
            if ((partialRxDone != this->m_rx_consumed_count) || (filled > this->m_active_processed)) {
                this->m_partial_pending = true;
                this->m_partial_rx_done = partialRxDone;
                this->m_partial_filled = filled;
            }
        }

        // Emit diagnostics on the sched tick (no added TX load beyond telemetry).
        auto time = getTime();
        this->tlmWrite_rxOverflows(this->m_rxOverflows, time);
        this->tlmWrite_rxOverruns(this->m_rxOverruns, time);
        this->tlmWrite_rxBytes(this->m_rxBytes, time);
        this->tlmWrite_txBytes(this->m_txBytes, time);
    }
}

bool UsartDriver::activeIn_handler(FwIndexType portNum, U32 context) {
    if (!this->m_configured) {
        // Not configured: nothing to do this tick.
        return false;
    }

    // Tracks whether any work was done this tick. Returned to the caller so the
    // cycler knows whether to re-invoke us or let it go idle.
    bool didWork = false;

    // TX: return one buffer per completed DMA transfer, in submission order
    const U32 txDone = this->m_tx_done_count;
    while (this->m_tx_returned_count != txDone) {
        ThinBuffer thinBuffer;
        const Fw::Success status = this->m_tx_queue.dequeue(thinBuffer);
        // Every completion belongs to a transfer queued by send_handler
        FW_ASSERT(status == Fw::Success::SUCCESS, status);
        this->m_tx_returned_count++;
        didWork = true;

        Fw::Buffer thickBuffer = thinBuffer.getBuffer();
        this->sendReturnOut_out(0, thickBuffer, Drv::ByteStreamStatus::OP_OK);
    }

    // RX: buffer number N (counting completions) is filled while m_rx_done_count == N
    // and lives in m_rx[N % 2]. The active buffer is number m_rx_consumed_count; the
    // DMA is filling number rxDone.
    const U32 rxDone = this->m_rx_done_count;
    U32 lag = rxDone - this->m_rx_consumed_count;

    if (lag > 1) {
        // The DMA has wrapped back into the active buffer and is overwriting bytes
        // that were never forwarded. Everything older than the last completed buffer
        // is lost: drop it and count it, then carry on from the last completed buffer
        // (intact, the DMA is filling the other one).
        this->m_rxOverruns += lag - 1;
        this->advanceRx(lag - 1);
        lag = 1;
        didWork = true;
    }

    // A partial read of the active buffer goes first so its bytes stay in order
    if (this->m_partial_pending && (this->m_partial_rx_done == this->m_rx_consumed_count)) {
        didWork = this->forwardRx(this->m_partial_filled) || didWork;
        this->m_partial_pending = false;
    }

    if (lag == 1) {
        // The active buffer is complete: forward its remainder and move to the next
        this->forwardRx(this->m_rx_buffer_size);
        this->advanceRx(1);
        didWork = true;
    }

    // A partial read taken after that completion belongs to the new active buffer.
    // One for a buffer that has since been retired or dropped is stale.
    if (this->m_partial_pending) {
        if (this->m_partial_rx_done == this->m_rx_consumed_count) {
            didWork = this->forwardRx(this->m_partial_filled) || didWork;
        }
        this->m_partial_pending = false;
    }

    return didWork;
}

bool UsartDriver::forwardRx(U16 filled) {
    FW_ASSERT(filled <= this->m_rx_buffer_size, this->m_sercom, filled);

    // A fill level at or below what was already forwarded has nothing new. This
    // happens when a partial read races a completion: the read then sees the next
    // buffer's (lower) level while the completion count still names this one.
    if (filled <= this->m_active_processed) {
        return false;
    }

    const U16 newBytes = static_cast<U16>(filled - this->m_active_processed);

    // Wrap the newly received region of the current DMA buffer in a Fw::Buffer
    U8* data = nullptr;
    switch (this->m_active_rx) {
        case RxDmaBufferID::A:
            data = this->m_rx_data[0];
            break;
        case RxDmaBufferID::B:
            data = this->m_rx_data[1];
            break;
        default:
            FW_ASSERT(false, static_cast<FwAssertArgType>(this->m_active_rx));
            break;
    }
    Fw::Buffer thickBuffer(data + this->m_active_processed, newBytes);
    this->m_active_processed = filled;

    // Send the data we received to downstream uplink
    this->m_rxBytes += static_cast<U32>(newBytes);
    if (this->isConnected_recv_OutputPort(0)) {
        this->recv_out(0, thickBuffer, Drv::ByteStreamStatus::OP_OK);
    }
    return true;
}

void UsartDriver::advanceRx(U32 count) {
    // Two buffers: an odd number of completions swaps the active buffer
    if ((count % 2) != 0) {
        switch (this->m_active_rx) {
            case RxDmaBufferID::A:
                this->m_active_rx = RxDmaBufferID::B;
                break;
            case RxDmaBufferID::B:
                this->m_active_rx = RxDmaBufferID::A;
                break;
            default:
                FW_ASSERT(false, static_cast<FwAssertArgType>(this->m_active_rx));
                break;
        }
    }
    this->m_rx_consumed_count += count;
    this->m_active_processed = 0;
}

void UsartDriver::dmaReplyIn_handler(FwIndexType portNum, const Samd21::Dma::Reply& reply) {
    switch (portNum) {
        case UsartDriver_DmaChannel::TX:
            this->dmaReplyTxIsr(reply);
            break;
        case UsartDriver_DmaChannel::RX:
            this->dmaReplyRxIsr(reply);
            break;
        default:
            FW_ASSERT(false, static_cast<FwAssertArgType>(portNum));
    }
}

void UsartDriver::recvReturnIn_handler(FwIndexType portNum, Fw::Buffer& fwBuffer) {
    // The downstream process gave us our buffer back. These buffers never leave the
    // DMA chain, so there is nothing to do. Overrun (the DMA lapping a buffer before
    // it was drained) is detected from the completion count in activeIn_handler.
}

void UsartDriver::send_handler(FwIndexType portNum, Fw::Buffer& fwBuffer) {
    FW_ASSERT(this->m_configured);
    FW_ASSERT(fwBuffer.getData() != nullptr);

    auto status = this->m_tx_queue.enqueue(ThinBuffer(fwBuffer));
    if (status == Fw::Success::SUCCESS) {
        this->m_txBytes += static_cast<U32>(fwBuffer.getSize());
        // This job has been added to the queue, send it to the DMA
        // Note: Use DATA.reg to get the actual register address, not the structure address
        this->dmaQueueOut_out(
            UsartDriver_DmaChannel::TX, SercomUtil::txDmaTrigger(m_sercom), Dma::TransactionType::BEAT,
            Dma::Priority::PRIORITY_0, static_cast<U32>(reinterpret_cast<uintptr_t>(fwBuffer.getData())),
            UsartHardware::UsartHal::getDataRegisterAddress(m_sercom), fwBuffer.getSize(), Dma::BeatSize::BYTE,
            /* increment source */ true,
            /* incrementDestination */ false, Dma::AddressIncrementStepSize::SIZE_1, Dma::StepSelection::SOURCE);
    } else {
        // We could not add this buffer to the queue
        // Reply back to the producer with a "retry"
        this->sendReturnOut_out(0, fwBuffer, Drv::ByteStreamStatus::SEND_RETRY);
    }
}

Drv::ByteStreamStatus UsartDriver::sendSync_handler(FwIndexType portNum, Fw::Buffer& sendBuffer) {
    FW_ASSERT((sendBuffer.getData() != nullptr) || (sendBuffer.getSize() == 0),
              static_cast<FwAssertArgType>(sendBuffer.getSize()));
    UsartHardware::UsartHal::sendSync(this->m_sercom, sendBuffer.getData(), sendBuffer.getSize());
    return Drv::ByteStreamStatus::OP_OK;
}

void UsartDriver::dmaQueueRxSend(const ThinBuffer& buffer) {
    this->dmaQueueOut_out(
        UsartDriver_DmaChannel::RX, SercomUtil::rxDmaTrigger(m_sercom), Dma::TransactionType::BEAT,
        Dma::Priority::PRIORITY_0, UsartHardware::UsartHal::getDataRegisterAddress(m_sercom),
        static_cast<U32>(reinterpret_cast<uintptr_t>(buffer.getData())), buffer.getSize(), Dma::BeatSize::BYTE,
        /* increment source */ false,
        /* incrementDestination */ true, Dma::AddressIncrementStepSize::SIZE_1, Dma::StepSelection::DESTINATION);
}

void UsartDriver::dmaReplyTxIsr(const Samd21::Dma::Reply& reply) {
    FW_ASSERT(reply.get_status() == Dma::Status::OK, this->m_sercom, static_cast<FwAssertArgType>(reply.get_status()));

    // Only this ISR writes the count; activeIn returns the buffer
    this->m_tx_done_count++;
}

void UsartDriver::dmaReplyRxIsr(const Samd21::Dma::Reply& reply) {
    FW_ASSERT(reply.get_status() == Dma::Status::OK, this->m_sercom, static_cast<FwAssertArgType>(reply.get_status()));
    // A circular-chain completion always means the whole buffer was filled
    FW_ASSERT(reply.get_remainingBytes() == 0, this->m_sercom, reply.get_remainingBytes());

    // Only this ISR writes the count; activeIn drains and retires the buffer. A count
    // cannot overflow the way a queue of completions could under a fast RX burst.
    this->m_rx_done_count++;
}

}  // namespace Samd21
