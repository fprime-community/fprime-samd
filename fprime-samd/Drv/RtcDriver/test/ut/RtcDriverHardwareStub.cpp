// ======================================================================
// \title  RtcDriverHardwareStub.cpp
// \author tumbar
// \brief  Stub hardware implementation for RTC peripheral (Linux/test builds)
//
// This file is compiled for Linux/test builds to enable unit testing.
// For SAMD21 target builds, RtcDriverHardware.cpp is used instead.
// ======================================================================

#include "fprime-samd/Drv/RtcDriver/RtcDriverHardware.hpp"

namespace Samd21 {
namespace RtcHardware {

//! Global RTC state instance for stub
static RtcState g_rtc_state = {
    .wakeup_interrupt = false,
    .deadline_reached = false,
    .deadline_exceeded = 0,
    .configured = false,
    .n_ticks = 0,
    .rate_hz = RtcDriver::TickRate::TICK_1_HZ,
    .clock_rate_hz = 0,
};

//! Simulated RTC counter for stub
static U32 g_rtc_counter = 0;

//! COMP0 value from the last configureRtc()
static U32 g_rtc_compare = 0;

//! Simulated pending compare match (INTFLAG.CMP0) and the counter value after it
static bool g_tick_pending = false;
static U32 g_counter_after_tick = 0;

RtcState& getRtcState() {
    return g_rtc_state;
}

void RtcHal::waitForGclk() {
    // Stub: no-op
}

void RtcHal::waitForRtcMode0() {
    // Stub: no-op
}

void RtcHal::configureGclk(RtcDriver::ClockSource clock_source) {
    // Stub: no-op for tests
}

void RtcHal::configureRtc(U32 compare) {
    // Stub: reset counter, record the compare value
    g_rtc_counter = 0;
    g_rtc_compare = compare;
}

void RtcHal::enableRtc() {
    // Stub: no-op
}

U32 RtcHal::readRtcCounter() {
    // Stub: return simulated counter. A pending tick takes effect after the first
    // read, as if the compare match landed between two reads.
    const U32 counter = g_rtc_counter;
    if (g_tick_pending) {
        g_rtc_counter = g_counter_after_tick;
    }
    return counter;
}

void RtcHal::clearRtcInterrupt() {
    g_tick_pending = false;
}

bool RtcHal::isTickPending() {
    return g_tick_pending;
}

//! Test helper: simulate an RTC interrupt through the real tick accounting
void simulateRtcInterrupt() {
    serviceTick(getRtcState());
}

//! Test helper: a compare match lands during the next timeNow()
void setTickPending(U32 counter_after_tick) {
    g_tick_pending = true;
    g_counter_after_tick = counter_after_tick;
}

//! Test helper: COMP0 from the last configureRtc()
U32 getRtcCompare() {
    return g_rtc_compare;
}

//! Test helper: reset RTC state for clean test runs
void resetRtcState() {
    g_rtc_state.wakeup_interrupt = false;
    g_rtc_state.deadline_reached = false;
    g_rtc_state.deadline_exceeded = 0;
    g_rtc_state.configured = false;
    g_rtc_state.n_ticks = 0;
    g_rtc_state.rate_hz = RtcDriver::TickRate::TICK_1_HZ;
    g_rtc_state.clock_rate_hz = 0;
    g_rtc_counter = 0;
    g_rtc_compare = 0;
    g_tick_pending = false;
    g_counter_after_tick = 0;
}

//! Test helper: set counter value for time queries
void setRtcCounter(U32 counter) {
    g_rtc_counter = counter;
}

}  // namespace RtcHardware
}  // namespace Samd21
