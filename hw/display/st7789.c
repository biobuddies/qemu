/*
 * Sitronix ST7789 LCD controller with a 240x240 panel
 *
 * ST7789V datasheet v1.6
 *
 * Accepts 16 bits per pixel, write-only. Tearing, partial and idle modes,
 * gamma and power control are ignored.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "hw/core/irq.h"
#include "hw/core/qdev.h"
#include "hw/display/st7789.h"
#include "migration/vmstate.h"
#include "qemu/bswap.h"
#include "qemu/log.h"
#include "ui/console.h"
#include "ui/pixel_ops.h"

#define CMD_SWRESET             0x01
#define CMD_SLPIN               0x10
#define CMD_SLPOUT              0x11
#define CMD_INVOFF              0x20
#define CMD_INVON               0x21
#define CMD_DISPOFF             0x28
#define CMD_DISPON              0x29
#define CMD_CASET               0x2A
#define CMD_RASET               0x2B
#define CMD_RAMWR               0x2C
#define CMD_VSCRDEF             0x33
#define CMD_MADCTL              0x36
#define CMD_VSCSAD              0x37
#define CMD_COLMOD              0x3A
#define CMD_RAMWRC              0x3C

#define MADCTL_MY               BIT(7)
#define MADCTL_MX               BIT(6)
#define MADCTL_MV               BIT(5)

#define COLMOD_CONTROL_16BPP    5

static void st7789_soft_reset(ST7789State *s)
{
    s->command = 0;
    s->num_parameters = 0;
    s->awake = false;
    s->on = false;
    s->inverted = false;
    s->madctl = 0;
    s->colmod = 0x66;
    s->column_start = s->column = 0;
    s->column_end = ST7789_COLUMNS - 1;
    s->row_start = s->row = 0;
    s->row_end = ST7789_ROWS - 1;
    s->scroll_top = 0;
    s->scroll_height = ST7789_ROWS;
    s->scroll_start = 0;
    s->redraw = true;
}

static void st7789_command(ST7789State *s, uint8_t command)
{
    s->command = command;
    s->num_parameters = 0;

    switch (command) {
    case CMD_SWRESET:
        st7789_soft_reset(s);
        break;
    case CMD_SLPIN:
        s->awake = false;
        break;
    case CMD_SLPOUT:
        s->awake = true;
        break;
    case CMD_INVOFF:
        s->inverted = false;
        break;
    case CMD_INVON:
        s->inverted = true;
        break;
    case CMD_DISPOFF:
        s->on = false;
        break;
    case CMD_DISPON:
        s->on = true;
        break;
    case CMD_RAMWR:
        s->column = s->column_start;
        s->row = s->row_start;
        break;
    }
    s->redraw = true;
}

static void st7789_pixel(ST7789State *s, uint16_t pixel)
{
    uint16_t column = s->madctl & MADCTL_MV ? s->row : s->column;
    uint16_t row = s->madctl & MADCTL_MV ? s->column : s->row;

    if (column < ST7789_COLUMNS && row < ST7789_ROWS) {
        if (s->madctl & MADCTL_MX) {
            column = ST7789_COLUMNS - 1 - column;
        }
        if (s->madctl & MADCTL_MY) {
            row = ST7789_ROWS - 1 - row;
        }
        s->ram[row * ST7789_COLUMNS + column] = pixel;
        s->redraw = true;
    }

    if (s->column++ == s->column_end) {
        s->column = s->column_start;
        if (s->row++ == s->row_end) {
            s->row = s->row_start;
        }
    }
}

static void st7789_parameter(ST7789State *s, uint8_t value)
{
    const uint8_t *p = s->parameters;

    if (s->num_parameters == sizeof(s->parameters)) {
        return;
    }
    s->parameters[s->num_parameters++] = value;

    switch (s->command) {
    case CMD_RAMWR:
    case CMD_RAMWRC:
        if ((s->colmod & 7) != COLMOD_CONTROL_16BPP) {
            qemu_log_mask(LOG_UNIMP, "st7789: pixel format 0x%02x\n",
                          s->colmod);
            s->num_parameters = 0;
        } else if (s->num_parameters == 2) {
            st7789_pixel(s, lduw_be_p(p));
            s->num_parameters = 0;
        }
        break;
    case CMD_CASET:
        if (s->num_parameters == 4) {
            s->column_start = lduw_be_p(p);
            s->column_end = lduw_be_p(p + 2);
        }
        break;
    case CMD_RASET:
        if (s->num_parameters == 4) {
            s->row_start = lduw_be_p(p);
            s->row_end = lduw_be_p(p + 2);
        }
        break;
    case CMD_VSCRDEF:
        if (s->num_parameters == 6) {
            uint16_t top = lduw_be_p(p), height = lduw_be_p(p + 2);

            if (height && top + height + lduw_be_p(p + 4) == ST7789_ROWS) {
                s->scroll_top = top;
                s->scroll_height = height;
                s->redraw = true;
            } else {
                qemu_log_mask(LOG_GUEST_ERROR, "st7789: bad scroll area\n");
            }
        }
        break;
    case CMD_VSCSAD:
        if (s->num_parameters == 2) {
            s->scroll_start = lduw_be_p(p);
            s->redraw = true;
        }
        break;
    case CMD_MADCTL:
        s->madctl = value;
        break;
    case CMD_COLMOD:
        s->colmod = value;
        break;
    }
}

static uint32_t st7789_transfer(SSIPeripheral *dev, uint32_t value)
{
    ST7789State *s = ST7789(dev);

    if (s->data) {
        st7789_parameter(s, value);
    } else {
        st7789_command(s, value);
    }
    return 0;
}

static unsigned st7789_ram_row(ST7789State *s, unsigned row)
{
    if (row < s->scroll_top || row >= s->scroll_top + s->scroll_height) {
        return row;
    }
    return s->scroll_top + (s->scroll_start + ST7789_ROWS * s->scroll_height -
                            s->scroll_top + row - s->scroll_top) %
                           s->scroll_height;
}

static bool st7789_gfx_update(void *opaque)
{
    ST7789State *s = opaque;
    DisplaySurface *surface = qemu_console_surface(s->con);
    bool lit = s->awake && s->on && s->backlight;

    if (!s->redraw) {
        return true;
    }

    for (unsigned y = 0; y < ST7789_PANEL_ROWS; y++) {
        uint32_t *to = surface_data(surface) + y * surface_stride(surface);
        const uint16_t *from = &s->ram[st7789_ram_row(s, y) * ST7789_COLUMNS];

        for (unsigned x = 0; x < ST7789_COLUMNS; x++) {
            /* IPS panels show true colours when told to invert */
            uint16_t pixel = !lit ? 0 : s->inverted ? from[x] : ~from[x];
            unsigned red = extract32(pixel, 11, 5);
            unsigned green = extract32(pixel, 5, 6);
            unsigned blue = extract32(pixel, 0, 5);

            to[x] = rgb_to_pixel32(red << 3 | red >> 2, green << 2 | green >> 4,
                                   blue << 3 | blue >> 2);
        }
    }

    s->redraw = false;
    qemu_console_update(s->con, 0, 0, ST7789_COLUMNS, ST7789_PANEL_ROWS);
    return true;
}

