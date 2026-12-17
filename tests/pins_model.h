// SPDX-License-Identifier: MIT
#pragma once
#include <assert.h>
extern unsigned edges, bursts, spi_bytes, br;
extern uint8_t pins;
extern bool in_spi;
extern uint8_t trace[1024];
bool model_tdo(void);
static inline bool read_tdo(void) {
    return model_tdo();
}

static inline void pins_init(uint8_t value) {
    pins = value;
}

static inline void wait_cycles(unsigned cycles) {
    assert(cycles > 0);
}

static inline void drive(uint8_t value) {
    assert(!in_spi);
    if (!(pins & TCK) && (value & TCK)) {
        assert(edges < sizeof trace);
        trace[edges++] = value;
    }
    pins = value;
}

static inline void spi_configure(unsigned code) {
    br = code;
}

static inline void spi_begin(void) {
    assert(!in_spi && !(pins & TCK));
    in_spi = true;
    bursts++;
}

static inline uint8_t spi_exchange(uint8_t byte) {
    assert(in_spi);
    spi_bytes++;
    uint8_t ret = 0;
    for (unsigned n = 0; n < 8; n++) {
        pins = (pins & TMS) | ((byte & (128 >> n)) ? TDI : 0);
        assert(edges < sizeof trace);
        trace[edges++] = pins | TCK;
        ret = (ret << 1) | model_tdo();
    }
    return ret;
}

static inline void spi_end(uint8_t last) {
    assert(in_spi && pins == last);
    in_spi = false;
}
