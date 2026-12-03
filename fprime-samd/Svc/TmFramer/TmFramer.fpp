module Samd21 {
    @ CCSDS TM Transfer Frame downlink framer with static memory (no heap, DMA double-buffered)
    @
    @ Uses schedIn (not activeIn) intentionally: this component only needs periodic flush
    @ cadence for its double-buffer, not ISR-signal-queue draining. The DMA-adjacent
    @ latency-critical work is already owned by the byte-stream driver's own activeIn
    @ connection (see Samd21.UsartDriver); TmFramer just hands completed frames to it.
    passive component TmFramer {

        @ Input port that flushes the active Tx buffer to the driver
        sync input port schedIn: Svc.Sched

        @ Input port that handles downlink packets
        sync input port comPacketQueueIn: Fw.Com

        @ Input port that handles downlink packets too large for an Fw.Com buffer, e.g. file
        @ downlink. A packet must be either exactly one TM frame data field minus a Space Packet
        @ header, or at least an idle packet (7 B) smaller than that: a size in between leaves
        @ a remainder nothing can fill, and asserts (TmFrameLayout::fitsInOneFrame). The bytes
        @ are copied into the frame before the call returns, so the caller keeps ownership of
        @ the buffer. Unlike comPacketQueueIn, a packet that finds both frame buffers in flight
        @ is not dropped: BUSY is returned and the caller offers it again later.
        sync input port bufferPacketIn: PacketQueue

        @ Signal from the driver that it is ready
        sync input port drvConnected: Drv.ByteStreamReady

        @ Send a framed packet to the driver
        output port drvSendOut: Fw.BufferSend

        @ Receive buffer back from driver
        sync input port drvReturnIn: Drv.ByteStreamData

        import Fw.Channel
        time get port timeGetOut

        @ Number of comPacketQueueIn packets dropped: no frame buffer free (both in flight, or
        @ the active frame full before drvConnected), or shorter than FwPacketDescriptorType.
        @ bufferPacketIn packets are refused with BUSY instead, and not counted.
        telemetry DroppedPackets: U32 update on change

        @ Number of times a distinct APID could not be tracked because
        @ Samd21::FramerConfig::MAX_TRACKED_APIDS was already exceeded. Packets from an untracked
        @ APID still downlink normally, just without per-APID sequence count continuity.
        telemetry ApidOverflowCount: U8 update on change

    }
}
