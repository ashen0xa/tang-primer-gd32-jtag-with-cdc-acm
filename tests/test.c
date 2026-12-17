// SPDX-License-Identifier: MIT
// Actual USB core + application, with modeled pin operations and USB endpoints.
#include "probe.h"
#include "console.h"
#include "usb.h"
#include "pins_model.h"
#include <libopencm3/usb/bos.h>
#include "usb_private.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <setjmp.h>

unsigned edges, bursts, spi_bytes, br;
uint8_t pins, trace[1024];
bool in_spi;
bool model_tdo(void) {
    return !(pins & TDI);
}

static void start_trace(void) {
    edges = bursts = spi_bytes = 0;
}

static void test_scans(void) {
    const unsigned speeds[] = {100, 1000, 1001, 1125, 2250, 4500, 9000, 16000};
    const int dividers[] = {-1, -1, 6, 5, 4, 3, 2, 2};
    uint8_t p[64], out[64];
    for (unsigned s = 0; s < sizeof(speeds) / sizeof(*speeds); s++) {
        assert(spi_divider(speeds[s]) == dividers[s]);
        unsigned f = speeds[s];
        assert(!dirty_packet((uint8_t[]){2, f >> 8, f, 0}, 4, out));
        if (dividers[s] >= 0)
            assert(br == (unsigned)dividers[s]);
        for (unsigned bits = 1; bits <= 496; bits++) {
            unsigned n = (bits + 7) / 8;
            p[0] = bits >= 256 ? 0x43 : 3;
            p[1] = bits;
            for (unsigned i = 0; i < n; i++)
                p[i + 2] = (bits + i * 87) ^ 0x92;
            for (unsigned skip = 0; skip < 2; skip++) {
                if (skip)
                    p[0] |= 0x80;
                start_trace();
                memset(out, 0xaa, sizeof out);
                assert(dirty_packet(p, n + 2, out) == (skip ? 0 : n));
                assert(edges == bits && !(pins & TCK) && !in_spi);
                assert(spi_bytes == (f > 1000 ? bits / 8 : 0));
                assert(bursts == (spi_bytes != 0));
                for (unsigned i = 0; i < bits; i++) {
                    unsigned mask = 128u >> (i % 8);
                    unsigned value = (p[2 + i / 8] & mask) ? TDI : 0;
                    assert(trace[i] == (value | TCK));
                    if (!skip)
                        assert(!!(out[i / 8] & mask) == !value);
                }
                assert(out[skip ? 0 : n] == 0xaa);
            }
        }
    }
    start_trace();
    // Final bit with TMS high. GETSIG must sample before TCK drops.
    uint8_t final[] = {4, 22, 16, 4, 22, 18, 5, 0};
    assert(dirty_packet(final, sizeof final, out) == 1 && out[0] == TDO);
    assert(edges == 1 && trace[0] == (TMS | TCK));
    assert(dirty_packet((uint8_t[]){0x86, 20, 65}, 3, out) == 1 && !out[0]);
    assert(edges == 66 && spi_bytes == 8);
    for (unsigned i = 1; i < 66; i++)
        assert(trace[i] == OUTPUTS);
    start_trace();
    assert(!dirty_packet((uint8_t[]){6, 0, 4, 3, 255}, 5, out) && !edges);
    memset(p, 1, sizeof p);
    assert(!dirty_packet(p, 64, out));
    assert(!dirty_packet((uint8_t[]){0xc3, 255}, 2, out));
    puts("PASS: 7936 scans, 1..496 bits, NO_READ, SPI/GPIO boundaries, CLK, final bit, malformed "
         "packets");
}

static void test_button(void) {
    struct button key = {0};
    assert(!button_event(&key, true, 5));
    assert(!button_event(&key, false, 50));
    assert(!button_event(&key, true, 60));
    assert(!button_event(&key, false, 180));
    assert(!button_event(&key, true, UINT32_MAX - 600));
    assert(!button_event(&key, true, 450));
    assert(!button_event(&key, false, 500));
    assert(!button_event(&key, true, 502));
    assert(!button_event(&key, false, 525));
    assert(button_event(&key, false, 550));
    assert(!button_event(&key, false, 1050));
    puts("PASS: USER short press, long hold, release bounce, millisecond wrap");
}

static struct _usbd_device device;
static struct packet {
    uint8_t data[64];
    unsigned n;
    bool pending;
} in[9], out[9];
static bool nak[9], opened, stall, blocked;
static unsigned endpoints, allocated;
static struct usb_cdc_line_coding line = {.dwDTERate = 115200, .bDataBits = 8};
static unsigned echo_count;
static uint8_t echo[64];
static jmp_buf reboot;