static void st7789_invalidate(void *opaque)
{
    ST7789State *s = opaque;

    s->redraw = true;
}

static const GraphicHwOps st7789_gfx_ops = {
    .invalidate = st7789_invalidate,
    .gfx_update = st7789_gfx_update,
};

static void st7789_set_dc(void *opaque, int n, int level)
{
    ST7789State *s = opaque;

    s->data = level;
}

static void st7789_set_reset(void *opaque, int n, int level)
{
    if (!level) {
        st7789_soft_reset(opaque);
    }
}

static void st7789_set_backlight(void *opaque, int n, int level)
{
    ST7789State *s = opaque;

    s->backlight = deposit32(s->backlight, n, 1, !level);
    s->redraw = true;
}

static void st7789_reset_hold(Object *obj, ResetType type)
{
    ST7789State *s = ST7789(obj);

    s->data = false;
    s->backlight = 0;
    memset(s->ram, 0, sizeof(s->ram));
    st7789_soft_reset(s);
}

static void st7789_realize(SSIPeripheral *dev, Error **errp)
{
    ST7789State *s = ST7789(dev);

    s->con = qemu_graphic_console_create(DEVICE(dev), 0, &st7789_gfx_ops, s);
    qemu_console_resize(s->con, ST7789_COLUMNS, ST7789_PANEL_ROWS);
    qdev_init_gpio_in_named(DEVICE(dev), st7789_set_dc, "dc", 1);
    qdev_init_gpio_in_named(DEVICE(dev), st7789_set_reset, "reset", 1);
    qdev_init_gpio_in_named(DEVICE(dev), st7789_set_backlight, "backlight",
                            ST7789_NUM_BACKLIGHTS);
}

