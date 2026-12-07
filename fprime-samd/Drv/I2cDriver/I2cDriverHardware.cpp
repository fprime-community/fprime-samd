// ======================================================================
// \title  I2cDriverHardware.cpp
// \author tumbar
// \brief  MCU-specific hardware implementation for the SAMD21 I2C peripheral
//
// This file is only compiled for SAMD21 target builds.
// For Linux/test builds, I2cDriverHardwareStub.cpp is used instead.
// ======================================================================

#include "fprime-samd/Drv/I2cDriver/I2cDriverHardware.hpp"
#include "Fw/Types/Assert.hpp"
#include "config/FwAssertArgTypeAliasAc.h"
#include "fprime-samd/Drv/Types/Sercom.hpp"

namespace Samd21 {
namespace I2cHardware {

// ----------------------------------------------------------------------
// File-local helpers
// ----------------------------------------------------------------------

// Bound hardware synchronization waits to ~1s (F_CPU cycles), matching the
// pattern used in RtcDriver/DmaDriver/UsartDriver. A stuck sync flag asserts
// rather than hanging the CPU forever.
static void waitForGclkSync() {
    volatile U32 limit = F_CPU;
    while (limit > 0 && GCLK->STATUS.bit.SYNCBUSY) {
        limit--;
    }

    // Check if we timed out
    FW_ASSERT(limit != 0);
}

static void waitForI2cSync(Sercom* sercom_hw, U32 mask) {
    volatile U32 limit = F_CPU;
    while (limit > 0 && (sercom_hw->I2CM.SYNCBUSY.reg & mask)) {
        limit--;
    }

    // Check if we timed out
    FW_ASSERT(limit != 0);
}

//! CTRLA.SPEED field values
static constexpr U8 SPEED_STANDARD_FAST = 0x0;  //!< Sm/Fm up to 400 kHz
static constexpr U8 SPEED_FAST_PLUS = 0x1;      //!< Fm+ up to 1 MHz
static constexpr U8 SPEED_HIGH = 0x2;           //!< Hs up to 3.4 MHz

//! CTRLA.SDAHOLD field values
static constexpr U8 SDAHOLD_DISABLED = 0x0;
static constexpr U8 SDAHOLD_75_NS = 0x1;
static constexpr U8 SDAHOLD_450_NS = 0x2;
static constexpr U8 SDAHOLD_600_NS = 0x3;

//! CTRLA.INACTOUT field values
static constexpr U8 INACTOUT_DISABLED = 0x0;
static constexpr U8 INACTOUT_55_US = 0x1;
static constexpr U8 INACTOUT_105_US = 0x2;
static constexpr U8 INACTOUT_205_US = 0x3;

//! SCL period is 2 * BAUD ticks (BAUDLOW = 0) ...
static constexpr U32 SCL_HALF_PERIODS = 2;

//! ... plus a fixed 10 GCLK-tick overhead, i.e. BAUD = fGCLK / (2 * fSCL) - 5
static constexpr U32 BAUD_OVERHEAD_HALF = 5;

//! HSBAUD = fGCLK / (2 * fSCL) - 1
static constexpr U32 HSBAUD_OVERHEAD_HALF = 1;

//! BAUD and HSBAUD are 8-bit fields
static constexpr U32 MAX_BAUD_REGISTER = 255;

//! Map the target SCL Frequency to the CTRLA.SPEED transfer-mode field.
//!
//! CTRLA.SPEED only selects the electrical/protocol timing mode; the actual
//! SCL rate comes from the BAUD register. See §29.10.1 (CTRLA.SPEED).
static U8 speedFieldFor(I2cDriver::Frequency frequency) {
    switch (frequency) {
        case I2cDriver::Frequency::STANDARD_100KHZ:
        case I2cDriver::Frequency::FAST_400KHZ:
            return SPEED_STANDARD_FAST;
        case I2cDriver::Frequency::FAST_PLUS_1MHZ:
            return SPEED_FAST_PLUS;
        case I2cDriver::Frequency::HIGH_SPEED_3400KHZ:
            return SPEED_HIGH;
        default:
            FW_ASSERT(false, static_cast<FwAssertArgType>(frequency));
            return SPEED_STANDARD_FAST;
    }
}

//! Compute the BAUD register value for Sm/Fm/Fm+ modes.
//!
//! From §29.6.2.4.1, with BAUD.BAUDLOW = 0 the BAUD field times both the SCL
//! high and low periods:
//!
//!     fSCL = fGCLK / (10 + 2*BAUD + fGCLK*Trise)
//!
//! Solving for BAUD and assuming Trise = 0 (conservative -- ignoring rise time
//! only makes the divisor smaller, i.e. the computed BAUD larger, so the real
//! SCL comes out slightly SLOWER than target and never overclocks the bus):
//!
//!     BAUD = (fGCLK / (2*fSCL)) - 5
//!
//! The result is clamped to the 8-bit BAUD field.
static U8 calculateBaud(I2cDriver::Frequency frequency) {
    const U32 f_gclk = F_CPU;
    const U32 f_scl = static_cast<U32>(frequency);

    // BAUD = fGCLK / (2*fSCL) - 5
    const U32 half = f_gclk / (SCL_HALF_PERIODS * f_scl);
    // Guard against the subtraction underflowing for very slow GCLK / fast SCL
    FW_ASSERT(half > BAUD_OVERHEAD_HALF, half);
    const U32 baud = half - BAUD_OVERHEAD_HALF;

    // BAUD is an 8-bit field
    FW_ASSERT(baud <= MAX_BAUD_REGISTER, baud);
    return static_cast<U8>(baud);
}

//! Compute the HSBAUD register value for High-speed mode.
//!
//! From §29.6.2.4.1, with HSBAUDLOW = 0:
//!
//!     fSCL = fGCLK / (2 + 2*HSBAUD)   =>   HSBAUD = fGCLK/(2*fSCL) - 1
static U8 calculateHsBaud(I2cDriver::Frequency frequency) {
    const U32 f_gclk = F_CPU;
    const U32 f_scl = static_cast<U32>(frequency);

    const U32 half = f_gclk / (SCL_HALF_PERIODS * f_scl);
    FW_ASSERT(half > HSBAUD_OVERHEAD_HALF, half);
    const U32 hsbaud = half - HSBAUD_OVERHEAD_HALF;

    FW_ASSERT(hsbaud <= MAX_BAUD_REGISTER, hsbaud);
    return static_cast<U8>(hsbaud);
}

static ::IRQn_Type getSercomIrq(SercomKind sercom) {
    switch (sercom) {
        case SercomKind::SERCOM_0:
            return IRQn_Type::SERCOM0_IRQn;
        case SercomKind::SERCOM_1:
            return IRQn_Type::SERCOM1_IRQn;
        case SercomKind::SERCOM_2:
            return IRQn_Type::SERCOM2_IRQn;
        case SercomKind::SERCOM_3:
            return IRQn_Type::SERCOM3_IRQn;
#ifdef SERCOM4
        case SercomKind::SERCOM_4:
            return IRQn_Type::SERCOM4_IRQn;
#endif
#ifdef SERCOM5
        case SercomKind::SERCOM_5:
            return IRQn_Type::SERCOM5_IRQn;
#endif
        default:
            FW_ASSERT(false, sercom.e);
            return IRQn_Type::SERCOM0_IRQn;
    }
}

// ----------------------------------------------------------------------
// I2cHal implementation
// ----------------------------------------------------------------------

void I2cHal::registerIsr(SercomKind sercom,
                         void (*callback)(Fw::PassiveComponentBase*, SercomKind),
                         Fw::PassiveComponentBase* data) {
    SercomUtil::registerIsrHandler(sercom, callback, data);
}

void I2cHal::configure(SercomKind sercom,
                       I2cDriver::SclLowTimeout scl_low_timeout,
                       I2cDriver::InactiveTimeout inactive_timeout,
                       I2cDriver::ClockStretchMode clock_stretch_mode,
                       I2cDriver::Frequency frequency,
                       I2cDriver::ClientSclLowTimeout client_scl_low_timeout,
                       I2cDriver::HostSclLowTimeout host_scl_low_timeout,
                       I2cDriver::SdaHold sda_hold,
                       I2cDriver::PinUsage pin_usage,
                       I2cDriver::RunInStandby run_in_standby) {
    // Get SERCOM hardware register base
    Sercom* sercom_hw = SercomUtil::getHardware(sercom);
    FW_ASSERT(sercom_hw != nullptr, sercom);

    // Enable SERCOM peripheral clock (APBC bus)
    // Per §8.6 PM – Power Manager and datasheet Table 14-2
    switch (sercom.e) {
        case SercomKind::SERCOM_0:
            PM->APBCMASK.reg |= PM_APBCMASK_SERCOM0;
            break;
        case SercomKind::SERCOM_1:
            PM->APBCMASK.reg |= PM_APBCMASK_SERCOM1;
            break;
        case SercomKind::SERCOM_2:
            PM->APBCMASK.reg |= PM_APBCMASK_SERCOM2;
            break;
        case SercomKind::SERCOM_3:
            PM->APBCMASK.reg |= PM_APBCMASK_SERCOM3;
            break;
#ifdef SERCOM4
        case SercomKind::SERCOM_4:
            PM->APBCMASK.reg |= PM_APBCMASK_SERCOM4;
            break;
#endif
#ifdef SERCOM5
        case SercomKind::SERCOM_5:
            PM->APBCMASK.reg |= PM_APBCMASK_SERCOM5;
            break;
#endif
        default:
            FW_ASSERT(false, static_cast<FwAssertArgType>(sercom));
    }

    waitForGclkSync();

    // Assign a 32kHz generator to the shared SERCOMx_SLOW clock. This clock drives
    // the SMBus SCL-low / bus-inactive / SCL-extend time-out counters (§28.6.3.1:
    // "These time-outs are driven by the GCLK_SERCOM_SLOW clock ... must be
    // configured to use a 32KHz oscillator"). Without it, every time-out we enable
    // in CTRLA is dead -- including the SCL-low time-out that is supposed to auto-
    // recover a bus a client is holding low, so a stuck bus would hang forever.
    //
    // SERCOMX_SLOW is a SINGLE clock shared by all SERCOM instances, so this is set
    // once for the whole peripheral (writing it again per-instance is harmless).
    GCLK->CLKCTRL.reg = GCLK_CLKCTRL_ID_SERCOMX_SLOW | GCLK_CLKCTRL_GEN_GCLK1 | GCLK_CLKCTRL_CLKEN;
    waitForGclkSync();

    // Assign Generic Clock Generator 0 (48MHz) to the SERCOM core clock.
    // GCLK_SERCOMx_CORE clocks the I2C host baud-rate generator (§29.5.3).
    // Per §14.8.3 GCLK_CLKCTRL – Generic Clock Control
    U8 gclk_id = static_cast<U8>(GCLK_CLKCTRL_ID_SERCOM0_CORE_Val) + sercom.e;
    GCLK->CLKCTRL.reg = GCLK_CLKCTRL_ID(gclk_id) |
                        GCLK_CLKCTRL_GEN_GCLK0 |  // Use Generic Clock Generator 0 (48MHz main clock)
                        GCLK_CLKCTRL_CLKEN;
    waitForGclkSync();

    // Build CTRLA and CTRLB registers per §29.6.2.1 initialization sequence.
    // These registers are enable-protected: they can only be written while
    // CTRLA.ENABLE=0.
    SERCOM_I2CM_CTRLA_Type ctrla = {.reg = 0};
    SERCOM_I2CM_CTRLB_Type ctrlb = {.reg = 0};

    // Step 1: Select I2C Host (master) operating mode (CTRLA.MODE = 0x5)
    ctrla.bit.MODE = SERCOM_I2CM_CTRLA_MODE_I2C_MASTER_Val;

    // Step 2: SDA hold time (CTRLA.SDAHOLD)
    switch (sda_hold) {
        case I2cDriver::SdaHold::DISABLED:
            ctrla.bit.SDAHOLD = SDAHOLD_DISABLED;
            break;
        case I2cDriver::SdaHold::HOLD_75_NS:
            ctrla.bit.SDAHOLD = SDAHOLD_75_NS;
            break;
        case I2cDriver::SdaHold::HOLD_450_NS:
            ctrla.bit.SDAHOLD = SDAHOLD_450_NS;
            break;
        case I2cDriver::SdaHold::HOLD_600_NS:
            ctrla.bit.SDAHOLD = SDAHOLD_600_NS;
            break;
        default:
            FW_ASSERT(false, static_cast<FwAssertArgType>(sda_hold));
    }

    // Step 4: SCL low time-out (CTRLA.LOWTOUTEN)
    switch (scl_low_timeout) {
        case I2cDriver::SclLowTimeout::DISABLED:
            ctrla.bit.LOWTOUTEN = 0;
            break;
        case I2cDriver::SclLowTimeout::ENABLED:
            ctrla.bit.LOWTOUTEN = 1;
            break;
        default:
            FW_ASSERT(false, static_cast<FwAssertArgType>(scl_low_timeout));
    }

    // Step 5a (Host mode): Inactive bus time-out (CTRLA.INACTOUT)
    switch (inactive_timeout) {
        case I2cDriver::InactiveTimeout::DISABLED:
            ctrla.bit.INACTOUT = INACTOUT_DISABLED;
            break;
        case I2cDriver::InactiveTimeout::TIMEOUT_55_US:
            ctrla.bit.INACTOUT = INACTOUT_55_US;
            break;
        case I2cDriver::InactiveTimeout::TIMEOUT_105_US:
            ctrla.bit.INACTOUT = INACTOUT_105_US;
            break;
        case I2cDriver::InactiveTimeout::TIMEOUT_205_US:
            ctrla.bit.INACTOUT = INACTOUT_205_US;
            break;
        default:
            FW_ASSERT(false, static_cast<FwAssertArgType>(inactive_timeout));
    }

    // Transfer speed / clock-stretch mode (CTRLA.SPEED, CTRLA.SCLSM).
    // High-speed mode requires CTRLA.SCLSM=1 (§29.6.2.4, Note).
    const U8 speed_field = speedFieldFor(frequency);
    ctrla.bit.SPEED = speed_field;

    switch (clock_stretch_mode) {
        case I2cDriver::ClockStretchMode::ALWAYS:
            ctrla.bit.SCLSM = 0;
            break;
        case I2cDriver::ClockStretchMode::AFTER_ACK:
            ctrla.bit.SCLSM = 1;
            break;
        default:
            FW_ASSERT(false, static_cast<FwAssertArgType>(clock_stretch_mode));
    }

    if (frequency == I2cDriver::Frequency::HIGH_SPEED_3400KHZ) {
        // Hs mode mandates SCL stretch only after ACK regardless of request.
        ctrla.bit.SCLSM = 1;
    }

    // Client/Host SCL low extend time-outs (CTRLA.SEXTTOEN / CTRLA.MEXTTOEN)
    switch (client_scl_low_timeout) {
        case I2cDriver::ClientSclLowTimeout::DISABLED:
            ctrla.bit.SEXTTOEN = 0;
            break;
        case I2cDriver::ClientSclLowTimeout::ENABLED:
            ctrla.bit.SEXTTOEN = 1;
            break;
        default:
            FW_ASSERT(false, static_cast<FwAssertArgType>(client_scl_low_timeout));
    }

    switch (host_scl_low_timeout) {
        case I2cDriver::HostSclLowTimeout::DISABLED:
            ctrla.bit.MEXTTOEN = 0;
            break;
        case I2cDriver::HostSclLowTimeout::ENABLED:
            ctrla.bit.MEXTTOEN = 1;
            break;
        default:
            FW_ASSERT(false, static_cast<FwAssertArgType>(host_scl_low_timeout));
    }

    // Pin usage: two- or four-wire operation (CTRLA.PINOUT)
    switch (pin_usage) {
        case I2cDriver::PinUsage::TWO_WIRE:
            ctrla.bit.PINOUT = 0;
            break;
        case I2cDriver::PinUsage::FOUR_WIRE:
            ctrla.bit.PINOUT = 1;
            break;
        default:
            FW_ASSERT(false, static_cast<FwAssertArgType>(pin_usage));
    }

    // Run in standby (CTRLA.RUNSTDBY)
    switch (run_in_standby) {
        case I2cDriver::RunInStandby::DISABLED:
            ctrla.bit.RUNSTDBY = 0;
            break;
        case I2cDriver::RunInStandby::ENABLED:
            ctrla.bit.RUNSTDBY = 1;
            break;
        default:
            FW_ASSERT(false, static_cast<FwAssertArgType>(run_in_standby));
    }

    // CTRLB: enable smart mode so the host auto-ACKs during reads (§29.6.2.4).
    ctrlb.bit.SMEN = 1;

    // §29.6.2.1 Initialization: enable-protected registers require ENABLE=0.

    // Reset the peripheral to a known state before configuring.
    sercom_hw->I2CM.CTRLA.bit.ENABLE = 0;
    waitForI2cSync(sercom_hw, SERCOM_I2CM_SYNCBUSY_ENABLE);

    sercom_hw->I2CM.CTRLA.reg |= SERCOM_I2CM_CTRLA_SWRST;
    waitForI2cSync(sercom_hw, SERCOM_I2CM_SYNCBUSY_SWRST);

    // Write CTRLA (mode, timeouts, speed, pinout, sda hold, standby)
    sercom_hw->I2CM.CTRLA.reg = ctrla.reg;

    // Write CTRLB (smart mode). ACKACT/CMD are not enable-protected.
    sercom_hw->I2CM.CTRLB.reg = ctrlb.reg;
    waitForI2cSync(sercom_hw, SERCOM_I2CM_SYNCBUSY_SYSOP);

    // Step 5b (Host mode): program the baud rate to generate the target SCL.
    if (frequency == I2cDriver::Frequency::HIGH_SPEED_3400KHZ) {
        // Hs uses the HSBAUD field; leave BAUD/BAUDLOW for the Fs (arbitration)
        // phase and HSBAUDLOW=0 so HSBAUD times both high and low.
        sercom_hw->I2CM.BAUD.reg = SERCOM_I2CM_BAUD_HSBAUD(calculateHsBaud(frequency));
    } else {
        // Sm/Fm/Fm+: BAUDLOW=0 so BAUD times both high and low periods.
        sercom_hw->I2CM.BAUD.reg = SERCOM_I2CM_BAUD_BAUD(calculateBaud(frequency));
    }

    // Enable only the ERROR interrupt for this sercom device
    sercom_hw->I2CM.INTENSET.reg = SERCOM_I2CM_INTENSET_ERROR;

    // Enable I2C interrupt at lowest priority
    static constexpr U32 LOWEST_PRIORITY = (1U << __NVIC_PRIO_BITS) - 1;
    auto irqn = getSercomIrq(sercom);
    NVIC_EnableIRQ(irqn);
    NVIC_SetPriority(irqn, LOWEST_PRIORITY);

    // Enable the peripheral.
    sercom_hw->I2CM.CTRLA.reg |= SERCOM_I2CM_CTRLA_ENABLE;
    waitForI2cSync(sercom_hw, SERCOM_I2CM_SYNCBUSY_ENABLE);

    // After enable the bus state is UNKNOWN (0b00). Force it to IDLE (0b01) so
    // the host is ready to start a transaction (§29.6.2.3).
    sercom_hw->I2CM.STATUS.bit.BUSSTATE = BUSSTATE_IDLE;
    waitForI2cSync(sercom_hw, SERCOM_I2CM_SYNCBUSY_SYSOP);
}

U32 I2cHal::getDataRegisterAddress(SercomKind sercom) {
    Sercom* sercom_hw = SercomUtil::getHardware(sercom);
    FW_ASSERT(sercom_hw != nullptr, sercom);
    return reinterpret_cast<U32>(&sercom_hw->I2CM.DATA);
}

I2cInterruptStatus I2cHal::readInterruptStatus(SercomKind sercom) {
    Sercom* sercom_hw = SercomUtil::getHardware(sercom);
    FW_ASSERT(sercom_hw != nullptr, sercom);

    I2cInterruptStatus status = {};
    status.error = (sercom_hw->I2CM.INTFLAG.reg & SERCOM_I2CM_INTFLAG_ERROR) != 0;
    status.masterOnBus = (sercom_hw->I2CM.INTFLAG.reg & SERCOM_I2CM_INTFLAG_MB) != 0;
    status.busError = sercom_hw->I2CM.STATUS.bit.BUSERR != 0;
    status.arbLost = sercom_hw->I2CM.STATUS.bit.ARBLOST != 0;
    status.lowTimeout = sercom_hw->I2CM.STATUS.bit.LOWTOUT != 0;
    status.masterExtTimeout = sercom_hw->I2CM.STATUS.bit.MEXTTOUT != 0;
    status.slaveExtTimeout = sercom_hw->I2CM.STATUS.bit.SEXTTOUT != 0;
    status.lengthError = sercom_hw->I2CM.STATUS.bit.LENERR != 0;
    status.rxNack = sercom_hw->I2CM.STATUS.bit.RXNACK != 0;
    return status;
}

I2cBusStatus I2cHal::readBusStatus(SercomKind sercom) {
    Sercom* sercom_hw = SercomUtil::getHardware(sercom);
    FW_ASSERT(sercom_hw != nullptr, sercom);

    I2cBusStatus status = {};
    status.busState = sercom_hw->I2CM.STATUS.bit.BUSSTATE;
    status.clockHold = sercom_hw->I2CM.STATUS.bit.CLKHOLD != 0;
    status.rxNack = sercom_hw->I2CM.STATUS.bit.RXNACK != 0;
    status.slaveOnBus = sercom_hw->I2CM.INTFLAG.bit.SB != 0;
    status.masterOnBus = sercom_hw->I2CM.INTFLAG.bit.MB != 0;
    return status;
}

I2cRawRegisters I2cHal::readRawRegisters(SercomKind sercom) {
    Sercom* sercom_hw = SercomUtil::getHardware(sercom);
    FW_ASSERT(sercom_hw != nullptr, sercom);

    I2cRawRegisters regs = {};
    regs.intflag = sercom_hw->I2CM.INTFLAG.reg;
    regs.status = sercom_hw->I2CM.STATUS.reg;
    return regs;
}

void I2cHal::recoverBusToIdle(SercomKind sercom) {
    Sercom* sercom_hw = SercomUtil::getHardware(sercom);
    FW_ASSERT(sercom_hw != nullptr, sercom);

    // Disable the MB interrupt: a stalled write-read may have left it enabled.
    sercom_hw->I2CM.INTENCLR.bit.MB = 1;

    // Acknowledge every pending error STATUS bit and the ERROR/MB/SB interrupt
    // flags (all write-1-clear) so no stale flag survives into the next
    // transaction. This mirrors acknowledgeErrors() plus SB/MB.
    if (sercom_hw->I2CM.STATUS.bit.BUSERR) {
        sercom_hw->I2CM.STATUS.bit.BUSERR = 1;
    }
    if (sercom_hw->I2CM.STATUS.bit.ARBLOST) {
        sercom_hw->I2CM.STATUS.bit.ARBLOST = 1;
    }
    if (sercom_hw->I2CM.STATUS.bit.LOWTOUT) {
        sercom_hw->I2CM.STATUS.bit.LOWTOUT = 1;
    }
    if (sercom_hw->I2CM.STATUS.bit.MEXTTOUT) {
        sercom_hw->I2CM.STATUS.bit.MEXTTOUT = 1;
    }
    if (sercom_hw->I2CM.STATUS.bit.SEXTTOUT) {
        sercom_hw->I2CM.STATUS.bit.SEXTTOUT = 1;
    }
    if (sercom_hw->I2CM.STATUS.bit.LENERR) {
        sercom_hw->I2CM.STATUS.bit.LENERR = 1;
    }
    sercom_hw->I2CM.INTFLAG.reg = SERCOM_I2CM_INTFLAG_ERROR | SERCOM_I2CM_INTFLAG_MB | SERCOM_I2CM_INTFLAG_SB;

    // Force the bus state back to IDLE (0b01) so the host is ready to start a
    // new transaction (§29.6.2.3, same as the tail of configure()).
    sercom_hw->I2CM.STATUS.bit.BUSSTATE = BUSSTATE_IDLE;
    waitForI2cSync(sercom_hw, SERCOM_I2CM_SYNCBUSY_SYSOP);
}

void I2cHal::acknowledgeErrors(SercomKind sercom) {
    Sercom* sercom_hw = SercomUtil::getHardware(sercom);
    FW_ASSERT(sercom_hw != nullptr, sercom);

    // The MB flag may also be set; ack it and ignore it while handling an error.
    if (sercom_hw->I2CM.INTFLAG.reg & SERCOM_I2CM_INTFLAG_MB) {
        sercom_hw->I2CM.INTFLAG.bit.MB = 1;
    }

    // Ack each error STATUS bit that is set (write-1-clear).
    if (sercom_hw->I2CM.STATUS.bit.BUSERR) {
        sercom_hw->I2CM.STATUS.bit.BUSERR = 1;
    }
    if (sercom_hw->I2CM.STATUS.bit.ARBLOST) {
        sercom_hw->I2CM.STATUS.bit.ARBLOST = 1;
    }
    if (sercom_hw->I2CM.STATUS.bit.LOWTOUT) {
        sercom_hw->I2CM.STATUS.bit.LOWTOUT = 1;
    }
    if (sercom_hw->I2CM.STATUS.bit.MEXTTOUT) {
        sercom_hw->I2CM.STATUS.bit.MEXTTOUT = 1;
    }
    if (sercom_hw->I2CM.STATUS.bit.SEXTTOUT) {
        sercom_hw->I2CM.STATUS.bit.SEXTTOUT = 1;
    }
    if (sercom_hw->I2CM.STATUS.bit.LENERR) {
        sercom_hw->I2CM.STATUS.bit.LENERR = 1;
    }

    // Acknowledge the error interrupt flag.
    sercom_hw->I2CM.INTFLAG.bit.ERROR = 1;
}

void I2cHal::acknowledgeMasterOnBus(SercomKind sercom) {
    Sercom* sercom_hw = SercomUtil::getHardware(sercom);
    FW_ASSERT(sercom_hw != nullptr, sercom);
    sercom_hw->I2CM.INTFLAG.bit.MB = 1;
}

void I2cHal::enableMasterOnBusInterrupt(SercomKind sercom) {
    Sercom* sercom_hw = SercomUtil::getHardware(sercom);
    FW_ASSERT(sercom_hw != nullptr, sercom);
    sercom_hw->I2CM.INTENSET.bit.MB = 1;
}

void I2cHal::disableMasterOnBusInterrupt(SercomKind sercom) {
    Sercom* sercom_hw = SercomUtil::getHardware(sercom);
    FW_ASSERT(sercom_hw != nullptr, sercom);
    sercom_hw->I2CM.INTENCLR.bit.MB = 1;
}

void I2cHal::beginRead(SercomKind sercom, U32 addr, U8 byteCount) {
    Sercom* sercom_hw = SercomUtil::getHardware(sercom);
    FW_ASSERT(sercom_hw != nullptr, sercom);

    // Send ACK to data coming back from the peripheral
    sercom_hw->I2CM.CTRLB.bit.ACKACT = 0;

    SERCOM_I2CM_ADDR_Type addrReg = {};
    addrReg.bit.HS = 0;     // We do not currently support high speed mode
    addrReg.bit.LENEN = 1;  // Enable length mode to generate DMA requests
    addrReg.bit.LEN = byteCount;
    addrReg.bit.ADDR = (addr << ADDRESS_SHIFT) | ADDRESS_READ_BIT;  // send a read request

    // Kick off the I2C job by writing the address
    sercom_hw->I2CM.ADDR.reg = addrReg.reg;
}

void I2cHal::beginWrite(SercomKind sercom, U32 addr, U8 byteCount, bool generateStopCondition) {
    Sercom* sercom_hw = SercomUtil::getHardware(sercom);
    FW_ASSERT(sercom_hw != nullptr, sercom);

    SERCOM_I2CM_ADDR_Type addrReg = {};
    addrReg.bit.HS = 0;  // We do not currently support high speed mode
    if (generateStopCondition) {
        // Enable length mode to generate an automatic stop condition after
        // the DMA writes all the bytes into DATA
        addrReg.bit.LENEN = 1;
        addrReg.bit.LEN = byteCount;
    } else {
        // Disable length mode to not generate an automatic stop condition
        addrReg.bit.LENEN = 0;
    }

    addrReg.bit.ADDR = (addr << ADDRESS_SHIFT);  // send a write request (R/W bit = 0)

    // Send NACK if anyone tries to send data to us
    sercom_hw->I2CM.CTRLB.bit.ACKACT = 1;

    // Kick off the I2C job by writing the address
    sercom_hw->I2CM.ADDR.reg = addrReg.reg;
}

}  // namespace I2cHardware
}  // namespace Samd21
