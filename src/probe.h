// SPDX-License-Identifier: MIT
#pragma once
#include "board.h"

enum signal_bits { TCK = 2, TDI = 4, TDO = 8, TMS = 16, OUTPUTS = TCK | TDI | TMS };
enum { PACKET_SIZE = 64, SWITCH_MS = 1000 };

// SPI prescaler encoding, or -1 for GPIO. The request is a ceiling.
int spi_divider(unsigned khz);
void jtag_init(void);
void jtag_speed(unsigned khz, bool allow_spi);
void jtag_set(uint8_t mask, uint8_t levels);
bool jtag_sample(void);
void jtag_shift(const uint8_t *tx, uint8_t *rx, unsigned bits);
bool jtag_clocks(uint8_t levels, unsigned count);
unsigned dirty_packet(const uint8_t *in, unsigned size, uint8_t *out);
void anlogic_packet(const uint8_t *in, unsigned size, uint8_t *out);
void anlogic_speed(uint8_t code);

struct button {
    enum { WAIT_RELEASE, READY, HELD, RELEASED } state;
    uint32_t since;
};
bool button_event(struct button *key, bool down, uint32_t now);
