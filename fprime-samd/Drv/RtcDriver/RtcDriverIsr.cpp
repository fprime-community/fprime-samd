#include "fprime-samd/Drv/RtcDriver/RtcDriverHardware.hpp"

//! RTC interrupt handler
extern "C" __attribute__((used)) void RTC_Handler(void) {
    Samd21::RtcHardware::serviceTick(Samd21::RtcHardware::getRtcState());
    Samd21::RtcHardware::RtcHal::clearRtcInterrupt();
}
