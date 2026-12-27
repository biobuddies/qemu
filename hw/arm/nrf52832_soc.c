/*
 * Nordic Semiconductor nRF52832 SoC
 *
 * nRF52832 Product Specification v1.4
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "hw/arm/nrf52.h"
#include "hw/arm/nrf52832_soc.h"
#include "hw/core/qdev-clock.h"
#include "hw/core/qdev-properties.h"
#include "hw/misc/unimp.h"
#include "qapi/error.h"
#include "qemu/units.h"

#define HCLK_HZ                 (64 * 1000 * 1000)
#define NUM_PRIORITY_BITS       3

static const hwaddr rtc_bases[NRF52832_NUM_RTCS] = {
    NRF52_RTC0_BASE, NRF52_RTC1_BASE, NRF52_RTC2_BASE,
};

static bool nrf52832_realize_child(NRF52832State *s, void *child, hwaddr base,
                                   Error **errp)
{
    SysBusDevice *sbd = SYS_BUS_DEVICE(child);

    if (!sysbus_realize(sbd, errp)) {
        return false;
    }
    memory_region_add_subregion(&s->container, base,
                                sysbus_mmio_get_region(sbd, 0));
    if (sysbus_has_irq(sbd, 0)) {
        sysbus_connect_irq(sbd, 0, qdev_get_gpio_in(DEVICE(&s->armv7m),
                                                    NRF52_BASE_TO_IRQ(base)));
    }
    return true;
}

static void nrf52832_soc_realize(DeviceState *dev, Error **errp)
{
    NRF52832State *s = NRF52832_SOC(dev);
    SysBusDevice *nvm = SYS_BUS_DEVICE(&s->nvm);

    if (!s->board_memory) {
        error_setg(errp, "memory property was not set");
        return;
    }
    if (clock_has_source(s->sysclk)) {
        error_setg(errp, "sysclk clock must not be wired up by the board code");
        return;
    }
    clock_set_hz(s->sysclk, HCLK_HZ);
    qdev_connect_clock_in(DEVICE(&s->armv7m), "cpuclk", s->sysclk);

    object_property_set_link(OBJECT(&s->armv7m), "memory",
                             OBJECT(&s->container), &error_abort);
    if (!sysbus_realize(SYS_BUS_DEVICE(&s->armv7m), errp)) {
        return;
    }

    memory_region_add_subregion_overlap(&s->container, 0, s->board_memory, -1);
    if (!memory_region_init_ram(&s->sram, OBJECT(s), "nrf52832.sram",
                                NRF52832_SRAM_SIZE, errp)) {
        return;
    }
    memory_region_add_subregion(&s->container, NRF52_SRAM_BASE, &s->sram);

    object_property_set_link(OBJECT(&s->spim), "memory", OBJECT(&s->container),
                             &error_abort);
    object_property_set_link(OBJECT(&s->twim), "memory", OBJECT(&s->container),
                             &error_abort);
    object_property_set_link(OBJECT(&s->ecb), "memory", OBJECT(&s->container),
                             &error_abort);
    object_property_set_link(OBJECT(&s->saadc), "memory",
                             OBJECT(&s->container), &error_abort);

    if (!nrf52832_realize_child(s, &s->power, NRF52_POWER_BASE, errp) ||
        !nrf52832_realize_child(s, &s->uart, NRF52_UART0_BASE, errp) ||
        !nrf52832_realize_child(s, &s->spim, NRF52_SPIM0_BASE, errp) ||
        !nrf52832_realize_child(s, &s->twim, NRF52_TWIM1_BASE, errp) ||
        !nrf52832_realize_child(s, &s->gpiote, NRF52_GPIOTE_BASE, errp) ||
        !nrf52832_realize_child(s, &s->saadc, NRF52_SAADC_BASE, errp) ||
        !nrf52832_realize_child(s, &s->rng, NRF52_RNG_BASE, errp) ||
        !nrf52832_realize_child(s, &s->ecb, NRF52_ECB_BASE, errp) ||
        !nrf52832_realize_child(s, &s->wdt, NRF52_WDT_BASE, errp) ||
        !nrf52832_realize_child(s, &s->nvm, NRF52_NVMC_BASE, errp) ||
        !nrf52832_realize_child(s, &s->ppi, NRF52_PPI_BASE, errp) ||
        !nrf52832_realize_child(s, &s->gpio, NRF52_GPIO_BASE, errp)) {
        return;
    }
    for (unsigned i = 0; i < NRF52832_NUM_TIMERS; i++) {
        /* TIMER3 and TIMER4 sit apart from the first three */
        hwaddr base = i < 3 ? NRF52_TIMER0_BASE + i * NRF52_PERIPHERAL_SIZE :
                      NRF52_TIMER3_BASE + (i - 3) * NRF52_PERIPHERAL_SIZE;

        qdev_prop_set_uint8(DEVICE(&s->timer[i]), "id", i);
        if (!nrf52832_realize_child(s, &s->timer[i], base, errp)) {
            return;
        }
    }
    for (unsigned i = 0; i < NRF52832_NUM_RTCS; i++) {
        if (!nrf52832_realize_child(s, &s->rtc[i], rtc_bases[i], errp)) {
            return;
        }
    }

    memory_region_add_subregion(&s->container, NRF52_FICR_BASE,
                                sysbus_mmio_get_region(nvm, 1));
    memory_region_add_subregion(&s->container, NRF52_UICR_BASE,
                                sysbus_mmio_get_region(nvm, 2));
    memory_region_add_subregion(&s->container, 0,
                                sysbus_mmio_get_region(nvm, 3));

    qdev_pass_gpios(DEVICE(&s->gpio), dev, NULL);
    qdev_connect_gpio_out_named(DEVICE(&s->gpio), "detect", 0,
                                qdev_get_gpio_in_named(DEVICE(&s->gpiote),
                                                       "detect", 0));
    qdev_connect_gpio_out_named(DEVICE(&s->armv7m), "SYSRESETREQ", 0,
                                qdev_get_gpio_in_named(DEVICE(&s->power),
                                                       "sysreset", 0));
    qdev_connect_gpio_out_named(DEVICE(&s->wdt), "reset", 0,
                                qdev_get_gpio_in_named(DEVICE(&s->power),
                                                       "wdt-reset", 0));

    /* Includes RADIO: Bluetooth firmware runs but transmits nothing */
    create_unimplemented_device("nrf52832.apb", NRF52_APB_BASE, NRF52_APB_SIZE);
    /* Vendor start-up code reads silicon revision registers here */
    create_unimplemented_device("nrf52832.private", 0xF0000000, 0x10000000);
}

