module Samd21 {
    @ A component for reporting system information about the SAMD21 MCU
    passive component SystemInfo {

        @ Reset the MCU
        sync command RESET opcode 0

        @ Report the system information event and telemetry, as at startup
        sync command REPORT opcode 1

        @ System information is reported one field per channel. A single struct-valued
        @ channel would serialize to 28 bytes and not fit FW_TLM_BUFFER_MAX_SIZE; each
        @ channel below fits an 8 byte buffer.

        @ Cause of the most recent reset
        telemetry ResetCause: Samd21.ResetReason id 0

        @ Leading 64 bits of the project HEAD commit this image was built from
        telemetry ProjectCommit: U64 id 1 format "{x}"

        @ Leading 64 bits of the fprime HEAD commit this image was built from
        telemetry FprimeCommit: U64 id 2 format "{x}"

        @ Leading 64 bits of the fprime-samd HEAD commit this image was built from
        telemetry SamdCommit: U64 id 3 format "{x}"

        @ System information gathered at startup
        event SystemInfo(
            resetReason: Samd21.ResetReason
            projectCommit: U64
            fprimeCommit: U64
            samdCommit: U64
            serialWord0: U32 @< Serial number word 0 (0x0080A00C)
            serialWord1: U32 @< Serial number word 1 (0x0080A040)
            serialWord2: U32 @< Serial number word 2 (0x0080A044)
            serialWord3: U32 @< Serial number word 3 (0x0080A048)
        ) \
            severity activity high \
            id 0 \
            format "SAMD MCU started up after {} reset, built from project={x} fprime={x} samd={x}, serial={x}-{x}-{x}-{x}"

        @ Port for requesting the current time
        time get port timeCaller

        @ Enables command handling
        import Fw.Command

        @ Enables event handling
        import Fw.Event

        @ Enables telemetry channels handling
        import Fw.Channel

    }
}
