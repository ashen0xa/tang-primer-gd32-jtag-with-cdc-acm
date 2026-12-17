// SPDX-License-Identifier: MIT
#pragma once
#include "board.h"
#include <libopencm3/usb/usbd.h>

enum endpoint {
    DIRTY_OUT = 0x01,
    JTAG_IN = 0x82,
    NOTIFY_IN = 0x83,
    UART_OUT = 0x04,
    UART_IN = 0x84,
    ANLOGIC_OUT = 0x06,
    ANLOGIC_CONFIG = 0x08
};
enum { CONTROL_IF = 1, DATA_IF = 2 };
extern const struct usb_device_descriptor devices[2];
extern const struct usb_config_descriptor configs[2];
void usb_init(enum mode mode);
void usb_poll(void);
