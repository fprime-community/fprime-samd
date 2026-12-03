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
// queuePacket() flushes before any packet that would leave an unfillable remainder in a
// partly-full frame, so this is the only case that check cannot fix.
static_assert(TmFrameLayout::fitsInOneFrame(FW_COM_BUFFER_MAX_SIZE),
              "FW_COM_BUFFER_MAX_SIZE vs ComCfg::TmFrameFixedSize: a full ComBuffer cannot go in one TM frame");

// ----------------------------------------------------------------------
// Component construction and destruction
// ----------------------------------------------------------------------

TmFramer ::TmFramer(const char* const compName)
    : TmFramerComponentBase(compName),
      m_driverConnected(false),
      m_activeBufferIdx(0),
      m_droppedPackets(0),
      m_apidOverflowCount(0),
      m_numApidsTracked(0),
      m_masterFrameCount(0),
      m_virtualFrameCount(0) {
    for (FwIndexType i = 0; i < 2; i++) {
        m_buffers[i].dataFieldSize = 0;
        m_buffers[i].state = IDLE;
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
    // logged by drivers), and buffer completion arrives on yet another path, so the double
    // buffer is only ever touched with interrupts masked. The section covers appending one
    // packet and, when the packet closes a frame, the idle fill and CRC of that frame: at
    // most ComCfg::TmFrameFixedSize bytes.
    Samd21::CriticalSection cs;

    // Fw.Com has no return value, so a packet that cannot be framed is lost and counted:
    // one too short to carry the FwPacketDescriptorType its APID comes from, or one that
    // finds no free frame buffer
    if ((data.getSize() < sizeof(FwPacketDescriptorType)) ||
        (this->queuePacket(data.getBuffAddr(), data.getSize()) == PacketQueueStatus::BUSY)) {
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
    return this->queuePacket(data.getData(), data.getSize());
}

PacketQueueStatus TmFramer ::queuePacket(const U8* data, FwSizeType size) {
    // Caller holds a Samd21::CriticalSection and has checked the size is at least a descriptor
    FW_ASSERT(size >= sizeof(FwPacketDescriptorType), static_cast<FwAssertArgType>(size));
    TxBuffer* activeBuf = &m_buffers[m_activeBufferIdx];

    // Space Packet header (6B) + payload, no idle padding included yet.
    FwSizeType spaceNeeded = Svc::Ccsds::SpacePacketHeader::SERIALIZED_SIZE + size;

    // Both buffers in flight (backpressure)
    if (activeBuf->state == TRANSMITTING) {
        return PacketQueueStatus::BUSY;
    }

    // Flush first if adding this Space Packet would overflow the data field, OR would fit but
    // leave a remainder too small for closeFrame()'s idle pad (the dead zone described above).
    FwSizeType afterAppend = activeBuf->dataFieldSize + spaceNeeded;
    bool wouldOverflow = afterAppend > TM_DATA_FIELD_CAPACITY;
    bool wouldLeaveDeadZone = false;
    if (!wouldOverflow) {
        FwSizeType remainderAfterAppend = TM_DATA_FIELD_CAPACITY - afterAppend;
        wouldLeaveDeadZone = remainderAfterAppend > 0 && remainderAfterAppend < IDLE_SPACE_PACKET_MIN_SIZE;
    }

    if (wouldOverflow || wouldLeaveDeadZone) {
        // Nowhere to send the full frame until the driver is ready: the frame keeps what it
        // has, and this packet is refused like any other with no buffer free
        if (!this->m_driverConnected) {
            return PacketQueueStatus::BUSY;
        }

        flushActiveBuffer();

        // flushActiveBuffer() swapped the active buffer -- re-acquire it
        activeBuf = &m_buffers[m_activeBufferIdx];

        // Both buffers now in flight (backpressure): the flushed frame waits in the driver's TX
        // queue behind the other one, and this packet waits for a buffer to come back
        if (activeBuf->state == TRANSMITTING) {
            return PacketQueueStatus::BUSY;
        }

        FW_ASSERT(activeBuf->state == IDLE);
        FW_ASSERT(activeBuf->dataFieldSize == 0);
    }

    // A single packet + Space Packet header must never exceed the entire data field
    // capacity -- otherwise it could never fit in any frame regardless of flushing.
    FW_ASSERT(spaceNeeded <= TM_DATA_FIELD_CAPACITY, static_cast<FwAssertArgType>(spaceNeeded));

    if (activeBuf->state == IDLE) {
        activeBuf->state = ACTIVE;
    }

    // Data field starts after the (not-yet-written) TMHeader; append at that offset.
    U8* dataFieldStart = activeBuf->data + Svc::Ccsds::TMHeader::SERIALIZED_SIZE;
    FwSizeType written = appendSpacePacket(dataFieldStart + activeBuf->dataFieldSize,
                                           TM_DATA_FIELD_CAPACITY - activeBuf->dataFieldSize, data, size);
    activeBuf->dataFieldSize += written;
    FW_ASSERT(activeBuf->dataFieldSize <= TM_DATA_FIELD_CAPACITY,
              static_cast<FwAssertArgType>(activeBuf->dataFieldSize));

    // dataFieldSize must end up either exactly full or with room for a valid idle pad.
    FwSizeType finalRemainder = TM_DATA_FIELD_CAPACITY - activeBuf->dataFieldSize;
    FW_ASSERT(finalRemainder == 0 || finalRemainder >= IDLE_SPACE_PACKET_MIN_SIZE,
              static_cast<FwAssertArgType>(finalRemainder));
    return PacketQueueStatus::QUEUED;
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

U16 TmFramer ::nextApidSequenceCount(ComCfg::Apid apid) {
    FwIndexType slotIdx = -1;
    for (FwIndexType i = 0; i < this->m_numApidsTracked; i++) {
        if (this->m_apidSequenceCounts[i].apid == apid) {
            slotIdx = i;
            break;
        }
    }

    if (slotIdx == -1) {
        // First time seeing this APID -- claim the next free slot if one is available. If
        // every downlink packet source is accounted for in Samd21::FramerConfig::MAX_TRACKED_APIDS,
        // This path must stay non-fatal because it can be reached while handling a
        // fatal/assert packet, and a crash here would prevent that packet from ever being sent.
        if (this->m_numApidsTracked >= Samd21::FramerConfig::MAX_TRACKED_APIDS) {
            this->m_apidOverflowCount++;
            return 0;
        }
        slotIdx = this->m_numApidsTracked;
        this->m_apidSequenceCounts[slotIdx].apid = apid;
        this->m_apidSequenceCounts[slotIdx].count = 0;
        this->m_numApidsTracked++;
    }

    U16 count = this->m_apidSequenceCounts[slotIdx].count;
    // Sequence count is 14 bits, mod-16384 per APID (CCSDS 133.0-B-2 4.1.3.4).
    this->m_apidSequenceCounts[slotIdx].count =
        static_cast<U16>((count + 1) & Svc::Ccsds::SpacePacketSubfields::SeqCountMask);
    return count;
}

FwSizeType TmFramer ::appendSpacePacket(U8* dest, FwSizeType destCapacity, const U8* data, FwSizeType size) {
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
    packetSequenceControl |= (nextApidSequenceCount(apid) & Svc::Ccsds::SpacePacketSubfields::SeqCountMask);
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

void TmFramer ::drvConnected_handler(FwIndexType portNum) {
    this->m_driverConnected = true;
}

void TmFramer ::drvReturnIn_handler(FwIndexType portNum, Fw::Buffer& fwBuffer, const Drv::ByteStreamStatus& status) {
    Samd21::CriticalSection cs;  // see comPacketQueueIn_handler
    for (FwIndexType i = 0; i < 2; i++) {
        if (m_buffers[i].state == TRANSMITTING && fwBuffer.getData() == m_buffers[i].data) {
            m_buffers[i].state = IDLE;
            m_buffers[i].dataFieldSize = 0;
            return;
        }
    }
    FW_ASSERT(false);  // Buffer returned that we didn't send
}

void TmFramer ::closeFrame(U8* frameData, FwSizeType dataFieldUsed) {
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

    header.set_globalVcId(globalVcId);
    header.set_masterFrameCount(this->m_masterFrameCount);
    header.set_virtualFrameCount(this->m_virtualFrameCount);
    header.set_dataFieldStatus(dataFieldStatus);

    // Single Master Channel / Virtual Channel in this deployment, so both counters
    // track together.
    this->m_masterFrameCount++;   // U8 wraps mod-256
    this->m_virtualFrameCount++;  // U8 wraps mod-256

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

void TmFramer ::flushActiveBuffer() {
    FW_ASSERT(this->m_driverConnected);

    TxBuffer& activeBuf = m_buffers[m_activeBufferIdx];

    // Nothing to flush if the buffer hasn't been touched since its last return.
    if (activeBuf.state == IDLE) {
        return;
    }

    FW_ASSERT(activeBuf.state == ACTIVE);
    FW_ASSERT(activeBuf.dataFieldSize > 0);

    closeFrame(activeBuf.data, activeBuf.dataFieldSize);

    activeBuf.state = TRANSMITTING;
    m_activeBufferIdx = (m_activeBufferIdx + 1) % 2;

    Fw::Buffer txBuffer(activeBuf.data, ComCfg::TmFrameFixedSize);
    drvSendOut_out(0, txBuffer);
}

void TmFramer ::schedIn_handler(FwIndexType portNum, U32 context) {
    if (this->m_driverConnected) {
        U32 droppedPackets = 0;
        U8 apidOverflowCount = 0;
        {
            Samd21::CriticalSection cs;  // see comPacketQueueIn_handler
            droppedPackets = this->m_droppedPackets;
            apidOverflowCount = this->m_apidOverflowCount;

            // Only flush if the other buffer is not transmitting; otherwise both buffers
            // would be in flight, so wait for the next schedule cycle
            FwIndexType nextBufferIdx = (m_activeBufferIdx + 1) % 2;
            const TxBuffer& nextBuf = m_buffers[nextBufferIdx];
            if (nextBuf.state != TRANSMITTING) {
                flushActiveBuffer();
            }
        }

        // Written outside the critical section to keep interrupts masked only for the buffers
        this->tlmWrite_DroppedPackets(droppedPackets);
        this->tlmWrite_ApidOverflowCount(apidOverflowCount);
    }
}

}  // namespace Samd21
