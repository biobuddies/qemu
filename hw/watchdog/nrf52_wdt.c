/*
 * Nordic Semiconductor nRF52 watchdog timer (WDT)
 *
 * nRF52832 Product Specification v1.4, chapter 36
 *
 * CONFIG, which can pause the watchdog during sleep or debug, is stored only.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "hw/arm/nrf52.h"
#include "hw/core/irq.h"
#include "hw/watchdog/nrf52_wdt.h"
#include "migration/vmstate.h"
#include "qemu/log.h"
#include "qemu/timer.h"
#include "system/watchdog.h"

#define TASK_START              0x000
#define EVENT_TIMEOUT           0x100
#define REG_INTENSET            0x304
#define REG_INTENCLR            0x308
#define REG_RUNSTATUS           0x400
#define REG_REQSTATUS           0x404
#define REG_CRV                 0x504
#define REG_RREN                0x508
#define REG_CONFIG              0x50C
#define REG_RR_FIRST            0x600
#define REG_RR_LAST             0x61C

#define RELOAD_VALUE            0x6E524635

static void nrf52_wdt_reload(NRF52WDTState *s)
{
    s->reqstatus = s->rren;
    timer_mod(s->timer, qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) +
              muldiv64((uint64_t)s->crv + 1, NANOSECONDS_PER_SECOND,
                       NRF52_LFCLK_HZ));
}

static void nrf52_wdt_expire(void *opaque)
{
    NRF52WDTState *s = opaque;

    s->timeout = true;
    qemu_set_irq(s->irq, s->inten & 1);
    qemu_irq_pulse(s->reset);
    watchdog_perform_action();
}

static uint64_t nrf52_wdt_read(void *opaque, hwaddr offset, unsigned size)
{
    NRF52WDTState *s = opaque;

    switch (offset) {
    case TASK_START:
        return 0;
    case EVENT_TIMEOUT:
        return s->timeout;
    case REG_INTENSET:
    case REG_INTENCLR:
        return s->inten;
    case REG_RUNSTATUS:
        return s->running;
    case REG_REQSTATUS:
        return s->reqstatus;
    case REG_CRV:
        return s->crv;
    case REG_RREN:
        return s->rren;
    case REG_CONFIG:
        return s->config;
    default:
        qemu_log_mask(LOG_GUEST_ERROR, "%s: bad offset 0x%" HWADDR_PRIx "\n",
                      __func__, offset);
        return 0;
    }
}

static void nrf52_wdt_write(void *opaque, hwaddr offset, uint64_t value,
                            unsigned size)
{
    NRF52WDTState *s = opaque;

    switch (offset) {
    case TASK_START:
        if ((value & 1) && !s->running) {
            s->running = true;
            nrf52_wdt_reload(s);
        }
        break;
    case EVENT_TIMEOUT:
        s->timeout = value & 1;
        break;
    case REG_INTENSET:
        s->inten |= value & 1;
        break;
    case REG_INTENCLR:
        s->inten &= ~value;
        break;
    case REG_CRV:
    case REG_RREN:
    case REG_CONFIG:
        if (s->running) {
            qemu_log_mask(LOG_GUEST_ERROR,
                          "%s: configuration is locked while running\n",
                          __func__);
        } else if (offset == REG_CRV) {
            s->crv = MAX(value, 0xF);
        } else if (offset == REG_RREN) {
            s->rren = value & 0xFF;
        } else {
            s->config = value;
        }
        break;
    case REG_RR_FIRST ... REG_RR_LAST:
        if (value == RELOAD_VALUE && s->running) {
            s->reqstatus &= ~BIT((offset - REG_RR_FIRST) / 4);
            if (!s->reqstatus) {
                nrf52_wdt_reload(s);
            }
        }
        break;
    default:
        qemu_log_mask(LOG_GUEST_ERROR, "%s: bad offset 0x%" HWADDR_PRIx "\n",
                      __func__, offset);
    }
    qemu_set_irq(s->irq, s->timeout && (s->inten & 1));
}

static const MemoryRegionOps nrf52_wdt_ops = {
    .read = nrf52_wdt_read,
    .write = nrf52_wdt_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .impl.min_access_size = 4,
    .impl.max_access_size = 4,
};

static void nrf52_wdt_reset_hold(Object *obj, ResetType type)
{
    NRF52WDTState *s = NRF52_WDT(obj);

    timer_del(s->timer);
    s->timeout = false;
    s->running = false;
    s->inten = 0;
    s->crv = UINT32_MAX;
    s->rren = 1;
    s->config = 1;
    s->reqstatus = 1;
    qemu_irq_lower(s->irq);
}

static const VMStateDescription vmstate_nrf52_wdt = {
    .name = TYPE_NRF52_WDT,
    .version_id = 1,
    .minimum_version_id = 1,
    .fields = (const VMStateField[]) {
        VMSTATE_TIMER_PTR(timer, NRF52WDTState),
        VMSTATE_BOOL(timeout, NRF52WDTState),
        VMSTATE_BOOL(running, NRF52WDTState),
        VMSTATE_UINT32(inten, NRF52WDTState),
        VMSTATE_UINT32(crv, NRF52WDTState),
        VMSTATE_UINT32(rren, NRF52WDTState),
        VMSTATE_UINT32(config, NRF52WDTState),
        VMSTATE_UINT32(reqstatus, NRF52WDTState),
        VMSTATE_END_OF_LIST()
    }
};

static void nrf52_wdt_init(Object *obj)
{
    NRF52WDTState *s = NRF52_WDT(obj);

    memory_region_init_io(&s->mmio, obj, &nrf52_wdt_ops, s, TYPE_NRF52_WDT,
                          NRF52_PERIPHERAL_SIZE);
    sysbus_init_mmio(SYS_BUS_DEVICE(obj), &s->mmio);
    sysbus_init_irq(SYS_BUS_DEVICE(obj), &s->irq);
    qdev_init_gpio_out_named(DEVICE(obj), &s->reset, "reset", 1);
    s->timer = timer_new_ns(QEMU_CLOCK_VIRTUAL, nrf52_wdt_expire, s);
}

static void nrf52_wdt_finalize(Object *obj)
{
    timer_free(NRF52_WDT(obj)->timer);
}

static void nrf52_wdt_class_init(ObjectClass *klass, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);

    RESETTABLE_CLASS(klass)->phases.hold = nrf52_wdt_reset_hold;
    dc->vmsd = &vmstate_nrf52_wdt;
    dc->desc = "nRF52 watchdog timer";
    set_bit(DEVICE_CATEGORY_WATCHDOG, dc->categories);
}

static const TypeInfo nrf52_wdt_types[] = {
    {
        .name = TYPE_NRF52_WDT,
        .parent = TYPE_SYS_BUS_DEVICE,
        .instance_size = sizeof(NRF52WDTState),
        .instance_init = nrf52_wdt_init,
        .instance_finalize = nrf52_wdt_finalize,
        .class_init = nrf52_wdt_class_init,
    },
};

DEFINE_TYPES(nrf52_wdt_types)
