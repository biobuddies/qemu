/*
 * Nordic Semiconductor nRF52 I2C master with EasyDMA (TWIM)
 *
 * nRF52832 Product Specification v1.4, chapter 33
 *
 * Transfers complete instantly. Pin selection, clock rate and EasyDMA array
 * lists are ignored.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "hw/arm/nrf52.h"
#include "hw/core/irq.h"
#include "hw/core/qdev-properties.h"
#include "hw/i2c/nrf52_twim.h"
#include "migration/vmstate.h"
#include "qapi/error.h"
#include "qemu/log.h"

#define TASK_STARTRX            0x000
#define TASK_STARTTX            0x008
#define TASK_STOP               0x014
#define TASK_SUSPEND            0x01C
#define TASK_RESUME             0x020
#define EVENT_FIRST             0x100
#define EVENT_STOPPED           0x104
#define EVENT_ERROR             0x124
#define EVENT_SUSPENDED         0x148
#define EVENT_RXSTARTED         0x14C
#define EVENT_TXSTARTED         0x150
#define EVENT_LASTRX            0x15C
#define EVENT_LASTTX            0x160
#define REG_SHORTS              0x200
#define REG_INTENSET            0x304
#define REG_INTENCLR            0x308
#define REG_ERRORSRC            0x4C4
#define REG_ENABLE              0x500
#define REG_RXD_PTR             0x534
#define REG_RXD_MAXCNT          0x538
#define REG_RXD_AMOUNT          0x53C
#define REG_TXD_PTR             0x544
#define REG_TXD_MAXCNT          0x548
#define REG_TXD_AMOUNT          0x54C
#define REG_ADDRESS             0x588

#define SHORT_LASTTX_STARTRX    BIT(7)
#define SHORT_LASTTX_SUSPEND    BIT(8)
#define SHORT_LASTTX_STOP       BIT(9)
#define SHORT_LASTRX_STARTTX    BIT(10)
#define SHORT_LASTRX_STOP       BIT(12)

#define ERRORSRC_ANACK          BIT(1)
#define ERRORSRC_DNACK          BIT(2)

#define ENABLE_TWIM             6

#define REG(s, offset) ((s)->regs[(offset) / 4])

static void nrf52_twim_update_irq(NRF52TWIMState *s)
{
    uint32_t events = 0;

    for (unsigned i = 0; i <= (EVENT_LASTTX - EVENT_FIRST) / 4; i++) {
        events |= REG(s, EVENT_FIRST + i * 4) << i;
    }
    qemu_set_irq(s->irq, !!(events & s->inten));
}

static void nrf52_twim_error(NRF52TWIMState *s, uint32_t source)
{
    REG(s, REG_ERRORSRC) |= source;
    REG(s, EVENT_ERROR) = 1;
}

static void nrf52_twim_stop(NRF52TWIMState *s)
{
    i2c_end_transfer(s->bus);
    REG(s, EVENT_STOPPED) = 1;
}

static bool nrf52_twim_enabled(NRF52TWIMState *s)
{
    if (REG(s, REG_ENABLE) != ENABLE_TWIM) {
        qemu_log_mask(LOG_GUEST_ERROR, "nrf52-twim: TWIM is disabled\n");
        return false;
    }
    return true;
}

static bool nrf52_twim_receive(NRF52TWIMState *s)
{
    uint8_t buffer[UINT8_MAX];
    /* MAXCNT is 8 bits wide on the nRF52832 */
    uint32_t count = REG(s, REG_RXD_MAXCNT) & 0xFF;

    REG(s, REG_RXD_AMOUNT) = 0;
    if (i2c_start_recv(s->bus, REG(s, REG_ADDRESS) & 0x7F)) {
        nrf52_twim_error(s, ERRORSRC_ANACK);
        return false;
    }
    REG(s, EVENT_RXSTARTED) = 1;
    for (unsigned i = 0; i < count; i++) {
        buffer[i] = i2c_recv(s->bus);
    }
    address_space_write(&s->as, REG(s, REG_RXD_PTR), MEMTXATTRS_UNSPECIFIED,
                        buffer, count);
    REG(s, REG_RXD_AMOUNT) = count;
    REG(s, EVENT_LASTRX) = 1;
    return true;
}

static bool nrf52_twim_send(NRF52TWIMState *s)
{
    uint8_t buffer[UINT8_MAX];
    uint32_t count = REG(s, REG_TXD_MAXCNT) & 0xFF;

    if (count && REG(s, REG_TXD_PTR) < NRF52_SRAM_BASE) {
        qemu_log_mask(LOG_GUEST_ERROR,
                      "%s: EasyDMA cannot read flash at 0x%" PRIx32 "\n",
                      __func__, REG(s, REG_TXD_PTR));
    }

    REG(s, REG_TXD_AMOUNT) = 0;
    if (i2c_start_send(s->bus, REG(s, REG_ADDRESS) & 0x7F)) {
        nrf52_twim_error(s, ERRORSRC_ANACK);
        return false;
    }
    REG(s, EVENT_TXSTARTED) = 1;
    address_space_read(&s->as, REG(s, REG_TXD_PTR), MEMTXATTRS_UNSPECIFIED,
                       buffer, count);
    for (unsigned i = 0; i < count; i++) {
        if (i2c_send(s->bus, buffer[i])) {
            nrf52_twim_error(s, ERRORSRC_DNACK);
            return false;
        }
        REG(s, REG_TXD_AMOUNT)++;
    }
    REG(s, EVENT_LASTTX) = 1;
    return true;
}

