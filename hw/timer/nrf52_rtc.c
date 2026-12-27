/*
 * Nordic Semiconductor nRF52 real-time counter (RTC)
 *
 * nRF52832 Product Specification v1.4, chapter 25
 *
 * A 24-bit counter clocked by the 32.768 kHz LFCLK through a 12-bit prescaler.
 * As in hardware, events only occur while enabled in INTEN or EVTEN.
 * Routing events through PPI is not modelled.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "hw/arm/nrf52.h"
#include "hw/core/irq.h"
#include "hw/timer/nrf52_rtc.h"
#include "migration/vmstate.h"
#include "qemu/log.h"
#include "qemu/timer.h"

#define TASK_START              0x000
#define TASK_STOP               0x004
#define TASK_CLEAR              0x008
#define TASK_TRIGOVRFLW         0x00C
#define EVENT_FIRST             0x100
#define EVENT_LAST              0x14C
#define REG_INTENSET            0x304
#define REG_INTENCLR            0x308
#define REG_EVTEN               0x340
#define REG_EVTENSET            0x344
#define REG_EVTENCLR            0x348
#define REG_COUNTER             0x504
#define REG_PRESCALER           0x508
#define REG_CC_FIRST            0x540
#define REG_CC_LAST             0x54C

#define EVENT_TICK              BIT(0)
#define EVENT_OVRFLW            BIT(1)
#define EVENT_COMPARE(n)        BIT(16 + (n))
#define EVENT_MASK              0x000F0003

#define HOLD_NS                 (100 * SCALE_MS)

#define COUNTER_BITS            24
#define COUNTER_PERIOD          BIT_ULL(COUNTER_BITS)
#define COUNTER_MASK            (COUNTER_PERIOD - 1)

/*
 * Tickless firmware such as the FreeRTOS nRF52 port trusts that sleeping until
 * a compare event never overshoots by a whole tick, and may sleep forever if it
 * does. Hosts often wake us milliseconds late. So the counter waits at each
 * enabled event until the guest acknowledges the interrupt, for at most
 * HOLD_NS, then runs at up to twice its normal speed until it catches up.
 */
static uint64_t nrf52_rtc_advance(NRF52RTCState *s, uint64_t delta_ns)
{
    if (s->events & s->inten) {
        return delta_ns > HOLD_NS ? delta_ns - HOLD_NS : 0;
    }
    return MIN(delta_ns * 2, delta_ns + s->lag_ns);
}

static uint64_t nrf52_rtc_ticks(NRF52RTCState *s)
{
    return s->base_ticks +
           muldiv64(s->elapsed_ns, NRF52_LFCLK_HZ, NANOSECONDS_PER_SECOND) /
           (s->prescaler + 1);
}

/* First tick after @ticks at which the counter reads @value */
static uint64_t nrf52_rtc_next(uint64_t ticks, uint32_t value)
{
    return ticks + 1 + ((value - ticks - 1) & COUNTER_MASK);
}

static void nrf52_rtc_sync(NRF52RTCState *s)
{
    int64_t clock_ns = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);
    uint32_t enabled = s->inten | s->evten;
    uint64_t now;

    if (s->running) {
        uint64_t delta_ns = clock_ns - s->synced_ns;
        uint64_t advance_ns = MIN(nrf52_rtc_advance(s, delta_ns),
                                  s->deadline_ns - s->elapsed_ns);

        s->elapsed_ns += advance_ns;
        s->lag_ns += delta_ns - advance_ns;
    }
    s->synced_ns = clock_ns;

    now = nrf52_rtc_ticks(s);
    if (now > s->seen_ticks) {
        s->events |= enabled & EVENT_TICK;
        if (nrf52_rtc_next(s->seen_ticks, 0) <= now) {
            s->events |= enabled & EVENT_OVRFLW;
        }
        for (unsigned i = 0; i < NRF52_RTC_NUM_CC; i++) {
            if (nrf52_rtc_next(s->seen_ticks, s->cc[i]) <= now) {
                s->events |= enabled & EVENT_COMPARE(i);
            }
        }
        s->seen_ticks = now;
    }
}

