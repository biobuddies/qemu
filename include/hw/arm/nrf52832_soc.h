/*
 * Nordic Semiconductor nRF52832 SoC
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * QEMU interface:
 *  + QOM property "memory": board memory, mapped beneath the SoC
 *  + QOM property "serial0": UART0 character device
 *  + unnamed GPIO inputs and outputs 0..31: pins P0.00 to P0.31; a negative
 *    level leaves a pin floating
 */

#ifndef HW_ARM_NRF52832_SOC_H
#define HW_ARM_NRF52832_SOC_H

#include "hw/adc/nrf52_saadc.h"
#include "hw/arm/armv7m.h"
#include "hw/char/nrf51_uart.h"
#include "hw/core/clock.h"
#include "hw/core/sysbus.h"
#include "hw/gpio/nrf51_gpio.h"
#include "hw/gpio/nrf52_gpiote.h"
#include "hw/i2c/nrf52_twim.h"
#include "hw/misc/nrf51_rng.h"
#include "hw/misc/nrf52_ecb.h"
#include "hw/misc/nrf52_power.h"
#include "hw/misc/nrf52_ppi.h"
#include "hw/nvram/nrf51_nvm.h"
#include "hw/ssi/nrf52_spim.h"
#include "hw/timer/nrf51_timer.h"
#include "hw/timer/nrf52_rtc.h"
#include "hw/watchdog/nrf52_wdt.h"
#include "qom/object.h"

#define TYPE_NRF52832_SOC "nrf52832-soc"
OBJECT_DECLARE_SIMPLE_TYPE(NRF52832State, NRF52832_SOC)

#define NRF52832_FLASH_SIZE     (512 * KiB)
#define NRF52832_SRAM_SIZE      (64 * KiB)
#define NRF52832_NUM_IRQS       39
#define NRF52832_NUM_RTCS       3
#define NRF52832_NUM_TIMERS     5

struct NRF52832State {
    SysBusDevice parent_obj;

    ARMv7MState armv7m;
    NRF52PowerState power;
    NRF51UARTState uart;
    NRF52SPIMState spim;
    NRF52TWIMState twim;
    NRF52GPIOTEState gpiote;
    NRF52SAADCState saadc;
    NRF51TimerState timer[NRF52832_NUM_TIMERS];
    NRF52RTCState rtc[NRF52832_NUM_RTCS];
    NRF51RNGState rng;
    NRF52ECBState ecb;
    NRF52WDTState wdt;
    NRF51NVMState nvm;
    NRF52PPIState ppi;
    NRF51GPIOState gpio;

    MemoryRegion *board_memory;
    MemoryRegion container;
    MemoryRegion sram;
    Clock *sysclk;
};

#endif
