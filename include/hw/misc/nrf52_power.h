/*
 * Nordic Semiconductor nRF52 CLOCK and POWER peripherals
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * QEMU interface:
 *  + sysbus MMIO region 0: the register bank shared by CLOCK and POWER
 *  + sysbus IRQ 0: POWER_CLOCK interrupt
 *  + named GPIO input "sysreset": software reset request from the CPU
 *  + named GPIO input "wdt-reset": watchdog expiry; only records RESETREAS
 */

#ifndef HW_MISC_NRF52_POWER_H
#define HW_MISC_NRF52_POWER_H

#include "hw/core/sysbus.h"
#include "qom/object.h"

#define TYPE_NRF52_POWER "nrf52-power"
OBJECT_DECLARE_SIMPLE_TYPE(NRF52PowerState, NRF52_POWER)

#define NRF52_POWER_NUM_REGS (0x1000 / 4)

struct NRF52PowerState {
    SysBusDevice parent_obj;

    MemoryRegion mmio;
    qemu_irq irq;

    uint32_t inten;
    uint32_t regs[NRF52_POWER_NUM_REGS];
    /* Survive reset, as in hardware */
    uint32_t resetreas;
    uint32_t gpregret[2];
};

#endif
