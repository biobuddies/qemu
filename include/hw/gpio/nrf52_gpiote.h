/*
 * Nordic Semiconductor nRF52 GPIO tasks and events (GPIOTE)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * QEMU interface:
 *  + sysbus MMIO region 0: the register bank
 *  + sysbus IRQ 0: interrupt
 *  + named GPIO input "detect": the GPIO controller's DETECT signal
 */

#ifndef HW_GPIO_NRF52_GPIOTE_H
#define HW_GPIO_NRF52_GPIOTE_H

#include "hw/core/sysbus.h"
#include "qom/object.h"

#define TYPE_NRF52_GPIOTE "nrf52-gpiote"
OBJECT_DECLARE_SIMPLE_TYPE(NRF52GPIOTEState, NRF52_GPIOTE)

#define NRF52_GPIOTE_NUM_CHANNELS 8

struct NRF52GPIOTEState {
    SysBusDevice parent_obj;

    MemoryRegion mmio;
    qemu_irq irq;

    bool detect;
    /* One bit per event, laid out like INTEN */
    uint32_t events;
    uint32_t inten;
    uint32_t config[NRF52_GPIOTE_NUM_CHANNELS];
};

#endif
