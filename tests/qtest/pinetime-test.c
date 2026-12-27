/*
 * QTest testcase for the PineTime machine and its nRF52832 SoC
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "libqtest.h"
#include "qemu/bitops.h"

#define FICR_PART       0x10000100
#define UICR_PSELRESET  0x10001200
#define POWER           0x40000000
#define SPIM            0x40003000
#define TWIM            0x40004000
#define GPIOTE          0x40006000
#define SAADC           0x40007000
#define WDT             0x40010000
#define ECB             0x4000E000
#define RTC1            0x40011000
#define NVMC            0x4001E000
#define GPIO            0x50000000
#define SRAM            0x20000000
#define DWT             0xE0001000

#define PIN_FLASH_CS    5
#define PIN_BUTTON      13
#define PIN_TOUCH_IRQ   28

#define LFCLK_HZ        32768
#define SECOND_NS       1000000000LL

static void configure_input(QTestState *qts, unsigned pin, unsigned sense)
{
    qtest_writel(qts, GPIO + 0x700 + pin * 4, sense << 16);
}

static void test_identity(void)
{
    QTestState *qts = qtest_init("-M pinetime");

    g_assert_cmphex(qtest_readl(qts, FICR_PART), ==, 0x52832);

    /* Vendor start-up code programs UICR once, then expects it to persist */
    qtest_writel(qts, NVMC + 0x504, 1);
    qtest_writel(qts, UICR_PSELRESET, 21);
    qtest_system_reset(qts);
    g_assert_cmpuint(qtest_readl(qts, UICR_PSELRESET), ==, 21);

    /* Flash erases in 4 KiB pages */
    qtest_writel(qts, NVMC + 0x504, 1);
    qtest_writel(qts, 0x7F000, 0x12345678);
    qtest_writel(qts, 0x7FFFC, 0x12345678);
    qtest_writel(qts, NVMC + 0x504, 2);
    qtest_writel(qts, NVMC + 0x508, 0x7F000);
    g_assert_cmphex(qtest_readl(qts, 0x7F000), ==, 0xFFFFFFFF);
    g_assert_cmphex(qtest_readl(qts, 0x7FFFC), ==, 0xFFFFFFFF);

    qtest_quit(qts);
}

static void test_rtc(void)
{
    QTestState *qts = qtest_init("-M pinetime");

    qtest_writel(qts, RTC1 + 0x508, 31);            /* PRESCALER: 1024 Hz */
    qtest_writel(qts, RTC1 + 0x540, 1024);          /* CC[0] */
    qtest_writel(qts, RTC1 + 0x344, BIT(16));       /* EVTENSET: COMPARE0 */
    qtest_writel(qts, RTC1 + 0x000, 1);             /* START */

    qtest_clock_step(qts, SECOND_NS - SECOND_NS / 1024);
    g_assert_cmpuint(qtest_readl(qts, RTC1 + 0x504), ==, 1023);
    g_assert_cmpuint(qtest_readl(qts, RTC1 + 0x140), ==, 0);
    qtest_clock_step(qts, SECOND_NS / 1024 + 1);
    g_assert_cmpuint(qtest_readl(qts, RTC1 + 0x504), ==, 1024);
    g_assert_cmpuint(qtest_readl(qts, RTC1 + 0x140), ==, 1);
    /* TICK stays silent unless enabled */
    g_assert_cmpuint(qtest_readl(qts, RTC1 + 0x100), ==, 0);

    /* The 24-bit counter overflows */
    qtest_writel(qts, RTC1 + 0x344, BIT(1));        /* EVTENSET: OVRFLW */
    qtest_writel(qts, RTC1 + 0x00C, 1);             /* TRIGOVRFLW */
    g_assert_cmphex(qtest_readl(qts, RTC1 + 0x504), ==, 0xFFFFF0);
    qtest_clock_step(qts, SECOND_NS / 1024 * 17);
    g_assert_cmpuint(qtest_readl(qts, RTC1 + 0x104), ==, 1);
    g_assert_cmpuint(qtest_readl(qts, RTC1 + 0x504), <, 16);

    /* A stopped counter holds its value */
    qtest_writel(qts, RTC1 + 0x004, 1);             /* STOP */
    qtest_writel(qts, RTC1 + 0x008, 1);             /* CLEAR */
    qtest_clock_step(qts, SECOND_NS);
    g_assert_cmpuint(qtest_readl(qts, RTC1 + 0x504), ==, 0);

    qtest_quit(qts);
}

