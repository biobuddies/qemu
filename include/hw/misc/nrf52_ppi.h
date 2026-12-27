/*
 * Nordic Semiconductor nRF52 programmable peripheral interconnect (PPI)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * QEMU interface:
 *  + sysbus MMIO region 0: the register bank
 */

#ifndef HW_MISC_NRF52_PPI_H
#define HW_MISC_NRF52_PPI_H

#include "hw/core/sysbus.h"
#include "qom/object.h"

#define TYPE_NRF52_PPI "nrf52-ppi"
OBJECT_DECLARE_SIMPLE_TYPE(NRF52PPIState, NRF52_PPI)

#define NRF52_PPI_NUM_REGS (0x1000 / 4)

struct NRF52PPIState {
    SysBusDevice parent_obj;

    MemoryRegion mmio;
    uint32_t regs[NRF52_PPI_NUM_REGS];
};

#endif
