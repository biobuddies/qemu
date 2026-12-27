/*
 * Hynitron CST816S capacitive touch controller
 *
 * CST816S datasheet v1.1 and register manual
 *
 * Turns the host pointer into one finger on a 240x240 panel. Recognises slides,
 * single taps and long presses, but not double taps. Configuration registers
 * other than sleep are ignored.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "hw/core/irq.h"
#include "hw/input/cst816s.h"
#include "migration/vmstate.h"
#include "qemu/timer.h"

#define REG_GESTURE             0x01
#define REG_FINGERS             0x02
#define REG_X_HIGH              0x03
#define REG_X_LOW               0x04
#define REG_Y_HIGH              0x05
#define REG_Y_LOW               0x06
#define REG_SLEEP               0xA5
#define REG_CHIP_ID             0xA7
#define REG_FIRMWARE_VERSION    0xA9

#define GESTURE_NONE            0x00
#define GESTURE_SLIDE_DOWN      0x01
#define GESTURE_SLIDE_UP        0x02
#define GESTURE_SLIDE_LEFT      0x03
#define GESTURE_SLIDE_RIGHT     0x04
#define GESTURE_SINGLE_TAP      0x05
#define GESTURE_LONG_PRESS      0x0C

#define SLEEP_VALUE             0x03
#define CHIP_ID_CST816S         0xB4

#define PANEL_PIXELS            240
#define SLIDE_PIXELS            40
#define LONG_PRESS_MS           500
#define PULSE_MS                1

static void cst816s_pulse(CST816SState *s)
{
    if (s->irq_busy) {
        /* The guest may already have read the registers: tell it again */
        s->irq_again = true;
        return;
    }
    s->irq_busy = true;
    s->irq_low = true;
    qemu_irq_lower(s->irq);
    timer_mod(s->pulse_timer,
              qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL) + PULSE_MS);
}

static void cst816s_pulse_expire(void *opaque)
{
    CST816SState *s = opaque;

    if (s->irq_low) {
        s->irq_low = false;
        qemu_irq_raise(s->irq);
        timer_mod(s->pulse_timer,
                  qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL) + PULSE_MS);
        return;
    }
    s->irq_busy = false;
    if (s->irq_again) {
        s->irq_again = false;
        cst816s_pulse(s);
    }
}

static void cst816s_press_expire(void *opaque)
{
    CST816SState *s = opaque;

    if (s->touching && s->gesture == GESTURE_NONE) {
        s->gesture = GESTURE_LONG_PRESS;
        cst816s_pulse(s);
    }
}

static uint8_t cst816s_slide(CST816SState *s)
{
    int x = s->x - s->start_x, y = s->y - s->start_y;

    if (MAX(abs(x), abs(y)) < SLIDE_PIXELS) {
        return GESTURE_NONE;
    }
    if (abs(x) > abs(y)) {
        return x > 0 ? GESTURE_SLIDE_RIGHT : GESTURE_SLIDE_LEFT;
    }
    return y > 0 ? GESTURE_SLIDE_DOWN : GESTURE_SLIDE_UP;
}

static void cst816s_input_event(DeviceState *dev, QemuConsole *src,
                                QemuInputEvent *evt)
{
    CST816SState *s = CST816S(dev);
    uint16_t pixel;

    if (evt->type == INPUT_EVENT_KIND_BTN) {
        if (evt->btn.button == INPUT_BUTTON_LEFT) {
            s->pressed = evt->btn.down;
        }
        return;
    }

    pixel = qemu_input_scale_axis(evt->abs.value, INPUT_EVENT_ABS_MIN,
                                  INPUT_EVENT_ABS_MAX, 0, PANEL_PIXELS - 1);
    if (evt->abs.axis == INPUT_AXIS_X) {
        s->pointer_x = pixel;
    } else {
        s->pointer_y = pixel;
    }
}

static void cst816s_input_sync(DeviceState *dev)
{
    CST816SState *s = CST816S(dev);
    bool moved = s->x != s->pointer_x || s->y != s->pointer_y;

    if (s->asleep || (!s->pressed && !s->touching) ||
        (s->pressed && s->touching && !moved)) {
        return;
    }

    s->x = s->pointer_x;
    s->y = s->pointer_y;
    if (!s->touching) {
        s->touching = true;
        s->gesture = GESTURE_NONE;
        s->start_x = s->x;
        s->start_y = s->y;
        timer_mod(s->press_timer,
                  qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL) + LONG_PRESS_MS);
    } else if (!s->pressed) {
        s->touching = false;
        timer_del(s->press_timer);
        if (s->gesture == GESTURE_NONE) {
            s->gesture = GESTURE_SINGLE_TAP;
        }
    } else if (s->gesture == GESTURE_NONE) {
        s->gesture = cst816s_slide(s);
    }
    cst816s_pulse(s);
}

static const QemuInputHandler cst816s_input_handler = {
    .name = "CST816S Touch Panel",
    .mask = INPUT_EVENT_MASK_BTN | INPUT_EVENT_MASK_ABS,
    .event = cst816s_input_event,
    .sync = cst816s_input_sync,
};