static void test_rtc_hold(void)
{
    QTestState *qts = qtest_init("-M pinetime");

    qtest_writel(qts, RTC1 + 0x508, 31);            /* PRESCALER: 1024 Hz */
    qtest_writel(qts, RTC1 + 0x540, 1024);          /* CC[0] */
    qtest_writel(qts, RTC1 + 0x304, BIT(16));       /* INTENSET: COMPARE0 */
    qtest_writel(qts, RTC1 + 0x000, 1);             /* START */

    /* The counter waits at the compare value for a slow guest */
    qtest_clock_step(qts, SECOND_NS + SECOND_NS / 20);
    g_assert_cmpuint(qtest_readl(qts, RTC1 + 0x140), ==, 1);
    g_assert_cmpuint(qtest_readl(qts, RTC1 + 0x504), ==, 1024);

    /* Once acknowledged, it runs at double speed until it catches up */
    qtest_writel(qts, RTC1 + 0x140, 0);
    qtest_clock_step(qts, SECOND_NS / 40);
    g_assert_cmpuint(qtest_readl(qts, RTC1 + 0x504), ==, 1024 + 51);
    qtest_clock_step(qts, SECOND_NS / 40 * 3);
    g_assert_cmpuint(qtest_readl(qts, RTC1 + 0x504), ==, 1024 + 153);

    qtest_quit(qts);
}

static void test_dwt(void)
{
    QTestState *qts = qtest_init("-M pinetime");

    qtest_clock_step(qts, 1000);
    g_assert_cmpuint(qtest_readl(qts, DWT + 0x4), ==, 0);
    qtest_writel(qts, DWT + 0x0, 1);                /* CYCCNTENA */
    qtest_clock_step(qts, 1000);
    g_assert_cmpuint(qtest_readl(qts, DWT + 0x4), ==, 64);

    qtest_quit(qts);
}

static void test_ecb(void)
{
    /* FIPS 197, appendix C.1 */
    static const uint8_t in[] = {
        0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07,
        0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f,
        0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77,
        0x88, 0x99, 0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff,
    };
    static const uint8_t expected[] = {
        0x69, 0xc4, 0xe0, 0xd8, 0x6a, 0x7b, 0x04, 0x30,
        0xd8, 0xcd, 0xb7, 0x80, 0x70, 0xb4, 0xc5, 0x5a,
    };
    uint8_t out[sizeof(expected)];
    QTestState *qts = qtest_init("-M pinetime");

    qtest_memwrite(qts, SRAM, in, sizeof(in));
    qtest_writel(qts, ECB + 0x504, SRAM);           /* ECBDATAPTR */
    qtest_writel(qts, ECB + 0x000, 1);              /* STARTECB */
    g_assert_cmpuint(qtest_readl(qts, ECB + 0x100), ==, 1);
    qtest_memread(qts, SRAM + sizeof(in), out, sizeof(out));
    g_assert_cmpmem(out, sizeof(out), expected, sizeof(expected));

    qtest_quit(qts);
}

static void test_watchdog(void)
{
    QTestState *qts = qtest_init("-M pinetime");

    qtest_writel(qts, WDT + 0x504, LFCLK_HZ - 1);   /* CRV: one second */
    qtest_writel(qts, WDT + 0x000, 1);              /* START */
    qtest_clock_step(qts, SECOND_NS / 2);
    qtest_writel(qts, WDT + 0x600, 0x6E524635);     /* RR[0] */
    qtest_clock_step(qts, SECOND_NS * 3 / 4);
    g_assert_cmpuint(qtest_readl(qts, WDT + 0x400), ==, 1);

    qtest_clock_step(qts, SECOND_NS / 2);
    qtest_qmp_eventwait(qts, "RESET");
    g_assert_cmpuint(qtest_readl(qts, WDT + 0x400), ==, 0);
    g_assert_cmphex(qtest_readl(qts, POWER + 0x400), ==, BIT(1));

    qtest_quit(qts);
}

