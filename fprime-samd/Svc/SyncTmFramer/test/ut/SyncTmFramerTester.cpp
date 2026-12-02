// ======================================================================
// \title  SyncTmFramerTester.cpp
// \brief  cpp file for SyncTmFramer component test harness implementation class
// ======================================================================

#include "fprime-samd/Svc/SyncTmFramer/test/ut/SyncTmFramerTester.hpp"
#include <cstring>
#include "Fw/Test/UnitTest.hpp"
#include "STest/Pick/Pick.hpp"
#include "config/ApidEnumAc.hpp"

namespace Samd21 {

constexpr FwSizeType SyncTmFramerTester::STREAM_CAPACITY;
constexpr FwSizeType SyncTmFramerTester::MIN_PACKET_SIZE;

// Frame layout, written out independently of the framer and TmFrameLayout
static constexpr FwSizeType FRAME_SIZE = ComCfg::TmFrameFixedSize;
static constexpr FwSizeType TM_HEADER_SIZE = 6;
static constexpr FwSizeType SP_HEADER_SIZE = 6;
static constexpr FwSizeType FECF_SIZE = 2;
static constexpr FwSizeType MAX_PACKET = FRAME_SIZE - TM_HEADER_SIZE - FECF_SIZE - SP_HEADER_SIZE;
// From the config, not 0x7FF: a project with a U8 FwPacketDescriptorType cannot use the standard
// all-ones 11-bit idle APID
static constexpr U16 IDLE_APID = static_cast<U16>(ComCfg::Apid::SPP_IDLE_PACKET);
static constexpr U8 IDLE_BYTE = 0x44;
static constexpr U8 VCID = 1;

//! Bitwise CRC-16/CCITT-FALSE (poly 0x1021, init 0xFFFF, no reflection, no final XOR)
static U16 crc16(const U8* data, FwSizeType size) {
    U16 crc = 0xFFFF;
    for (FwSizeType i = 0; i < size; i++) {
        crc = static_cast<U16>(crc ^ (static_cast<U16>(data[i]) << 8));
        for (U32 bit = 0; bit < 8; bit++) {
            crc = (crc & 0x8000) ? static_cast<U16>((crc << 1) ^ 0x1021) : static_cast<U16>(crc << 1);
        }
    }
    return crc;
}

// ----------------------------------------------------------------------
// Construction and destruction
// ----------------------------------------------------------------------

SyncTmFramerTester::SyncTmFramerTester()
    : SyncTmFramerGTestBase("SyncTmFramerTester", SyncTmFramerTester::MAX_HISTORY_SIZE),
      component("SyncTmFramer"),
      m_stream(),
      m_streamSize(0),
      m_sendStatus(Drv::ByteStreamStatus::OP_OK) {
    this->initComponents();
    this->connectPorts();
}

SyncTmFramerTester::~SyncTmFramerTester() {}

// ----------------------------------------------------------------------
// Handlers for typed from ports
// ----------------------------------------------------------------------

Drv::ByteStreamStatus SyncTmFramerTester::from_drvSendOut_handler(FwIndexType portNum, Fw::Buffer& sendBuffer) {
    const FwSizeType size = sendBuffer.getSize();
    EXPECT_LE(this->m_streamSize + size, STREAM_CAPACITY);
    if ((this->m_streamSize + size <= STREAM_CAPACITY) && (size > 0)) {
        (void)::memcpy(&this->m_stream[this->m_streamSize], sendBuffer.getData(), static_cast<size_t>(size));
        this->m_streamSize += size;
    }
    return this->m_sendStatus;
}

// ----------------------------------------------------------------------
// Helper functions
// ----------------------------------------------------------------------

void SyncTmFramerTester::resetTest() {
    this->clearHistory();
    this->m_streamSize = 0;
}

void SyncTmFramerTester::fillPacket(Fw::ComBuffer& packet, FwSizeType size, FwPacketDescriptorType descriptor) {
    U8 bytes[FW_COM_BUFFER_MAX_SIZE];
    ASSERT_LE(size, sizeof(bytes));
    for (FwSizeType i = 0; i < size; i++) {
        bytes[i] = static_cast<U8>(STest::Pick::lowerUpper(0, 0xFF));
    }
    if (size >= sizeof(FwPacketDescriptorType)) {
        // Serialized the way Fw::ComPacket writes it, at whatever width the config gives it
        Fw::ExternalSerializeBuffer serializer(bytes, sizeof(FwPacketDescriptorType));
        ASSERT_EQ(serializer.serializeFrom(descriptor), Fw::FW_SERIALIZE_OK);
    }
    packet.resetSer();
    ASSERT_EQ(packet.serializeFrom(bytes, size, Fw::Serialization::OMIT_LENGTH), Fw::FW_SERIALIZE_OK);
}

void SyncTmFramerTester::sendPacket(Fw::ComBuffer& packet) {
    this->invoke_to_comPacketIn(0, packet, STest::Pick::any());
}

U16 SyncTmFramerTester::streamU16(FwSizeType offset) const {
    return static_cast<U16>((static_cast<U16>(this->m_stream[offset]) << 8) | this->m_stream[offset + 1]);
}

void SyncTmFramerTester::assertFrame(FwSizeType offset, const Fw::ComBuffer& packet, U8 frameCount, U16 seqCount) {
    ASSERT_LE(offset + FRAME_SIZE, this->m_streamSize);
    const FwSizeType size = packet.getSize();
    const U8* const frame = &this->m_stream[offset];

    // TM primary header: version 00, SCID, VCID, OCF 0
    const U16 word0 = this->streamU16(offset);
    EXPECT_EQ(word0 >> 14, 0U) << "frame version";
    EXPECT_EQ((word0 >> 4) & 0x3FF, static_cast<U16>(ComCfg::SpacecraftId)) << "SCID";
    EXPECT_EQ((word0 >> 1) & 0x7, VCID) << "VCID";
    EXPECT_EQ(word0 & 0x1, 0U) << "OCF flag";
    EXPECT_EQ(frame[2], frameCount) << "master channel frame count";
    EXPECT_EQ(frame[3], frameCount) << "virtual channel frame count";
    const U16 status = this->streamU16(offset + 4);
    EXPECT_EQ(status >> 13, 0U) << "secondary header / sync / packet order flags";
    EXPECT_EQ((status >> 11) & 0x3, 0x3U) << "segment length ID";
    EXPECT_EQ(status & 0x7FF, 0U) << "first header pointer";

    // Space Packet carrying the packet
    const FwSizeType sp = offset + TM_HEADER_SIZE;
    // Leading FwPacketDescriptorType of the packet, big-endian at whatever width the config gives it
    FwPacketDescriptorType descriptor = 0;
    for (FwSizeType i = 0; i < sizeof(FwPacketDescriptorType); i++) {
        descriptor = static_cast<FwPacketDescriptorType>((static_cast<U32>(descriptor) << 8) |
                                                         this->m_stream[sp + SP_HEADER_SIZE + i]);
    }
    EXPECT_EQ(this->streamU16(sp), static_cast<U16>(descriptor & 0x7FF)) << "version 0, TM, no sec hdr, APID";
    EXPECT_EQ(this->streamU16(sp + 2), static_cast<U16>(0xC000 | (seqCount & 0x3FFF))) << "seq flags and count";
    EXPECT_EQ(this->streamU16(sp + 4), static_cast<U16>(size - 1)) << "packet data length";
    EXPECT_EQ(::memcmp(&this->m_stream[sp + SP_HEADER_SIZE], packet.getBuffAddr(), static_cast<size_t>(size)), 0)
        << "packet bytes";

    // Idle Space Packet over the rest of the data field
    const FwSizeType remaining = MAX_PACKET - size;
    if (remaining > 0) {
        const FwSizeType idle = sp + SP_HEADER_SIZE + size;
        EXPECT_EQ(this->streamU16(idle), IDLE_APID) << "idle packet identification";
        EXPECT_EQ(this->streamU16(idle + 2), 0xC000U) << "idle seq control";
        EXPECT_EQ(this->streamU16(idle + 4), static_cast<U16>(remaining - SP_HEADER_SIZE - 1)) << "idle data length";
        for (FwSizeType i = idle + SP_HEADER_SIZE; i < offset + FRAME_SIZE - FECF_SIZE; i++) {
            ASSERT_EQ(this->m_stream[i], IDLE_BYTE) << "idle byte at frame offset " << (i - offset);
        }
    }

    // FECF
    EXPECT_EQ(this->streamU16(offset + FRAME_SIZE - FECF_SIZE), crc16(frame, FRAME_SIZE - FECF_SIZE)) << "FECF";
}

// ----------------------------------------------------------------------
// Tests
// ----------------------------------------------------------------------

void SyncTmFramerTester::testFrameLayout() {
    REQUIREMENT(
        "SAMD21-SYNCTMFRAMER-001: SyncTmFramer shall send each packet received on comPacketIn as one "
        "ComCfg::TmFrameFixedSize CCSDS TM Transfer Frame with the layout Samd21::TmFramer uses: SCID "
        "ComCfg::SpacecraftId, VCID 1, no OCF, first header pointer 0, the packet as the first Space Packet "
        "with its descriptor as APID, an idle Space Packet over the rest of the data field, and a "
        "CRC-16/CCITT-FALSE FECF");

    // An event packet, as FatalHandler sends
    Fw::ComBuffer packet;
    fillPacket(packet, 50, static_cast<FwPacketDescriptorType>(ComCfg::Apid::FW_PACKET_LOG));
    this->sendPacket(packet);

    ASSERT_EQ(this->m_streamSize, FRAME_SIZE);
    this->assertFrame(0, packet, 0, 0);
}

void SyncTmFramerTester::testPacketSizes() {
    REQUIREMENT(
        "SAMD21-SYNCTMFRAMER-002: SyncTmFramer shall frame every packet size from the descriptor size up to "
        "FW_COM_BUFFER_MAX_SIZE that leaves the data field exactly full or with room for an idle packet");

    U8 frameCount = 0;
    U16 seqCount = 0;
    for (FwSizeType size = MIN_PACKET_SIZE; size <= FW_COM_BUFFER_MAX_SIZE; size++) {
        const FwSizeType remaining = MAX_PACKET - size;
        if ((remaining != 0) && (remaining < SP_HEADER_SIZE + 1)) {
            continue;  // testRejectedSizes
        }
        this->resetTest();
        Fw::ComBuffer packet;
        fillPacket(packet, size, static_cast<FwPacketDescriptorType>(ComCfg::Apid::FW_PACKET_TELEM));
        this->sendPacket(packet);
        ASSERT_EQ(this->m_streamSize, FRAME_SIZE) << "packet size " << size;
        ASSERT_NO_FATAL_FAILURE(this->assertFrame(0, packet, frameCount, seqCount)) << "packet size " << size;
        frameCount++;
        seqCount++;
    }
}

void SyncTmFramerTester::testGroundDeframes() {
    REQUIREMENT(
        "SAMD21-SYNCTMFRAMER-003: A frame sent by SyncTmFramer shall carry a FECF that detects any single "
        "corrupted bit");

    for (U32 iter = 0; iter < 100; iter++) {
        this->resetTest();
        Fw::ComBuffer packet;
        fillPacket(packet, STest::Pick::lowerUpper(MIN_PACKET_SIZE, 64),
                   static_cast<FwPacketDescriptorType>(ComCfg::Apid::FW_PACKET_LOG));
        this->sendPacket(packet);
        ASSERT_EQ(this->m_streamSize, FRAME_SIZE);
        ASSERT_EQ(this->streamU16(FRAME_SIZE - FECF_SIZE), crc16(this->m_stream, FRAME_SIZE - FECF_SIZE));

        const FwSizeType corrupt = STest::Pick::lowerUpper(0, static_cast<U32>(FRAME_SIZE - 1));
        this->m_stream[corrupt] ^= static_cast<U8>(1U << STest::Pick::lowerUpper(0, 7));
        ASSERT_NE(this->streamU16(FRAME_SIZE - FECF_SIZE), crc16(this->m_stream, FRAME_SIZE - FECF_SIZE))
            << "corrupted index " << corrupt;
    }
}

void SyncTmFramerTester::testCounts() {
    REQUIREMENT(
        "SAMD21-SYNCTMFRAMER-004: SyncTmFramer shall increment its frame counts (mod 256) and its Space "
        "Packet sequence count (mod 16384) after each frame, and send the whole frame before comPacketIn "
        "returns");

    Fw::ComBuffer packet;
    fillPacket(packet, 50, static_cast<FwPacketDescriptorType>(ComCfg::Apid::FW_PACKET_LOG));

    // Back to back: each frame complete when the call returns, counts advancing
    for (U32 i = 0; i < 3; i++) {
        this->sendPacket(packet);
        ASSERT_EQ(this->m_streamSize, (i + 1) * FRAME_SIZE);
    }
    for (U32 i = 0; i < 3; i++) {
        ASSERT_NO_FATAL_FAILURE(this->assertFrame(i * FRAME_SIZE, packet, static_cast<U8>(i), static_cast<U16>(i)));
    }

    // Wraps
    for (U32 i = 3; i < 16384; i++) {
        this->resetTest();
        this->sendPacket(packet);
    }
    this->resetTest();
    this->sendPacket(packet);
    ASSERT_NO_FATAL_FAILURE(this->assertFrame(0, packet, static_cast<U8>(16384 % 256), 0));
}

void SyncTmFramerTester::testRejectedSizes() {
    REQUIREMENT(
        "SAMD21-SYNCTMFRAMER-005: SyncTmFramer shall send nothing, without asserting, for a packet shorter "
        "than a descriptor, larger than one frame carries, or leaving a data field remainder too small for "
        "an idle packet");

    ASSERT_FALSE(SyncTmFramer::canFrame(0));
    ASSERT_FALSE(SyncTmFramer::canFrame(MIN_PACKET_SIZE - 1));
    ASSERT_TRUE(SyncTmFramer::canFrame(MIN_PACKET_SIZE));
    ASSERT_TRUE(SyncTmFramer::canFrame(MAX_PACKET));
    ASSERT_FALSE(SyncTmFramer::canFrame(MAX_PACKET + 1));
    ASSERT_TRUE(SyncTmFramer::canFrame(MAX_PACKET - (SP_HEADER_SIZE + 1)));
    for (FwSizeType gap = 1; gap < SP_HEADER_SIZE + 1; gap++) {
        ASSERT_FALSE(SyncTmFramer::canFrame(MAX_PACKET - gap)) << "remainder " << gap;
    }

    // Through the port, for the sizes a ComBuffer can hold: every size shorter than a descriptor
    Fw::ComBuffer packet;
    for (FwSizeType size = 0; size < MIN_PACKET_SIZE; size++) {
        fillPacket(packet, size, 0);
        ASSERT_EQ(packet.getSize(), size);
        this->sendPacket(packet);
    }
    ASSERT_from_drvSendOut_SIZE(0);
    ASSERT_EQ(this->m_streamSize, 0U);
}

void SyncTmFramerTester::testDriverErrorIgnored() {
    REQUIREMENT(
        "SAMD21-SYNCTMFRAMER-006: SyncTmFramer shall send the whole frame regardless of the status "
        "drvSendOut returns, without asserting");

    const Drv::ByteStreamStatus::T statuses[] = {Drv::ByteStreamStatus::SEND_RETRY, Drv::ByteStreamStatus::OTHER_ERROR};
    U8 count = 0;
    for (const Drv::ByteStreamStatus::T status : statuses) {
        this->resetTest();
        this->m_sendStatus = status;
        Fw::ComBuffer packet;
        fillPacket(packet, 50, static_cast<FwPacketDescriptorType>(ComCfg::Apid::FW_PACKET_LOG));
        this->sendPacket(packet);
        ASSERT_EQ(this->m_streamSize, FRAME_SIZE);
        ASSERT_NO_FATAL_FAILURE(this->assertFrame(0, packet, count, count));
        count++;
    }
}

void SyncTmFramerTester::testUnconnected() {
    REQUIREMENT(
        "SAMD21-SYNCTMFRAMER-007: SyncTmFramer shall do nothing, without asserting, when drvSendOut is "
        "not connected");

    SyncTmFramer unconnected("unconnected");
    unconnected.init(TEST_INSTANCE_ID);
    // Only comPacketIn is connected: drvSendOut is left open
    Fw::InputComPort* const in = unconnected.get_comPacketIn_InputPort(0);
    Fw::ComBuffer packet;
    fillPacket(packet, 50, static_cast<FwPacketDescriptorType>(ComCfg::Apid::FW_PACKET_LOG));
    in->invoke(packet, 0);
    ASSERT_EQ(this->m_streamSize, 0U);
}

void SyncTmFramerTester::testDrvConnectedNoOp() {
    REQUIREMENT(
        "SAMD21-SYNCTMFRAMER-008: SyncTmFramer shall frame packets without waiting for drvConnected, and "
        "drvConnected shall have no effect");

    Fw::ComBuffer packet;
    fillPacket(packet, 50, static_cast<FwPacketDescriptorType>(ComCfg::Apid::FW_PACKET_LOG));
    this->sendPacket(packet);
    ASSERT_NO_FATAL_FAILURE(this->assertFrame(0, packet, 0, 0));

    this->resetTest();
    this->invoke_to_drvConnected(0);
    ASSERT_FROM_PORT_HISTORY_SIZE(0);
    ASSERT_EQ(this->m_streamSize, 0U);

    this->sendPacket(packet);
    ASSERT_NO_FATAL_FAILURE(this->assertFrame(0, packet, 1, 1));
}

}  // namespace Samd21
