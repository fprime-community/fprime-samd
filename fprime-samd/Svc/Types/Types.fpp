module Svc {

    @ Scheduler Port with order argument meant to run actively on the MCU main context.
    @ Returns 'true' if any work was done (re-requests loop)
    port ActiveSched(
        context: U32 @< The call order
    ) -> bool

}

module Samd21 {

    @ A framer's answer to a packet offered on a PacketQueue port
    enum PacketQueueStatus : U8 {
        QUEUED @< Copied into a frame; the caller may reuse the buffer
        BUSY @< No frame buffer free; nothing was copied. Offer the same packet again later.
    }

    @ Offer one packet (leading FwPacketDescriptorType) to a framer. The bytes are copied
    @ before the call returns, so the caller always keeps the buffer.
    port PacketQueue(
        ref data: Fw.Buffer @< Packet bytes
    ) -> PacketQueueStatus

    @ Transfer a run of parameter store bytes to or from persistent storage.
    @ Completion is reported asynchronously with a Drv.ByteStreamData carrying the same buffer.
    port PrmTransfer(
        offset: U32 @< Byte offset of the transfer within the parameter store
        ref buffer: Fw.Buffer @< The bytes to write, or the space to read into
    )

}
