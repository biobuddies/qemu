/*
 * Nordic Semiconductor nRF52 I2C master with EasyDMA (TWIM)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * QEMU interface:
 *  + QOM property "memory": address space EasyDMA reads and writes
 *  + sysbus MMIO region 0: the register bank
 *  + sysbus IRQ 0: interrupt
 *  + I2C bus "i2c"
 */

#ifndef HW_I2C_NRF52_TWIM_H
#define HW_I2C_NRF52_TWIM_H

#include "hw/core/sysbus.h"
#include "hw/i2c/i2c.h"
#include "qom/object.h"

#define TYPE_NRF52_TWIM "nrf52-twim"
OBJECT_DECLARE_SIMPLE_TYPE(NRF52TWIMState, NRF52_TWIM)

#define NRF52_TWIM_NUM_REGS (0x1000 / 4)

struct NRF52TWIMState {
    SysBusDevice parent_obj;

    MemoryRegion mmio;
    MemoryRegion *memory;
    AddressSpace as;
    I2CBus *bus;
    qemu_irq irq;

    uint32_t inten;
    uint32_t regs[NRF52_TWIM_NUM_REGS];
};

#endif
