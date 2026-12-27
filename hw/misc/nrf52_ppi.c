/*
 * Nordic Semiconductor nRF52 programmable peripheral interconnect (PPI)
 *
 * nRF52832 Product Specification v1.4, chapter 22
 *
 * Stores channel configuration but routes no events to tasks.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "hw/misc/nrf52_ppi.h"
#include "migration/vmstate.h"
#include "qemu/log.h"

#define TASK_CHG_FIRST          0x000
#define TASK_CHG_LAST           0x02C
#define REG_CHEN                0x500
#define REG_CHENSET             0x504
#define REG_CHENCLR             0x508
#define REG_CHG_FIRST           0x800

#define REG(s, offset) ((s)->regs[(offset) / 4])

static uint64_t nrf52_ppi_read(void *opaque, hwaddr offset, unsigned size)
{
    NRF52PPIState *s = opaque;

    switch (offset) {
    case REG_CHENSET:
    case REG_CHENCLR:
        return REG(s, REG_CHEN);
    default:
        return REG(s, offset);
    }
}

static void nrf52_ppi_write(void *opaque, hwaddr offset, uint64_t value,
                            unsigned size)
{
    NRF52PPIState *s = opaque;
    uint32_t group;

    switch (offset) {
    case TASK_CHG_FIRST ... TASK_CHG_LAST:
        /* Tasks alternate between enabling and disabling each channel group */
        if (value & 1) {
            group = REG(s, REG_CHG_FIRST + offset / 8 * 4);
            if (offset & 4) {
                REG(s, REG_CHEN) &= ~group;
            } else {
                REG(s, REG_CHEN) |= group;
            }
        }
        break;
    case REG_CHENSET:
        REG(s, REG_CHEN) |= value;
        break;
    case REG_CHENCLR:
        REG(s, REG_CHEN) &= ~value;
        break;
    default:
        REG(s, offset) = value;
    }
}

static const MemoryRegionOps nrf52_ppi_ops = {
    .read = nrf52_ppi_read,
    .write = nrf52_ppi_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .impl.min_access_size = 4,
    .impl.max_access_size = 4,
};

static void nrf52_ppi_reset_hold(Object *obj, ResetType type)
{
    NRF52PPIState *s = NRF52_PPI(obj);

    memset(s->regs, 0, sizeof(s->regs));
}

static const VMStateDescription vmstate_nrf52_ppi = {
    .name = TYPE_NRF52_PPI,
    .version_id = 1,
    .minimum_version_id = 1,
    .fields = (const VMStateField[]) {
        VMSTATE_UINT32_ARRAY(regs, NRF52PPIState, NRF52_PPI_NUM_REGS),
        VMSTATE_END_OF_LIST()
    }
};

static void nrf52_ppi_init(Object *obj)
{
    NRF52PPIState *s = NRF52_PPI(obj);

    memory_region_init_io(&s->mmio, obj, &nrf52_ppi_ops, s, TYPE_NRF52_PPI,
                          sizeof(s->regs));
    sysbus_init_mmio(SYS_BUS_DEVICE(obj), &s->mmio);
}

static void nrf52_ppi_class_init(ObjectClass *klass, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);

    RESETTABLE_CLASS(klass)->phases.hold = nrf52_ppi_reset_hold;
    dc->vmsd = &vmstate_nrf52_ppi;
    dc->desc = "nRF52 programmable peripheral interconnect";
}

static const TypeInfo nrf52_ppi_types[] = {
    {
        .name = TYPE_NRF52_PPI,
        .parent = TYPE_SYS_BUS_DEVICE,
        .instance_size = sizeof(NRF52PPIState),
        .instance_init = nrf52_ppi_init,
        .class_init = nrf52_ppi_class_init,
    },
};

DEFINE_TYPES(nrf52_ppi_types)