static uint8_t cst816s_recv(I2CSlave *i2c)
{
    CST816SState *s = CST816S(i2c);

    switch (s->address++) {
    case REG_GESTURE:
        return s->gesture;
    case REG_FINGERS:
        return s->touching;
    case REG_X_HIGH:
        return s->x >> 8;
    case REG_X_LOW:
        return s->x & 0xFF;
    case REG_Y_HIGH:
        return s->y >> 8;
    case REG_Y_LOW:
        return s->y & 0xFF;
    case REG_CHIP_ID:
        return CHIP_ID_CST816S;
    case REG_FIRMWARE_VERSION:
        return 1;
    default:
        return 0;
    }
}

static int cst816s_send(I2CSlave *i2c, uint8_t value)
{
    CST816SState *s = CST816S(i2c);

    if (!s->have_address) {
        s->have_address = true;
        s->address = value;
    } else if (s->address++ == REG_SLEEP && value == SLEEP_VALUE) {
        s->asleep = true;
    }
    return 0;
}

static int cst816s_event(I2CSlave *i2c, enum i2c_event event)
{
    CST816SState *s = CST816S(i2c);

    if (event == I2C_START_SEND) {
        s->have_address = false;
    }
    return 0;
}

static void cst816s_restart(CST816SState *s)
{
    timer_del(s->pulse_timer);
    timer_del(s->press_timer);
    s->touching = false;
    s->gesture = GESTURE_NONE;
    s->asleep = false;
    s->irq_low = false;
    s->irq_busy = false;
    s->irq_again = false;
    s->have_address = false;
    s->address = 0;
}

static void cst816s_set_reset(void *opaque, int n, int level)
{
    CST816SState *s = opaque;

    if (!level) {
        cst816s_restart(s);
        qemu_irq_raise(s->irq);
    }
}

static void cst816s_reset_hold(Object *obj, ResetType type)
{
    CST816SState *s = CST816S(obj);

    cst816s_restart(s);
    s->x = s->y = 0;
}

static void cst816s_reset_exit(Object *obj, ResetType type)
{
    qemu_irq_raise(CST816S(obj)->irq);
}

static void cst816s_realize(DeviceState *dev, Error **errp)
{
    CST816SState *s = CST816S(dev);

    s->input = qemu_input_handler_register(dev, &cst816s_input_handler);
}

static void cst816s_unrealize(DeviceState *dev)
{
    qemu_input_handler_unregister(CST816S(dev)->input);
}

static void cst816s_init(Object *obj)
{
    CST816SState *s = CST816S(obj);

    s->pulse_timer = timer_new_ms(QEMU_CLOCK_VIRTUAL, cst816s_pulse_expire, s);
    s->press_timer = timer_new_ms(QEMU_CLOCK_VIRTUAL, cst816s_press_expire, s);
    qdev_init_gpio_out(DEVICE(obj), &s->irq, 1);
    qdev_init_gpio_in_named(DEVICE(obj), cst816s_set_reset, "reset", 1);
}

static void cst816s_finalize(Object *obj)
{
    timer_free(CST816S(obj)->pulse_timer);
    timer_free(CST816S(obj)->press_timer);
}

static const VMStateDescription vmstate_cst816s = {
    .name = TYPE_CST816S,
    .version_id = 1,
    .minimum_version_id = 1,
    .fields = (const VMStateField[]) {
        VMSTATE_I2C_SLAVE(parent_obj, CST816SState),
        VMSTATE_TIMER_PTR(pulse_timer, CST816SState),
        VMSTATE_TIMER_PTR(press_timer, CST816SState),
        VMSTATE_BOOL(pressed, CST816SState),
        VMSTATE_UINT16(pointer_x, CST816SState),
        VMSTATE_UINT16(pointer_y, CST816SState),
        VMSTATE_BOOL(touching, CST816SState),
        VMSTATE_UINT8(gesture, CST816SState),
        VMSTATE_UINT16(x, CST816SState),
        VMSTATE_UINT16(y, CST816SState),
        VMSTATE_UINT16(start_x, CST816SState),
        VMSTATE_UINT16(start_y, CST816SState),
        VMSTATE_BOOL(asleep, CST816SState),
        VMSTATE_BOOL(irq_low, CST816SState),
        VMSTATE_BOOL(irq_busy, CST816SState),
        VMSTATE_BOOL(irq_again, CST816SState),
        VMSTATE_BOOL(have_address, CST816SState),
        VMSTATE_UINT8(address, CST816SState),
        VMSTATE_END_OF_LIST()
    }
};

static void cst816s_class_init(ObjectClass *klass, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);
    I2CSlaveClass *k = I2C_SLAVE_CLASS(klass);
    ResettableClass *rc = RESETTABLE_CLASS(klass);

    dc->realize = cst816s_realize;
    dc->unrealize = cst816s_unrealize;
    dc->vmsd = &vmstate_cst816s;
    dc->desc = "CST816S touch controller";
    k->event = cst816s_event;
    k->recv = cst816s_recv;
    k->send = cst816s_send;
    rc->phases.hold = cst816s_reset_hold;
    rc->phases.exit = cst816s_reset_exit;
    set_bit(DEVICE_CATEGORY_INPUT, dc->categories);
}

static const TypeInfo cst816s_types[] = {
    {
        .name = TYPE_CST816S,
        .parent = TYPE_I2C_SLAVE,
        .instance_size = sizeof(CST816SState),
        .instance_init = cst816s_init,
        .instance_finalize = cst816s_finalize,
        .class_init = cst816s_class_init,
    },
};

DEFINE_TYPES(cst816s_types)
