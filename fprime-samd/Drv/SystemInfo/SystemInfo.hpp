// ======================================================================
// \title  SystemInfo.hpp
// \author tumbar
// \brief  hpp file for SystemInfo component implementation class
// ======================================================================

#ifndef Samd21_SystemInfo_HPP
#define Samd21_SystemInfo_HPP

#include "fprime-samd/Drv/SystemInfo/SystemInfoComponentAc.hpp"

namespace Samd21 {

class SystemInfo final : public SystemInfoComponentBase {
  public:
    // ----------------------------------------------------------------------
    // Component construction and destruction
    // ----------------------------------------------------------------------

    //! Construct SystemInfo object
    SystemInfo(const char* const compName  //!< The component name
    );

    //! Destroy SystemInfo object
    ~SystemInfo();

    //! Emit the system information event
    void emit();

  private:
    // ----------------------------------------------------------------------
    // Handler implementations for commands
    // ----------------------------------------------------------------------

    //! Handler implementation for command RESET
    //!
    //! Reset the MCU
    void RESET_cmdHandler(FwOpcodeType opCode,  //!< The opcode
                          U32 cmdSeq            //!< The command sequence number
                          ) override;

    //! Handler implementation for command REPORT
    //!
    //! Report the system information event and telemetry, as at startup
    void REPORT_cmdHandler(FwOpcodeType opCode,  //!< The opcode
                           U32 cmdSeq            //!< The command sequence number
                           ) override;
};

}  // namespace Samd21

#endif
