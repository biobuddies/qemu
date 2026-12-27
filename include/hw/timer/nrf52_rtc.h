/*
 * Nordic Semiconductor nRF52 real-time counter (RTC)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * QEMU interface:
 *  + sysbus MMIO region 0: the register bank
 *  + sysbus IRQ 0: interrupt
 */

#ifndef HW_TIMER_NRF52_RTC_H
#define HW_TIMER_NRF52_RTC_H

#include "hw/core/sysbus.h"
#include "qom/object.h"

#define TYPE_NRF52_RTC "nrf52-rtc"
OBJECT_DECLARE_SIMPLE_TYPE(NRF52RTCState, NRF52_RTC)

#define NRF52_RTC_NUM_CC 4

struct NRF52RTCState {
    SysBusDevice parent_obj;

    MemoryRegion mmio;
    qemu_irq irq;
    QEMUTimer *timer;

    /* One bit per event, laid out like INTEN and EVTEN */
    uint32_t events;
    uint32_t inten;
    uint32_t evten;
    uint32_t prescaler;
    uint32_t cc[NRF52_RTC_NUM_CC];
    bool running;
    /* Ticks accumulated by start_ns, then ticks already checked for events */
    uint64_t base_ticks;
    uint64_t seen_ticks;
    uint64_t elapsed_ns;
    uint64_t deadline_ns;
    uint64_t lag_ns;
    int64_t synced_ns;
};

#endif