static void nrf52832_soc_init(Object *obj)
{
    NRF52832State *s = NRF52832_SOC(obj);

    memory_region_init(&s->container, obj, "nrf52832-container", UINT64_MAX);

    object_initialize_child(obj, "armv7m", &s->armv7m, TYPE_ARMV7M);
    qdev_prop_set_string(DEVICE(&s->armv7m), "cpu-type",
                         ARM_CPU_TYPE_NAME("cortex-m4"));
    qdev_prop_set_uint32(DEVICE(&s->armv7m), "num-irq", NRF52832_NUM_IRQS);
    object_property_set_uint(OBJECT(&s->armv7m), "num-prio-bits",
                             NUM_PRIORITY_BITS, &error_abort);

    object_initialize_child(obj, "power", &s->power, TYPE_NRF52_POWER);
    object_initialize_child(obj, "uart", &s->uart, TYPE_NRF51_UART);
    object_property_add_alias(obj, "serial0", OBJECT(&s->uart), "chardev");
    object_initialize_child(obj, "spim", &s->spim, TYPE_NRF52_SPIM);
    object_initialize_child(obj, "twim", &s->twim, TYPE_NRF52_TWIM);
    object_initialize_child(obj, "gpiote", &s->gpiote, TYPE_NRF52_GPIOTE);
    object_initialize_child(obj, "saadc", &s->saadc, TYPE_NRF52_SAADC);
    for (unsigned i = 0; i < NRF52832_NUM_TIMERS; i++) {
        object_initialize_child(obj, "timer[*]", &s->timer[i],
                                TYPE_NRF51_TIMER);
    }
    for (unsigned i = 0; i < NRF52832_NUM_RTCS; i++) {
        object_initialize_child(obj, "rtc[*]", &s->rtc[i], TYPE_NRF52_RTC);
    }
    object_initialize_child(obj, "rng", &s->rng, TYPE_NRF51_RNG);
    object_initialize_child(obj, "ecb", &s->ecb, TYPE_NRF52_ECB);
    object_initialize_child(obj, "wdt", &s->wdt, TYPE_NRF52_WDT);
    object_initialize_child(obj, "nvm", &s->nvm, TYPE_NRF52832_NVM);
    qdev_prop_set_uint32(DEVICE(&s->nvm), "flash-size", NRF52832_FLASH_SIZE);
    object_initialize_child(obj, "ppi", &s->ppi, TYPE_NRF52_PPI);
    object_initialize_child(obj, "gpio", &s->gpio, TYPE_NRF51_GPIO);

    s->sysclk = qdev_init_clock_in(DEVICE(s), "sysclk", NULL, NULL, 0);
}

static const Property nrf52832_soc_properties[] = {
    DEFINE_PROP_LINK("memory", NRF52832State, board_memory,
                     TYPE_MEMORY_REGION, MemoryRegion *),
};

static void nrf52832_soc_class_init(ObjectClass *klass, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);

    dc->realize = nrf52832_soc_realize;
    dc->desc = "nRF52832 SoC";
    device_class_set_props(dc, nrf52832_soc_properties);
}

static const TypeInfo nrf52832_soc_types[] = {
    {
        .name = TYPE_NRF52832_SOC,
        .parent = TYPE_SYS_BUS_DEVICE,
        .instance_size = sizeof(NRF52832State),
        .instance_init = nrf52832_soc_init,
        .class_init = nrf52832_soc_class_init,
    },
};

DEFINE_TYPES(nrf52832_soc_types)
