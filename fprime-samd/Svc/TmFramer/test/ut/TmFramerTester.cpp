// ======================================================================
// \title  TmFramerTester.cpp
// \brief  cpp file for TmFramer component test harness implementation class
// ======================================================================

#include "TmFramerTester.hpp"
#include "Drv/ByteStreamDriverModel/ByteStreamStatusEnumAc.hpp"
#include "Svc/Ccsds/Types/SpacePacketHeaderSerializableAc.hpp"
#include "Svc/Ccsds/Types/TMHeaderSerializableAc.hpp"
#include "Svc/Ccsds/Types/TMTrailerSerializableAc.hpp"
#include "Svc/Ccsds/Utils/IdlePacket.hpp"
#include "config/FrameContextSerializableAc.hpp"

namespace Samd21 {

// ----------------------------------------------------------------------
// Construction and destruction
// ----------------------------------------------------------------------

TmFramerTester ::TmFramerTester(bool connectDriver)
    : TmFramerGTestBase("TmFramerTester", TmFramerTester::MAX_HISTORY_SIZE), component("TmFramer") {
    this->initComponents();
    this->connectPorts();

    // Signal that driver is connected -- required before any flush can occur
    if (connectDriver) {
        invoke_to_drvConnected(0);
    }
}

TmFramerTester ::~TmFramerTester() {}

// ----------------------------------------------------------------------
// Tests
// ----------------------------------------------------------------------

void TmFramerTester ::testNominalFraming() {
    const FwSizeType payloadSize = 20;
    sendPacket(ComCfg::Apid::FW_PACKET_TELEM, payloadSize);

    // Not sent yet -- comPacketQueueIn only accumulates, schedIn/overflow triggers the flush
    ASSERT_from_drvSendOut_SIZE(0);

    invoke_to_schedIn(0, 0);
    ASSERT_from_drvSendOut_SIZE(1);

    const Fw::Buffer& outBuffer = this->fromPortHistory_drvSendOut->at(0).fwBuffer;
    ASSERT_EQ(outBuffer.getSize(), static_cast<FwSizeType>(ComCfg::TmFrameFixedSize));

    U8* frameData = outBuffer.getData();
    ASSERT_EQ(getFrameScId(frameData), static_cast<U16>(ComCfg::SpacecraftId));
    ASSERT_EQ(getFrameVcId(frameData), 1);
    // TmFrameLayout::VIRTUAL_CHANNEL_ID must track the ComCfg.FrameContext default
    ASSERT_EQ(TmFrameLayout::VIRTUAL_CHANNEL_ID, ComCfg::FrameContext().get_vcId());
    ASSERT_EQ(getFrameMcCount(frameData), 0);
    ASSERT_EQ(getFrameVcCount(frameData), 0);

    ASSERT_EQ(getSpacePacketApid(frameData, 0), static_cast<U16>(ComCfg::Apid::FW_PACKET_TELEM));
    ASSERT_EQ(getSpacePacketSeqCount(frameData, 0), 0);

    // Idle Space Packet fills the remainder: header + payload + idle Space Packet header,
    // then idle-fill pattern out to the trailer.
    const FwSizeType idleDataOffset = Svc::Ccsds::TMHeader::SERIALIZED_SIZE +
                                      Svc::Ccsds::SpacePacketHeader::SERIALIZED_SIZE + payloadSize +
                                      Svc::Ccsds::SpacePacketHeader::SERIALIZED_SIZE;
    const FwSizeType idleDataEndOffset =
        static_cast<FwSizeType>(ComCfg::TmFrameFixedSize) - Svc::Ccsds::TMTrailer::SERIALIZED_SIZE;
    for (FwSizeType i = idleDataOffset; i < idleDataEndOffset; ++i) {
        ASSERT_EQ(frameData[i], Svc::Ccsds::Utils::IdlePacket::DATA_PATTERN)
            << "Idle data at index " << i << " does not match";
    }
}

void TmFramerTester ::testMultiPacketAccumulation() {
    for (FwIndexType i = 0; i < 5; i++) {
        sendPacket(ComCfg::Apid::FW_PACKET_TELEM, 10, static_cast<U8>(i));
    }
    ASSERT_from_drvSendOut_SIZE(0);

    invoke_to_schedIn(0, 0);
    ASSERT_from_drvSendOut_SIZE(1);

    // All 5 Space Packets landed in the same frame, back to back
    const U8* frameData = this->fromPortHistory_drvSendOut->at(0).fwBuffer.getData();
    for (FwIndexType i = 0; i < 5; i++) {
        FwSizeType offset = static_cast<FwSizeType>(i) * (Svc::Ccsds::SpacePacketHeader::SERIALIZED_SIZE + 10);
        ASSERT_EQ(getSpacePacketSeqCount(frameData, offset), static_cast<U16>(i));
    }
}

void TmFramerTester ::testDeadZoneAvoidance() {
    // Fill the buffer close to capacity using several max-size packets (a single ComBuffer is
    // capped at FW_COM_BUFFER_MAX_SIZE, so one packet alone can't approach dataFieldCapacity),
    // stopping just short of where the NEXT packet would leave a remainder smaller than a
    // valid idle Space Packet (SpacePacketHeader::SERIALIZED_SIZE + 1 = 7 bytes) but greater
    // than zero. comPacketQueueIn_handler checks this look-ahead BEFORE appending: rather than
    // appending into that dead zone, it must flush the accumulated buffer first and place the
    // triggering packet into the newly-active buffer instead.
    const FwSizeType dataFieldCapacity =
        static_cast<FwSizeType>(ComCfg::TmFrameFixedSize) -
        (Svc::Ccsds::TMHeader::SERIALIZED_SIZE + Svc::Ccsds::TMTrailer::SERIALIZED_SIZE);
    const FwSizeType idleMinSize = Svc::Ccsds::SpacePacketHeader::SERIALIZED_SIZE + 1;
    const FwSizeType maxPacketWireSize = Svc::Ccsds::SpacePacketHeader::SERIALIZED_SIZE + FW_COM_BUFFER_MAX_SIZE;

    FwSizeType used = 0;
    while (dataFieldCapacity - used > maxPacketWireSize + (idleMinSize - 1)) {
        sendPacket(ComCfg::Apid::FW_PACKET_TELEM, FW_COM_BUFFER_MAX_SIZE);
        used += maxPacketWireSize;
    }
    ASSERT_from_drvSendOut_SIZE(0);

    // Size this packet so that appending it would leave exactly idleMinSize - 1 bytes free --
    // the smallest possible dead zone. That must defer it to a flush instead.
    FwSizeType triggerComBufferSize =
        dataFieldCapacity - used - Svc::Ccsds::SpacePacketHeader::SERIALIZED_SIZE - (idleMinSize - 1);
    sendPacket(ComCfg::Apid::FW_PACKET_LOG, triggerComBufferSize);
    ASSERT_from_drvSendOut_SIZE(1);

    // The flushed frame holds only the accumulated TELEM packets; the LOG trigger packet
    // landed in the newly-active buffer instead.
    const U8* frameData = this->fromPortHistory_drvSendOut->at(0).fwBuffer.getData();
    ASSERT_EQ(getSpacePacketApid(frameData, 0), static_cast<U16>(ComCfg::Apid::FW_PACKET_TELEM));

    returnBuffer(0);
    invoke_to_schedIn(0, 0);
    ASSERT_from_drvSendOut_SIZE(2);

    const U8* secondFrame = this->fromPortHistory_drvSendOut->at(1).fwBuffer.getData();
    ASSERT_EQ(getSpacePacketApid(secondFrame, 0), static_cast<U16>(ComCfg::Apid::FW_PACKET_LOG));
}

void TmFramerTester ::testBufferOverflow() {
    fillActiveBufferToCapacity();
    ASSERT_from_drvSendOut_SIZE(0);

    // No room left at all -- this must overflow and trigger a flush.
    sendPacket(ComCfg::Apid::FW_PACKET_TELEM, sizeof(FwPacketDescriptorType));
    ASSERT_from_drvSendOut_SIZE(1);
}

void TmFramerTester ::testDoubleBufferLifecycle() {
    sendPacket(ComCfg::Apid::FW_PACKET_TELEM, 10, 0xAA);
    invoke_to_schedIn(0, 0);
    ASSERT_from_drvSendOut_SIZE(1);
    returnBuffer(0);

    sendPacket(ComCfg::Apid::FW_PACKET_TELEM, 10, 0xBB);
    invoke_to_schedIn(0, 0);
    ASSERT_from_drvSendOut_SIZE(2);
    returnBuffer(1);

    sendPacket(ComCfg::Apid::FW_PACKET_TELEM, 10, 0xCC);
    invoke_to_schedIn(0, 0);
    ASSERT_from_drvSendOut_SIZE(3);
}

void TmFramerTester ::testBackpressure() {
    // schedIn_handler refuses to flush the active buffer if doing so would put both buffers
    // in flight, so the only way both buffers become TRANSMITTING without an explicit return
    // in between is via comPacketQueueIn_handler's own overflow-triggered flush, which has no
    // such guard.
    sendPacket(ComCfg::Apid::FW_PACKET_TELEM, 10);
    invoke_to_schedIn(0, 0);
    ASSERT_from_drvSendOut_SIZE(1);  // buffer 0 now TRANSMITTING

    fillActiveBufferToCapacity();
    ASSERT_from_drvSendOut_SIZE(1);

    // Overflowing buffer 1 flushes it (buffer 1 -> TRANSMITTING) and re-activates buffer 0,
    // which is still TRANSMITTING -- so this same overflow-triggering packet gets dropped.
    sendPacket(ComCfg::Apid::FW_PACKET_TELEM, sizeof(FwPacketDescriptorType));
    ASSERT_from_drvSendOut_SIZE(2);

    // DroppedPackets telemetry is only written from schedIn_handler, not at drop time. It's
    // `update on change`, so the first schedIn call (writing 0) already produced one history
    // entry; this is the second, now that the count has changed to 1.
    invoke_to_schedIn(0, 0);
    ASSERT_TLM_DroppedPackets_SIZE(2);
    ASSERT_TLM_DroppedPackets(1, 1);

    // Free up both buffers and confirm normal operation resumes
    returnBuffer(0);
    returnBuffer(1);
    sendPacket(ComCfg::Apid::FW_PACKET_TELEM, 10);
    invoke_to_schedIn(0, 0);
    ASSERT_from_drvSendOut_SIZE(3);
}

void TmFramerTester ::testSchedInFlush() {
    sendPacket(ComCfg::Apid::FW_PACKET_TELEM, 10);
    ASSERT_from_drvSendOut_SIZE(0);
    invoke_to_schedIn(0, 0);
    ASSERT_from_drvSendOut_SIZE(1);

    // Nothing accumulated -- schedIn with an idle active buffer is a no-op
    returnBuffer(0);
    invoke_to_schedIn(0, 0);
    ASSERT_from_drvSendOut_SIZE(1);
}

void TmFramerTester ::testPerApidSequenceCounts() {
    // TELEM and LOG packets are fanned into the same port but must track independent
    // sequence counts (see nextApidSequenceCount).
    sendPacket(ComCfg::Apid::FW_PACKET_TELEM, 10);
    sendPacket(ComCfg::Apid::FW_PACKET_LOG, 10);
    sendPacket(ComCfg::Apid::FW_PACKET_TELEM, 10);
    sendPacket(ComCfg::Apid::FW_PACKET_LOG, 10);
    invoke_to_schedIn(0, 0);
    ASSERT_from_drvSendOut_SIZE(1);

    const U8* frameData = this->fromPortHistory_drvSendOut->at(0).fwBuffer.getData();
    const FwSizeType packetStride = Svc::Ccsds::SpacePacketHeader::SERIALIZED_SIZE + 10;

    ASSERT_EQ(getSpacePacketApid(frameData, 0), static_cast<U16>(ComCfg::Apid::FW_PACKET_TELEM));
    ASSERT_EQ(getSpacePacketSeqCount(frameData, 0), 0);
    ASSERT_EQ(getSpacePacketApid(frameData, packetStride), static_cast<U16>(ComCfg::Apid::FW_PACKET_LOG));
    ASSERT_EQ(getSpacePacketSeqCount(frameData, packetStride), 0);
    ASSERT_EQ(getSpacePacketApid(frameData, 2 * packetStride), static_cast<U16>(ComCfg::Apid::FW_PACKET_TELEM));
    ASSERT_EQ(getSpacePacketSeqCount(frameData, 2 * packetStride), 1);
    ASSERT_EQ(getSpacePacketApid(frameData, 3 * packetStride), static_cast<U16>(ComCfg::Apid::FW_PACKET_LOG));
    ASSERT_EQ(getSpacePacketSeqCount(frameData, 3 * packetStride), 1);
}

void TmFramerTester ::testFrameCountWrapAround() {
    // Master/Virtual Frame Count are U8 and must wrap mod-256. Flush 257 frames (>255) and
    // confirm the counts wrap back around rather than overflowing/asserting. Checks the
    // component's own counters directly (via friendship) rather than keeping 257 frames of
    // port history alive.
    ASSERT_EQ(this->component.m_masterFrameCount, 0);
    for (U32 i = 0; i < 257; i++) {
        sendPacket(ComCfg::Apid::FW_PACKET_TELEM, 10);
        invoke_to_schedIn(0, 0);
        returnBuffer(0);
        this->fromPortHistory_drvSendOut->clear();
    }
    ASSERT_EQ(this->component.m_masterFrameCount, 1);  // wrapped: 257 mod 256 == 1
    ASSERT_EQ(this->component.m_virtualFrameCount, 1);
}

void TmFramerTester ::testUnexpectedBufferReturn() {
    U8 bufferData[10];
    Fw::Buffer foreignBuffer(bufferData, sizeof(bufferData));
    ASSERT_DEATH_IF_SUPPORTED(this->invoke_to_drvReturnIn(0, foreignBuffer, Drv::ByteStreamStatus::OP_OK), "Assert:");
}

void TmFramerTester ::testApidTrackingOverflow() {
    // Claim every slot up to Samd21::FramerConfig::MAX_TRACKED_APIDS with distinct APIDs.
    // FW_PACKET_TELEM and FW_PACKET_LOG are this project's two real downlink sources; if
    // MAX_TRACKED_APIDS is ever raised, this test needs more distinct APIDs sent here to
    // still exercise the assert below.
    invoke_to_schedIn(0, 0);
    clearHistory();
    U8 apid = 0;
    while (apid < Samd21::FramerConfig::MAX_TRACKED_APIDS) {
        sendPacket(static_cast<ComCfg::Apid>(apid++), 10);
        invoke_to_schedIn(0, 0);
        ASSERT_TLM_ApidOverflowCount_SIZE(0);
    }

    sendPacket(static_cast<ComCfg::Apid>(apid++), 10);
    invoke_to_schedIn(0, 0);
    ASSERT_TLM_ApidOverflowCount_SIZE(1);
    ASSERT_TLM_ApidOverflowCount(0, 1);
}

void TmFramerTester ::testBufferPacketMatchesComPacket() {
    // The same bytes sent on comPacketQueueIn and on bufferPacketIn must frame identically.
    const FwSizeType size = 40;
    sendPacket(ComCfg::Apid::FW_PACKET_FILE, size, 0x5A);
    invoke_to_schedIn(0, 0);
    ASSERT_from_drvSendOut_SIZE(1);
    returnBuffer(0);

    U8 bytes[size];
    makePacketBytes(bytes, ComCfg::Apid::FW_PACKET_FILE, size, 0x5A);
    Fw::Buffer buffer(bytes, size);
    ASSERT_EQ(this->invoke_to_bufferPacketIn(0, buffer), PacketQueueStatus::QUEUED);
    invoke_to_schedIn(0, 0);
    ASSERT_from_drvSendOut_SIZE(2);

    const U8* comFrame = this->fromPortHistory_drvSendOut->at(0).fwBuffer.getData();
    const U8* bufFrame = this->fromPortHistory_drvSendOut->at(1).fwBuffer.getData();
    ASSERT_EQ(getSpacePacketApid(bufFrame, 0), static_cast<U16>(ComCfg::Apid::FW_PACKET_FILE));
    // Second packet on the same APID gets the next sequence count
    ASSERT_EQ(getSpacePacketSeqCount(bufFrame, 0), 1);
    // Packet Data Length field and payload bytes are identical
    const FwSizeType spStart = Svc::Ccsds::TMHeader::SERIALIZED_SIZE;
    ASSERT_EQ(comFrame[spStart + 4], bufFrame[spStart + 4]);
    ASSERT_EQ(comFrame[spStart + 5], bufFrame[spStart + 5]);
    for (FwSizeType i = 0; i < size; i++) {
        const FwSizeType at = spStart + Svc::Ccsds::SpacePacketHeader::SERIALIZED_SIZE + i;
        ASSERT_EQ(comFrame[at], bufFrame[at]) << "byte " << i;
    }
}

void TmFramerTester ::testBufferPacketFillsFrame() {
    // A packet of one data field minus a Space Packet header fills a frame with no idle
    // packet, so the next packet flushes it rather than sharing the frame.
    const FwSizeType maxSize = dataFieldCapacity() - Svc::Ccsds::SpacePacketHeader::SERIALIZED_SIZE;
    U8 bytes[ComCfg::TmFrameFixedSize];
    makePacketBytes(bytes, ComCfg::Apid::FW_PACKET_FILE, maxSize, 0x77);
    Fw::Buffer buffer(bytes, maxSize);
    ASSERT_EQ(this->invoke_to_bufferPacketIn(0, buffer), PacketQueueStatus::QUEUED);
    ASSERT_from_drvSendOut_SIZE(0);

    sendPacket(ComCfg::Apid::FW_PACKET_TELEM, 10);
    ASSERT_from_drvSendOut_SIZE(1);

    const U8* frameData = this->fromPortHistory_drvSendOut->at(0).fwBuffer.getData();
    ASSERT_EQ(getSpacePacketApid(frameData, 0), static_cast<U16>(ComCfg::Apid::FW_PACKET_FILE));
    // The last data-field byte is packet payload, not idle fill
    const FwSizeType lastDataByte = Svc::Ccsds::TMHeader::SERIALIZED_SIZE + dataFieldCapacity() - 1;
    ASSERT_EQ(frameData[lastDataByte], 0x77);
}

void TmFramerTester ::testBufferPacketTooLarge() {
    const FwSizeType tooBig = dataFieldCapacity() - Svc::Ccsds::SpacePacketHeader::SERIALIZED_SIZE + 1;
    U8 bytes[ComCfg::TmFrameFixedSize];
    makePacketBytes(bytes, ComCfg::Apid::FW_PACKET_FILE, tooBig, 0x11);
    Fw::Buffer buffer(bytes, tooBig);
    ASSERT_DEATH_IF_SUPPORTED(this->invoke_to_bufferPacketIn(0, buffer), "Assert:");
}

void TmFramerTester ::testBufferPacketDeadZone() {
    // A packet 1 to 6 B short of a full data field leaves a remainder smaller than an idle
    // packet even in an empty frame: refused at the port, for every size in that range
    const FwSizeType maxSize = dataFieldCapacity() - Svc::Ccsds::SpacePacketHeader::SERIALIZED_SIZE;
    U8 bytes[ComCfg::TmFrameFixedSize];
    for (FwSizeType gap = 1; gap < Svc::Ccsds::Utils::IdlePacket::MIN_SIZE; gap++) {
        const FwSizeType size = maxSize - gap;
        ASSERT_FALSE(TmFrameLayout::fitsInOneFrame(size)) << "size " << size;
        makePacketBytes(bytes, ComCfg::Apid::FW_PACKET_FILE, size, 0x22);
        Fw::Buffer buffer(bytes, size);
        ASSERT_DEATH_IF_SUPPORTED(this->invoke_to_bufferPacketIn(0, buffer), "Assert:") << "size " << size;
    }

    // The largest size below the dead zone fits, with a minimum idle packet after it
    const FwSizeType padded = maxSize - Svc::Ccsds::Utils::IdlePacket::MIN_SIZE;
    ASSERT_TRUE(TmFrameLayout::fitsInOneFrame(padded));
    ASSERT_TRUE(TmFrameLayout::fitsInOneFrame(maxSize));
    makePacketBytes(bytes, ComCfg::Apid::FW_PACKET_FILE, padded, 0x22);
    Fw::Buffer buffer(bytes, padded);
    ASSERT_EQ(this->invoke_to_bufferPacketIn(0, buffer), PacketQueueStatus::QUEUED);
    invoke_to_schedIn(0, 0);
    ASSERT_from_drvSendOut_SIZE(1);
    const U8* frameData = this->fromPortHistory_drvSendOut->at(0).fwBuffer.getData();
    const FwSizeType idleOffset = Svc::Ccsds::SpacePacketHeader::SERIALIZED_SIZE + padded;
    ASSERT_EQ(getSpacePacketApid(frameData, idleOffset), static_cast<U16>(ComCfg::Apid::SPP_IDLE_PACKET));
}

void TmFramerTester ::testBufferPacketBackpressure() {
    // Frame A on the wire, telemetry in frame B, then a full-size file packet: B is flushed
    // behind A (both in flight), and the file packet gets BUSY, not dropped.
    const FwSizeType maxSize = dataFieldCapacity() - Svc::Ccsds::SpacePacketHeader::SERIALIZED_SIZE;
    U8 bytes[ComCfg::TmFrameFixedSize];
    makePacketBytes(bytes, ComCfg::Apid::FW_PACKET_FILE, maxSize, 0x66);
    Fw::Buffer buffer(bytes, maxSize);

    sendPacket(ComCfg::Apid::FW_PACKET_TELEM, 10);
    invoke_to_schedIn(0, 0);
    ASSERT_from_drvSendOut_SIZE(1);                 // A in flight
    sendPacket(ComCfg::Apid::FW_PACKET_TELEM, 40);  // into B

    ASSERT_EQ(this->invoke_to_bufferPacketIn(0, buffer), PacketQueueStatus::BUSY);
    // B went out behind A; nothing was copied, so the next file sequence count is unused
    ASSERT_from_drvSendOut_SIZE(2);
    ASSERT_EQ(this->component.m_droppedPackets, 0U);
    // Still busy until a buffer comes back
    ASSERT_EQ(this->invoke_to_bufferPacketIn(0, buffer), PacketQueueStatus::BUSY);
    ASSERT_from_drvSendOut_SIZE(2);

    // A comes back: the same packet is taken and fills the next frame
    returnBuffer(0);
    ASSERT_EQ(this->invoke_to_bufferPacketIn(0, buffer), PacketQueueStatus::QUEUED);
    returnBuffer(1);
    invoke_to_schedIn(0, 0);
    ASSERT_from_drvSendOut_SIZE(3);
    const U8* frameData = this->fromPortHistory_drvSendOut->at(2).fwBuffer.getData();
    ASSERT_EQ(getSpacePacketApid(frameData, 0), static_cast<U16>(ComCfg::Apid::FW_PACKET_FILE));
    ASSERT_EQ(getSpacePacketSeqCount(frameData, 0), 0);
    const FwSizeType lastDataByte = Svc::Ccsds::TMHeader::SERIALIZED_SIZE + dataFieldCapacity() - 1;
    ASSERT_EQ(frameData[lastDataByte], 0x66);

    // A comPacketQueueIn packet in the same situation (file frame still in flight, the other
    // buffer full) is still dropped and counted: Fw.Com cannot report BUSY
    fillActiveBufferToCapacity();
    sendPacket(ComCfg::Apid::FW_PACKET_TELEM, sizeof(FwPacketDescriptorType));
    ASSERT_from_drvSendOut_SIZE(4);
    ASSERT_EQ(this->component.m_droppedPackets, 1U);
}

void TmFramerTester ::testComPacketTooShort() {
    // Every size from 0 B up to one byte short of FwPacketDescriptorType (whatever width the
    // config gives it) cannot carry the descriptor its APID comes from
    const U8 byte = 0x01;
    U32 expectedDrops = 0;
    for (FwSizeType size = 0; size < sizeof(FwPacketDescriptorType); size++) {
        Fw::ComBuffer shortBuffer;
        for (FwSizeType i = 0; i < size; i++) {
            ASSERT_EQ(shortBuffer.serializeFrom(&byte, sizeof(byte), Fw::Serialization::OMIT_LENGTH),
                      Fw::FW_SERIALIZE_OK);
        }
        ASSERT_EQ(shortBuffer.getSize(), size);
        this->invoke_to_comPacketQueueIn(0, shortBuffer, 0);
        expectedDrops++;
        ASSERT_EQ(this->component.m_droppedPackets, expectedDrops) << "size " << size;
    }

    // Nothing was framed: the next packet is alone in its frame with sequence count 0, and
    // the frame holds only that packet followed by the idle packet
    const FwSizeType size = 10;
    sendPacket(ComCfg::Apid::FW_PACKET_TELEM, size);
    invoke_to_schedIn(0, 0);
    ASSERT_from_drvSendOut_SIZE(1);
    const U8* frameData = this->fromPortHistory_drvSendOut->at(0).fwBuffer.getData();
    ASSERT_EQ(getSpacePacketApid(frameData, 0), static_cast<U16>(ComCfg::Apid::FW_PACKET_TELEM));
    ASSERT_EQ(getSpacePacketSeqCount(frameData, 0), 0);
    const FwSizeType idleOffset = Svc::Ccsds::SpacePacketHeader::SERIALIZED_SIZE + size;
    ASSERT_EQ(getSpacePacketApid(frameData, idleOffset), static_cast<U16>(ComCfg::Apid::SPP_IDLE_PACKET));
    ASSERT_TLM_DroppedPackets(0, expectedDrops);
}

void TmFramerTester ::testBufferPacketTooShort() {
    U8 bytes[sizeof(FwPacketDescriptorType)] = {};
    for (FwSizeType size = 0; size < sizeof(FwPacketDescriptorType); size++) {
        Fw::Buffer buffer(bytes, size);
        ASSERT_DEATH_IF_SUPPORTED(this->invoke_to_bufferPacketIn(0, buffer), "Assert:") << "size " << size;
    }
}

void TmFramerTester ::testFullFrameBeforeConnected() {
    // Constructed without drvConnected. Fill the active frame exactly, then offer more.
    fillActiveBufferToCapacity();
    sendPacket(ComCfg::Apid::FW_PACKET_TELEM, 10);
    ASSERT_from_drvSendOut_SIZE(0);
    ASSERT_EQ(this->component.m_droppedPackets, 1U);

    const FwSizeType maxSize = dataFieldCapacity() - Svc::Ccsds::SpacePacketHeader::SERIALIZED_SIZE;
    U8 bytes[ComCfg::TmFrameFixedSize];
    makePacketBytes(bytes, ComCfg::Apid::FW_PACKET_FILE, maxSize, 0x33);
    Fw::Buffer buffer(bytes, maxSize);
    ASSERT_EQ(this->invoke_to_bufferPacketIn(0, buffer), PacketQueueStatus::BUSY);
    ASSERT_from_drvSendOut_SIZE(0);
    ASSERT_EQ(this->component.m_droppedPackets, 1U);

    // schedIn does nothing until the driver is connected
    invoke_to_schedIn(0, 0);
    ASSERT_from_drvSendOut_SIZE(0);
    ASSERT_TLM_DroppedPackets_SIZE(0);

    // Once connected, the held frame goes out and the refused packet is taken
    invoke_to_drvConnected(0);
    invoke_to_schedIn(0, 0);
    ASSERT_from_drvSendOut_SIZE(1);
    ASSERT_TLM_DroppedPackets(0, 1);
    const U8* frameData = this->fromPortHistory_drvSendOut->at(0).fwBuffer.getData();
    ASSERT_EQ(getSpacePacketApid(frameData, 0), static_cast<U16>(ComCfg::Apid::FW_PACKET_TELEM));
    ASSERT_EQ(getSpacePacketSeqCount(frameData, 0), 0);

    ASSERT_EQ(this->invoke_to_bufferPacketIn(0, buffer), PacketQueueStatus::QUEUED);
    returnBuffer(0);
    invoke_to_schedIn(0, 0);
    ASSERT_from_drvSendOut_SIZE(2);
    const U8* fileFrame = this->fromPortHistory_drvSendOut->at(1).fwBuffer.getData();
    ASSERT_EQ(getSpacePacketApid(fileFrame, 0), static_cast<U16>(ComCfg::Apid::FW_PACKET_FILE));
    ASSERT_EQ(getSpacePacketSeqCount(fileFrame, 0), 0);
}

// ----------------------------------------------------------------------
// Helper functions
// ----------------------------------------------------------------------

Fw::ComBuffer TmFramerTester ::makeComBuffer(ComCfg::Apid apid, FwSizeType size, U8 fillValue) {
    // `size` is the on-wire ComBuffer size (matching comPacketQueueIn_handler's spaceNeeded =
    // SpacePacketHeader::SERIALIZED_SIZE + data.getSize()), so the fill loop must account for
    // the leading FwPacketDescriptorType this writes first.
    FW_ASSERT(size >= sizeof(FwPacketDescriptorType), static_cast<FwAssertArgType>(size));
    Fw::ComBuffer comBuf;
    Fw::SerializeStatus status = comBuf.serializeFrom(static_cast<FwPacketDescriptorType>(apid));
    FW_ASSERT(status == Fw::FW_SERIALIZE_OK, status);
    FwSizeType fillBytes = size - sizeof(FwPacketDescriptorType);
    for (FwSizeType i = 0; i < fillBytes; i++) {
        status = comBuf.serializeFrom(&fillValue, sizeof(fillValue), Fw::Serialization::OMIT_LENGTH);
        FW_ASSERT(status == Fw::FW_SERIALIZE_OK, status);
    }
    return comBuf;
}

void TmFramerTester ::makePacketBytes(U8* dest, ComCfg::Apid apid, FwSizeType size, U8 fillValue) {
    // Same layout as makeComBuffer: FwPacketDescriptorType (serialized at whatever width the
    // config gives it), then fill bytes
    FW_ASSERT(size >= sizeof(FwPacketDescriptorType), static_cast<FwAssertArgType>(size));
    Fw::ExternalSerializeBuffer serializer(dest, size);
    Fw::SerializeStatus status = serializer.serializeFrom(static_cast<FwPacketDescriptorType>(apid));
    FW_ASSERT(status == Fw::FW_SERIALIZE_OK, status);
    FW_ASSERT(serializer.getSize() == sizeof(FwPacketDescriptorType),
              static_cast<FwAssertArgType>(serializer.getSize()));
    for (FwSizeType i = sizeof(FwPacketDescriptorType); i < size; i++) {
        dest[i] = fillValue;
    }
}

FwSizeType TmFramerTester ::dataFieldCapacity() {
    return static_cast<FwSizeType>(ComCfg::TmFrameFixedSize) -
           (Svc::Ccsds::TMHeader::SERIALIZED_SIZE + Svc::Ccsds::TMTrailer::SERIALIZED_SIZE);
}

void TmFramerTester ::sendPacket(ComCfg::Apid apid, FwSizeType size, U8 fillValue) {
    Fw::ComBuffer comBuf = makeComBuffer(apid, size, fillValue);
    this->invoke_to_comPacketQueueIn(0, comBuf, 0);
}

void TmFramerTester ::fillActiveBufferToCapacity() {
    const FwSizeType dataFieldCapacity =
        static_cast<FwSizeType>(ComCfg::TmFrameFixedSize) -
        (Svc::Ccsds::TMHeader::SERIALIZED_SIZE + Svc::Ccsds::TMTrailer::SERIALIZED_SIZE);
    const FwSizeType maxPacketWireSize = Svc::Ccsds::SpacePacketHeader::SERIALIZED_SIZE + FW_COM_BUFFER_MAX_SIZE;

    // Max-size packets, then a final packet sized to land exactly at dataFieldCapacity
    // (remainder == 0 is not a dead zone -- see comPacketQueueIn_handler's own invariant
    // comment), leaving zero room for anything further.
    FwSizeType used = 0;
    while (dataFieldCapacity - used > maxPacketWireSize) {
        sendPacket(ComCfg::Apid::FW_PACKET_TELEM, FW_COM_BUFFER_MAX_SIZE);
        used += maxPacketWireSize;
    }
    FwSizeType topOffComBufferSize = dataFieldCapacity - used - Svc::Ccsds::SpacePacketHeader::SERIALIZED_SIZE;
    sendPacket(ComCfg::Apid::FW_PACKET_TELEM, topOffComBufferSize);
}

void TmFramerTester ::returnBuffer(FwIndexType historyIndex) {
    ASSERT_LT(historyIndex, this->fromPortHistory_drvSendOut->size());
    const Fw::Buffer& sentConst = this->fromPortHistory_drvSendOut->at(historyIndex).fwBuffer;
    Fw::Buffer sent(sentConst.getData(), sentConst.getSize());
    this->invoke_to_drvReturnIn(0, sent, Drv::ByteStreamStatus::OP_OK);
}

U16 TmFramerTester ::getFrameScId(const U8* frameData) {
    U16 globalVcId = static_cast<U16>((frameData[0] << 8) | frameData[1]);
    return (globalVcId >> Svc::Ccsds::TMSubfields::spacecraftIdOffset) & 0x3FF;
}
U8 TmFramerTester ::getFrameVcId(const U8* frameData) {
    U16 globalVcId = static_cast<U16>((frameData[0] << 8) | frameData[1]);
    return static_cast<U8>((globalVcId >> Svc::Ccsds::TMSubfields::virtualChannelIdOffset) & 0x7);
}
U8 TmFramerTester ::getFrameMcCount(const U8* frameData) {
    return frameData[2];
}
U8 TmFramerTester ::getFrameVcCount(const U8* frameData) {
    return frameData[3];
}

U16 TmFramerTester ::getSpacePacketApid(const U8* frameData, FwSizeType dataFieldOffset) {
    const U8* spOffset = frameData + Svc::Ccsds::TMHeader::SERIALIZED_SIZE + dataFieldOffset;
    U16 packetIdentification = static_cast<U16>((spOffset[0] << 8) | spOffset[1]);
    return packetIdentification & Svc::Ccsds::SpacePacketSubfields::ApidMask;
}
U16 TmFramerTester ::getSpacePacketSeqCount(const U8* frameData, FwSizeType dataFieldOffset) {
    const U8* spOffset = frameData + Svc::Ccsds::TMHeader::SERIALIZED_SIZE + dataFieldOffset;
    U16 packetSequenceControl = static_cast<U16>((spOffset[2] << 8) | spOffset[3]);
    return packetSequenceControl & Svc::Ccsds::SpacePacketSubfields::SeqCountMask;
}

}  // namespace Samd21
