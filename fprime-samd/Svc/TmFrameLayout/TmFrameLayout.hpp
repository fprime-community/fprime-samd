// ======================================================================
// \title  TmFrameLayout.hpp
// \brief  Layout of the CCSDS TM Transfer Frames the fprime-samd framers send
//
// Shared by Samd21::TmFramer and Samd21::SyncTmFramer so that both produce the same frames
// (CCSDS 132.0-B-3 TM Transfer Frame carrying CCSDS 133.0-B-2 Space Packets). Sizes come from
// Svc::Ccsds, and idle packets from Svc::Ccsds::Utils::IdlePacket, so these frames match the
// ones fprime's own TmFramer sends.
// ======================================================================

#ifndef Samd21_TmFrameLayout_HPP
#define Samd21_TmFrameLayout_HPP

#include "Svc/Ccsds/Types/FppConstantsAc.hpp"
#include "Svc/Ccsds/Types/SpacePacketHeaderSerializableAc.hpp"
#include "Svc/Ccsds/Types/TMHeaderSerializableAc.hpp"
#include "Svc/Ccsds/Types/TMTrailerSerializableAc.hpp"
#include "Svc/Ccsds/Utils/IdlePacket.hpp"
#include "config/FppConstantsAc.hpp"

namespace Samd21 {
namespace TmFrameLayout {

static_assert(ComCfg::TmFrameFixedSize > Svc::Ccsds::TMHeader::SERIALIZED_SIZE + Svc::Ccsds::TMTrailer::SERIALIZED_SIZE,
              "ComCfg::TmFrameFixedSize too small to hold TMHeader + TMTrailer");
static_assert(static_cast<FwSizeType>(Svc::Ccsds::TMHeader::SERIALIZED_SIZE) ==
                  static_cast<FwSizeType>(Svc::Ccsds::TmHeaderSize),
              "Svc.Ccsds.TmHeaderSize must match TMHeader");
static_assert(static_cast<FwSizeType>(Svc::Ccsds::TMTrailer::SERIALIZED_SIZE) ==
                  static_cast<FwSizeType>(Svc::Ccsds::TmTrailerSize),
              "Svc.Ccsds.TmTrailerSize must match TMTrailer");

//! Virtual channel ID of every downlink frame. Keep equal to the ComCfg.FrameContext vcId
//! default, which fprime's TmFramer uses when no upstream component sets one (the FPP default
//! is not constexpr, so this cannot be a static_assert; the UTs check it).
static constexpr U8 VIRTUAL_CHANNEL_ID = 1;

//! Segment length ID in the TM data field status (0b11: no segmentation)
static constexpr U16 SEGMENT_LENGTH_ID = 0x3;

//! Space Packet sequence flags (0b11: unsegmented)
static constexpr U16 SEQUENCE_FLAGS_UNSEGMENTED = 0x3;

//! Bytes of the TM Transfer Frame data field (between the TM header and the FECF)
static constexpr FwSizeType DATA_FIELD_SIZE = static_cast<FwSizeType>(Svc::Ccsds::TmDataFieldSize);

//! Largest packet one frame carries: one Space Packet filling the whole data field
static constexpr FwSizeType MAX_PACKET_SIZE = DATA_FIELD_SIZE - Svc::Ccsds::SpacePacketHeader::SERIALIZED_SIZE;

//! Largest packet that leaves room for an idle packet in an otherwise empty frame. Packets
//! between this and MAX_PACKET_SIZE (exclusive) would leave 1 to IdlePacket::MIN_SIZE - 1
//! bytes that nothing can fill.
static constexpr FwSizeType MAX_PADDED_PACKET_SIZE = MAX_PACKET_SIZE - Svc::Ccsds::Utils::IdlePacket::MIN_SIZE;

//! Whether a packet of this many bytes (descriptor included) can go in a frame by itself: it
//! fills the data field exactly, or leaves room for an idle packet. These framers never split a
//! packet across frames, so a packet that fails this can never be sent.
constexpr bool fitsInOneFrame(FwSizeType size) {
    return (size == MAX_PACKET_SIZE) || (size <= MAX_PADDED_PACKET_SIZE);
}

}  // namespace TmFrameLayout
}  // namespace Samd21

#endif
