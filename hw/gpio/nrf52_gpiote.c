/*
 * Nordic Semiconductor nRF52 GPIO tasks and events (GPIOTE)
 *
 * nRF52832 Product Specification v1.4, chapter 21
 *
 * Models the PORT event. The eight per-pin channels only store their
 * configuration: they neither raise IN events nor drive pins.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "hw/arm/nrf52.h"
#include "hw/core/irq.h"
#include "hw/gpio/nrf52_gpiote.h"
#include "migration/vmstate.h"
#include "qemu/log.h"

#define TASK_FIRST              0x000
#define TASK_LAST               0x07C
#define EVENT_FIRST             0x100
#define EVENT_PORT              0x17C
#define REG_INTENSET            0x304
#define REG_INTENCLR            0x308
#define REG_CONFIG_FIRST        0x510
#define REG_CONFIG_LAST         0x52C

#define INT_PORT                BIT(31)

static void nrf52_gpiote_update_irq(NRF52GPIOTEState *s)
{
    qemu_set_irq(s->irq, !!(s->events & s->inten));
}

static void nrf52_gpiote_detect(void *opaque, int n, int level)
{
    NRF52GPIOTEState *s = opaque;

    if (level && !s->detect) {
        s->events |= INT_PORT;
        nrf52_gpiote_update_irq(s);
    }
    s->detect = level;
}

static uint64_t nrf52_gpiote_read(void *opaque, hwaddr offset, unsigned size)
{
    NRF52GPIOTEState *s = opaque;

    switch (offset) {
    case TASK_FIRST ... TASK_LAST:
        return 0;
    case EVENT_FIRST ... EVENT_PORT:
        return !!(s->events & BIT((offset - EVENT_FIRST) / 4));
    case REG_INTENSET:
    case REG_INTENCLR:
        return s->inten;
    case REG_CONFIG_FIRST ... REG_CONFIG_LAST:
        return s->config[(offset - REG_CONFIG_FIRST) / 4];
    default:
        qemu_log_mask(LOG_GUEST_ERROR, "%s: bad offset 0x%" HWADDR_PRIx "\n",
                      __func__, offset);
        return 0;
    }
}

static void nrf52_gpiote_write(void *opaque, hwaddr offset, uint64_t value,
                               unsigned size)
{
    NRF52GPIOTEState *s = opaque;

    switch (offset) {
    case TASK_FIRST ... TASK_LAST:
        qemu_log_mask(LOG_UNIMP, "%s: task 0x%" HWADDR_PRIx "\n",
                      __func__, offset);
        break;
    case EVENT_FIRST ... EVENT_PORT:
        if (!(value & 1)) {
            s->events &= ~BIT((offset - EVENT_FIRST) / 4);
        }
        break;
    case REG_INTENSET:
        s->inten |= value;
        break;
    case REG_INTENCLR:
        s->inten &= ~value;
        break;
    case REG_CONFIG_FIRST ... REG_CONFIG_LAST:
        s->config[(offset - REG_CONFIG_FIRST) / 4] = value;
        break;
    default:
        qemu_log_mask(LOG_GUEST_ERROR, "%s: bad offset 0x%" HWADDR_PRIx "\n",
                      __func__, offset);
    }
    nrf52_gpiote_update_irq(s);
}

static const MemoryRegionOps nrf52_gpiote_ops = {
    .read = nrf52_gpiote_read,
    .write = nrf52_gpiote_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .impl.min_access_size = 4,
    .impl.max_access_size = 4,
};

static void nrf52_gpiote_reset_hold(Object *obj, ResetType type)
{
    NRF52GPIOTEState *s = NRF52_GPIOTE(obj);

    s->detect = false;
    s->events = 0;
    s->inten = 0;
    memset(s->config, 0, sizeof(s->config));
    nrf52_gpiote_update_irq(s);
}

static const VMStateDescription vmstate_nrf52_gpiote = {
    .name = TYPE_NRF52_GPIOTE,
    .version_id = 1,
    .minimum_version_id = 1,
    .fields = (const VMStateField[]) {
        VMSTATE_BOOL(detect, NRF52GPIOTEState),
        VMSTATE_UINT32(events, NRF52GPIOTEState),
        VMSTATE_UINT32(inten, NRF52GPIOTEState),
        VMSTATE_UINT32_ARRAY(config, NRF52GPIOTEState,
                             NRF52_GPIOTE_NUM_CHANNELS),
        VMSTATE_END_OF_LIST()
    }
};

static void nrf52_gpiote_init(Object *obj)
{
    NRF52GPIOTEState *s = NRF52_GPIOTE(obj);

    memory_region_init_io(&s->mmio, obj, &nrf52_gpiote_ops, s,
                          TYPE_NRF52_GPIOTE, NRF52_PERIPHERAL_SIZE);
    sysbus_init_mmio(SYS_BUS_DEVICE(obj), &s->mmio);
    sysbus_init_irq(SYS_BUS_DEVICE(obj), &s->irq);
    qdev_init_gpio_in_named(DEVICE(obj), nrf52_gpiote_detect, "detect", 1);
}

static void nrf52_gpiote_class_init(ObjectClass *klass, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);

    RESETTABLE_CLASS(klass)->phases.hold = nrf52_gpiote_reset_hold;
    dc->vmsd = &vmstate_nrf52_gpiote;
    dc->desc = "nRF52 GPIO tasks and events";
}

static const TypeInfo nrf52_gpiote_types[] = {
    {
        .name = TYPE_NRF52_GPIOTE,
        .parent = TYPE_SYS_BUS_DEVICE,
        .instance_size = sizeof(NRF52GPIOTEState),
        .instance_init = nrf52_gpiote_init,
        .class_init = nrf52_gpiote_class_init,
    },
};

DEFINE_TYPES(nrf52_gpiote_types)
