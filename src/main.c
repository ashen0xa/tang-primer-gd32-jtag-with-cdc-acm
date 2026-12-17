// SPDX-License-Identifier: MIT
#include "probe.h"
#include "console.h"
#include "usb.h"

int main(void) {
    enum mode mode = board_init();
    jtag_init();
    if (mode == DIRTY)
        console_init();
    usb_init(mode);
    board_attach();
    struct button key = {.since = millis()};
    for (;;) {
        usb_poll();
        if (button_event(&key, board_button(), millis()))
            board_reboot(mode == DIRTY ? ANLOGIC : DIRTY);
    }
}
