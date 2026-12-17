// SPDX-License-Identifier: MIT
#pragma once
#include <libopencm3/usb/cdc.h>
#include <stdbool.h>
#include <stddef.h>

void console_init(void);
void console_open(bool active);
bool console_set_line(const struct usb_cdc_line_coding *line);
const struct usb_cdc_line_coding *console_line(void);
bool console_can_accept(void);
void console_write(const uint8_t *data, size_t n);
size_t console_read(uint8_t *data, size_t capacity);
