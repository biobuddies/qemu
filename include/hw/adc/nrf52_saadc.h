/*
 * Nordic Semiconductor nRF52 analog-to-digital converter (SAADC)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * QEMU interface:
 *  + QOM property "memory": address space EasyDMA writes
 *  + QOM property "input-microvolts": voltage every analog input sees
 *  + sysbus MMIO region 0: the register bank
 *  + sysbus IRQ 0: interrupt
 */

#ifndef HW_ADC_NRF52_SAADC_H
#define HW_ADC_NRF52_SAADC_H

#include "hw/core/sysbus.h"
#include "qom/object.h"

#define TYPE_NRF52_SAADC "nrf52-saadc"
OBJECT_DECLARE_SIMPLE_TYPE(NRF52SAADCState, NRF52_SAADC)

#define NRF52_SAADC_NUM_REGS (0x1000 / 4)

struct NRF52SAADCState {
    SysBusDevice parent_obj;

    MemoryRegion mmio;
    MemoryRegion *memory;
    AddressSpace as;
    qemu_irq irq;
    uint32_t input_microvolts;

    uint32_t inten;
    uint32_t regs[NRF52_SAADC_NUM_REGS];
};

#endif
