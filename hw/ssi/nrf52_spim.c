/*
 * Nordic Semiconductor nRF52 SPI master with EasyDMA (SPIM)
 *
 * nRF52832 Product Specification v1.4, chapter 31
 *
 * Transfers complete instantly. Pin selection, clock rate, mode, bit order and
 * EasyDMA array lists are ignored.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "hw/arm/nrf52.h"
#include "hw/core/irq.h"
#include "hw/core/qdev-properties.h"
#include "hw/ssi/nrf52_spim.h"
#include "migration/vmstate.h"
#include "qapi/error.h"
#include "qemu/log.h"

#define TASK_START              0x010
#define TASK_STOP               0x014
#define TASK_SUSPEND            0x01C
#define TASK_RESUME             0x020
#define EVENT_FIRST             0x100
#define EVENT_STOPPED           0x104
#define EVENT_ENDRX             0x110
#define EVENT_END               0x118
#define EVENT_ENDTX             0x120
#define EVENT_STARTED           0x14C
#define REG_INTENSET            0x304
#define REG_INTENCLR            0x308
#define REG_ENABLE              0x500
#define REG_RXD_PTR             0x534
#define REG_RXD_MAXCNT          0x538
#define REG_RXD_AMOUNT          0x53C
#define REG_TXD_PTR             0x544
#define REG_TXD_MAXCNT          0x548
#define REG_TXD_AMOUNT          0x54C
#define REG_ORC                 0x5C0

#define ENABLE_SPIM             7

#define REG(s, offset) ((s)->regs[(offset) / 4])

static void nrf52_spim_update_irq(NRF52SPIMState *s)
{
    uint32_t events = 0;

    for (unsigned i = 0; i <= (EVENT_STARTED - EVENT_FIRST) / 4; i++) {
        events |= REG(s, EVENT_FIRST + i * 4) << i;
    }
    qemu_set_irq(s->irq, !!(events & s->inten));
}

static void nrf52_spim_start(NRF52SPIMState *s)
{
    uint8_t tx[UINT8_MAX], rx[UINT8_MAX];
    /* MAXCNT is 8 bits wide on the nRF52832 */
    uint32_t tx_count = REG(s, REG_TXD_MAXCNT) & 0xFF;
    uint32_t rx_count = REG(s, REG_RXD_MAXCNT) & 0xFF;

    if (REG(s, REG_ENABLE) != ENABLE_SPIM) {
        qemu_log_mask(LOG_GUEST_ERROR, "%s: SPIM is disabled\n", __func__);
        return;
    }
    if (tx_count && REG(s, REG_TXD_PTR) < NRF52_SRAM_BASE) {
        qemu_log_mask(LOG_GUEST_ERROR,
                      "%s: EasyDMA cannot read flash at 0x%" PRIx32 "\n",
                      __func__, REG(s, REG_TXD_PTR));
    }

    memset(tx, REG(s, REG_ORC), sizeof(tx));
    address_space_read(&s->as, REG(s, REG_TXD_PTR), MEMTXATTRS_UNSPECIFIED,
                       tx, tx_count);
    for (unsigned i = 0; i < MAX(tx_count, rx_count); i++) {
        rx[i] = ssi_transfer(s->bus, tx[i]);
    }
    address_space_write(&s->as, REG(s, REG_RXD_PTR), MEMTXATTRS_UNSPECIFIED,
                        rx, rx_count);

    REG(s, REG_TXD_AMOUNT) = tx_count;
    REG(s, REG_RXD_AMOUNT) = rx_count;
    REG(s, EVENT_STARTED) = 1;
    REG(s, EVENT_ENDRX) = 1;
    REG(s, EVENT_ENDTX) = 1;
    REG(s, EVENT_END) = 1;
}

static uint64_t nrf52_spim_read(void *opaque, hwaddr offset, unsigned size)
{
    NRF52SPIMState *s = opaque;

    switch (offset) {
    case REG_INTENSET:
    case REG_INTENCLR:
        return s->inten;
    default:
        return REG(s, offset);
    }
}

static void nrf52_spim_write(void *opaque, hwaddr offset, uint64_t value,
                             unsigned size)
{
    NRF52SPIMState *s = opaque;

    switch (offset) {
    case TASK_START:
        if (value & 1) {
            nrf52_spim_start(s);
        }
        break;
    case TASK_STOP:
        if (value & 1) {
            REG(s, EVENT_STOPPED) = 1;
        }
        break;
    case TASK_SUSPEND:
    case TASK_RESUME:
        break;
    case REG_INTENSET:
        s->inten |= value;
        break;
    case REG_INTENCLR:
        s->inten &= ~value;
        break;
    case EVENT_FIRST ... EVENT_STARTED:
        REG(s, offset) = value & 1;
        break;
    default:
        REG(s, offset) = value;
    }
    nrf52_spim_update_irq(s);
}

static const MemoryRegionOps nrf52_spim_ops = {
    .read = nrf52_spim_read,
    .write = nrf52_spim_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .impl.min_access_size = 4,
    .impl.max_access_size = 4,
};

static void nrf52_spim_reset_hold(Object *obj, ResetType type)
{
    NRF52SPIMState *s = NRF52_SPIM(obj);

    s->inten = 0;
    memset(s->regs, 0, sizeof(s->regs));
    qemu_irq_lower(s->irq);
}

static void nrf52_spim_realize(DeviceState *dev, Error **errp)
{
    NRF52SPIMState *s = NRF52_SPIM(dev);

    if (!s->memory) {
        error_setg(errp, "memory property was not set");
        return;
    }
    address_space_init(&s->as, s->memory, TYPE_NRF52_SPIM);
}

static const VMStateDescription vmstate_nrf52_spim = {
    .name = TYPE_NRF52_SPIM,
    .version_id = 1,
    .minimum_version_id = 1,
    .fields = (const VMStateField[]) {
        VMSTATE_UINT32(inten, NRF52SPIMState),
        VMSTATE_UINT32_ARRAY(regs, NRF52SPIMState, NRF52_SPIM_NUM_REGS),
        VMSTATE_END_OF_LIST()
    }
};

static const Property nrf52_spim_properties[] = {
    DEFINE_PROP_LINK("memory", NRF52SPIMState, memory, TYPE_MEMORY_REGION,
                     MemoryRegion *),
};

static void nrf52_spim_init(Object *obj)
{
    NRF52SPIMState *s = NRF52_SPIM(obj);

    memory_region_init_io(&s->mmio, obj, &nrf52_spim_ops, s, TYPE_NRF52_SPIM,
                          sizeof(s->regs));
    sysbus_init_mmio(SYS_BUS_DEVICE(obj), &s->mmio);
    sysbus_init_irq(SYS_BUS_DEVICE(obj), &s->irq);
    s->bus = ssi_create_bus(DEVICE(obj), "spi");
}

static void nrf52_spim_class_init(ObjectClass *klass, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);

    RESETTABLE_CLASS(klass)->phases.hold = nrf52_spim_reset_hold;
    dc->realize = nrf52_spim_realize;
    dc->vmsd = &vmstate_nrf52_spim;
    dc->desc = "nRF52 SPI master with EasyDMA";
    device_class_set_props(dc, nrf52_spim_properties);
}

static const TypeInfo nrf52_spim_types[] = {
    {
        .name = TYPE_NRF52_SPIM,
        .parent = TYPE_SYS_BUS_DEVICE,
        .instance_size = sizeof(NRF52SPIMState),
        .instance_init = nrf52_spim_init,
        .class_init = nrf52_spim_class_init,
    },
};

DEFINE_TYPES(nrf52_spim_types)
