module Samd21 {
    @ CCSDS TM Transfer Frame downlink framer with static memory (no heap, DMA double-buffered)
    @
    @ Serves Samd21.TmFramerConfig.NUM_LINKS downlinks. The input port index a packet arrives
    @ on is its destination link, and every frame carries packets for one link only.
    @
    @ Uses schedIn (not activeIn) intentionally: this component only needs periodic flush
    @ cadence for its double-buffer, not ISR-signal-queue draining. The DMA-adjacent
    @ latency-critical work is already owned by the byte-stream driver's own activeIn
    @ connection (see Samd21.UsartDriver); TmFramer just hands completed frames to it.
    passive component TmFramer {

        @ Input port that flushes the active Tx buffer to the driver
        sync input port schedIn: Svc.Sched

        @ Downlink packets; the port index is the destination link
        sync input port comPacketQueueIn: [Samd21.TmFramerConfig.NUM_LINKS] Fw.Com

        @ Input port that handles downlink packets too large for an Fw.Com buffer, e.g. file
        @ downlink; the port index is the destination link. A packet must be either exactly one
        @ TM frame data field minus a Space Packet header, or at least an idle packet (7 B)
        @ smaller than that: a size in between leaves a remainder nothing can fill, and asserts
        @ (TmFrameLayout::fitsInOneFrame). The bytes are copied into the frame before the call
        @ returns, so the caller keeps ownership of the buffer. Unlike comPacketQueueIn, a
        @ packet that finds no frame buffer free is not dropped: BUSY is returned and the
        @ caller offers it again later.
        sync input port bufferPacketIn: [Samd21.TmFramerConfig.NUM_LINKS] PacketQueue

        @ Signal from a link's driver that it is ready
        sync input port drvConnected: [Samd21.TmFramerConfig.NUM_LINKS] Drv.ByteStreamReady

        @ Send a frame to a link's driver
        output port drvSendOut: [Samd21.TmFramerConfig.NUM_LINKS] Fw.BufferSend

        @ Receive a frame buffer back from a link's driver
        sync input port drvReturnIn: [Samd21.TmFramerConfig.NUM_LINKS] Drv.ByteStreamData

        @ Asks whether a link may send now. A frame for a link that answers false is held, not
        @ sent, until it answers true. A held link uses at most one frame buffer, so it can
        @ never block another link. Called with interrupts masked. Optional: an unconnected
        @ index is always permitted.
        output port linkPermit: [Samd21.TmFramerConfig.NUM_LINKS] LinkPermit

        import Fw.Channel
        time get port timeGetOut

        @ Number of comPacketQueueIn packets dropped: no frame buffer free (in flight, held for
        @ an unpermitted link, or the active frame full before drvConnected), or shorter than
        @ FwPacketDescriptorType. Counts every link. bufferPacketIn packets are refused with
        @ BUSY instead, and not counted.
        telemetry DroppedPackets: U32 update on change

        @ Number of times a distinct APID could not be tracked because
        @ Samd21::FramerConfig::MAX_TRACKED_APIDS was already exceeded on its link. Packets from
        @ an untracked APID still downlink normally, just without per-APID sequence count
        @ continuity.
        telemetry ApidOverflowCount: U8 update on change

    }
}