static void test_spi_flash(void)
{
    QTestState *qts = qtest_init("-M pinetime");

    qtest_writeb(qts, SRAM, 0x9F);                  /* Read identification */
    qtest_writel(qts, GPIO + 0x508, BIT(PIN_FLASH_CS));
    qtest_writel(qts, GPIO + 0x518, BIT(PIN_FLASH_CS));
    qtest_writel(qts, SPIM + 0x500, 7);             /* ENABLE */
    qtest_writel(qts, SPIM + 0x544, SRAM);          /* TXD.PTR */
    qtest_writel(qts, SPIM + 0x548, 1);             /* TXD.MAXCNT */
    qtest_writel(qts, SPIM + 0x534, SRAM + 4);      /* RXD.PTR */
    qtest_writel(qts, SPIM + 0x538, 4);             /* RXD.MAXCNT */
    qtest_writel(qts, GPIO + 0x50C, BIT(PIN_FLASH_CS));
    qtest_writel(qts, SPIM + 0x010, 1);             /* START */

    g_assert_cmpuint(qtest_readl(qts, SPIM + 0x118), ==, 1);
    g_assert_cmpuint(qtest_readl(qts, SPIM + 0x53C), ==, 4);
    g_assert_cmphex(qtest_readl(qts, SRAM + 4), ==, 0x1640C800);

    qtest_quit(qts);
}

static uint8_t read_touch_register(QTestState *qts, uint8_t address)
{
    qtest_writeb(qts, SRAM, address);
    qtest_writel(qts, TWIM + 0x500, 6);             /* ENABLE */
    qtest_writel(qts, TWIM + 0x588, 0x15);          /* ADDRESS */
    qtest_writel(qts, TWIM + 0x544, SRAM);          /* TXD.PTR */
    qtest_writel(qts, TWIM + 0x548, 1);             /* TXD.MAXCNT */
    qtest_writel(qts, TWIM + 0x534, SRAM + 4);      /* RXD.PTR */
    qtest_writel(qts, TWIM + 0x538, 1);             /* RXD.MAXCNT */
    qtest_writel(qts, TWIM + 0x200, BIT(7) | BIT(12)); /* SHORTS */
    qtest_writel(qts, TWIM + 0x008, 1);             /* STARTTX */
    g_assert_cmpuint(qtest_readl(qts, TWIM + 0x124), ==, 0);
    return qtest_readb(qts, SRAM + 4);
}

static void send_pointer(QTestState *qts, unsigned x, unsigned y, bool down)
{
    qtest_qmp_assert_success(qts,
        "{ 'execute': 'input-send-event', 'arguments': { 'events': ["
        "  { 'type': 'abs', 'data': { 'axis': 'x', 'value': %u } },"
        "  { 'type': 'abs', 'data': { 'axis': 'y', 'value': %u } },"
        "  { 'type': 'btn', 'data': { 'button': 'left', 'down': %i } }"
        "] } }", x, y, down);
}