void board_reboot(enum mode m) {
    longjmp(reboot, m + 1);
}

void serial_number(char s[25]) {
    strcpy(s, "123456781234567812345678");
}

void console_open(bool active) {
    opened = active;
}

bool console_set_line(const struct usb_cdc_line_coding *p) {
    line = *p;
    return true;
}

const struct usb_cdc_line_coding *console_line(void) {
    return &line;
}

bool console_can_accept(void) {
    return !blocked;
}

void console_write(const uint8_t *p, size_t n) {
    assert(opened);
    memcpy(echo, p, n);
    echo_count = n;
}

size_t console_read(uint8_t *p, size_t n) {
    if (!echo_count)
        return 0;
    assert(echo_count <= n);
    memcpy(p, echo, echo_count);
    n = echo_count;
    echo_count = 0;
    return n;
}

static usbd_device *init(void) {
    memset(&device, 0, sizeof device);
    return &device;
}

static void poll(usbd_device *d) {
    (void)d;
}

static void addr(usbd_device *d, uint8_t a) {
    (void)d;
    (void)a;
}

static void reset_eps(usbd_device *d) {
    (void)d;
    endpoints = 0;
    allocated = 64 + 128;
    memset(in, 0, sizeof in);
    memset(out, 0, sizeof out);
    memset(nak, 0, sizeof nak);
}

static void setup_ep(usbd_device *d, uint8_t a, uint8_t type, uint16_t size,
                     usbd_endpoint_callback cb) {
    if (!a)
        return;
    assert(type == USB_ENDPOINT_ATTR_BULK || type == USB_ENDPOINT_ATTR_INTERRUPT);
    allocated += size;
    assert(allocated <= 512);
    unsigned ep = a & 127;
    endpoints |= 1u << ep;
    if (ep == 8)
        ep = 7;
    d->user_callback_ctr[ep][a & 128 ? USB_TRANSACTION_IN : USB_TRANSACTION_OUT] = cb;
}

static void set_nak(usbd_device *d, uint8_t a, uint8_t b) {
    (void)d;
    nak[a] = b;
}

static void set_stall(usbd_device *d, uint8_t a, uint8_t b) {
    (void)d;
    (void)a;
    stall = b;
}

static uint16_t write_ep(usbd_device *d, uint8_t a, const void *p, uint16_t n) {
    (void)d;
    struct packet *b = &in[a & 127];
    assert(n <= 64 && !b->pending);
    if (n)
        memcpy(b->data, p, n);
    b->n = n;
    b->pending = true;
    return n;
}

static uint16_t read_ep(usbd_device *d, uint8_t ep, void *p, uint16_t n) {
    (void)d;
    struct packet *b = &out[ep];
    assert(b->pending && b->n <= n);
    if (b->n)
        memcpy(p, b->data, b->n);
    b->pending = false;
    return b->n;
}

const struct _usbd_driver st_usbfs_v1_usb_driver = {.init = init,
                                                    .set_address = addr,
                                                    .ep_setup = setup_ep,
                                                    .ep_reset = reset_eps,
                                                    .ep_stall_set = set_stall,
                                                    .ep_nak_set = set_nak,
                                                    .ep_write_packet = write_ep,
                                                    .ep_read_packet = read_ep,
                                                    .poll = poll};
static void send_out(unsigned ep, const uint8_t *p, unsigned n) {
    if (ep == 8)
        ep = 7;
    assert(!nak[ep] && !out[ep].pending && n <= 64);
    if (n)
        memcpy(out[ep].data, p, n);
    out[ep].n = n;
    out[ep].pending = true;
    device.user_callback_ctr[ep][USB_TRANSACTION_OUT](&device, ep);
    usb_poll();
}

static unsigned read_in(unsigned ep, uint8_t *p) {
    struct packet *b = &in[ep];
    assert(b->pending);
    unsigned n = b->n;
    if (n)
        memcpy(p, b->data, n);
    b->pending = false;
    device.user_callback_ctr[ep][USB_TRANSACTION_IN](&device, ep);
    usb_poll();
    return n;
}

static void setup(unsigned type, unsigned req, unsigned val, unsigned idx, unsigned n) {
    device.control_state.req = (struct usb_setup_data){
        .bmRequestType = type, .bRequest = req, .wValue = val, .wIndex = idx, .wLength = n};
    device.user_callback_ctr[0][USB_TRANSACTION_SETUP](&device, 0);
    assert(!stall);
}

static unsigned get(unsigned type, unsigned req, unsigned val, unsigned idx, unsigned n,
                    uint8_t *buf) {
    setup(type, req, val, idx, n);
    unsigned count = 0;
    while (in[0].pending)
        count += read_in(0, buf + count);
    send_out(0, NULL, 0);
    return count;
}

