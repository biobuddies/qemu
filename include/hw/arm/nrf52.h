/*
 * Nordic Semiconductor nRF52 Series SoC peripheral layout
 *
 * nRF52832 Product Specification v1.4
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef HW_ARM_NRF52_H
#define HW_ARM_NRF52_H

#define NRF52_PERIPHERAL_SIZE   0x1000
#define NRF52_LFCLK_HZ          32768

#define NRF52_FICR_BASE         0x10000000
#define NRF52_UICR_BASE         0x10001000
#define NRF52_SRAM_BASE         0x20000000
#define NRF52_APB_BASE          0x40000000
#define NRF52_APB_SIZE          0x00080000

#define NRF52_POWER_BASE        0x40000000
#define NRF52_UART0_BASE        0x40002000
#define NRF52_SPIM0_BASE        0x40003000
#define NRF52_TWIM1_BASE        0x40004000
#define NRF52_GPIOTE_BASE       0x40006000
#define NRF52_SAADC_BASE        0x40007000
#define NRF52_TIMER0_BASE       0x40008000
#define NRF52_RTC0_BASE         0x4000B000
#define NRF52_RNG_BASE          0x4000D000
#define NRF52_ECB_BASE          0x4000E000
#define NRF52_WDT_BASE          0x40010000
#define NRF52_RTC1_BASE         0x40011000
#define NRF52_TIMER3_BASE       0x4001A000
#define NRF52_NVMC_BASE         0x4001E000
#define NRF52_PPI_BASE          0x4001F000
#define NRF52_RTC2_BASE         0x40024000
#define NRF52_GPIO_BASE         0x50000000

/* The peripheral ID doubles as the interrupt number */
#define NRF52_BASE_TO_IRQ(base) (((base) >> 12) & 0x3F)

#endif
