/*
 * Nordic Semiconductor nRF52 analog-to-digital converter (SAADC)
 *
 * nRF52832 Product Specification v1.4, chapter 37
 *
 * Converts one fixed voltage, single-ended, against the internal 0.6 V
 * reference. Conversions complete instantly. Oversampling, limits and the
 * sample rate timer are ignored.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "hw/adc/nrf52_saadc.h"
#include "hw/core/irq.h"
#include "hw/core/qdev-properties.h"
#include "migration/vmstate.h"
#include "qapi/error.h"
#include "qemu/bitops.h"

#define TASK_START              0x000
#define TASK_SAMPLE             0x004
#define TASK_STOP               0x008
#define TASK_CALIBRATEOFFSET    0x00C
#define EVENT_FIRST             0x100
#define EVENT_STARTED           0x100
#define EVENT_END               0x104
#define EVENT_DONE              0x108
#define EVENT_RESULTDONE        0x10C
#define EVENT_CALIBRATEDONE     0x110
#define EVENT_STOPPED           0x114
#define EVENT_LAST              0x154
#define REG_INTEN               0x300
#define REG_INTENSET            0x304
#define REG_INTENCLR            0x308
#define REG_CH_PSELP(n)         (0x510 + (n) * 0x10)
#define REG_CH_CONFIG(n)        (0x518 + (n) * 0x10)
#define REG_RESOLUTION          0x5F0
#define REG_RESULT_PTR          0x62C
#define REG_RESULT_MAXCNT       0x630
#define REG_RESULT_AMOUNT       0x634

#define NUM_CHANNELS            8
#define REFERENCE_MICROVOLTS    600000

#define REG(s, offset) ((s)->regs[(offset) / 4])

static void nrf52_saadc_update_irq(NRF52SAADCState *s)
{
    uint32_t events = 0;

    for (unsigned i = 0; i <= (EVENT_LAST - EVENT_FIRST) / 4; i++) {
        events |= REG(s, EVENT_FIRST + i * 4) << i;
    }
    qemu_set_irq(s->irq, !!(events & s->inten));
}

static uint16_t nrf52_saadc_convert(NRF52SAADCState *s, unsigned channel)
{
    /* Gain 1/6, 1/5, 1/4, 1/3, 1/2, 1, 2, 4 in units of 1/60 */
    static const uint8_t gains[] = { 10, 12, 15, 20, 30, 60, 120, 240 };
    uint32_t gain = gains[extract32(REG(s, REG_CH_CONFIG(channel)), 8, 3)];
    unsigned bits = 8 + MIN(REG(s, REG_RESOLUTION) & 7, 3) * 2;

    return MIN(((uint64_t)s->input_microvolts * gain << bits) /
               (60 * REFERENCE_MICROVOLTS), BIT(bits) - 1);
}

static void nrf52_saadc_sample(NRF52SAADCState *s)
{
    uint32_t maximum = REG(s, REG_RESULT_MAXCNT) & 0x7FFF;

    for (unsigned i = 0; i < NUM_CHANNELS; i++) {
        uint32_t amount = REG(s, REG_RESULT_AMOUNT);

        if (REG(s, REG_CH_PSELP(i)) && amount < maximum) {
            address_space_stw_le(&s->as, REG(s, REG_RESULT_PTR) + amount * 2,
                                 nrf52_saadc_convert(s, i),
                                 MEMTXATTRS_UNSPECIFIED, NULL);
            REG(s, REG_RESULT_AMOUNT) = amount + 1;
            REG(s, EVENT_DONE) = 1;
            REG(s, EVENT_RESULTDONE) = 1;
            if (amount + 1 == maximum) {
                REG(s, EVENT_END) = 1;
            }
        }
    }
}

static uint64_t nrf52_saadc_read(void *opaque, hwaddr offset, unsigned size)
{
    NRF52SAADCState *s = opaque;

    switch (offset) {
    case REG_INTEN ... REG_INTENCLR:
        return s->inten;
    default:
        return REG(s, offset);
    }
}

