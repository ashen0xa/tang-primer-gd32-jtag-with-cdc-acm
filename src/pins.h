// SPDX-License-Identifier: MIT
#pragma once
// The host test supplies an edge-level model of precisely these operations.
#ifdef MODEL
#include "pins_model.h"
#else
#include <libopencm3/cm3/systick.h>
#include <libopencm3/gd32/gpio.h>
#include <libopencm3/gd32/rcc.h>
#include <libopencm3/stm32/spi.h>

#define PIN_TMS GPIO4
#define PIN_TCK GPIO5
#define PIN_TDO GPIO6
#define PIN_TDI GPIO7
#define SPI_PINS (PIN_TCK | PIN_TDI | PIN_TDO)
#define OUTPUT_PINS (PIN_TMS | PIN_TCK | PIN_TDI)

static inline bool read_tdo(void) {
    return GPIO_IDR(GPIOA) & PIN_TDO;
}

static inline void drive(uint8_t v) {
    uint32_t set = (v & TMS ? PIN_TMS : 0) | (v & TDI ? PIN_TDI : 0) | (v & TCK ? PIN_TCK : 0);
    GPIO_BSRR(GPIOA) = set | ((OUTPUT_PINS ^ set) << 16);
}

static inline void wait_cycles(unsigned cycles) {
    // Down counter reloads every millisecond. Longest half-period is 500 us.
    unsigned start = STK_CVR;
    for (;;) {
        unsigned now = STK_CVR;
        unsigned elapsed = start >= now ? start - now : start + TICKS_PER_MS - now;
        if (elapsed >= cycles)
            return;
    }
}

static void pins_init(uint8_t initial) {
    rcc_periph_clock_enable(RCC_SPI1); // GD32 SPI0, libopencm3 SPI1
    rcc_periph_reset_pulse(RST_SPI1);
    drive(initial);
    gpio_set_output_options(GPIOA, GPIO_OTYPE_PP, GPIO_OSPEED_HIGH, PIN_TMS);
    gpio_set_output_options(GPIOA, JTAG_PUSH_PULL ? GPIO_OTYPE_PP : GPIO_OTYPE_OD, GPIO_OSPEED_HIGH,
                            PIN_TCK | PIN_TDI);
    gpio_mode_setup(GPIOA, GPIO_MODE_INPUT, GPIO_PUPD_PULLUP, PIN_TDO);
    gpio_mode_setup(GPIOA, GPIO_MODE_OUTPUT, GPIO_PUPD_NONE, OUTPUT_PINS);
    gpio_set_af(GPIOA, GPIO_AF0, SPI_PINS);
}

static void spi_configure(unsigned divider) {
    spi_disable(SPI1);
    spi_init_master(SPI1, divider << 3, SPI_CR1_CPOL_CLK_TO_0_WHEN_IDLE,
                    SPI_CR1_CPHA_CLK_TRANSITION_1, SPI_CR1_DFF_8BIT, SPI_CR1_MSBFIRST);
    spi_enable_software_slave_management(SPI1);
    spi_set_nss_high(SPI1); // PA4 stays GPIO for TMS
}

static inline void spi_begin(void) {
    spi_enable(SPI1);
    // Switch all three pins at once. Keep TDO's pull-up and the chosen
    // TCK/TDI output type across both functions.
    const uint32_t mask = GPIO_MODE_MASK(5) | GPIO_MODE_MASK(6) | GPIO_MODE_MASK(7);
    GPIO_MODER(GPIOA) = (GPIO_MODER(GPIOA) & ~mask) | GPIO_MODE(5, GPIO_MODE_AF) |
                        GPIO_MODE(6, GPIO_MODE_AF) | GPIO_MODE(7, GPIO_MODE_AF);
}

static inline uint8_t spi_exchange(uint8_t byte) {
    // Only one byte in flight, so an interrupt cannot overrun the receiver.
    while (!(SPI_SR(SPI1) & SPI_SR_TXE)) {
    }
    SPI_DR(SPI1) = byte;
    while (!(SPI_SR(SPI1) & SPI_SR_RXNE)) {
    }
    return SPI_DR(SPI1);
}

static inline void spi_end(uint8_t last) {
    while (SPI_SR(SPI1) & SPI_SR_BSY) {
    }
    drive(last);
    const uint32_t mask = GPIO_MODE_MASK(5) | GPIO_MODE_MASK(6) | GPIO_MODE_MASK(7);
    GPIO_MODER(GPIOA) = (GPIO_MODER(GPIOA) & ~mask) | GPIO_MODE(5, GPIO_MODE_OUTPUT) |
                        GPIO_MODE(7, GPIO_MODE_OUTPUT);
    spi_disable(SPI1);
}
#endif
