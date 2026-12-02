module Samd21 {
    @ A framer that sends each packet synchronously as one CCSDS TM Transfer Frame, built and
    @ sent piece by piece so it needs no frame buffer. Same ports as Samd21.SyncFramer; meant
    @ for Samd21.FatalHandler on a link whose ground expects Samd21.TmFramer's frames.
    passive component SyncTmFramer {

        @ Packet to frame and send (leading FwPacketDescriptorType, used as the APID)
        sync input port comPacketIn: Fw.Com

        @ Signal from the driver that it is ready; ignored
        sync input port drvConnected: Drv.ByteStreamReady

        @ Frame bytes, in several pieces per frame. Connect to a send that is finished with
        @ the buffer when it returns, such as Samd21.UsartDriver.sendSync.
        output port drvSendOut: Drv.ByteStreamSend

    }
}
