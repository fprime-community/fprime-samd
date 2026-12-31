// ======================================================================
// \title  SystemInfo.cpp
// \author tumbar
// \brief  cpp file for SystemInfo component implementation class
// ======================================================================

#include "fprime-samd/Drv/SystemInfo/SystemInfo.hpp"
#include "fprime-samd/Drv/SystemInfo/SystemInfoHardware.hpp"
#include "fprime-samd/Drv/SystemInfo/SystemInfoVersion.hpp"
#include "fprime-samd/Drv/Types/ResetReasonEnumAc.hpp"

namespace Samd21 {

// ----------------------------------------------------------------------
// Component construction and destruction
// ----------------------------------------------------------------------

SystemInfo::SystemInfo(const char* const compName) : SystemInfoComponentBase(compName) {}

SystemInfo::~SystemInfo() {}

// ----------------------------------------------------------------------
// Public interface
// ----------------------------------------------------------------------

void SystemInfo::emit() {
    const ResetReason resetReason = SystemInfoHardware::SystemInfoHal::getResetReason();
    const SystemInfoHardware::SerialNumber serial = SystemInfoHardware::SystemInfoHal::getSerialNumber();

    this->log_ACTIVITY_HI_SystemInfo(resetReason, SystemInfoVersion::PROJECT_COMMIT, SystemInfoVersion::FPRIME_COMMIT,
                                     SystemInfoVersion::SAMD_COMMIT, serial.words[0], serial.words[1], serial.words[2],
                                     serial.words[3]);

    this->tlmWrite_ResetCause(resetReason);
    this->tlmWrite_ProjectCommit(SystemInfoVersion::PROJECT_COMMIT);
    this->tlmWrite_FprimeCommit(SystemInfoVersion::FPRIME_COMMIT);
    this->tlmWrite_SamdCommit(SystemInfoVersion::SAMD_COMMIT);
}

// ----------------------------------------------------------------------
// Handler implementations for commands
// ----------------------------------------------------------------------

void SystemInfo::RESET_cmdHandler(FwOpcodeType opCode, U32 cmdSeq) {
    // Respond before resetting: the reset does not return, so this is the only chance
    // for the dispatcher to see the command complete
    this->cmdResponse_out(opCode, cmdSeq, Fw::CmdResponse::OK);
    SystemInfoHardware::SystemInfoHal::reset();
}

void SystemInfo::REPORT_cmdHandler(FwOpcodeType opCode, U32 cmdSeq) {
    this->emit();
    this->cmdResponse_out(opCode, cmdSeq, Fw::CmdResponse::OK);
}

}  // namespace Samd21
