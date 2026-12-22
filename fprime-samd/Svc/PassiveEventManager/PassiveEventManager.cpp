// ======================================================================
// \title  PassiveEventManager.cpp
// \author tumbar
// \brief  cpp file for PassiveEventManager component implementation class
// ======================================================================

#include "fprime-samd/Svc/PassiveEventManager/PassiveEventManager.hpp"
#include "Fw/Com/ComBuffer.hpp"
#include "Fw/Com/ComPacket.hpp"
#include "Fw/Types/Serializable.hpp"

namespace Samd21 {

// ----------------------------------------------------------------------
// Component construction and destruction
// ----------------------------------------------------------------------

PassiveEventManager ::PassiveEventManager(const char* const compName) : PassiveEventManagerComponentBase(compName) {}

PassiveEventManager ::~PassiveEventManager() {}

// ----------------------------------------------------------------------
// Handler implementations for typed input ports
// ----------------------------------------------------------------------

void PassiveEventManager ::LogRecv_handler(FwIndexType portNum,
                                           FwEventIdType id,
                                           Fw::Time& timeTag,
                                           const Fw::LogSeverity& severity,
                                           Fw::LogBuffer& args) {
    // Serialize straight into the ComBuffer in the Fw::LogPacket wire layout (descriptor, id,
    // time tag, argument bytes without a length) rather than building an Fw::LogPacket, which
    // holds its own copy of the LogBuffer and would put a second LogBuffer on the stack.
    Fw::ComBuffer buf;

    // A maximum-size LogBuffer plus the packet header can exceed the com buffer capacity.
    // Drop the packet rather than asserting; a FATAL is still announced below.
    Fw::SerializeStatus stat =
        buf.serializeFrom(static_cast<FwPacketDescriptorType>(Fw::ComPacketType::FW_PACKET_LOG));
    if (Fw::FW_SERIALIZE_OK == stat) {
        stat = buf.serializeFrom(id);
    }
    if (Fw::FW_SERIALIZE_OK == stat) {
        stat = buf.serializeFrom(timeTag);
    }
    if (Fw::FW_SERIALIZE_OK == stat) {
        stat = buf.serializeFrom(args.getBuffAddr(), args.getSize(), Fw::Serialization::OMIT_LENGTH);
    }
    if ((Fw::FW_SERIALIZE_OK == stat) && this->isConnected_PktSend_OutputPort(0)) {
        this->PktSend_out(0, buf, 0);
    }

    // if connected, announce the FATAL
    if (Fw::LogSeverity::FATAL == severity.e) {
        if (this->isConnected_FatalAnnounce_OutputPort(0)) {
            this->FatalAnnounce_out(0, id);
        }
    }
}

}  // namespace Samd21
