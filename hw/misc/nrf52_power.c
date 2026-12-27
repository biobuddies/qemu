/*
 * Nordic Semiconductor nRF52 CLOCK and POWER peripherals
 *
 * nRF52832 Product Specification v1.4, chapters 18 (POWER) and 19 (CLOCK)
 *
 * Oscillators start instantly. Power supply registers only store values.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "hw/core/irq.h"
#include "hw/misc/nrf52_power.h"
#include "migration/vmstate.h"
#include "qemu/log.h"
#include "system/runstate.h"

#define TASK_HFCLKSTART         0x000
#define TASK_HFCLKSTOP          0x004
#define TASK_LFCLKSTART         0x008
#define TASK_LFCLKSTOP          0x00C
#define TASK_CAL                0x010
#define TASK_CTSTART            0x014
#define TASK_CTSTOP             0x018
#define TASK_CONSTLAT           0x078
#define TASK_LOWPWR             0x07C
#define EVENT_FIRST             0x100
#define EVENT_HFCLKSTARTED      0x100
#define EVENT_LFCLKSTARTED      0x104
#define EVENT_DONE              0x10C
#define EVENT_LAST              0x118
#define REG_INTENSET            0x304
#define REG_INTENCLR            0x308
#define REG_RESETREAS           0x400
#define REG_HFCLKRUN            0x408
#define REG_HFCLKSTAT           0x40C
#define REG_LFCLKRUN            0x414
#define REG_LFCLKSTAT           0x418
#define REG_LFCLKSRCCOPY        0x41C
#define REG_SYSTEMOFF           0x500
#define REG_LFCLKSRC            0x518
#define REG_GPREGRET            0x51C
#define REG_GPREGRET2           0x520

#define RESETREAS_DOG           BIT(1)
#define RESETREAS_SREQ          BIT(2)

#define HFCLKSTAT_SRC_XTAL      BIT(0)
#define CLKSTAT_STATE_RUNNING   BIT(16)

#define REG(s, offset) ((s)->regs[(offset) / 4])

static void nrf52_power_update_irq(NRF52PowerState *s)
{
    uint32_t events = 0;

    for (unsigned i = 0; i <= (EVENT_LAST - EVENT_FIRST) / 4; i++) {
        events |= REG(s, EVENT_FIRST + i * 4) << i;
    }
    qemu_set_irq(s->irq, !!(events & s->inten));
}

static uint64_t nrf52_power_read(void *opaque, hwaddr offset, unsigned size)
{
    NRF52PowerState *s = opaque;

    switch (offset) {
    case TASK_HFCLKSTART ... EVENT_FIRST - 4:
        return 0;
    case REG_INTENSET:
    case REG_INTENCLR:
        return s->inten;
    case REG_RESETREAS:
        return s->resetreas;
    case REG_GPREGRET:
        return s->gpregret[0];
    case REG_GPREGRET2:
        return s->gpregret[1];
    default:
        return REG(s, offset);
    }
}

static void nrf52_power_task(NRF52PowerState *s, hwaddr offset)
{
    switch (offset) {
    case TASK_HFCLKSTART:
        REG(s, REG_HFCLKRUN) = 1;
        REG(s, REG_HFCLKSTAT) = CLKSTAT_STATE_RUNNING | HFCLKSTAT_SRC_XTAL;
        REG(s, EVENT_HFCLKSTARTED) = 1;
        break;
    case TASK_HFCLKSTOP:
        REG(s, REG_HFCLKRUN) = 0;
        /* The internal oscillator takes over */
        REG(s, REG_HFCLKSTAT) = CLKSTAT_STATE_RUNNING;
        break;
    case TASK_LFCLKSTART:
        REG(s, REG_LFCLKRUN) = 1;
        REG(s, REG_LFCLKSRCCOPY) = REG(s, REG_LFCLKSRC) & 3;
        REG(s, REG_LFCLKSTAT) = CLKSTAT_STATE_RUNNING |
                                REG(s, REG_LFCLKSRCCOPY);
        REG(s, EVENT_LFCLKSTARTED) = 1;
        break;
    case TASK_LFCLKSTOP:
        REG(s, REG_LFCLKRUN) = 0;
        REG(s, REG_LFCLKSTAT) = 0;
        break;
    case TASK_CAL:
        REG(s, EVENT_DONE) = 1;
        break;
    case TASK_CONSTLAT:
    case TASK_LOWPWR:
        break;
    case TASK_CTSTART:
    case TASK_CTSTOP:
    default:
        qemu_log_mask(LOG_UNIMP, "%s: task 0x%" HWADDR_PRIx "\n",
                      __func__, offset);
    }
}

