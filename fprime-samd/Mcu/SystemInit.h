// ======================================================================
// \title  SystemInit.h
// \author tumbar
// \brief  SAMD21 system clock initialization header
// ======================================================================

#ifndef FPRIME_SAMD_SYSTEMINIT_H
#define FPRIME_SAMD_SYSTEMINIT_H

#ifdef __cplusplus
extern "C" {
#endif

/**
 * \brief Initialize the SAMD21 system clocks
 *
 * Configures the SAMD21 to run at 48MHz using the DFLL48M.
 * This function must be called before any peripheral initialization.
 *
 * Clock configuration:
 * - GCLK0 (main clock): DFLL48M @ 48MHz
 * - GCLK1: XOSC32K or OSC32K @ 32.768kHz
 * - GCLK3: OSC8M @ 8MHz
 * - Flash wait states: 1 (for 48MHz operation)
 * - CPU/APB dividers: all set to /1
 */
void SystemInit(void);

/**
 * \brief Optional hooks around the XOSC32K start-up wait in SystemInit() (SAMD21 with crystal only)
 *
 * Each has a weak no-op default. A project overrides one by providing a strong definition. The
 * object holding the override must be force-linked (e.g. --whole-archive or deployment SOURCES),
 * because the weak default already satisfies the reference. Not called in CRYSTALLESS builds.
 *
 * Start is called right after XOSC32K is enabled, Poll on every pass of the wait loop, and Done
 * once XOSC32K is ready. The core runs on OSC8M/8 (1MHz) throughout, and .data/.bss are
 * already initialized.
 */
void SystemInitXosc32kWaitStartHook(void);
void SystemInitXosc32kWaitPollHook(void);
void SystemInitXosc32kWaitDoneHook(void);

#ifdef __cplusplus
}
#endif

#endif  // FPRIME_SAMD_SYSTEMINIT_H
