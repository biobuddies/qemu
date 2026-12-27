/*
 * Arm M-profile Data Watchpoint and Trace unit (DWT)
 *
 * ARMv7-M Architecture Reference Manual, section C1.8
 *
 * Models only the cycle counter, which firmware busy-waits on. It follows
 * virtual time rather than executed instructions. Reports no comparators.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "hw/core/qdev-clock.h"
#include "hw/misc/armv7m_dwt.h"
#include "migration/vmstate.h"
#include "qemu/log.h"
#include "qemu/timer.h"

#define REG_CTRL                0x000
#define REG_CYCCNT              0x004

#define CTRL_CYCCNTENA          BIT(0)

static uint32_t armv7m_dwt_now(ARMv7MDWT *s)
{
    return clock_ns_to_ticks(s->cpuclk, qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL));
}

static MemTxResult armv7m_dwt_read(void *opaque, hwaddr offset, uint64_t *data,
                                   unsigned size, MemTxAttrs attrs)
{
    ARMv7MDWT *s = opaque;

    if (attrs.user) {
        return MEMTX_ERROR;
    }

    switch (offset) {
    case REG_CTRL:
        *data = s->enabled;
        break;
    case REG_CYCCNT:
        *data = (uint32_t)(s->cycles + (s->enabled ? armv7m_dwt_now(s) : 0));
        break;
    default:
        qemu_log_mask(LOG_UNIMP, "%s: offset 0x%" HWADDR_PRIx "\n",
                      __func__, offset);
        *data = 0;
    }
    return MEMTX_OK;
}

static MemTxResult armv7m_dwt_write(void *opaque, hwaddr offset, uint64_t value,
                                    unsigned size, MemTxAttrs attrs)
{
    ARMv7MDWT *s = opaque;
    bool enable;

    if (attrs.user) {
        return MEMTX_ERROR;
    }

    switch (offset) {
    case REG_CTRL:
        enable = value & CTRL_CYCCNTENA;
        if (enable && !s->enabled) {
            s->cycles -= armv7m_dwt_now(s);
        } else if (!enable && s->enabled) {
            s->cycles += armv7m_dwt_now(s);
        }
        s->enabled = enable;
        break;
    case REG_CYCCNT:
        s->cycles = value - (s->enabled ? armv7m_dwt_now(s) : 0);
        break;
    default:
        qemu_log_mask(LOG_UNIMP, "%s: offset 0x%" HWADDR_PRIx "\n",
                      __func__, offset);
    }
    return MEMTX_OK;
}

static const MemoryRegionOps armv7m_dwt_ops = {
    .read_with_attrs = armv7m_dwt_read,
    .write_with_attrs = armv7m_dwt_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .impl.min_access_size = 4,
    .impl.max_access_size = 4,
};

static void armv7m_dwt_reset_hold(Object *obj, ResetType type)
{
    ARMv7MDWT *s = ARMV7M_DWT(obj);

    s->enabled = false;
    s->cycles = 0;
}

static const VMStateDescription vmstate_armv7m_dwt = {
    .name = TYPE_ARMV7M_DWT,
    .version_id = 1,
    .minimum_version_id = 1,
    .fields = (const VMStateField[]) {
        VMSTATE_CLOCK(cpuclk, ARMv7MDWT),
        VMSTATE_BOOL(enabled, ARMv7MDWT),
        VMSTATE_UINT32(cycles, ARMv7MDWT),
        VMSTATE_END_OF_LIST()
    }
};

static void armv7m_dwt_init(Object *obj)
{
    ARMv7MDWT *s = ARMV7M_DWT(obj);

    memory_region_init_io(&s->iomem, obj, &armv7m_dwt_ops, s, TYPE_ARMV7M_DWT,
                          0x1000);
    sysbus_init_mmio(SYS_BUS_DEVICE(obj), &s->iomem);
    s->cpuclk = qdev_init_clock_in(DEVICE(obj), "cpuclk", NULL, NULL, 0);
}

static void armv7m_dwt_class_init(ObjectClass *klass, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);

    RESETTABLE_CLASS(klass)->phases.hold = armv7m_dwt_reset_hold;
    dc->vmsd = &vmstate_armv7m_dwt;
    dc->desc = "M-profile Data Watchpoint and Trace unit";
}

static const TypeInfo armv7m_dwt_types[] = {
    {
        .name = TYPE_ARMV7M_DWT,
        .parent = TYPE_SYS_BUS_DEVICE,
        .instance_size = sizeof(ARMv7MDWT),
        .instance_init = armv7m_dwt_init,
        .class_init = armv7m_dwt_class_init,
    },
};

DEFINE_TYPES(armv7m_dwt_types)