static void nrf52_rtc_update(NRF52RTCState *s)
{
    /* An event already pending cannot become any more so */
    uint32_t awaited = (s->inten | s->evten) & ~s->events;
    uint64_t next = UINT64_MAX;

    qemu_set_irq(s->irq, !!(s->events & s->inten));

    if (awaited & EVENT_TICK) {
        next = s->seen_ticks + 1;
    }
    if (awaited & EVENT_OVRFLW) {
        next = MIN(next, nrf52_rtc_next(s->seen_ticks, 0));
    }
    for (unsigned i = 0; i < NRF52_RTC_NUM_CC; i++) {
        if (awaited & EVENT_COMPARE(i)) {
            next = MIN(next, nrf52_rtc_next(s->seen_ticks, s->cc[i]));
        }
    }

    if (s->running && next != UINT64_MAX) {
        uint64_t wait_ns;

        s->deadline_ns = muldiv64_round_up((next - s->base_ticks) *
                                           (s->prescaler + 1),
                                           NANOSECONDS_PER_SECOND,
                                           NRF52_LFCLK_HZ);
        wait_ns = s->deadline_ns - s->elapsed_ns;
        if (s->events & s->inten) {
            wait_ns += HOLD_NS;
        } else {
            wait_ns -= MIN(wait_ns / 2, s->lag_ns);
        }
        timer_mod(s->timer, s->synced_ns + wait_ns);
    } else {
        s->deadline_ns = UINT64_MAX;
        timer_del(s->timer);
    }
}

static void nrf52_rtc_expire(void *opaque)
{
    NRF52RTCState *s = opaque;

    nrf52_rtc_sync(s);
    nrf52_rtc_update(s);
}

static void nrf52_rtc_set_ticks(NRF52RTCState *s, uint64_t ticks)
{
    s->base_ticks = ticks;
    s->seen_ticks = ticks;
    s->elapsed_ns = 0;
}

/* EVENTS_COMPARE[n] sits at 0x140 + 4n, matching INTEN bit 16 + n */
static uint32_t nrf52_rtc_event_bit(hwaddr offset)
{
    return BIT((offset - EVENT_FIRST) / 4) & EVENT_MASK;
}

static uint64_t nrf52_rtc_read(void *opaque, hwaddr offset, unsigned size)
{
    NRF52RTCState *s = opaque;

    nrf52_rtc_sync(s);

    switch (offset) {
    case TASK_START ... TASK_TRIGOVRFLW:
        return 0;
    case EVENT_FIRST ... EVENT_LAST:
        return !!(s->events & nrf52_rtc_event_bit(offset));
    case REG_INTENSET:
    case REG_INTENCLR:
        return s->inten;
    case REG_EVTEN:
    case REG_EVTENSET:
    case REG_EVTENCLR:
        return s->evten;
    case REG_COUNTER:
        return s->seen_ticks & COUNTER_MASK;
    case REG_PRESCALER:
        return s->prescaler;
    case REG_CC_FIRST ... REG_CC_LAST:
        return s->cc[(offset - REG_CC_FIRST) / 4];
    default:
        qemu_log_mask(LOG_GUEST_ERROR, "%s: bad offset 0x%" HWADDR_PRIx "\n",
                      __func__, offset);
        return 0;
    }
}

static void nrf52_rtc_write(void *opaque, hwaddr offset, uint64_t value,
                            unsigned size)
{
    NRF52RTCState *s = opaque;

    nrf52_rtc_sync(s);

    switch (offset) {
    case TASK_START:
        if ((value & 1) && !s->running) {
            s->running = true;
        }
        break;
    case TASK_STOP:
        if (value & 1) {
            nrf52_rtc_set_ticks(s, s->seen_ticks);
            s->lag_ns = 0;
            s->running = false;
        }
        break;
    case TASK_CLEAR:
        if (value & 1) {
            nrf52_rtc_set_ticks(s, 0);
        }
        break;
    case TASK_TRIGOVRFLW:
        if (value & 1) {
            nrf52_rtc_set_ticks(s, 0xFFFFF0);
        }
        break;
    case EVENT_FIRST ... EVENT_LAST:
        if (!(value & 1)) {
            s->events &= ~nrf52_rtc_event_bit(offset);
        }
        break;
    case REG_INTENSET:
        s->inten |= value & EVENT_MASK;
        break;
    case REG_INTENCLR:
        s->inten &= ~value;
        break;
    case REG_EVTEN:
        s->evten = value & EVENT_MASK;
        break;
    case REG_EVTENSET:
        s->evten |= value & EVENT_MASK;
        break;
    case REG_EVTENCLR:
        s->evten &= ~value;
        break;
    case REG_PRESCALER:
        if (s->running) {
            qemu_log_mask(LOG_GUEST_ERROR,
                          "%s: PRESCALER is read-only while running\n",
                          __func__);
        } else {
            s->prescaler = value & 0xFFF;
        }
        break;
    case REG_CC_FIRST ... REG_CC_LAST:
        s->cc[(offset - REG_CC_FIRST) / 4] = value & COUNTER_MASK;
        break;
    default:
        qemu_log_mask(LOG_GUEST_ERROR, "%s: bad offset 0x%" HWADDR_PRIx "\n",
                      __func__, offset);
    }

    nrf52_rtc_update(s);
}

