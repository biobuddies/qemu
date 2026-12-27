/*
 * Sitronix ST7789 LCD controller with a 240x240 panel
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * QEMU interface:
 *  + SSI peripheral with an active-low chip select
 *  + named GPIO input "dc": low for commands, high for data
 *  + named GPIO input "reset": active low
 *  + named GPIO inputs "backlight"[0..2]: active low; any one lights the panel
 */

#ifndef HW_DISPLAY_ST7789_H
#define HW_DISPLAY_ST7789_H

#include "hw/ssi/ssi.h"
#include "qom/object.h"

#define TYPE_ST7789 "st7789"
OBJECT_DECLARE_SIMPLE_TYPE(ST7789State, ST7789)

#define ST7789_COLUMNS          240
#define ST7789_ROWS             320
#define ST7789_PANEL_ROWS       240
#define ST7789_NUM_BACKLIGHTS   3

struct ST7789State {
    SSIPeripheral parent_obj;

    QemuConsole *con;
    bool redraw;

    bool data;
    uint8_t backlight;

    uint8_t command;
    uint32_t num_parameters;
    uint8_t parameters[6];
    bool awake;
    bool on;
    bool inverted;
    uint8_t madctl;
    uint8_t colmod;
    uint16_t column_start, column_end, column;
    uint16_t row_start, row_end, row;
    uint16_t scroll_top, scroll_height, scroll_start;
    uint16_t ram[ST7789_ROWS * ST7789_COLUMNS];
};

#endif
