// ======================================================================
// \title  TmFramer.cpp
// \brief  cpp file for CCSDS TM Transfer Frame downlink framer implementation class
// ======================================================================

#include "fprime-samd/Svc/TmFramer/TmFramer.hpp"
#include "Drv/ByteStreamDriverModel/ByteStreamStatusEnumAc.hpp"
#include "Fw/Com/ComBuffer.hpp"
#include "Fw/Types/Assert.hpp"
#include "Svc/Ccsds/Utils/CRC16.hpp"
#include "Svc/Ccsds/Utils/IdlePacket.hpp"
#include "fprime-samd/Drv/Types/CriticalSection.hpp"
#include "fprime-samd/Svc/TmFrameLayout/TmFrameLayout.hpp"
#include "samd-config/FramerConfig.hpp"

namespace Samd21 {

// Frame layout shared with Samd21::SyncTmFramer (Svc/TmFrameLayout/TmFrameLayout.hpp)
static constexpr FwSizeType TM_DATA_FIELD_CAPACITY = TmFrameLayout::DATA_FIELD_SIZE;
static constexpr FwSizeType IDLE_SPACE_PACKET_MIN_SIZE = Svc::Ccsds::Utils::IdlePacket::MIN_SIZE;

// comPacketQueueIn cannot refuse a packet, so every ComBuffer size must fit one frame by itself.
// queuePacket() closes the open frame before any packet that would leave an unfillable
// remainder in it, so this is the only case that check cannot fix.
static_assert(TmFrameLayout::fitsInOneFrame(FW_COM_BUFFER_MAX_SIZE),
              "FW_COM_BUFFER_MAX_SIZE vs ComCfg::TmFrameFixedSize: a full ComBuffer cannot go in one TM frame");

// A link is stored in TxBuffer::link
static_assert(TmFramer::NUM_LINKS <= 255, "TmFramerConfig.NUM_LINKS must fit a U8");

// Out-of-class definitions required pre-C++17 for any ODR-use of a static constexpr member
constexpr FwIndexType TmFramer::NUM_LINKS;
constexpr FwIndexType TmFramer::NUM_BUFFERS;

// ----------------------------------------------------------------------
// Component construction and destruction
// ----------------------------------------------------------------------

TmFramer ::TmFramer(const char* const compName)
    : TmFramerComponentBase(compName), m_droppedPackets(0), m_apidOverflowCount(0) {
    for (FwIndexType i = 0; i < NUM_BUFFERS; i++) {
        this->m_buffers[i].dataFieldSize = 0;
        this->m_buffers[i].state = IDLE;
        this->m_buffers[i].link = 0;
    }
    for (FwIndexType link = 0; link < NUM_LINKS; link++) {
        this->m_links[link].numApidsTracked = 0;
        this->m_links[link].masterFrameCount = 0;
        this->m_links[link].virtualFrameCount = 0;
        this->m_links[link].driverConnected = false;
    }
}

TmFramer ::~TmFramer() {}

// ----------------------------------------------------------------------
// Handler implementations for typed input ports
// ----------------------------------------------------------------------

// Unlike stock Svc::Ccsds::TmFramer (one buffer per frame), this component accumulates
// multiple Space Packets per frame

void TmFramer ::comPacketQueueIn_handler(FwIndexType portNum, Fw::ComBuffer& data, U32 context) {
    // Packets arrive from main context (telemetry, command responses) and from ISRs (events
    // logged by drivers), and buffer completion arrives on yet another path, so the frame
    // buffers are only ever touched with interrupts masked. The section covers appending one
    // packet and, when the packet closes a frame, the idle fill and CRC of that frame: at
    // most ComCfg::TmFrameFixedSize bytes.
    Samd21::CriticalSection cs;

    // Fw.Com has no return value, so a packet that cannot be framed is lost and counted:
    // one too short to carry the FwPacketDescriptorType its APID comes from, or one that
    // finds no free frame buffer
    if ((data.getSize() < sizeof(FwPacketDescriptorType)) ||
        (this->queuePacket(portNum, data.getBuffAddr(), data.getSize()) == PacketQueueStatus::BUSY)) {
        this->m_droppedPackets++;
    }
}

PacketQueueStatus TmFramer ::bufferPacketIn_handler(FwIndexType portNum, Fw::Buffer& data) {
    // The caller keeps ownership: the bytes are copied into the TM frame before this returns.
    // A packet too short to carry its FwPacketDescriptorType, or failing
    // TmFrameLayout::fitsInOneFrame() (too large, or leaving a remainder no idle packet fits),
    // could never be sent, so it is a caller error. Checked here, before any state changes.
    // BUSY goes back to the caller, which offers the same packet again later.
    FW_ASSERT(data.getData() != nullptr);
    FW_ASSERT(data.getSize() >= sizeof(FwPacketDescriptorType), static_cast<FwAssertArgType>(data.getSize()));
    FW_ASSERT(TmFrameLayout::fitsInOneFrame(data.getSize()), static_cast<FwAssertArgType>(data.getSize()));
    Samd21::CriticalSection cs;  // see comPacketQueueIn_handler
    return this->queuePacket(portNum, data.getData(), data.getSize());
}

void TmFramer ::drvConnected_handler(FwIndexType portNum) {
    Samd21::CriticalSection cs;  // see comPacketQueueIn_handler
    this->m_links[portNum].driverConnected = true;
}

void TmFramer ::drvReturnIn_handler(FwIndexType portNum, Fw::Buffer& fwBuffer, const Drv::ByteStreamStatus& status) {
    Samd21::CriticalSection cs;  // see comPacketQueueIn_handler
    for (FwIndexType i = 0; i < NUM_BUFFERS; i++) {
        TxBuffer& buf = this->m_buffers[i];
        if ((buf.state == TRANSMITTING) && (fwBuffer.getData() == buf.data)) {
            // Each link's driver returns only the frames sent to it
            FW_ASSERT(buf.link == portNum, static_cast<FwAssertArgType>(buf.link),
                      static_cast<FwAssertArgType>(portNum));
            buf.state = IDLE;
            buf.dataFieldSize = 0;
            return;
        }
    }
    FW_ASSERT(false);  // Buffer returned that we didn't send
}

void TmFramer ::schedIn_handler(FwIndexType portNum, U32 context) {
    U32 droppedPackets = 0;
    U8 apidOverflowCount = 0;
    bool anyConnected = false;
    {
        Samd21::CriticalSection cs;  // see comPacketQueueIn_handler
        droppedPackets = this->m_droppedPackets;
        apidOverflowCount = this->m_apidOverflowCount;
        for (FwIndexType link = 0; link < NUM_LINKS; link++) {
            anyConnected = anyConnected || this->m_links[link].driverConnected;
        }

        // Held frames go first, so each link's frames leave in the order they were closed
        this->releaseHeld();

        // The open frame goes out if its link may send and no frame is still in flight: with
        // one in flight, sending this one too would leave no buffer to fill, so it waits for
        // the next schedIn. A held frame does not count, because waiting would not free it.
        // A frame for a link that may not send stays open and keeps filling, so a held link's
        // frames carry as much data as they can.
        const FwIndexType active = this->findBuffer(ACTIVE);
        if ((active >= 0) && (this->findBuffer(TRANSMITTING) < 0) && this->maySend(this->m_buffers[active].link)) {
            this->closeBuffer(active);
        }
    }

    // Written outside the critical section to keep interrupts masked only for the buffers.
    // Nothing is written before any driver connects, as before links were added.
    if (anyConnected) {
        this->tlmWrite_DroppedPackets(droppedPackets);
        this->tlmWrite_ApidOverflowCount(apidOverflowCount);
    }
}

// ----------------------------------------------------------------------
// Helpers
// ----------------------------------------------------------------------

PacketQueueStatus TmFramer ::queuePacket(FwIndexType link, const U8* data, FwSizeType size) {
    // Caller holds a Samd21::CriticalSection and has checked the size is at least a descriptor
    FW_ASSERT((link >= 0) && (link < NUM_LINKS), static_cast<FwAssertArgType>(link));
    FW_ASSERT(size >= sizeof(FwPacketDescriptorType), static_cast<FwAssertArgType>(size));

    // Space Packet header (6B) + payload, no idle padding included yet.
    const FwSizeType spaceNeeded = Svc::Ccsds::SpacePacketHeader::SERIALIZED_SIZE + size;
    // A single packet + Space Packet header must never exceed the entire data field
    // capacity -- otherwise it could never fit in any frame regardless of flushing.
    FW_ASSERT(spaceNeeded <= TM_DATA_FIELD_CAPACITY, static_cast<FwAssertArgType>(spaceNeeded));

    // A frame held for a link that may now send goes out before anything is added after it
    this->releaseHeld();

    FwIndexType active = this->findBuffer(ACTIVE);
    if (active >= 0) {
        const TxBuffer& open = this->m_buffers[active];
        bool mustClose = (open.link != link);
        if (!mustClose) {
            // Close first if adding this Space Packet would overflow the data field, OR would
            // fit but leave a remainder too small for closeFrame()'s idle pad (the dead zone)
            const FwSizeType afterAppend = open.dataFieldSize + spaceNeeded;
            mustClose = (afterAppend > TM_DATA_FIELD_CAPACITY) ||
                        ((afterAppend < TM_DATA_FIELD_CAPACITY) &&
                         (TM_DATA_FIELD_CAPACITY - afterAppend < IDLE_SPACE_PACKET_MIN_SIZE));
        }
        if (mustClose) {
            // A link that may not send keeps at most one buffer: closing its open frame to
            // start a second one of its own would let it take every buffer and block the
            // other links. Its open frame keeps what it has, and this packet is refused.
            if ((open.link == link) && !this->maySend(link)) {
                return PacketQueueStatus::BUSY;
            }
            this->closeBuffer(active);
            active = -1;
        }
    }

    if (active < 0) {
        // A new frame for this link. Refused if no buffer is free, or if this link may not
        // send and already holds a buffer (the one-buffer rule above).
        if (!this->maySend(link) && (this->findBuffer(HELD, link) >= 0)) {
            return PacketQueueStatus::BUSY;
        }
        active = this->findBuffer(IDLE);
        if (active < 0) {
            return PacketQueueStatus::BUSY;
        }
        TxBuffer& fresh = this->m_buffers[active];
        FW_ASSERT(fresh.dataFieldSize == 0, static_cast<FwAssertArgType>(fresh.dataFieldSize));
        fresh.state = ACTIVE;
        fresh.link = static_cast<U8>(link);
    }

    TxBuffer& activeBuf = this->m_buffers[active];
    // Data field starts after the (not-yet-written) TMHeader; append at that offset.
    U8* dataFieldStart = activeBuf.data + Svc::Ccsds::TMHeader::SERIALIZED_SIZE;
    const FwSizeType written = this->appendSpacePacket(link, dataFieldStart + activeBuf.dataFieldSize,
                                                       TM_DATA_FIELD_CAPACITY - activeBuf.dataFieldSize, data, size);
    activeBuf.dataFieldSize += written;
    FW_ASSERT(activeBuf.dataFieldSize <= TM_DATA_FIELD_CAPACITY, static_cast<FwAssertArgType>(activeBuf.dataFieldSize));

    // dataFieldSize must end up either exactly full or with room for a valid idle pad.
    const FwSizeType finalRemainder = TM_DATA_FIELD_CAPACITY - activeBuf.dataFieldSize;
    FW_ASSERT(finalRemainder == 0 || finalRemainder >= IDLE_SPACE_PACKET_MIN_SIZE,
              static_cast<FwAssertArgType>(finalRemainder));
    return PacketQueueStatus::QUEUED;
}

bool TmFramer ::maySend(FwIndexType link) {
    if (!this->m_links[link].driverConnected) {
        return false;
    }
    // An unconnected linkPermit is always permitted
    return !this->isConnected_linkPermit_OutputPort(link) || this->linkPermit_out(link);
}

void TmFramer ::closeBuffer(FwIndexType idx) {
    TxBuffer& buf = this->m_buffers[idx];
    FW_ASSERT(buf.state == ACTIVE, static_cast<FwAssertArgType>(buf.state));
    FW_ASSERT(buf.dataFieldSize > 0);
    this->closeFrame(buf.link, buf.data, buf.dataFieldSize);
    buf.state = HELD;
    if (this->maySend(buf.link)) {
        this->sendBuffer(idx);
    }
}

void TmFramer ::sendBuffer(FwIndexType idx) {
    TxBuffer& buf = this->m_buffers[idx];
    FW_ASSERT(buf.state == HELD, static_cast<FwAssertArgType>(buf.state));
    buf.state = TRANSMITTING;
    Fw::Buffer txBuffer(buf.data, ComCfg::TmFrameFixedSize);
    this->drvSendOut_out(buf.link, txBuffer);
}

void TmFramer ::releaseHeld() {
    for (FwIndexType i = 0; i < NUM_BUFFERS; i++) {
        if ((this->m_buffers[i].state == HELD) && this->maySend(this->m_buffers[i].link)) {
            this->sendBuffer(i);
        }
    }
}

FwIndexType TmFramer ::findBuffer(BufferState state, FwIndexType link) const {
    for (FwIndexType i = 0; i < NUM_BUFFERS; i++) {
        if ((this->m_buffers[i].state == state) && ((link < 0) || (this->m_buffers[i].link == link))) {
            return i;
        }
    }
    return -1;
}

ComCfg::Apid TmFramer ::apidForPacket(const U8* data, FwSizeType size) const {
    // Every packet (Fw::TlmPacket/Fw::LogPacket ComBuffers, and file packets on bufferPacketIn)
    // leads with a FwPacketDescriptorType (Fw::ComPacket::serializeBase()) that is
    // bit-identical to the ComCfg::Apid value we want. Peek it via a temporary
    // ExternalSerializeBuffer over the same memory -- setBuffLen() marks its bytes readable
    // without copying.
    Fw::ExternalSerializeBuffer peek(const_cast<U8*>(data), size);
    Fw::SerializeStatus status = peek.setBuffLen(size);
    FW_ASSERT(status == Fw::FW_SERIALIZE_OK, status);
    FwPacketDescriptorType descriptor = 0;
    status = peek.deserializeTo(descriptor);
    FW_ASSERT(status == Fw::FW_SERIALIZE_OK, status);
    return static_cast<ComCfg::Apid>(descriptor);
}

U16 TmFramer ::nextApidSequenceCount(FwIndexType link, ComCfg::Apid apid) {
    LinkState& state = this->m_links[link];
    FwIndexType slotIdx = -1;
    for (FwIndexType i = 0; i < state.numApidsTracked; i++) {
        if (state.apidSequenceCounts[i].apid == apid) {
            slotIdx = i;
            break;
        }
    }

    if (slotIdx == -1) {
        // First time this link sees this APID -- claim the next free slot if one is available.
        // This path must stay non-fatal because it can be reached while handling a
        // fatal/assert packet, and a crash here would prevent that packet from ever being sent.
        if (state.numApidsTracked >= Samd21::FramerConfig::MAX_TRACKED_APIDS) {
            this->m_apidOverflowCount++;
            return 0;
        }
        slotIdx = state.numApidsTracked;
        state.apidSequenceCounts[slotIdx].apid = apid;
        state.apidSequenceCounts[slotIdx].count = 0;
        state.numApidsTracked++;
    }

    const U16 count = state.apidSequenceCounts[slotIdx].count;
    // Sequence count is 14 bits, mod-16384 per APID (CCSDS 133.0-B-2 4.1.3.4).
    state.apidSequenceCounts[slotIdx].count =
        static_cast<U16>((count + 1) & Svc::Ccsds::SpacePacketSubfields::SeqCountMask);
    return count;
}

FwSizeType TmFramer ::appendSpacePacket(FwIndexType link,
                                        U8* dest,
                                        FwSizeType destCapacity,
                                        const U8* data,
                                        FwSizeType size) {
    FW_ASSERT(destCapacity >= Svc::Ccsds::SpacePacketHeader::SERIALIZED_SIZE + size);

    Fw::Buffer bufWrapper(dest, destCapacity);
    Fw::ExternalSerializeBuffer serializer(bufWrapper.getData(), bufWrapper.getSize());

    // Space Packet primary header (CCSDS 133.0-B-2): Packet Type = 0 (TM), Secondary Header
    // Flag = 0, Sequence Flags = 0b11 (unsegmented) for every packet this framer builds.
    ComCfg::Apid apid = apidForPacket(data, size);

    Svc::Ccsds::SpacePacketHeader header;
    U16 packetIdentification = static_cast<U16>(apid) & Svc::Ccsds::SpacePacketSubfields::ApidMask;
    header.set_packetIdentification(packetIdentification);

    U16 packetSequenceControl =
        static_cast<U16>(TmFrameLayout::SEQUENCE_FLAGS_UNSEGMENTED << Svc::Ccsds::SpacePacketSubfields::SeqFlagsOffset);
    packetSequenceControl |= (nextApidSequenceCount(link, apid) & Svc::Ccsds::SpacePacketSubfields::SeqCountMask);
    header.set_packetSequenceControl(packetSequenceControl);

    // Packet Data Length = size of user data field minus one (CCSDS 133.0-B-2 4.1.3.5.3)
    FW_ASSERT(size > 0, static_cast<FwAssertArgType>(size));
    header.set_packetDataLength(static_cast<U16>(size - 1));

    Fw::SerializeStatus status = serializer.serializeFrom(header);
    FW_ASSERT(status == Fw::FW_SERIALIZE_OK, status);

    status = serializer.serializeFrom(data, size, Fw::Serialization::OMIT_LENGTH);
    FW_ASSERT(status == Fw::FW_SERIALIZE_OK, status, static_cast<FwAssertArgType>(size));

    return serializer.getSize();
}

void TmFramer ::closeFrame(FwIndexType link, U8* frameData, FwSizeType dataFieldUsed) {
    U8* dataField = frameData + Svc::Ccsds::TMHeader::SERIALIZED_SIZE;

    // Pad the remainder of the data field with a CCSDS idle Space Packet
    // (CCSDS 132.0-B-3 4.2.2.5).
    FwSizeType remaining = TM_DATA_FIELD_CAPACITY - dataFieldUsed;
    // IdlePacket::serialize() asserts remaining >= IdlePacket::MIN_SIZE.
    if (remaining > 0) {
        Fw::ExternalSerializeBuffer idleSerializer(dataField + dataFieldUsed, remaining);
        Fw::SerializeStatus status = Svc::Ccsds::Utils::IdlePacket::serialize(idleSerializer, remaining);
        FW_ASSERT(status == Fw::FW_SERIALIZE_OK, status, static_cast<FwAssertArgType>(remaining));
    }

    // -----------------------------------------------
    // Header (TM Transfer Frame Primary Header, CCSDS 132.0-B-3 4.1.2)
    // -----------------------------------------------
    Svc::Ccsds::TMHeader header;
    U16 globalVcId =
        static_cast<U16>(TmFrameLayout::VIRTUAL_CHANNEL_ID << Svc::Ccsds::TMSubfields::virtualChannelIdOffset);
    globalVcId |= static_cast<U16>(ComCfg::SpacecraftId << Svc::Ccsds::TMSubfields::spacecraftIdOffset);
    globalVcId |= 0x0;  // Operational Control Field: Flag = 0 (no OCF present)

    U16 dataFieldStatus =
        static_cast<U16>(TmFrameLayout::SEGMENT_LENGTH_ID << Svc::Ccsds::TMSubfields::segLengthOffset);
    // First Header Pointer = 0: the first Space Packet in every frame starts at data-field
    // offset 0 (this framer never spans a packet across frames).

    // Each link is its own Master Channel with one Virtual Channel, so both of its counters
    // track together
    LinkState& state = this->m_links[link];
    header.set_globalVcId(globalVcId);
    header.set_masterFrameCount(state.masterFrameCount);
    header.set_virtualFrameCount(state.virtualFrameCount);
    header.set_dataFieldStatus(dataFieldStatus);

    state.masterFrameCount++;   // U8 wraps mod-256
    state.virtualFrameCount++;  // U8 wraps mod-256

    Fw::Buffer headerWrapper(frameData, Svc::Ccsds::TMHeader::SERIALIZED_SIZE);
    Fw::ExternalSerializeBuffer headerSerializer(headerWrapper.getData(), headerWrapper.getSize());
    Fw::SerializeStatus status = headerSerializer.serializeFrom(header);
    FW_ASSERT(status == Fw::FW_SERIALIZE_OK, status);

    // -----------------------------------------------
    // Trailer (FECF, CRC-16/CCITT-FALSE per CCSDS 132.0-B-3 4.1.6)
    // -----------------------------------------------
    U16 crc =
        Svc::Ccsds::Utils::CRC16::compute(frameData, ComCfg::TmFrameFixedSize - Svc::Ccsds::TMTrailer::SERIALIZED_SIZE);
    Svc::Ccsds::TMTrailer trailer;
    trailer.set_fecf(crc);

    Fw::Buffer trailerWrapper(frameData + ComCfg::TmFrameFixedSize - Svc::Ccsds::TMTrailer::SERIALIZED_SIZE,
                              Svc::Ccsds::TMTrailer::SERIALIZED_SIZE);
    Fw::ExternalSerializeBuffer trailerSerializer(trailerWrapper.getData(), trailerWrapper.getSize());
    status = trailerSerializer.serializeFrom(trailer);
    FW_ASSERT(status == Fw::FW_SERIALIZE_OK, status);
}

}  // namespace Samd21
