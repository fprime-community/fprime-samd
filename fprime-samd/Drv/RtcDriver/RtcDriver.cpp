// ======================================================================
// \title  RtcDriver.cpp
// \author tumbar
// \brief  cpp file for RtcDriver component implementation class
// ======================================================================

#include "fprime-samd/Drv/RtcDriver/RtcDriver.hpp"
#include "Fw/Types/Assert.hpp"
#include "Os/RawTime.hpp"
#include "config/FwAssertArgTypeAliasAc.h"
#include "fprime-samd/Drv/RtcDriver/RawTime.hpp"
#include "fprime-samd/Drv/RtcDriver/RtcDriverHardware.hpp"
#include "fprime-samd/Drv/Types/CriticalSection.hpp"
#include "samd-config/RtcDriverConfig.hpp"

namespace Os {
namespace Samd21 {

//! Microseconds in one second
static constexpr U32 USEC_PER_SEC = 1000000;

Os::Samd21::Samd21RawTimeHandle timeNow() {
    Os::Samd21::Samd21RawTimeHandle time;

    ::Samd21::RtcHardware::RtcState& state = ::Samd21::RtcHardware::getRtcState();

    if (state.configured) {
        // The tick count (advanced by the ISR) and the hardware counter (cleared on the
        // same compare match) must come from the same tick. Hold off the ISR across both
        // reads; a match that lands meanwhile leaves INTFLAG.CMP0 pending, so count it
        // here and re-read the counter, which has already been cleared for the new tick.
        const U32 counts_per_tick = state.clock_rate_hz / static_cast<U32>(state.rate_hz);
        U32 n_ticks;
        U32 subtick_counter;
        {
            ::Samd21::CriticalSection cs;
            n_ticks = state.n_ticks;
            subtick_counter = ::Samd21::RtcHardware::RtcHal::readRtcCounter();
            if (::Samd21::RtcHardware::RtcHal::isTickPending()) {
                n_ticks++;
                subtick_counter = ::Samd21::RtcHardware::RtcHal::readRtcCounter();
                // COUNT is read through a synchronizer a few RTC cycles behind the counter,
                // so just after the match it can still show the pre-clear value. The new
                // tick is only microseconds old, so a reading in the upper half is stale.
                if (subtick_counter >= (counts_per_tick / 2)) {
                    subtick_counter = 0;
                }
            }
        }

        U32 seconds_offset = n_ticks / static_cast<U32>(state.rate_hz);
        U32 subsecond_ticks = n_ticks % static_cast<U32>(state.rate_hz);

        // Use 64-bit arithmetic to avoid overflow, then cast result back to U32
        // Maximum intermediate value: 32768 * 1000000 = 32,768,000,000 (fits in U64)
        U32 usecond_offset =
            static_cast<U32>((static_cast<U64>(subsecond_ticks) * USEC_PER_SEC) / static_cast<U32>(state.rate_hz));
        U32 useconds_counter =
            static_cast<U32>((static_cast<U64>(subtick_counter) * USEC_PER_SEC) / state.clock_rate_hz);

        // Compute the final time
        U32 useconds = usecond_offset + useconds_counter;
        U32 seconds = seconds_offset + (useconds / USEC_PER_SEC);
        useconds %= USEC_PER_SEC;

        time.m_seconds = seconds;
        time.m_micros = useconds;
    } else {
        // RTC is not configured, we have no way of determining the processor time
        time.m_seconds = 0;
        time.m_micros = 0;
    }

    return time;
}

Fw::TimeInterval timeInterval(const Samd21RawTimeHandle& a, const Samd21RawTimeHandle& b) {
    const bool a_is_newer = (a.m_seconds > b.m_seconds) || ((a.m_seconds == b.m_seconds) && (a.m_micros > b.m_micros));
    const Samd21RawTimeHandle& newer = a_is_newer ? a : b;
    const Samd21RawTimeHandle& older = a_is_newer ? b : a;

    if (newer.m_micros < older.m_micros) {
        return Fw::TimeInterval(newer.m_seconds - older.m_seconds - 1, USEC_PER_SEC + newer.m_micros - older.m_micros);
    }
    return Fw::TimeInterval(newer.m_seconds - older.m_seconds, newer.m_micros - older.m_micros);
}

}  // namespace Samd21
}  // namespace Os

