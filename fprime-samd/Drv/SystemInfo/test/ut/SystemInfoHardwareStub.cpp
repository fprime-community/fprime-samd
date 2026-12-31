// ======================================================================
// \title  SystemInfoHardwareStub.cpp
// \author tumbar
// \brief  Stub hardware implementation for SAMD21 health queries (Linux/test builds)
// ======================================================================

#include "fprime-samd/Drv/SystemInfo/SystemInfoHardware.hpp"

namespace Samd21 {
namespace SystemInfoHardware {

//! Reset reason reported until a test injects another one. POWER_ON mirrors the hardware
//! RCAUSE reset value of 0x01 (RCAUSE.POR set), see datasheet 17.8.14.
static constexpr ResetReason::T DEFAULT_RESET_REASON = ResetReason::POWER_ON;

//! Serial number reported until a test injects another one. Each word is distinct so a
//! word-order mistake is visible.
static constexpr SerialNumber DEFAULT_SERIAL_NUMBER = {{0x00000000, 0x11111111, 0x22222222, 0x33333333}};

//! Global health state instance for stub
static SystemInfoState g_health_state = {
    .get_reset_reason_count = 0,
    .reset_reason = DEFAULT_RESET_REASON,
    .reset_count = 0,
    .get_serial_number_count = 0,
    .serial_number = DEFAULT_SERIAL_NUMBER,
};

SystemInfoState& getSystemInfoState() {
    return g_health_state;
}

ResetReason SystemInfoHal::getResetReason() {
    g_health_state.get_reset_reason_count++;
    return g_health_state.reset_reason;
}

SerialNumber SystemInfoHal::getSerialNumber() {
    g_health_state.get_serial_number_count++;
    return g_health_state.serial_number;
}

void SystemInfoHal::reset() {
    // There is no MCU to reset; record the request and return to the caller
    g_health_state.reset_count++;
}

//! Test helper: reset stub state for clean test runs
void resetSystemInfoState() {
    g_health_state.get_reset_reason_count = 0;
    g_health_state.reset_reason = DEFAULT_RESET_REASON;
    g_health_state.reset_count = 0;
    g_health_state.get_serial_number_count = 0;
    g_health_state.serial_number = DEFAULT_SERIAL_NUMBER;
}

//! Test helper: set the reason reported by the next getResetReason()
void setResetReason(ResetReason reason) {
    g_health_state.reset_reason = reason;
}

//! Test helper: set the serial number reported by the next getSerialNumber()
void setSerialNumber(const SerialNumber& serial) {
    g_health_state.serial_number = serial;
}

}  // namespace SystemInfoHardware
}  // namespace Samd21
