// ======================================================================
// \title  SyncTmFramerTester.hpp
// \brief  hpp file for SyncTmFramer component test harness implementation class
// ======================================================================

#ifndef Samd21_SyncTmFramerTester_HPP
#define Samd21_SyncTmFramerTester_HPP

#include "Fw/Com/ComBuffer.hpp"
#include "config/FppConstantsAc.hpp"
#include "fprime-samd/Svc/SyncTmFramer/SyncTmFramer.hpp"
#include "fprime-samd/Svc/SyncTmFramer/SyncTmFramerGTestBase.hpp"

namespace Samd21 {

class SyncTmFramerTester final : public SyncTmFramerGTestBase {
  public:
    // ----------------------------------------------------------------------
    // Constants
    // ----------------------------------------------------------------------

    // Maximum size of histories storing events, telemetry, and port outputs
    static constexpr FwSizeType MAX_HISTORY_SIZE = 64;

    // Instance ID supplied to the component instance under test
    static constexpr FwEnumStoreType TEST_INSTANCE_ID = 0;

    //! Capacity of the byte stream recorded from drvSendOut
    static constexpr FwSizeType STREAM_CAPACITY = 4 * ComCfg::TmFrameFixedSize;

    //! Smallest packet that is a valid fprime packet (its descriptor)
    static constexpr FwSizeType MIN_PACKET_SIZE = sizeof(FwPacketDescriptorType);

  public:
    // ----------------------------------------------------------------------
    // Construction and destruction
    // ----------------------------------------------------------------------

    SyncTmFramerTester();
    ~SyncTmFramerTester();

  public:
    // ----------------------------------------------------------------------
    // Tests
    // ----------------------------------------------------------------------

    void testFrameLayout();
    void testPacketSizes();
    void testGroundDeframes();
    void testCounts();
    void testRejectedSizes();
    void testDriverErrorIgnored();
    void testUnconnected();
    void testDrvConnectedNoOp();

  private:
    // ----------------------------------------------------------------------
    // Handlers for typed from ports
    // ----------------------------------------------------------------------

    //! Record the bytes of each send as the driver would put them on the wire. The buffers
    //! the framer sends are only valid for the duration of the call.
    Drv::ByteStreamStatus from_drvSendOut_handler(FwIndexType portNum, Fw::Buffer& sendBuffer) override;

  private:
    // ----------------------------------------------------------------------
    // Helper functions
    // ----------------------------------------------------------------------

    void connectPorts();
    void initComponents();

    //! Clear the port history and the recorded byte stream
    void resetTest();

    //! Fill a ComBuffer with a packet of `size` bytes: `descriptor`, then random bytes
    static void fillPacket(Fw::ComBuffer& packet, FwSizeType size, FwPacketDescriptorType descriptor);

    //! Send a packet through comPacketIn
    void sendPacket(Fw::ComBuffer& packet);

    //! Assert the recorded stream at `offset` holds one TM frame carrying `packet` as its only
    //! Space Packet, with the given counts, padded by one idle packet, and a correct FECF.
    //! Decodes every field from raw bytes rather than through the framer's own types.
    void assertFrame(FwSizeType offset, const Fw::ComBuffer& packet, U8 frameCount, U16 seqCount);

    //! Read a big-endian U16 from the recorded stream
    U16 streamU16(FwSizeType offset) const;

  private:
    // ----------------------------------------------------------------------
    // Member variables
    // ----------------------------------------------------------------------

    //! The component under test
    SyncTmFramer component;

    //! Concatenation of every buffer sent on drvSendOut
    U8 m_stream[STREAM_CAPACITY];
    FwSizeType m_streamSize;

    //! Status returned from drvSendOut
    Drv::ByteStreamStatus m_sendStatus;
};

}  // namespace Samd21

#endif