static const MemoryRegionOps nrf52_rtc_ops = {
    .read = nrf52_rtc_read,
    .write = nrf52_rtc_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .impl.min_access_size = 4,
    .impl.max_access_size = 4,
};

static void nrf52_rtc_reset_hold(Object *obj, ResetType type)
{
    NRF52RTCState *s = NRF52_RTC(obj);

    s->events = 0;
    s->inten = 0;
    s->evten = 0;
    s->prescaler = 0;
    memset(s->cc, 0, sizeof(s->cc));
    s->running = false;
    s->synced_ns = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);
    s->lag_ns = 0;
    nrf52_rtc_set_ticks(s, 0);
    nrf52_rtc_update(s);
}

static const VMStateDescription vmstate_nrf52_rtc = {
    .name = TYPE_NRF52_RTC,
    .version_id = 1,
    .minimum_version_id = 1,
    .fields = (const VMStateField[]) {
        VMSTATE_TIMER_PTR(timer, NRF52RTCState),
        VMSTATE_UINT32(events, NRF52RTCState),
        VMSTATE_UINT32(inten, NRF52RTCState),
        VMSTATE_UINT32(evten, NRF52RTCState),
        VMSTATE_UINT32(prescaler, NRF52RTCState),
        VMSTATE_UINT32_ARRAY(cc, NRF52RTCState, NRF52_RTC_NUM_CC),
        VMSTATE_BOOL(running, NRF52RTCState),
        VMSTATE_UINT64(base_ticks, NRF52RTCState),
        VMSTATE_UINT64(seen_ticks, NRF52RTCState),
        VMSTATE_UINT64(elapsed_ns, NRF52RTCState),
        VMSTATE_UINT64(deadline_ns, NRF52RTCState),
        VMSTATE_UINT64(lag_ns, NRF52RTCState),
        VMSTATE_INT64(synced_ns, NRF52RTCState),
        VMSTATE_END_OF_LIST()
    }
};

static void nrf52_rtc_init(Object *obj)
{
    NRF52RTCState *s = NRF52_RTC(obj);

    memory_region_init_io(&s->mmio, obj, &nrf52_rtc_ops, s, TYPE_NRF52_RTC,
                          NRF52_PERIPHERAL_SIZE);
    sysbus_init_mmio(SYS_BUS_DEVICE(obj), &s->mmio);
    sysbus_init_irq(SYS_BUS_DEVICE(obj), &s->irq);
    s->timer = timer_new_ns(QEMU_CLOCK_VIRTUAL, nrf52_rtc_expire, s);
}

static void nrf52_rtc_finalize(Object *obj)
{
    timer_free(NRF52_RTC(obj)->timer);
}

static void nrf52_rtc_class_init(ObjectClass *klass, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);

    RESETTABLE_CLASS(klass)->phases.hold = nrf52_rtc_reset_hold;
    dc->vmsd = &vmstate_nrf52_rtc;
    dc->desc = "nRF52 real-time counter";
}

static const TypeInfo nrf52_rtc_types[] = {
    {
        .name = TYPE_NRF52_RTC,
        .parent = TYPE_SYS_BUS_DEVICE,
        .instance_size = sizeof(NRF52RTCState),
        .instance_init = nrf52_rtc_init,
        .instance_finalize = nrf52_rtc_finalize,
        .class_init = nrf52_rtc_class_init,
    },
};

DEFINE_TYPES(nrf52_rtc_types)
