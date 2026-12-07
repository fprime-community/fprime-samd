// ======================================================================
// \title  SyncTmFramer.hpp
// \brief  hpp file for SyncTmFramer component implementation class
// ======================================================================

#ifndef Samd21_SyncTmFramer_HPP
#define Samd21_SyncTmFramer_HPP

#include "Fw/Com/ComBuffer.hpp"
#include "Svc/Ccsds/Utils/CRC16.hpp"
#include "fprime-samd/Svc/SyncTmFramer/SyncTmFramerComponentAc.hpp"
#include "fprime-samd/Svc/TmFrameLayout/TmFrameLayout.hpp"

namespace Samd21 {

class SyncTmFramer final : public SyncTmFramerComponentBase {
  public:
    //! Stack scratch for the headers and the idle fill: the TM header and Space Packet header
    //! are sent together from it, and the idle fill is sent in pieces of this size
    static constexpr FwSizeType SCRATCH_SIZE =
        Svc::Ccsds::TMHeader::SERIALIZED_SIZE + Svc::Ccsds::SpacePacketHeader::SERIALIZED_SIZE;

    // ----------------------------------------------------------------------
    // Component construction and destruction
    // ----------------------------------------------------------------------

    //! Construct SyncTmFramer object
    SyncTmFramer(const char* const compName  //!< The component name
    );

    //! Destroy SyncTmFramer object
    ~SyncTmFramer();

    //! Whether a packet of this size can be framed: it holds at least a descriptor and
    //! TmFrameLayout::fitsInOneFrame() accepts it
    static bool canFrame(FwSizeType size);

  private:
    // ----------------------------------------------------------------------
    // Handler implementations for typed input ports
    // ----------------------------------------------------------------------

    //! Handler implementation for comPacketIn
    //!
    //! Send the packet as one TM Transfer Frame before returning
    void comPacketIn_handler(FwIndexType portNum,  //!< The port number
                             Fw::ComBuffer& data,  //!< Buffer containing packet data
                             U32 context           //!< Call context value; meaning chosen by user
                             ) override;

    //! Handler implementation for drvConnected
    //!
    //! Ignored: frames are sent without waiting for the driver
    void drvConnected_handler(FwIndexType portNum  //!< The port number
                              ) override;

    // ----------------------------------------------------------------------
    // Helpers
    // ----------------------------------------------------------------------

    //! Add `size` bytes to the frame CRC and send them on drvSendOut
    void sendPiece(Svc::Ccsds::Utils::CRC16& crc, U8* data, FwSizeType size);

    //! Master and virtual channel frame counts (one virtual channel, so they move together)
    U8 m_frameCount;

    //! Space Packet sequence count, shared by every APID this instance sends (14 bits)
    U16 m_seqCount;
};

}  // namespace Samd21

#endif