static void nrf52_power_write(void *opaque, hwaddr offset, uint64_t value,
                              unsigned size)
{
    NRF52PowerState *s = opaque;

    switch (offset) {
    case TASK_HFCLKSTART ... EVENT_FIRST - 4:
        if (value & 1) {
            nrf52_power_task(s, offset);
        }
        break;
    case EVENT_FIRST ... EVENT_LAST:
        REG(s, offset) = value & 1;
        break;
    case REG_INTENSET:
        s->inten |= value;
        break;
    case REG_INTENCLR:
        s->inten &= ~value;
        break;
    case REG_RESETREAS:
        s->resetreas &= ~value;
        break;
    case REG_HFCLKRUN ... REG_LFCLKSRCCOPY:
        qemu_log_mask(LOG_GUEST_ERROR,
                      "%s: read-only register 0x%" HWADDR_PRIx "\n",
                      __func__, offset);
        break;
    case REG_SYSTEMOFF:
        if (value & 1) {
            qemu_system_shutdown_request(SHUTDOWN_CAUSE_GUEST_SHUTDOWN);
        }
        break;
    case REG_GPREGRET:
        s->gpregret[0] = value & 0xFF;
        break;
    case REG_GPREGRET2:
        s->gpregret[1] = value & 0xFF;
        break;
    default:
        REG(s, offset) = value;
    }
    nrf52_power_update_irq(s);
}

static const MemoryRegionOps nrf52_power_ops = {
    .read = nrf52_power_read,
    .write = nrf52_power_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .impl.min_access_size = 4,
    .impl.max_access_size = 4,
};

static void nrf52_power_sysreset(void *opaque, int n, int level)
{
    NRF52PowerState *s = opaque;

    if (level) {
        s->resetreas |= RESETREAS_SREQ;
        qemu_system_reset_request(SHUTDOWN_CAUSE_GUEST_RESET);
    }
}

static void nrf52_power_wdt_reset(void *opaque, int n, int level)
{
    NRF52PowerState *s = opaque;

    if (level) {
        s->resetreas |= RESETREAS_DOG;
    }
}

static void nrf52_power_reset_hold(Object *obj, ResetType type)
{
    NRF52PowerState *s = NRF52_POWER(obj);

    s->inten = 0;
    memset(s->regs, 0, sizeof(s->regs));
    REG(s, REG_HFCLKSTAT) = CLKSTAT_STATE_RUNNING;
    qemu_irq_lower(s->irq);
}

static const VMStateDescription vmstate_nrf52_power = {
    .name = TYPE_NRF52_POWER,
    .version_id = 1,
    .minimum_version_id = 1,
    .fields = (const VMStateField[]) {
        VMSTATE_UINT32(inten, NRF52PowerState),
        VMSTATE_UINT32_ARRAY(regs, NRF52PowerState, NRF52_POWER_NUM_REGS),
        VMSTATE_UINT32(resetreas, NRF52PowerState),
        VMSTATE_UINT32_ARRAY(gpregret, NRF52PowerState, 2),
        VMSTATE_END_OF_LIST()
    }
};

static void nrf52_power_init(Object *obj)
{
    NRF52PowerState *s = NRF52_POWER(obj);

    memory_region_init_io(&s->mmio, obj, &nrf52_power_ops, s,
                          TYPE_NRF52_POWER, sizeof(s->regs));
    sysbus_init_mmio(SYS_BUS_DEVICE(obj), &s->mmio);
    sysbus_init_irq(SYS_BUS_DEVICE(obj), &s->irq);
    qdev_init_gpio_in_named(DEVICE(obj), nrf52_power_sysreset, "sysreset", 1);
    qdev_init_gpio_in_named(DEVICE(obj), nrf52_power_wdt_reset, "wdt-reset", 1);
}

static void nrf52_power_class_init(ObjectClass *klass, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);

    RESETTABLE_CLASS(klass)->phases.hold = nrf52_power_reset_hold;
    dc->vmsd = &vmstate_nrf52_power;
    dc->desc = "nRF52 CLOCK and POWER";
}

static const TypeInfo nrf52_power_types[] = {
    {
        .name = TYPE_NRF52_POWER,
        .parent = TYPE_SYS_BUS_DEVICE,
        .instance_size = sizeof(NRF52PowerState),
        .instance_init = nrf52_power_init,
        .class_init = nrf52_power_class_init,
    },
};

DEFINE_TYPES(nrf52_power_types)
