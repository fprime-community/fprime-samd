module Samd21 {
    module TmFramerConfig {
        @ Number of downlinks one TmFramer serves. Every per-link port array
        @ (comPacketQueueIn, bufferPacketIn, drvConnected, drvSendOut, drvReturnIn,
        @ linkPermit) has this size; the input port index is the destination link.
        constant NUM_LINKS = 1
    }
}
