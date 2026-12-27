/*
 * Hynitron CST816S capacitive touch controller
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * QEMU interface:
 *  + I2C target, address 0x15 by convention
 *  + unnamed GPIO output 0: interrupt, pulsed low
 *  + named GPIO input "reset": active low
 */

#ifndef HW_INPUT_CST816S_H
#define HW_INPUT_CST816S_H

#include "hw/i2c/i2c.h"
#include "qom/object.h"
#include "ui/input.h"

#define TYPE_CST816S "cst816s"
OBJECT_DECLARE_SIMPLE_TYPE(CST816SState, CST816S)

struct CST816SState {
    I2CSlave parent_obj;

    QemuInputHandlerState *input;
    QEMUTimer *pulse_timer;
    QEMUTimer *press_timer;
    qemu_irq irq;

    /* Pointer as last reported by the user interface */
    bool pressed;
    uint16_t pointer_x, pointer_y;

    /* Touch as reported to the guest */
    bool touching;
    uint8_t gesture;
    uint16_t x, y;
    uint16_t start_x, start_y;

    bool asleep;
    bool irq_low;
    bool irq_busy;
    bool irq_again;
    bool have_address;
    uint8_t address;
};

#endif