static void nrf52_saadc_write(void *opaque, hwaddr offset, uint64_t value,
                              unsigned size)
{
    NRF52SAADCState *s = opaque;

    switch (offset) {
    case TASK_START:
        if (value & 1) {
            REG(s, REG_RESULT_AMOUNT) = 0;
            REG(s, EVENT_STARTED) = 1;
        }
        break;
    case TASK_SAMPLE:
        if (value & 1) {
            nrf52_saadc_sample(s);
        }
        break;
    case TASK_STOP:
        if (value & 1) {
            REG(s, EVENT_STOPPED) = 1;
        }
        break;
    case TASK_CALIBRATEOFFSET:
        if (value & 1) {
            REG(s, EVENT_CALIBRATEDONE) = 1;
        }
        break;
    case EVENT_FIRST ... EVENT_LAST:
        REG(s, offset) = value & 1;
        break;
    case REG_INTEN:
        s->inten = value;
        break;
    case REG_INTENSET:
        s->inten |= value;
        break;
    case REG_INTENCLR:
        s->inten &= ~value;
        break;
    default:
        REG(s, offset) = value;
    }
    nrf52_saadc_update_irq(s);
}

static const MemoryRegionOps nrf52_saadc_ops = {
    .read = nrf52_saadc_read,
    .write = nrf52_saadc_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .impl.min_access_size = 4,
    .impl.max_access_size = 4,
};

static void nrf52_saadc_reset_hold(Object *obj, ResetType type)
{
    NRF52SAADCState *s = NRF52_SAADC(obj);

    s->inten = 0;
    memset(s->regs, 0, sizeof(s->regs));
    qemu_irq_lower(s->irq);
}

static void nrf52_saadc_realize(DeviceState *dev, Error **errp)
{
    NRF52SAADCState *s = NRF52_SAADC(dev);

    if (!s->memory) {
        error_setg(errp, "memory property was not set");
        return;
    }
    address_space_init(&s->as, s->memory, TYPE_NRF52_SAADC);
}

static const VMStateDescription vmstate_nrf52_saadc = {
    .name = TYPE_NRF52_SAADC,
    .version_id = 1,
    .minimum_version_id = 1,
    .fields = (const VMStateField[]) {
        VMSTATE_UINT32(inten, NRF52SAADCState),
        VMSTATE_UINT32_ARRAY(regs, NRF52SAADCState, NRF52_SAADC_NUM_REGS),
        VMSTATE_END_OF_LIST()
    }
};

static const Property nrf52_saadc_properties[] = {
    DEFINE_PROP_LINK("memory", NRF52SAADCState, memory, TYPE_MEMORY_REGION,
                     MemoryRegion *),
    DEFINE_PROP_UINT32("input-microvolts", NRF52SAADCState, input_microvolts,
                       0),
};

static void nrf52_saadc_init(Object *obj)
{
    NRF52SAADCState *s = NRF52_SAADC(obj);

    memory_region_init_io(&s->mmio, obj, &nrf52_saadc_ops, s,
                          TYPE_NRF52_SAADC, sizeof(s->regs));
    sysbus_init_mmio(SYS_BUS_DEVICE(obj), &s->mmio);
    sysbus_init_irq(SYS_BUS_DEVICE(obj), &s->irq);
}

static void nrf52_saadc_class_init(ObjectClass *klass, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);

    RESETTABLE_CLASS(klass)->phases.hold = nrf52_saadc_reset_hold;
    dc->realize = nrf52_saadc_realize;
    dc->vmsd = &vmstate_nrf52_saadc;
    dc->desc = "nRF52 analog-to-digital converter";
    device_class_set_props(dc, nrf52_saadc_properties);
}

static const TypeInfo nrf52_saadc_types[] = {
    {
        .name = TYPE_NRF52_SAADC,
        .parent = TYPE_SYS_BUS_DEVICE,
        .instance_size = sizeof(NRF52SAADCState),
        .instance_init = nrf52_saadc_init,
        .class_init = nrf52_saadc_class_init,
    },
};

DEFINE_TYPES(nrf52_saadc_types)