static void test_touch(void)
{
    QTestState *qts = qtest_init("-M pinetime");

    g_assert_cmphex(read_touch_register(qts, 0xA7), ==, 0xB4);

    /* An absent device does not acknowledge */
    qtest_writel(qts, TWIM + 0x588, 0x18);
    qtest_writel(qts, TWIM + 0x008, 1);
    g_assert_cmpuint(qtest_readl(qts, TWIM + 0x124), ==, 1);
    g_assert_cmphex(qtest_readl(qts, TWIM + 0x4C4), ==, BIT(1));
    qtest_writel(qts, TWIM + 0x124, 0);

    configure_input(qts, PIN_TOUCH_IRQ, 3);
    g_assert_cmpuint(qtest_readl(qts, GPIOTE + 0x17C), ==, 0);
    send_pointer(qts, 0x4000, 0x6000, true);
    g_assert_cmpuint(qtest_readl(qts, GPIOTE + 0x17C), ==, 1);
    g_assert_cmpuint(read_touch_register(qts, 0x02), ==, 1);
    g_assert_cmpuint(read_touch_register(qts, 0x04), ==, 119);

    qtest_clock_step(qts, SECOND_NS / 10);
    send_pointer(qts, 0x4000, 0x2000, true);
    g_assert_cmpuint(read_touch_register(qts, 0x01), ==, 2);

    qtest_clock_step(qts, SECOND_NS / 10);
    send_pointer(qts, 0x4000, 0x2000, false);
    g_assert_cmpuint(read_touch_register(qts, 0x02), ==, 0);

    qtest_quit(qts);
}

static void send_button(QTestState *qts, bool down)
{
    qtest_qmp_assert_success(qts,
        "{ 'execute': 'input-send-event', 'arguments': { 'events': ["
        "  { 'type': 'key', 'data': { 'down': %i,"
        "    'key': { 'type': 'qcode', 'data': 'ret' } } } ] } }", down);
}

static void test_button(void)
{
    QTestState *qts = qtest_init("-M pinetime");

    qtest_irq_intercept_in(qts, "/machine/soc/armv7m");
    configure_input(qts, PIN_BUTTON, 2);
    qtest_writel(qts, GPIOTE + 0x304, BIT(31));     /* INTENSET: PORT */
    g_assert_false(qtest_get_irq(qts, 6));

    send_button(qts, true);
    g_assert_true(qtest_get_irq(qts, 6));
    g_assert_true(qtest_readl(qts, GPIO + 0x510) & BIT(PIN_BUTTON));
    qtest_writel(qts, GPIOTE + 0x17C, 0);
    g_assert_false(qtest_get_irq(qts, 6));
    send_button(qts, false);
    g_assert_false(qtest_readl(qts, GPIO + 0x510) & BIT(PIN_BUTTON));

    qtest_quit(qts);
}

static void test_battery(void)
{
    QTestState *qts = qtest_init("-M pinetime");

    qtest_writel(qts, SAADC + 0x510, 8);            /* CH[0].PSELP: AIN7 */
    qtest_writel(qts, SAADC + 0x518, 2 << 8);       /* CH[0].CONFIG: 1/4 */
    qtest_writel(qts, SAADC + 0x5F0, 1);            /* RESOLUTION: 10 bits */
    qtest_writel(qts, SAADC + 0x62C, SRAM);         /* RESULT.PTR */
    qtest_writel(qts, SAADC + 0x630, 1);            /* RESULT.MAXCNT */
    qtest_writel(qts, SAADC + 0x000, 1);            /* START */
    qtest_writel(qts, SAADC + 0x004, 1);            /* SAMPLE */
    g_assert_cmpuint(qtest_readl(qts, SAADC + 0x104), ==, 1);
    /* 2.0 V / 4 against 0.6 V full scale */
    g_assert_cmpuint(qtest_readw(qts, SRAM), ==, 1024 * 5 / 6);

    qtest_quit(qts);
}

int main(int argc, char **argv)
{
    g_test_init(&argc, &argv, NULL);

    qtest_add_func("/pinetime/identity", test_identity);
    qtest_add_func("/pinetime/rtc", test_rtc);
    qtest_add_func("/pinetime/rtc-hold", test_rtc_hold);
    qtest_add_func("/pinetime/dwt", test_dwt);
    qtest_add_func("/pinetime/ecb", test_ecb);
    qtest_add_func("/pinetime/watchdog", test_watchdog);
    qtest_add_func("/pinetime/spi-flash", test_spi_flash);
    qtest_add_func("/pinetime/touch", test_touch);
    qtest_add_func("/pinetime/button", test_button);
    qtest_add_func("/pinetime/battery", test_battery);

    return g_test_run();
}