namespace Samd21 {

// ----------------------------------------------------------------------
// Component construction and destruction
// ----------------------------------------------------------------------

RtcDriver ::RtcDriver(const char* const compName) : RtcDriverComponentBase(compName) {}

void RtcDriver ::configure(ClockSource clk_source, TickRate rate) {
    RtcHardware::RtcState& state = RtcHardware::getRtcState();
    FW_ASSERT(!state.configured);

    // Validate the rate is one of our predefined rates
    switch (rate) {
        case TickRate::TICK_1_HZ:
        case TickRate::TICK_2_HZ:
        case TickRate::TICK_4_HZ:
        case TickRate::TICK_8_HZ:
        case TickRate::TICK_16_HZ:
        case TickRate::TICK_32_HZ:
        case TickRate::TICK_64_HZ:
        case TickRate::TICK_128_HZ:
            break;
        default:
            FW_ASSERT(0, static_cast<FwAssertArgType>(rate));
            break;
    }

    // Select the clock source
    switch (clk_source) {
        case RtcDriver::ClockSource::InternalOscillator:
            state.clock_rate_hz = RtcDriver::INTERNAL_CLOCK_FREQ_HZ;
            break;
        case RtcDriver::ClockSource::ExternalOscillator:
            state.clock_rate_hz = ::Samd21::RtcDriverConfig::EXTERNAL_CLOCK_FREQ_HZ;
            break;
        case RtcDriver::ClockSource::UltraLowPowerOscillator:
            state.clock_rate_hz = RtcDriver::INTERNAL_CLOCK_FREQ_HZ;
            break;
        default:
            FW_ASSERT(0, static_cast<FwAssertArgType>(clk_source));
            break;
    }

    // Configure GCLK and get the clock rate
    RtcHardware::RtcHal::configureGclk(clk_source);

    // Configure RTC peripheral. The clock must divide into at least two counts per tick.
    const U32 counts_per_tick = state.clock_rate_hz / static_cast<U32>(rate);
    FW_ASSERT(counts_per_tick > 1, static_cast<FwAssertArgType>(state.clock_rate_hz),
              static_cast<FwAssertArgType>(rate));
    // With clear-on-match the counter runs 0..COMP0, so a tick is COMP0 + 1 counts
    RtcHardware::RtcHal::configureRtc(counts_per_tick - 1);

    // Initialize state
    state.n_ticks = 0;
    state.rate_hz = rate;
    state.configured = true;
}

void RtcDriver ::enable() {
    RtcHardware::RtcState& state = RtcHardware::getRtcState();
    FW_ASSERT(state.configured);

    // Enable the RTC peripheral
    RtcHardware::RtcHal::enableRtc();
}

bool RtcDriver ::activeIn_handler(FwIndexType portNum, U32 context) {
    // Acknowledge the ISR on every cycle
    RtcHardware::RtcState& state = RtcHardware::getRtcState();
    state.deadline_reached = true;

    if (state.wakeup_interrupt) {
        // Acknowledge the interrupt
        state.wakeup_interrupt = false;

        // The RTC woke us up, emit the signal
        Os::RawTime cycle_start;
        auto status = cycle_start.now();
        FW_ASSERT(status == Os::RawTimeInterface::Status::OP_OK, status);

        this->tlmWrite_CycleOverrun(state.deadline_exceeded);
        this->CycleOut_out(0, cycle_start);

        // A cycle was emitted this tick, so work was done
        return true;
    }

    // No pending wakeup interrupt: nothing to do this tick
    return false;
}

RtcDriver ::~RtcDriver() {}

namespace RtcHardware {

void serviceTick(RtcState& state) {
    if (!state.deadline_reached) {
        // We did not set this deadline reached before the next RTC cycle
        // We should indicate slip in the cycle
        state.deadline_exceeded++;
    }

    state.deadline_reached = false;
    state.wakeup_interrupt = true;
    state.n_ticks++;
}

}  // namespace RtcHardware

}  // namespace Samd21
