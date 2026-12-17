// SPDX-License-Identifier: MIT
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define CORE_HZ 72000000u
#define TICKS_PER_MS (CORE_HZ / 1000u)

enum mode { DIRTY, ANLOGIC, DFU };
enum mode board_init(void);
void board_attach(void);
void board_reboot(enum mode mode) __attribute__((noreturn));
bool board_button(void);
uint32_t millis(void);
void serial_number(char out[25]);
