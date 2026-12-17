// SPDX-License-Identifier: MIT
#include "probe.h"
#include <stddef.h>
#include "pins.h"

static uint8_t levels;
static unsigned half_period;
static int divider;

void jtag_speed(unsigned khz, bool allow_spi) {
    if (!khz)
        khz = 1;
    divider = allow_spi ? spi_divider(khz) : -1;
    half_period = ((CORE_HZ / 2000u) + khz - 1) / khz;
    if (divider >= 0)
        spi_configure(divider);
}

void jtag_init(void) {
    levels = TMS | TDI;
    pins_init(levels);
    jtag_speed(100, false);
}

bool jtag_sample(void) {
    return read_tdo();
}

void jtag_set(uint8_t mask, uint8_t value) {
    mask &= OUTPUTS;
    levels = (levels & ~mask) | (value & mask);
    drive(levels);
    wait_cycles(half_period);
}

// SPI handles the byte prefix with constant TMS. GPIO handles the last
// 0..7 bits and all slow scans. Both paths leave TCK low and TDI stable.
static bool scan(uint8_t fixed, const uint8_t *tx, uint8_t *rx, unsigned bits) {
    uint8_t tms = fixed & TMS;
    uint8_t fill = (fixed & TDI) ? 0xff : 0;
    bool last = read_tdo();
    if (!bits) {
        jtag_set(OUTPUTS, fixed & ~TCK);
        return read_tdo();
    }
    if (divider >= 0 && bits >= 8) {
        levels = tms | ((tx ? *tx : fill) & 0x80 ? TDI : 0);
        drive(levels); // preload low SCK before the mux changes
        spi_begin();
        while (bits >= 8) {
            uint8_t byte = tx ? *tx++ : fill;
            uint8_t input = spi_exchange(byte); // drain RX even on NO_READ
            if (rx)
                *rx++ = input;
            levels = tms | (byte & 1 ? TDI : 0);
            last = input & 1;
            bits -= 8;
        }
        spi_end(levels);
    }
    while (bits) {
        uint8_t byte = tx ? *tx++ : fill;
        unsigned count = bits >= 8 ? 8 : bits;
        uint8_t input = 0;
        for (unsigned i = 0; i < count; i++) {
            levels = tms | ((byte & (0x80u >> i)) ? TDI : 0);
            drive(levels);
            wait_cycles(half_period);
            drive(levels | TCK);
            wait_cycles(half_period);
            last = read_tdo();
            if (last)
                input |= 0x80u >> i;
            drive(levels);
        }
        if (rx)
            *rx++ = input;
        bits -= count;
    }
    return last;
}

void jtag_shift(const uint8_t *tx, uint8_t *rx, unsigned bits) {
    scan(0, tx, rx, bits);
}

bool jtag_clocks(uint8_t value, unsigned count) {
    return scan(value, NULL, NULL, count);
}
