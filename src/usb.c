// SPDX-License-Identifier: MIT
#include "usb.h"
#include "probe.h"
#include "console.h"
#include <string.h>

static enum mode persona;
static usbd_device *dev;
static bool configured, jtag_busy, uart_busy, jtag_paused, uart_paused;
static uint8_t jtag_out;
static char serial[25];
static const char *strings[] = {"Tang Primer", "DirtyJTAG + UART", serial};
static _Alignas(4) uint8_t control_buffer[128];

// Anlogic's host sends eight 64-byte packets before its first IN token.
// Keep packet boundaries for short DirtyJTAG responses and apply backpressure
// only to the affected OUT endpoint. USB callbacks all run from usb_poll().
struct packet {
    _Alignas(4) uint8_t bytes[PACKET_SIZE];
    unsigned size;
};
enum { QUEUE = 8 };
static struct packet replies[QUEUE];
static unsigned head, tail;

static void completed(usbd_device *d, uint8_t ep) {
    (void)d;
    if ((ep & 0x7f) == (JTAG_IN & 0x7f))
        jtag_busy = false;
    else
        uart_busy = false;
}

static void on_jtag(usbd_device *d, uint8_t ep) {
    _Alignas(4) uint8_t data[PACKET_SIZE];
    if (head - tail == QUEUE)
        return; // RX is already NAK with one pending packet
    struct packet *p = &replies[head % QUEUE];
    if (head - tail == QUEUE - 1) {
        usbd_ep_nak_set(d, ep, 1);
        jtag_paused = true;
    }
    unsigned n = usbd_ep_read_packet(d, ep, data, sizeof data);
    if (persona == DIRTY)
        p->size = dirty_packet(data, n, p->bytes);
    else {
        anlogic_packet(data, n, p->bytes);
        p->size = n;
    }
    // In particular, do not queue a ZLP for a NO_READ scan.
    if (p->size)
        head++;
}

static void legacy_config(usbd_device *d, uint8_t ep) {
    _Alignas(4) uint8_t data[PACKET_SIZE];
    if (usbd_ep_read_packet(d, ep, data, sizeof data) != 2)
        return;
    if (data[0] == 1)
        anlogic_speed(data[1]);
    if (data[0] == 0x5a && data[1] == 0xa5)
        board_reboot(DFU);
}

static void on_serial(usbd_device *d, uint8_t ep) {
    _Alignas(4) uint8_t data[PACKET_SIZE];
    // Keep the next OUT in hardware until there is room for a full packet.
    usbd_ep_nak_set(d, ep, 1);
    uart_paused = true;
    unsigned n = usbd_ep_read_packet(d, ep, data, sizeof data);
    console_write(data, n);
}

static void after_status(usbd_device *d, struct usb_setup_data *req) {
    (void)d;
    board_reboot((enum mode)req->wValue);
}

static enum usbd_request_return_codes control_request(usbd_device *d, struct usb_setup_data *r,
                                                      uint8_t **data, uint16_t *n,
                                                      usbd_control_complete_callback *complete) {
    (void)d;
    if (!configured)
        return USBD_REQ_NEXT_CALLBACK;
    // Vendor request to interface 0. Complete the status stage before reset.
    if (r->bmRequestType == 0x41 && r->bRequest == 0x52 && !r->wIndex && !r->wLength &&
        r->wValue <= DFU) {
        *complete = after_status;
        return USBD_REQ_HANDLED;
    }
    if (persona != DIRTY || r->wIndex != CONTROL_IF)
        return USBD_REQ_NEXT_CALLBACK;
    if (r->bmRequestType == 0x21 && r->bRequest == USB_CDC_REQ_SET_CONTROL_LINE_STATE && !*n) {
        console_open(r->wValue & 1);
        return USBD_REQ_HANDLED;
    }
    if (*n != sizeof(struct usb_cdc_line_coding))
        return USBD_REQ_NEXT_CALLBACK;
    if (r->bmRequestType == 0xa1 && r->bRequest == USB_CDC_REQ_GET_LINE_CODING) {
        memcpy(*data, console_line(), *n);
        return USBD_REQ_HANDLED;
    }
    if (r->bmRequestType == 0x21 && r->bRequest == USB_CDC_REQ_SET_LINE_CODING) {
        struct usb_cdc_line_coding line;
        memcpy(&line, *data, sizeof line);
        return console_set_line(&line) ? USBD_REQ_HANDLED : USBD_REQ_NOTSUPP;
    }
    return USBD_REQ_NEXT_CALLBACK;
}

static void reset_queues(void) {
    configured = jtag_busy = uart_busy = jtag_paused = uart_paused = false;
    head = tail = 0;
    if (persona == DIRTY)
        console_open(false);
}

static void configure(usbd_device *d, uint16_t value) {
    reset_queues();
    if (!value)
        return;
    jtag_speed(100, false);
    usbd_ep_setup(d, JTAG_IN, USB_ENDPOINT_ATTR_BULK, 64, completed);
    usbd_ep_setup(d, jtag_out, USB_ENDPOINT_ATTR_BULK, 64, on_jtag);
    if (persona == DIRTY) {
        usbd_ep_setup(d, NOTIFY_IN, USB_ENDPOINT_ATTR_INTERRUPT, 16, NULL);
        usbd_ep_setup(d, UART_IN, USB_ENDPOINT_ATTR_BULK, 64, completed);
        usbd_ep_setup(d, UART_OUT, USB_ENDPOINT_ATTR_BULK, 64, on_serial);
    } else {
        usbd_ep_setup(d, ANLOGIC_CONFIG, USB_ENDPOINT_ATTR_BULK, 64, legacy_config);
    }
    usbd_register_control_callback(d, 0, 0, control_request);
    configured = true;
}

void usb_init(enum mode mode) {
    persona = mode;
    jtag_out = mode == DIRTY ? DIRTY_OUT : ANLOGIC_OUT;
    strings[1] = mode == DIRTY ? "DirtyJTAG + UART" : "USB-JTAG-Cable";
    serial_number(serial);
    dev = usbd_init(&st_usbfs_v1_usb_driver, &devices[mode], &configs[mode], strings, 3,
                    control_buffer, sizeof control_buffer);
    usbd_register_reset_callback(dev, reset_queues);
    usbd_register_set_config_callback(dev, configure);
}

void usb_poll(void) {
    usbd_poll(dev);
    if (!configured)
        return;
    if (head != tail && !jtag_busy) {
        struct packet *p = &replies[tail % QUEUE];
        if (usbd_ep_write_packet(dev, JTAG_IN, p->bytes, p->size) == p->size) {
            jtag_busy = true;
            tail++;
        }
    }
    if (jtag_paused && head - tail < QUEUE) {
        jtag_paused = false;
        usbd_ep_nak_set(dev, jtag_out, 0);
    }
    if (persona != DIRTY)
        return;
    if (uart_paused && console_can_accept()) {
        uart_paused = false;
        usbd_ep_nak_set(dev, UART_OUT, 0);
    }
    if (!uart_busy) {
        // End a host read with a short packet, even at sustained RX rates.
        _Alignas(4) uint8_t data[PACKET_SIZE];
        unsigned n = console_read(data, PACKET_SIZE - 1);
        if (n)
            uart_busy = usbd_ep_write_packet(dev, UART_IN, data, n) == n;
    }
}
