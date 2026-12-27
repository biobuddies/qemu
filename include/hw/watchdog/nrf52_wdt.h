/*
 * Nordic Semiconductor nRF52 watchdog timer (WDT)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * QEMU interface:
 *  + sysbus MMIO region 0: the register bank
 *  + sysbus IRQ 0: interrupt
 *  + named GPIO output "reset": raised on expiry, before resetting
 */

#ifndef HW_WATCHDOG_NRF52_WDT_H
#define HW_WATCHDOG_NRF52_WDT_H

#include "hw/core/sysbus.h"
#include "qom/object.h"

#define TYPE_NRF52_WDT "nrf52-wdt"
OBJECT_DECLARE_SIMPLE_TYPE(NRF52WDTState, NRF52_WDT)

struct NRF52WDTState {
    SysBusDevice parent_obj;

    MemoryRegion mmio;
    qemu_irq irq;
    qemu_irq reset;
    QEMUTimer *timer;

    bool timeout;
    bool running;
    uint32_t inten;
    uint32_t crv;
    uint32_t rren;
    uint32_t config;
    /* Reload registers enabled and not yet reloaded */
    uint32_t reqstatus;
};

#endif
