// SPDX-License-Identifier: MIT
#include "probe.h"
#include <string.h>

enum command {
    STOP = 0,
    INFO = 1,
    FREQ = 2,
    XFER = 3,
    SETSIG = 4,
    GETSIG = 5,
    CLK = 6,
    EXTEND = 0x40,
    NO_READ = 0x80,
    READOUT = 0x80,
};

int spi_divider(unsigned khz) {
    if (khz <= 1000)
        return -1;
    // SPI0 is on APB2 at 72 MHz. Skip /2 (above the F150 SPI limit).
    for (int br = 1; br <= 7; br++)
        if ((CORE_HZ / 1000u) <= (khz << (br + 1)))
            return br;
    return -1;
}

// Validate the entire packet before issuing any clocks. A full 496-bit
// transfer ends at the packet boundary, without a trailing STOP byte.
static unsigned run(const uint8_t *p, unsigned left, uint8_t *reply) {
    static const char info[10] = "DJTAG2\n";
    unsigned used = 0;
    while (left) {
        uint8_t op = *p++;
        left--;
        if (op == STOP)
            break;
        unsigned take = 0, give = 0, bits = 0;
        switch (op) {
        case INFO:
            give = sizeof info;
            break;
        case FREQ:
        case SETSIG:
        case CLK:
        case CLK | READOUT:
            take = 2;
            give = op == (CLK | READOUT);
            break;
        case GETSIG:
            give = 1;
            break;
        case XFER:
        case XFER | NO_READ:
        case XFER | EXTEND:
        case XFER | EXTEND | NO_READ:
            if (!left)
                return PACKET_SIZE + 1;
            bits = p[0] + ((op & EXTEND) ? 256 : 0);
            take = 1 + (bits + 7) / 8;
            if (!(op & NO_READ))
                give = take - 1;
            break;
        default:
            return PACKET_SIZE + 1;
        }
        if (take > left || used + give > PACKET_SIZE)
            return PACKET_SIZE + 1;
        if (reply) {
            uint8_t *dst = reply + used;
            switch (op & 0x3f) {
            case INFO:
                memcpy(dst, info, sizeof info);
                break;
            case FREQ:
                jtag_speed(((unsigned)p[0] << 8) | p[1], true);
                break;
            case SETSIG:
                jtag_set(p[0], p[1]);
                break;
            case GETSIG:
                *dst = jtag_sample() ? TDO : 0;
                break;
            case XFER:
                if (bits)
                    jtag_shift(p + 1, give ? dst : NULL, bits);
                break;
            case CLK: {
                bool last = jtag_clocks(p[0], p[1]);
                if (give)
                    *dst = last ? 0xff : 0;
                break;
            }
            }
        }
        used += give;
        left -= take;
        p += take;
    }
    return used;
}

unsigned dirty_packet(const uint8_t *in, unsigned size, uint8_t *out) {
    if (size > PACKET_SIZE || run(in, size, NULL) > PACKET_SIZE)
        return 0;
    return run(in, size, out);
}

static uint8_t signals(uint8_t n) {
    return (n & 1 ? TMS : 0) | (n & 2 ? TDI : 0) | (n & 4 ? TCK : 0);
}

void anlogic_packet(const uint8_t *in, unsigned size, uint8_t *out) {
    for (unsigned i = 0; i < size; i++) {
        uint8_t b = in[i];
        uint8_t result = jtag_sample();
        jtag_set(OUTPUTS, signals(b));
        result |= jtag_sample() << 4;
        jtag_set(OUTPUTS, signals(b >> 4));
        out[i] = result;
    }
}

void anlogic_speed(uint8_t code) {
    unsigned khz = code >= 255   ? 90
                   : code >= 232 ? 100
                   : code >= 112 ? 200
                   : code >= 56  ? 400
                                 : 500;
    jtag_speed(khz, false);
}

// USER is shared with FPGA K16 and is sampled by dapboot at reset.
// Wait for a debounced release before restarting, never reset while held.
bool button_event(struct button *key, bool down, uint32_t now) {
    switch (key->state) {
    case WAIT_RELEASE:
        if (down)
            key->since = now;
        else if (now - key->since >= 40)
            key->state = READY;
        break;
    case READY:
        if (down) {
            key->state = HELD;
            key->since = now;
        }
        break;
    case HELD:
        if (!down) {
            key->state = now - key->since >= SWITCH_MS ? RELEASED : READY;
            key->since = now;
        }
        break;
    case RELEASED:
        if (down)
            key->since = now;
        else if (now - key->since >= 40) {
            key->state = READY;
            return true;
        }
        break;
    }
    return false;
}
