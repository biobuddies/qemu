/*
 * Nordic Semiconductor nRF52 AES electronic codebook encryption (ECB)
 *
 * nRF52832 Product Specification v1.4, chapter 29
 *
 * Encrypts one block instantly, so STOPECB never finds one in progress.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "crypto/aes.h"
#include "hw/core/irq.h"
#include "hw/core/qdev-properties.h"
#include "hw/misc/nrf52_ecb.h"
#include "migration/vmstate.h"
#include "qapi/error.h"
#include "qemu/bitops.h"
#include "qemu/log.h"

#define TASK_STARTECB           0x000
#define TASK_STOPECB            0x004
#define EVENT_ENDECB            0x100
#define EVENT_ERRORECB          0x104
#define REG_INTENSET            0x304
#define REG_INTENCLR            0x308
#define REG_ECBDATAPTR          0x504

static void nrf52_ecb_update_irq(NRF52ECBState *s)
{
    qemu_set_irq(s->irq, !!((s->end | s->error << 1) & s->inten));
}

static void nrf52_ecb_encrypt(NRF52ECBState *s)
{
    struct {
        uint8_t key[AES_BLOCK_SIZE];
        uint8_t cleartext[AES_BLOCK_SIZE];
    } in;
    uint8_t ciphertext[AES_BLOCK_SIZE];
    AES_KEY key;

    if (address_space_read(&s->as, s->data_pointer, MEMTXATTRS_UNSPECIFIED,
                           &in, sizeof(in)) != MEMTX_OK) {
        s->error = 1;
        return;
    }
    AES_set_encrypt_key(in.key, 128, &key);
    AES_encrypt(in.cleartext, ciphertext, &key);
    if (address_space_write(&s->as, s->data_pointer + sizeof(in),
                            MEMTXATTRS_UNSPECIFIED, ciphertext,
                            sizeof(ciphertext)) != MEMTX_OK) {
        s->error = 1;
        return;
    }
    s->end = 1;
}

static uint64_t nrf52_ecb_read(void *opaque, hwaddr offset, unsigned size)
{
    NRF52ECBState *s = opaque;

    switch (offset) {
    case EVENT_ENDECB:
        return s->end;
    case EVENT_ERRORECB:
        return s->error;
    case REG_INTENSET:
    case REG_INTENCLR:
        return s->inten;
    case REG_ECBDATAPTR:
        return s->data_pointer;
    default:
        qemu_log_mask(LOG_GUEST_ERROR,
                      "%s: bad offset 0x%" HWADDR_PRIx "\n", __func__, offset);
        return 0;
    }
}

static void nrf52_ecb_write(void *opaque, hwaddr offset, uint64_t value,
                            unsigned size)
{
    NRF52ECBState *s = opaque;

    switch (offset) {
    case TASK_STARTECB:
        if (value & 1) {
            nrf52_ecb_encrypt(s);
        }
        break;
    case TASK_STOPECB:
        break;
    case EVENT_ENDECB:
        s->end = value & 1;
        break;
    case EVENT_ERRORECB:
        s->error = value & 1;
        break;
    case REG_INTENSET:
        s->inten |= value & 3;
        break;
    case REG_INTENCLR:
        s->inten &= ~value;
        break;
    case REG_ECBDATAPTR:
        s->data_pointer = value;
        break;
    default:
        qemu_log_mask(LOG_GUEST_ERROR,
                      "%s: bad offset 0x%" HWADDR_PRIx "\n", __func__, offset);
    }
    nrf52_ecb_update_irq(s);
}

static const MemoryRegionOps nrf52_ecb_ops = {
    .read = nrf52_ecb_read,
    .write = nrf52_ecb_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .impl.min_access_size = 4,
    .impl.max_access_size = 4,
};

static void nrf52_ecb_reset_hold(Object *obj, ResetType type)
{
    NRF52ECBState *s = NRF52_ECB(obj);

    s->end = 0;
    s->error = 0;
    s->inten = 0;
    s->data_pointer = 0;
    qemu_irq_lower(s->irq);
}

static void nrf52_ecb_realize(DeviceState *dev, Error **errp)
{
    NRF52ECBState *s = NRF52_ECB(dev);

    if (!s->memory) {
        error_setg(errp, "memory property was not set");
        return;
    }
    address_space_init(&s->as, s->memory, TYPE_NRF52_ECB);
}

static const VMStateDescription vmstate_nrf52_ecb = {
    .name = TYPE_NRF52_ECB,
    .version_id = 1,
    .minimum_version_id = 1,
    .fields = (const VMStateField[]) {
        VMSTATE_UINT32(end, NRF52ECBState),
        VMSTATE_UINT32(error, NRF52ECBState),
        VMSTATE_UINT32(inten, NRF52ECBState),
        VMSTATE_UINT32(data_pointer, NRF52ECBState),
        VMSTATE_END_OF_LIST()
    }
};

static const Property nrf52_ecb_properties[] = {
    DEFINE_PROP_LINK("memory", NRF52ECBState, memory, TYPE_MEMORY_REGION,
                     MemoryRegion *),
};

static void nrf52_ecb_init(Object *obj)
{
    NRF52ECBState *s = NRF52_ECB(obj);

    memory_region_init_io(&s->mmio, obj, &nrf52_ecb_ops, s, TYPE_NRF52_ECB,
                          0x1000);
    sysbus_init_mmio(SYS_BUS_DEVICE(obj), &s->mmio);
    sysbus_init_irq(SYS_BUS_DEVICE(obj), &s->irq);
}

static void nrf52_ecb_class_init(ObjectClass *klass, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);

    RESETTABLE_CLASS(klass)->phases.hold = nrf52_ecb_reset_hold;
    dc->realize = nrf52_ecb_realize;
    dc->vmsd = &vmstate_nrf52_ecb;
    dc->desc = "nRF52 AES-ECB encryption";
    device_class_set_props(dc, nrf52_ecb_properties);
}

static const TypeInfo nrf52_ecb_types[] = {
    {
        .name = TYPE_NRF52_ECB,
        .parent = TYPE_SYS_BUS_DEVICE,
        .instance_size = sizeof(NRF52ECBState),
        .instance_init = nrf52_ecb_init,
        .class_init = nrf52_ecb_class_init,
    },
};

DEFINE_TYPES(nrf52_ecb_types)
