/*
 * Arm M-profile Data Watchpoint and Trace unit (DWT)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * QEMU interface:
 *  + Clock input "cpuclk": CPU clock
 *  + sysbus MMIO region 0: the register bank
 */

#ifndef HW_MISC_ARMV7M_DWT_H
#define HW_MISC_ARMV7M_DWT_H

#include "hw/core/clock.h"
#include "hw/core/sysbus.h"
#include "qom/object.h"

#define TYPE_ARMV7M_DWT "armv7m-dwt"
OBJECT_DECLARE_SIMPLE_TYPE(ARMv7MDWT, ARMV7M_DWT)

struct ARMv7MDWT {
    SysBusDevice parent_obj;

    MemoryRegion iomem;
    Clock *cpuclk;

    bool enabled;
    /* CYCCNT while disabled; while enabled, its offset from the clock */
    uint32_t cycles;
};

#endif
