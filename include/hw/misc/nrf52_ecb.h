/*
 * Nordic Semiconductor nRF52 AES electronic codebook encryption (ECB)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * QEMU interface:
 *  + QOM property "memory": address space EasyDMA accesses
 *  + sysbus MMIO region 0: the register bank
 *  + sysbus IRQ 0: interrupt
 */

#ifndef HW_MISC_NRF52_ECB_H
#define HW_MISC_NRF52_ECB_H

#include "hw/core/sysbus.h"
#include "qom/object.h"

#define TYPE_NRF52_ECB "nrf52-ecb"
OBJECT_DECLARE_SIMPLE_TYPE(NRF52ECBState, NRF52_ECB)

struct NRF52ECBState {
    SysBusDevice parent_obj;

    MemoryRegion mmio;
    MemoryRegion *memory;
    AddressSpace as;
    qemu_irq irq;

    uint32_t end;
    uint32_t error;
    uint32_t inten;
    uint32_t data_pointer;
};

#endif