static int st7789_post_load(void *opaque, int version_id)
{
    ST7789State *s = opaque;

    s->redraw = true;
    return s->num_parameters <= sizeof(s->parameters) && s->scroll_height &&
           s->scroll_top + s->scroll_height <= ST7789_ROWS ? 0 : -EINVAL;
}

static const VMStateDescription vmstate_st7789 = {
    .name = TYPE_ST7789,
    .version_id = 1,
    .minimum_version_id = 1,
    .post_load = st7789_post_load,
    .fields = (const VMStateField[]) {
        VMSTATE_SSI_PERIPHERAL(parent_obj, ST7789State),
        VMSTATE_BOOL(data, ST7789State),
        VMSTATE_UINT8(backlight, ST7789State),
        VMSTATE_UINT8(command, ST7789State),
        VMSTATE_UINT32(num_parameters, ST7789State),
        VMSTATE_UINT8_ARRAY(parameters, ST7789State, 6),
        VMSTATE_BOOL(awake, ST7789State),
        VMSTATE_BOOL(on, ST7789State),
        VMSTATE_BOOL(inverted, ST7789State),
        VMSTATE_UINT8(madctl, ST7789State),
        VMSTATE_UINT8(colmod, ST7789State),
        VMSTATE_UINT16(column_start, ST7789State),
        VMSTATE_UINT16(column_end, ST7789State),
        VMSTATE_UINT16(column, ST7789State),
        VMSTATE_UINT16(row_start, ST7789State),
        VMSTATE_UINT16(row_end, ST7789State),
        VMSTATE_UINT16(row, ST7789State),
        VMSTATE_UINT16(scroll_top, ST7789State),
        VMSTATE_UINT16(scroll_height, ST7789State),
        VMSTATE_UINT16(scroll_start, ST7789State),
        VMSTATE_UINT16_ARRAY(ram, ST7789State, ST7789_ROWS * ST7789_COLUMNS),
        VMSTATE_END_OF_LIST()
    }
};

static void st7789_class_init(ObjectClass *klass, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);
    SSIPeripheralClass *k = SSI_PERIPHERAL_CLASS(klass);

    RESETTABLE_CLASS(klass)->phases.hold = st7789_reset_hold;
    k->cs_polarity = SSI_CS_LOW;
    k->realize = st7789_realize;
    k->transfer = st7789_transfer;
    dc->vmsd = &vmstate_st7789;
    dc->desc = "ST7789 LCD controller";
    set_bit(DEVICE_CATEGORY_DISPLAY, dc->categories);
}

static const TypeInfo st7789_types[] = {
    {
        .name = TYPE_ST7789,
        .parent = TYPE_SSI_PERIPHERAL,
        .instance_size = sizeof(ST7789State),
        .class_init = st7789_class_init,
    },
};

DEFINE_TYPES(st7789_types)
