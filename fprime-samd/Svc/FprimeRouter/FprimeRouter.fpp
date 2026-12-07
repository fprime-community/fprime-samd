module Samd21 {
    @ Routes packets deframed by the Deframer to the rest of the system
    passive component FprimeRouter {

        # ----------------------------------------------------------------------
        # Router interface
        # ----------------------------------------------------------------------
        import Svc.Router

        @ Port for forwarding non-recognized packet types
        @ Ownership of the buffer is passed to the receiver. The receiver must return
        @ the buffer via fileBufferReturnIn when done.
        output port unknownDataOut: Svc.ComDataWithContext

        @ An error occurred while serializing a com buffer
        event SerializationError(
                status: U32 @< The status of the operation
            ) \
            severity warning high \
            id 0 \
            format "Serializing com buffer failed with status {}" \
            throttle 5 every { seconds = 60 }

        ###############################################################################
        # Standard AC Ports for Events 
        ###############################################################################
        @ Port for requesting the current time
        time get port timeCaller

        @ Port for sending textual representation of events
        text event port logTextOut

        @ Port for sending events to downlink
        event port logOut

    }
}
