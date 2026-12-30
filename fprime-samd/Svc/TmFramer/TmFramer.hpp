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
    // Constants
    // ----------------------------------------------------------------------

    //! Number of downlinks (Samd21.TmFramerConfig.NUM_LINKS)
    static constexpr FwIndexType NUM_LINKS = NUM_DRVSENDOUT_OUTPUT_PORTS;

    //! Frame buffers, shared by all links
    static constexpr FwIndexType NUM_BUFFERS = 2;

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
    // Types
    // ----------------------------------------------------------------------

    //! Frame buffer state. A buffer's state alone says what it is doing: there is no separate
    //! "active buffer" index, because a held frame breaks strict alternation between buffers.
    enum BufferState : U8 {
        IDLE,          //!< Free for a new frame
        ACTIVE,        //!< The open frame, being filled with Space Packets (at most one at a time)
        HELD,          //!< Closed, waiting for its link to be allowed to send
        TRANSMITTING,  //!< Sent to the driver, not yet returned
    };

    struct TxBuffer {
        U8 data[ComCfg::TmFrameFixedSize];  //!< Buffer storage (one full TM Transfer Frame)
        FwSizeType dataFieldSize;           //!< Bytes written into the data field so far (after TMHeader)
        BufferState state;                  //!< Current state of buffer
        U8 link;                            //!< Link the frame is for (valid unless IDLE)
    };

    //! One slot in a link's per-APID sequence count table. `apid` is INVALID_UNINITIALIZED until
    //! nextApidSequenceCount() claims this slot for a newly-seen APID.
    struct ApidSequenceSlot {
        ComCfg::Apid apid;
        U16 count;  //!< Sequence count (mod-16384)
    };

    //! State kept separately for each link, so each ground station sees gap-free counts
    struct LinkState {
        //! Per-APID sequence count table, capacity Samd21::FramerConfig::MAX_TRACKED_APIDS.
        //! Slots are claimed lazily as distinct APIDs are first seen.
        ApidSequenceSlot apidSequenceCounts[Samd21::FramerConfig::MAX_TRACKED_APIDS];
        FwIndexType numApidsTracked;  //!< Slots claimed so far in apidSequenceCounts
        U8 masterFrameCount;          //!< Master Channel Frame Count (mod-256)
        U8 virtualFrameCount;         //!< Virtual Channel Frame Count (mod-256)
        bool driverConnected;         //!< drvConnected received
    };

    // ----------------------------------------------------------------------
    // Handler implementations for typed input ports
    // ----------------------------------------------------------------------

    //! Handler implementation for comPacketQueueIn
    //!
    //! Downlink packets for link portNum. Wraps each ComBuffer in a CCSDS Space Packet and
    //! accumulates it into that link's open TM Transfer Frame.
    void comPacketQueueIn_handler(FwIndexType portNum,  //!< The port number (destination link)
                                  Fw::ComBuffer& data,  //!< Buffer containing packet data
                                  U32 context           //!< Call context value; meaning chosen by user
                                  ) override;

    //! Handler implementation for bufferPacketIn
    //!
    //! Downlink packets held in an Fw::Buffer, for packets larger than an Fw::ComBuffer, for
    //! link portNum. Copies the bytes into the open frame; the caller keeps ownership. Returns
    //! BUSY, without copying, when no frame buffer is free for it.
    PacketQueueStatus bufferPacketIn_handler(FwIndexType portNum,  //!< The port number (destination link)
                                             Fw::Buffer& data      //!< Packet bytes, leading FwPacketDescriptorType
                                             ) override;

    //! Handler implementation for drvConnected
    //!
    //! Signal from link portNum's driver that it is ready
    void drvConnected_handler(FwIndexType portNum  //!< The port number (link)
                              ) override;

    //! Handler implementation for drvReturnIn
    //!
    //! Receive a frame buffer back from link portNum's driver
    void drvReturnIn_handler(FwIndexType portNum,  //!< The port number (link)
                             Fw::Buffer& fwBuffer,
                             const Drv::ByteStreamStatus& status) override;

    //! Handler implementation for schedIn
    //!
    //! Sends held frames whose link may now send, then the open frame if its link may send
    void schedIn_handler(FwIndexType portNum,  //!< The port number
                         U32 context           //!< The call order
                         ) override;

    // ----------------------------------------------------------------------
    // Helpers. All run inside a Samd21::CriticalSection held by the caller.
    // ----------------------------------------------------------------------

    //! Add one packet for `link`, closing the open frame first if it belongs to another link
    //! or the packet does not fit. The caller has checked `size` is at least a
    //! FwPacketDescriptorType. Returns BUSY, without copying, when no frame buffer is free for
    //! it: all in flight or held, or `link` may not send and already uses a buffer. The caller
    //! decides whether that is a drop.
    PacketQueueStatus queuePacket(FwIndexType link, const U8* data, FwSizeType size);

    //! True when `link`'s driver has connected and its linkPermit (if connected) allows it
    bool maySend(FwIndexType link);

    //! Close the open frame in buffer `idx` (idle fill, frame counts, CRC). It is sent at once
    //! if its link may send, and held otherwise.
    void closeBuffer(FwIndexType idx);

    //! Send the held frame in buffer `idx` to its link's driver
    void sendBuffer(FwIndexType idx);

    //! Send every held frame whose link may now send. Runs before any newer frame of that link
    //! can go out, so each link's frames leave in the order they were closed.
    void releaseHeld();

    //! Index of a buffer in `state` and, if `link` >= 0, for that link; -1 if there is none
    FwIndexType findBuffer(BufferState state, FwIndexType link = -1) const;

    //! Append one CCSDS Space Packet (header + packet bytes) for `link` at `dest`.
    //! Returns the number of bytes written.
    FwSizeType appendSpacePacket(FwIndexType link, U8* dest, FwSizeType destCapacity, const U8* data, FwSizeType size);

    //! Peek the leading FwPacketDescriptorType already embedded in a packet (written by
    //! Fw::ComPacket::serializeBase() -- see Fw::TlmPacket/Fw::LogPacket) and map it to the
    //! CCSDS APID this framer should assign. The bytes are only read, never modified.
    ComCfg::Apid apidForPacket(const U8* data, FwSizeType size) const;

    //! Look up (and advance) `link`'s sequence count for an APID, claiming a fresh slot in that
    //! link's table on first sight of the APID. An APID beyond
    //! Samd21::FramerConfig::MAX_TRACKED_APIDS is counted in ApidOverflowCount and sent with
    //! sequence count 0.
    U16 nextApidSequenceCount(FwIndexType link, ComCfg::Apid apid);

    //! Pad the remainder of a not-yet-full TM frame data field with a CCSDS idle Space Packet,
    //! write `link`'s frame counts, then compute and write the TMTrailer FECF
    //! (CRC-16/CCITT-FALSE). `dataFieldUsed` is the number of data-field bytes already written
    //! (after the TMHeader).
    void closeFrame(FwIndexType link, U8* frameData, FwSizeType dataFieldUsed);

    // ----------------------------------------------------------------------
    // Member variables
    // ----------------------------------------------------------------------

    TxBuffer m_buffers[NUM_BUFFERS];  //!< Frame buffers, shared by all links
    LinkState m_links[NUM_LINKS];     //!< Per-link counters and connection state
    U32 m_droppedPackets;             //!< Telemetry: dropped comPacketQueueIn packets, all links
    U8 m_apidOverflowCount;           //!< Telemetry: untracked-APID occurrences, all links
};

}  // namespace Samd21

#endif