static void enumerate(enum mode m) {
    uint8_t buf[256];
    usb_init(m);
    _usbd_reset(&device);
    assert(get(128, 6, 0x100, 0, 18, buf) == 18);
    assert(buf[8] == (m == DIRTY ? 9 : 0x47) && buf[9] == (m == DIRTY ? 0x12 : 5));
    assert(buf[10] == (m == DIRTY ? 0xca : 2) && buf[11] == (m == DIRTY ? 0xc0 : 0x10));
    unsigned n = get(128, 6, 0x200, 0, 255, buf);
    assert(n == (m == DIRTY ? 98 : 39) && buf[2] == n && buf[4] == (m == DIRTY ? 3 : 1));
    unsigned seen = 0;
    for (unsigned i = 0; i < n; i += buf[i]) {
        assert(buf[i] >= 2 && i + buf[i] <= n);
        if (buf[i + 1] == 5)
            seen |= 1u << (buf[i + 2] & 127);
    }
    setup(0, 9, 1, 0, 0);
    assert(read_in(0, NULL) == 0 && endpoints == seen);
    assert(allocated == (m == DIRTY ? 464 : 384));
}

static void test_usb(void) {
    uint8_t buf[256];
    enumerate(DIRTY);
    setup(33, 32, 0, 1, 7);
    send_out(0, (uint8_t[]){0, 0x84, 3, 0, 0, 0, 8}, 7);
    assert(!read_in(0, NULL) && line.dwDTERate == 230400);
    setup(33, 34, 3, 1, 0);
    assert(!read_in(0, NULL) && opened);
    send_out(1, (uint8_t[]){1, 0}, 2);
    assert(read_in(2, buf) == 10 && !memcmp(buf, "DJTAG2\n", 7));
    send_out(1, (uint8_t[]){2, 0x11, 0x94, 0}, 4);
    uint8_t command[64] = {0xc3, 240};
    for (unsigned i = 0; i < 64; i++) {
        start_trace();
        send_out(1, command, 64);
        assert(!in[2].pending && edges == 496 && spi_bytes == 62);
    }
    blocked = true;
    send_out(4, (uint8_t[]){'a', 'b', 'c'}, 3);
    assert(nak[4]);
    send_out(1, (uint8_t[]){3, 8, 0x15}, 3);
    assert(read_in(2, buf) == 1 && buf[0] == 0xea);
    assert(read_in(4, buf) == 3 && !memcmp(buf, "abc", 3));
    blocked = false;
    usb_poll();
    assert(!nak[4]);
    // Fill the eight reply slots behind an IN packet, then drain in order.
    for (unsigned i = 0; i < 9; i++)
        send_out(1, (uint8_t[]){3, 8, i}, 3);
    assert(nak[1]);
    assert(get(0xc1, 0x53, 0, 0, 24, buf) == 24);
    assert(buf[18] == 8 && buf[19] && buf[20] && buf[22] == 3 && buf[23] == 3);
    assert(nak[1]);
    for (unsigned i = 0; i < 9; i++)
        assert(read_in(2, buf) == 1 && buf[0] == 255 - i);
    assert(!nak[1]);
    int jump = setjmp(reboot);
    if (!jump) {
        setup(0x41, 0x52, ANLOGIC, 0, 0);
        assert(in[0].pending);
        read_in(0, NULL);
        abort();
    }
    assert(jump == ANLOGIC + 1);
    _usbd_reset(&device);
    assert(!opened);
    enumerate(ANLOGIC);
    start_trace();
    send_out(8, (uint8_t[]){1, 0}, 2);
    memset(buf, 0x40, 64);
    for (unsigned i = 0; i < 8; i++)
        send_out(6, buf, 64);
    assert(edges == 512 && !spi_bytes);
    for (unsigned i = 0; i < 8; i++) {
        assert(read_in(2, buf) == 64);
        for (unsigned k = 0; k < 64; k++)
            assert(buf[k] & 16);
    }
    memset(buf, 0x55, 64);
    buf[0] = 0x51;
    send_out(6, buf, 64);
    assert(edges == 513);
    jump = setjmp(reboot);
    if (!jump) {
        send_out(8, (uint8_t[]){0x5a, 0xa5}, 2);
        abort();
    }
    assert(jump == DFU + 1);
    puts("PASS: libopencm3 USB control, both descriptors, CDC, backpressure, Anlogic 512-byte "
         "exchange, reboot requests");
}

int main(void) {
    jtag_init();
    test_scans();
    test_button();
    test_usb();
}
