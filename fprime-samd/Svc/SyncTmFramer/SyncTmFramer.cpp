// ======================================================================
// \title  SyncTmFramer.cpp
// \brief  cpp file for SyncTmFramer component implementation class
// ======================================================================

#include "fprime-samd/Svc/SyncTmFramer/SyncTmFramer.hpp"
#include <cstring>
#include "Fw/Types/Serializable.hpp"
#include "Svc/Ccsds/Types/FppConstantsAc.hpp"
#include "Svc/Ccsds/Utils/IdlePacket.hpp"
#include "config/ApidEnumAc.hpp"

namespace Samd21 {

// Out-of-class definition required pre-C++17 for any ODR-use of a static constexpr member
constexpr FwSizeType SyncTmFramer::SCRATCH_SIZE;

static_assert(TmFrameLayout::MAX_PACKET_SIZE >= sizeof(FwPacketDescriptorType),
              "ComCfg::TmFrameFixedSize too small to carry a packet");
static_assert(SyncTmFramer::SCRATCH_SIZE >= Svc::Ccsds::TMTrailer::SERIALIZED_SIZE, "scratch must hold the FECF");

// ----------------------------------------------------------------------
// Component construction and destruction
// ----------------------------------------------------------------------

SyncTmFramer::SyncTmFramer(const char* const compName)
    : SyncTmFramerComponentBase(compName), m_frameCount(0), m_seqCount(0) {}

SyncTmFramer::~SyncTmFramer() {}

bool SyncTmFramer::canFrame(FwSizeType size) {
    return (size >= sizeof(FwPacketDescriptorType)) && TmFrameLayout::fitsInOneFrame(size);
}

// ----------------------------------------------------------------------
// Handler implementations for typed input ports
// ----------------------------------------------------------------------

// Nothing here asserts: this runs on the fatal path, where a second assert resets the MCU
// without sending the report. A packet that cannot be framed is not sent. Each serialize below
// writes a fixed size that fits the scratch buffer (checked above), so its status is ignored.
void SyncTmFramer::comPacketIn_handler(FwIndexType portNum, Fw::ComBuffer& packet, U32 context) {
    U8* const data = packet.getBuffAddr();
    const FwSizeType size = packet.getSize();
    if (!this->isConnected_drvSendOut_OutputPort(0) || !canFrame(size)) {
        return;
    }

    // APID = the packet's leading descriptor, as Samd21::TmFramer assigns it
    FwPacketDescriptorType descriptor = 0;
    {
        Fw::ExternalSerializeBuffer peek(data, size);
        (void)peek.setBuffLen(size);
        (void)peek.deserializeTo(descriptor);
    }
    const U16 apid = static_cast<U16>(descriptor) & Svc::Ccsds::SpacePacketSubfields::ApidMask;

    Svc::Ccsds::Utils::CRC16 crc;
    U8 scratch[SCRATCH_SIZE];

    // TM primary header and Space Packet header, as Samd21::TmFramer writes them
    {
        Fw::ExternalSerializeBuffer ser(scratch, sizeof(scratch));

        Svc::Ccsds::TMHeader tmHeader;
        tmHeader.set_globalVcId(static_cast<U16>(
            (static_cast<U16>(ComCfg::SpacecraftId) << Svc::Ccsds::TMSubfields::spacecraftIdOffset) |
            (static_cast<U16>(TmFrameLayout::VIRTUAL_CHANNEL_ID) << Svc::Ccsds::TMSubfields::virtualChannelIdOffset)));
        tmHeader.set_masterFrameCount(this->m_frameCount);
        tmHeader.set_virtualFrameCount(this->m_frameCount);
        // First header pointer 0: the packet starts the data field
        tmHeader.set_dataFieldStatus(
            static_cast<U16>(TmFrameLayout::SEGMENT_LENGTH_ID << Svc::Ccsds::TMSubfields::segLengthOffset));
        (void)ser.serializeFrom(tmHeader);

        // Version 0, type TM, no secondary header
        Svc::Ccsds::SpacePacketHeader spHeader;
        spHeader.set_packetIdentification(apid);
        spHeader.set_packetSequenceControl(
            static_cast<U16>((TmFrameLayout::SEQUENCE_FLAGS_UNSEGMENTED << Svc::Ccsds::SpacePacketSubfields::SeqFlagsOffset) |
                             (this->m_seqCount & Svc::Ccsds::SpacePacketSubfields::SeqCountMask)));
        spHeader.set_packetDataLength(static_cast<U16>(size - 1));
        (void)ser.serializeFrom(spHeader);

        this->sendPiece(crc, scratch, ser.getSize());
    }

    // The packet itself, sent from the caller's buffer
    this->sendPiece(crc, data, size);

    // Idle Space Packet over the rest of the data field. Written here rather than with
    // Svc::Ccsds::Utils::IdlePacket::serialize(), which needs the whole packet in one buffer and
    // asserts; the header matches what it writes.
    const FwSizeType remaining = TmFrameLayout::MAX_PACKET_SIZE - size;
    if (remaining > 0) {
        Fw::ExternalSerializeBuffer ser(scratch, sizeof(scratch));
        Svc::Ccsds::SpacePacketHeader idleHeader;
        idleHeader.set_packetIdentification(static_cast<U16>(ComCfg::Apid::SPP_IDLE_PACKET) &
                                            Svc::Ccsds::SpacePacketSubfields::ApidMask);
        idleHeader.set_packetSequenceControl(static_cast<U16>(TmFrameLayout::SEQUENCE_FLAGS_UNSEGMENTED
                                                              << Svc::Ccsds::SpacePacketSubfields::SeqFlagsOffset));
        const FwSizeType idleDataSize = remaining - Svc::Ccsds::SpacePacketHeader::SERIALIZED_SIZE;
        idleHeader.set_packetDataLength(static_cast<U16>(idleDataSize - 1));
        (void)ser.serializeFrom(idleHeader);
        this->sendPiece(crc, scratch, ser.getSize());

        (void)::memset(scratch, Svc::Ccsds::Utils::IdlePacket::DATA_PATTERN, sizeof(scratch));
        FwSizeType left = idleDataSize;
        while (left > 0) {
            const FwSizeType piece = (left < sizeof(scratch)) ? left : sizeof(scratch);
            this->sendPiece(crc, scratch, piece);
            left -= piece;
        }
    }

    // FECF: CRC-16/CCITT-FALSE over every byte sent above
    const U16 fecf = crc.finalize();
    scratch[0] = static_cast<U8>(fecf >> 8);
    scratch[1] = static_cast<U8>(fecf & 0xFF);
    Fw::Buffer trailer(scratch, Svc::Ccsds::TMTrailer::SERIALIZED_SIZE);
    (void)this->drvSendOut_out(0, trailer);

    this->m_frameCount++;  // U8 wraps mod-256
    this->m_seqCount = static_cast<U16>((this->m_seqCount + 1) & Svc::Ccsds::SpacePacketSubfields::SeqCountMask);
}

void SyncTmFramer::drvConnected_handler(FwIndexType portNum) {}

// ----------------------------------------------------------------------
// Helpers
// ----------------------------------------------------------------------

void SyncTmFramer::sendPiece(Svc::Ccsds::Utils::CRC16& crc, U8* data, FwSizeType size) {
    for (FwSizeType i = 0; i < size; i++) {
        crc.update(data[i]);
    }
    Fw::Buffer piece(data, static_cast<Fw::Buffer::SizeType>(size));
    // A failed send is not reported: the frame is lost and the ground drops it on its CRC
    (void)this->drvSendOut_out(0, piece);
}

}  // namespace Samd21