static void nrf52_twim_start(NRF52TWIMState *s, bool receive)
{
    uint32_t shorts = REG(s, REG_SHORTS);

    if (!nrf52_twim_enabled(s) ||
        !(receive ? nrf52_twim_receive(s) : nrf52_twim_send(s))) {
        return;
    }

    /* Follow one hop: LASTTX to STARTRX and back again would never end */
    if (receive && (shorts & SHORT_LASTRX_STARTTX)) {
        receive = false;
        if (!nrf52_twim_send(s)) {
            return;
        }
    } else if (!receive && (shorts & SHORT_LASTTX_STARTRX)) {
        receive = true;
        if (!nrf52_twim_receive(s)) {
            return;
        }
    }

    if (shorts & (receive ? SHORT_LASTRX_STOP : SHORT_LASTTX_STOP)) {
        nrf52_twim_stop(s);
    } else if (!receive && (shorts & SHORT_LASTTX_SUSPEND)) {
        REG(s, EVENT_SUSPENDED) = 1;
    }
}

static uint64_t nrf52_twim_read(void *opaque, hwaddr offset, unsigned size)
{
    NRF52TWIMState *s = opaque;

    switch (offset) {
    case REG_INTENSET:
    case REG_INTENCLR:
        return s->inten;
    default:
        return REG(s, offset);
    }
}

static void nrf52_twim_write(void *opaque, hwaddr offset, uint64_t value,
                             unsigned size)
{
    NRF52TWIMState *s = opaque;

    switch (offset) {
    case TASK_STARTRX:
    case TASK_STARTTX:
        if (value & 1) {
            nrf52_twim_start(s, offset == TASK_STARTRX);
        }
        break;
    case TASK_STOP:
        if (value & 1) {
            nrf52_twim_stop(s);
        }
        break;
    case TASK_SUSPEND:
        if (value & 1) {
            REG(s, EVENT_SUSPENDED) = 1;
        }
        break;
    case TASK_RESUME:
        break;
    case EVENT_FIRST ... EVENT_LASTTX:
        REG(s, offset) = value & 1;
        break;
    case REG_INTENSET:
        s->inten |= value;
        break;
    case REG_INTENCLR:
        s->inten &= ~value;
        break;
    case REG_ERRORSRC:
        REG(s, offset) &= ~value;
        break;
    default:
        REG(s, offset) = value;
    }
    nrf52_twim_update_irq(s);
}

static const MemoryRegionOps nrf52_twim_ops = {
    .read = nrf52_twim_read,
    .write = nrf52_twim_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .impl.min_access_size = 4,
    .impl.max_access_size = 4,
};

static void nrf52_twim_reset_hold(Object *obj, ResetType type)
{
    NRF52TWIMState *s = NRF52_TWIM(obj);

    s->inten = 0;
    memset(s->regs, 0, sizeof(s->regs));
    qemu_irq_lower(s->irq);
}

static void nrf52_twim_realize(DeviceState *dev, Error **errp)
{
    NRF52TWIMState *s = NRF52_TWIM(dev);

    if (!s->memory) {
        error_setg(errp, "memory property was not set");
        return;
    }
    address_space_init(&s->as, s->memory, TYPE_NRF52_TWIM);
}

static const VMStateDescription vmstate_nrf52_twim = {
    .name = TYPE_NRF52_TWIM,
    .version_id = 1,
    .minimum_version_id = 1,
    .fields = (const VMStateField[]) {
        VMSTATE_UINT32(inten, NRF52TWIMState),
        VMSTATE_UINT32_ARRAY(regs, NRF52TWIMState, NRF52_TWIM_NUM_REGS),
        VMSTATE_END_OF_LIST()
    }
};

static const Property nrf52_twim_properties[] = {
    DEFINE_PROP_LINK("memory", NRF52TWIMState, memory, TYPE_MEMORY_REGION,
                     MemoryRegion *),
};

static void nrf52_twim_init(Object *obj)
{
    NRF52TWIMState *s = NRF52_TWIM(obj);

    memory_region_init_io(&s->mmio, obj, &nrf52_twim_ops, s, TYPE_NRF52_TWIM,
                          sizeof(s->regs));
    sysbus_init_mmio(SYS_BUS_DEVICE(obj), &s->mmio);
    sysbus_init_irq(SYS_BUS_DEVICE(obj), &s->irq);
    s->bus = i2c_init_bus(DEVICE(obj), "i2c");
}

static void nrf52_twim_class_init(ObjectClass *klass, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);

    RESETTABLE_CLASS(klass)->phases.hold = nrf52_twim_reset_hold;
    dc->realize = nrf52_twim_realize;
    dc->vmsd = &vmstate_nrf52_twim;
    dc->desc = "nRF52 I2C master with EasyDMA";
    device_class_set_props(dc, nrf52_twim_properties);
}

static const TypeInfo nrf52_twim_types[] = {
    {
        .name = TYPE_NRF52_TWIM,
        .parent = TYPE_SYS_BUS_DEVICE,
        .instance_size = sizeof(NRF52TWIMState),
        .instance_init = nrf52_twim_init,
        .class_init = nrf52_twim_class_init,
    },
};

DEFINE_TYPES(nrf52_twim_types)
