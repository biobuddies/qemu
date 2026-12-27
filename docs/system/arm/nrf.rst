Nordic nRF boards (``microbit``, ``pinetime``)
==============================================

The `Nordic nRF`_ chips are a family of Arm-based System-on-Chip that
are designed to be used for low-power and short-range wireless solutions.

.. _Nordic nRF: https://www.nordicsemi.com/Products

The nRF51 series is the first series for short range wireless applications.
It is superseded by the nRF52 series.
The following machines are based on this chip :

- ``microbit``       BBC micro:bit board with nRF51822 SoC

The following machines are based on the nRF52 series:

- ``pinetime``       PINE64 PineTime smartwatch with nRF52832 SoC

There are other series such as nRF53 and nRF91 which are currently not
supported by QEMU.

Supported devices (nRF51)
-------------------------

 * Arm Cortex-M0 (ARMv6-M)
 * Serial ports (UART)
 * Clock controller
 * Timers
 * Random Number Generator (RNG)
 * GPIO controller
 * NVMC
 * SWI

Missing devices (nRF51)
-----------------------

 * Watchdog
 * Real-Time Clock (RTC) controller
 * TWI (i2c)
 * SPI controller
 * Analog to Digital Converter (ADC)
 * Quadrature decoder
 * Radio

Supported devices (nRF52832 and PineTime)
-----------------------------------------

 * Arm Cortex-M4F (ARMv7E-M) with cycle counter
 * UART, GPIO, timers, RNG and NVMC, as on the nRF51
 * Clock and power controllers
 * Real-Time Clock (RTC) controllers
 * Watchdog
 * AES-ECB encryption
 * GPIOTE port event
 * SPI and TWI (i2c) masters with EasyDMA (SPIM0 and TWIM1 only)
 * Analog to Digital Converter (SAADC), reading a constant voltage
 * ST7789 240x240 LCD, with backlight either on or off
 * CST816S touch controller, driven by the pointer
 * 4 MiB SPI NOR flash
 * Side button, on the Return key

Missing devices (nRF52832 and PineTime)
---------------------------------------

 * Radio: Bluetooth firmware runs, but nothing can connect to it
 * PPI channels and GPIOTE channels: registers only store values
 * PWM, NFC, I2S, PDM, quadrature decoder, comparators and temperature sensor
 * Accelerometer and heart rate sensor: their i2c addresses do not answer
 * Vibration motor and charger

Boot options
------------

The Micro:bit machine can be started using the ``-device`` option to load a
firmware in `ihex format`_. Example:

.. _ihex format: https://en.wikipedia.org/wiki/Intel_HEX

.. code-block:: bash

  $ qemu-system-arm -M microbit -device loader,file=test.hex

The PineTime machine takes the same option, or an ELF file as ``-kernel``. Back
the SPI flash with a 4 MiB image to keep settings and files between runs:

.. code-block:: bash

  $ truncate -s 4M spi-flash.img
  $ qemu-system-arm -M pinetime -icount shift=4 -kernel pinetime-app.out \
      -drive if=mtd,format=raw,file=spi-flash.img

``-icount shift=4`` executes one instruction every 16 ns, close to one per cycle
of the 64 MHz CPU. Without it, a busy host can stall the guest between two
register writes for longer than real hardware ever could, and tickless firmware
may then miss its wake-up and reset through the watchdog.
