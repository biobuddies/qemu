/*
 * Nordic Semiconductor nRF52 SPI master with EasyDMA (SPIM)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * QEMU interface:
 *  + QOM property "memory": address space EasyDMA reads and writes
 *  + sysbus MMIO region 0: the register bank
 *  + sysbus IRQ 0: interrupt
 *  + SSI bus "spi"; the guest drives chip selects through GPIO
 */

#ifndef HW_SSI_NRF52_SPIM_H
#define HW_SSI_NRF52_SPIM_H

#include "hw/core/sysbus.h"
#include "hw/ssi/ssi.h"
#include "qom/object.h"

#define TYPE_NRF52_SPIM "nrf52-spim"
OBJECT_DECLARE_SIMPLE_TYPE(NRF52SPIMState, NRF52_SPIM)

#define NRF52_SPIM_NUM_REGS (0x1000 / 4)

struct NRF52SPIMState {
    SysBusDevice parent_obj;

    MemoryRegion mmio;
    MemoryRegion *memory;
    AddressSpace as;
    SSIBus *bus;
    qemu_irq irq;

    uint32_t inten;
    uint32_t regs[NRF52_SPIM_NUM_REGS];
};

#endif
