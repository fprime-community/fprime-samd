// ======================================================================
// \title  TmFramer.hpp
// \brief  hpp file for CCSDS TM Transfer Frame downlink framer implementation class
// ======================================================================

#ifndef Samd21_TmFramer_HPP
#define Samd21_TmFramer_HPP

#include "Fw/Com/ComBuffer.hpp"
#include "Svc/Ccsds/Types/FppConstantsAc.hpp"
#include "Svc/Ccsds/Types/SpacePacketHeaderSerializableAc.hpp"
#include "Svc/Ccsds/Types/TMHeaderSerializableAc.hpp"
#include "Svc/Ccsds/Types/TMTrailerSerializableAc.hpp"
#include "config/ApidEnumAc.hpp"
#include "config/FppConstantsAc.hpp"
#include "fprime-samd/Svc/TmFrameLayout/TmFrameLayout.hpp"
#include "fprime-samd/Svc/TmFramer/TmFramerComponentAc.hpp"
#include "samd-config/FramerConfig.hpp"

namespace Samd21 {

class TmFramer final : public TmFramerComponentBase {
    friend class TmFramerTester;

  public:
    // ----------------------------------------------------------------------
    // Component construction and destruction
    // ----------------------------------------------------------------------

    //! Construct TmFramer object
    TmFramer(const char* const compName  //!< The component name
    );

    //! Destroy TmFramer object
    ~TmFramer();

  private:
    // ----------------------------------------------------------------------
    // Handler implementations for typed input ports
    // ----------------------------------------------------------------------

    //! Handler implementation for comPacketQueueIn
    //!
    //! Input port that handles downlink packets. Wraps each ComBuffer in a CCSDS Space
    //! Packet and accumulates it into the active TM Transfer Frame buffer.
    void comPacketQueueIn_handler(FwIndexType portNum,  //!< The port number
                                  Fw::ComBuffer& data,  //!< Buffer containing packet data
                                  U32 context           //!< Call context value; meaning chosen by user
                                  ) override;

    //! Handler implementation for bufferPacketIn
    //!
    //! Input port that handles downlink packets held in an Fw::Buffer, for packets larger than
    //! an Fw::ComBuffer. Copies the bytes into the active frame; the caller keeps ownership.
    //! Returns BUSY, without copying, when both frame buffers are in flight.
    PacketQueueStatus bufferPacketIn_handler(FwIndexType portNum,  //!< The port number
                                             Fw::Buffer& data      //!< Packet bytes, leading FwPacketDescriptorType
                                             ) override;

    //! Handler implementation for drvConnected
    //!
    //! Signal from the driver that it is ready
    void drvConnected_handler(FwIndexType portNum  //!< The port number
                              ) override;

    //! Handler implementation for drvReturnIn
    //!
    //! Receive buffer back from driver
    void drvReturnIn_handler(FwIndexType portNum,  //!< The port number
                             Fw::Buffer& fwBuffer,
                             const Drv::ByteStreamStatus& status) override;

    //! Handler implementation for schedIn
    //!
    //! Input port that flushes the active Tx buffer to the driver
    void schedIn_handler(FwIndexType portNum,  //!< The port number
                         U32 context           //!< The call order
                         ) override;

    //! Flush the active buffer (closing out the TM frame: idle-pad, CRC, send) to the driver
    void flushActiveBuffer();

    //! Add one packet to the active frame, flushing first if it doesn't fit. Shared by
    //! comPacketQueueIn and bufferPacketIn, which hold a Samd21::CriticalSection around it and
    //! have checked `size` is at least a FwPacketDescriptorType. Returns BUSY, without copying,
    //! when no frame buffer is free (both in flight, or the active one full before
    //! drvConnected); the caller decides whether that is a drop.
    PacketQueueStatus queuePacket(const U8* data, FwSizeType size);

    //! Append one CCSDS Space Packet (header + packet bytes) to the active buffer.
    //! Returns the number of bytes written.
    FwSizeType appendSpacePacket(U8* dest, FwSizeType destCapacity, const U8* data, FwSizeType size);

    //! Peek the leading FwPacketDescriptorType already embedded in a packet (written by
    //! Fw::ComPacket::serializeBase() -- see Fw::TlmPacket/Fw::LogPacket) and map it to the
    //! CCSDS APID this framer should assign. The bytes are only read, never modified.
    ComCfg::Apid apidForPacket(const U8* data, FwSizeType size) const;

    //! Look up (and advance) the sequence count for a given APID, claiming a fresh slot in
    //! m_apidSequenceCounts on first sight of that APID. Capacity is
    //! Samd21::FramerConfig::MAX_TRACKED_APIDS; asserts if a new, distinct APID would exceed
    //! it (see that constant's comment for what to do when adding a downlink packet source).
    U16 nextApidSequenceCount(ComCfg::Apid apid);

    //! Pad the remainder of a not-yet-full TM frame data field with a CCSDS idle Space Packet,
    //! then compute and write the TMTrailer FECF (CRC-16/CCITT-FALSE). `dataFieldUsed` is the
    //! number of data-field bytes already written (after the TMHeader).
    void closeFrame(U8* frameData, FwSizeType dataFieldUsed);

    //! Double-buffer state
    enum BufferState : U8 {
        IDLE,         //!< Buffer is idle and available for accumulation
        ACTIVE,       //!< Buffer is being filled with Space Packets
        TRANSMITTING  //!< Buffer has been sent to driver
    };

    struct TxBuffer {
        U8 data[ComCfg::TmFrameFixedSize];  //!< Buffer storage (one full TM Transfer Frame)
        FwSizeType dataFieldSize;           //!< Bytes written into the data field so far (after TMHeader)
        BufferState state;                  //!< Current state of buffer
    };

    //! One slot in the per-APID sequence count table. `apid` is INVALID_UNINITIALIZED until
    //! nextApidSequenceCount() claims this slot for a newly-seen APID.
    struct ApidSequenceSlot {
        ComCfg::Apid apid;
        U16 count;  //!< Sequence count (mod-16384)
    };

    bool m_driverConnected;
    TxBuffer m_buffers[2];          //!< Double buffer
    FwIndexType m_activeBufferIdx;  //!< Index of currently active buffer
    U32 m_droppedPackets;           //!< Telemetry tracking number of dropped packets
    U8 m_apidOverflowCount;         //!< Telemetry tracking number of untracked-APID occurrences

    //! Per-APID sequence count table, capacity Samd21::FramerConfig::MAX_TRACKED_APIDS. Slots
    //! are claimed lazily as distinct APIDs are first seen by nextApidSequenceCount().
    ApidSequenceSlot m_apidSequenceCounts[Samd21::FramerConfig::MAX_TRACKED_APIDS];
    FwIndexType m_numApidsTracked;  //!< Number of slots claimed so far in m_apidSequenceCounts

    U8 m_masterFrameCount;   //!< Master Channel Frame Count (mod-256)
    U8 m_virtualFrameCount;  //!< Virtual Channel Frame Count (mod-256)
};

}  // namespace Samd21

#endif
