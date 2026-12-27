/*
 * PINE64 PineTime smartwatch
 *
 * PineTime schematic v1.0
 * https://wiki.pine64.org/wiki/PineTime
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "hw/arm/boot.h"
#include "hw/arm/nrf52832_soc.h"
#include "hw/core/boards.h"
#include "hw/core/irq.h"
#include "hw/core/qdev-properties.h"
#include "hw/display/st7789.h"
#include "hw/input/cst816s.h"
#include "hw/input/stellaris_gamepad.h"
#include "qapi/error.h"
#include "qemu/units.h"
#include "qobject/qlist.h"
#include "system/address-spaces.h"
#include "system/blockdev.h"
#include "system/reset.h"
#include "system/system.h"

#define PIN_FLASH_CS            5
#define PIN_ACCELEROMETER_IRQ   8
#define PIN_TOUCH_RESET         10
#define PIN_CHARGING            12
#define PIN_BUTTON              13
#define PIN_LCD_DC              18
#define PIN_POWER_PRESENT       19
#define PIN_LCD_CS              25
#define PIN_LCD_RESET           26
#define PIN_TOUCH_IRQ           28

#define TOUCH_I2C_ADDRESS       0x15

/* A 2:1 divider feeds the ADC from a comfortably charged 4.0 V battery */
#define BATTERY_ADC_MICROVOLTS  2000000

struct PineTimeMachineState {
    MachineState parent;

    NRF52832State soc;
    DeviceState *flash;
    DeviceState *lcd;
};

#define TYPE_PINETIME_MACHINE MACHINE_TYPE_NAME("pinetime")
OBJECT_DECLARE_SIMPLE_TYPE(PineTimeMachineState, PINETIME_MACHINE)

static const int backlight_pins[ST7789_NUM_BACKLIGHTS] = { 14, 22, 23 };

static void pinetime_init(MachineState *machine)
{
    PineTimeMachineState *s = PINETIME_MACHINE(machine);
    DriveInfo *drive = drive_get(IF_MTD, 0, 0);
    DeviceState *soc, *touch, *button;
    QList *keycodes = qlist_new();

    object_initialize_child(OBJECT(machine), "soc", &s->soc,
                            TYPE_NRF52832_SOC);
    soc = DEVICE(&s->soc);
    qdev_prop_set_chr(soc, "serial0", serial_hd(0));
    object_property_set_link(OBJECT(soc), "memory",
                             OBJECT(get_system_memory()), &error_fatal);
    object_property_set_uint(OBJECT(&s->soc.saadc), "input-microvolts",
                             BATTERY_ADC_MICROVOLTS, &error_fatal);
    sysbus_realize(SYS_BUS_DEVICE(soc), &error_fatal);

    s->flash = qdev_new("gd25q32");
    if (drive) {
        qdev_prop_set_drive_err(s->flash, "drive", blk_by_legacy_dinfo(drive),
                                &error_fatal);
    }
    ssi_realize_and_unref(s->flash, s->soc.spim.bus, &error_fatal);
    qdev_connect_gpio_out(soc, PIN_FLASH_CS,
                          qdev_get_gpio_in_named(s->flash, SSI_GPIO_CS, 0));

    s->lcd = qdev_new(TYPE_ST7789);
    qdev_prop_set_uint8(s->lcd, "cs", 1);
    ssi_realize_and_unref(s->lcd, s->soc.spim.bus, &error_fatal);
    qdev_connect_gpio_out(soc, PIN_LCD_CS,
                          qdev_get_gpio_in_named(s->lcd, SSI_GPIO_CS, 0));
    qdev_connect_gpio_out(soc, PIN_LCD_DC,
                          qdev_get_gpio_in_named(s->lcd, "dc", 0));
    qdev_connect_gpio_out(soc, PIN_LCD_RESET,
                          qdev_get_gpio_in_named(s->lcd, "reset", 0));
    for (unsigned i = 0; i < ST7789_NUM_BACKLIGHTS; i++) {
        qdev_connect_gpio_out(soc, backlight_pins[i],
                              qdev_get_gpio_in_named(s->lcd, "backlight", i));
    }

    touch = DEVICE(i2c_slave_create_simple(s->soc.twim.bus, TYPE_CST816S,
                                           TOUCH_I2C_ADDRESS));
    qdev_connect_gpio_out(touch, 0, qdev_get_gpio_in(soc, PIN_TOUCH_IRQ));
    qdev_connect_gpio_out(soc, PIN_TOUCH_RESET,
                          qdev_get_gpio_in_named(touch, "reset", 0));

    button = qdev_new(TYPE_STELLARIS_GAMEPAD);
    qlist_append_int(keycodes, Q_KEY_CODE_RET);
    qdev_prop_set_array(button, "keycodes", keycodes);
    sysbus_realize_and_unref(SYS_BUS_DEVICE(button), &error_fatal);
    qdev_connect_gpio_out(button, 0, qdev_get_gpio_in(soc, PIN_BUTTON));

    armv7m_load_kernel(s->soc.armv7m.cpu, machine->kernel_filename, 0,
                       NRF52832_FLASH_SIZE);
}

static void pinetime_reset(MachineState *machine, ResetType type)
{
    PineTimeMachineState *s = PINETIME_MACHINE(machine);
    DeviceState *soc = DEVICE(&s->soc);

    qemu_devices_reset(type);

    /* Resetting the GPIO controller forgets its inputs, so drive them again */
    qemu_irq_lower(qdev_get_gpio_in(soc, PIN_BUTTON));
    qemu_irq_raise(qdev_get_gpio_in(soc, PIN_TOUCH_IRQ));
    qemu_irq_lower(qdev_get_gpio_in(soc, PIN_ACCELEROMETER_IRQ));
    /* Active low: running from the battery */
    qemu_irq_raise(qdev_get_gpio_in(soc, PIN_CHARGING));
    qemu_irq_raise(qdev_get_gpio_in(soc, PIN_POWER_PRESENT));

    /* Pull-ups keep both SPI devices deselected until firmware drives them */
    qemu_irq_raise(qdev_get_gpio_in_named(s->flash, SSI_GPIO_CS, 0));
    qemu_irq_raise(qdev_get_gpio_in_named(s->lcd, SSI_GPIO_CS, 0));
}

static void pinetime_machine_class_init(ObjectClass *oc, const void *data)
{
    MachineClass *mc = MACHINE_CLASS(oc);

    mc->desc = "PINE64 PineTime smartwatch (Cortex-M4)";
    mc->init = pinetime_init;
    mc->reset = pinetime_reset;
    mc->max_cpus = 1;
    mc->block_default_type = IF_MTD;
}

static const TypeInfo pinetime_types[] = {
    {
        .name = TYPE_PINETIME_MACHINE,
        .parent = TYPE_MACHINE,
        .instance_size = sizeof(PineTimeMachineState),
        .class_init = pinetime_machine_class_init,
    },
};

DEFINE_TYPES(pinetime_types)
