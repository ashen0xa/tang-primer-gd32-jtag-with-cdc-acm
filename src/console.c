// SPDX-License-Identifier: MIT
#include "console.h"
#include "probe.h"
#include <libopencm3/cm3/nvic.h>
#include <libopencm3/gd32/gpio.h>
#include <libopencm3/gd32/rcc.h>
#include <libopencm3/stm32/usart.h>

#define TX_PIN GPIO6
#define RX_PIN GPIO7
#define UART USART1 // GD32 USART0
#define RX_ERRORS (USART_ISR_FE | USART_ISR_NF | USART_ISR_PE | USART_ISR_ORE)

static struct usb_cdc_line_coding line = {.dwDTERate = 115200, .bDataBits = 8};
static bool opened;
static volatile unsigned errors, dropped;

// Single producer/consumer per direction. Publish each head only after
// filling the data. The IRQ consumes tx and produces rx.
static volatile uint8_t tx[512], rx[2048];
static volatile unsigned tx_head, tx_tail, rx_head, rx_tail;

void usart1_isr(void) {
    uint32_t status = USART_ISR(UART);
    if (status & RX_ERRORS) {
        USART_ICR(UART) = status & RX_ERRORS;
        errors++;
    }
    if (status & USART_ISR_RXNE) {
        uint8_t value = usart_recv(UART);
        if (!(status & (USART_ISR_FE | USART_ISR_PE | USART_ISR_NF))) {
            if (rx_head - rx_tail < sizeof rx) {
                rx[rx_head % sizeof rx] = value;
                rx_head++;
            } else
                dropped++;
        }
    }
    if ((status & USART_ISR_TXE) && (USART_CR1(UART) & USART_CR1_TXEIE)) {
        if (tx_tail != tx_head) {
            usart_send(UART, tx[tx_tail % sizeof tx]);
            tx_tail++;
        } else
            usart_disable_tx_interrupt(UART);
    }
}

static void apply_line(void) {
    nvic_disable_irq(NVIC_USART1_IRQ);
    gpio_mode_setup(GPIOB, GPIO_MODE_INPUT, GPIO_PUPD_NONE, TX_PIN);
    rcc_periph_reset_pulse(RST_USART1);
    tx_head = tx_tail = rx_head = rx_tail = 0;
    if (!opened)
        return;
    usart_set_baudrate(UART, line.dwDTERate);
    usart_set_mode(UART, USART_MODE_TX_RX);
    usart_enable_rx_interrupt(UART);
    usart_enable(UART);
    gpio_mode_setup(GPIOB, GPIO_MODE_AF, GPIO_PUPD_NONE, TX_PIN);
    nvic_clear_pending_irq(NVIC_USART1_IRQ);
    nvic_enable_irq(NVIC_USART1_IRQ);
}

void console_init(void) {
    rcc_periph_clock_enable(RCC_USART1);
    gpio_set_af(GPIOB, GPIO_AF0, TX_PIN | RX_PIN);
    gpio_set_output_options(GPIOB, GPIO_OTYPE_PP, GPIO_OSPEED_MED, TX_PIN);
    gpio_mode_setup(GPIOB, GPIO_MODE_AF, GPIO_PUPD_PULLUP, RX_PIN);
    apply_line();
}

void console_open(bool active) {
    if (opened == active)
        return;
    opened = active;
    apply_line();
}

bool console_set_line(const struct usb_cdc_line_coding *request) {
    unsigned baud = request->dwDTERate;
    if (baud < 1200 || baud > 1000000 || request->bDataBits != 8 ||
        request->bCharFormat != USB_CDC_1_STOP_BITS || request->bParityType != USB_CDC_NO_PARITY)
        return false;
    if (baud != line.dwDTERate) {
        line = *request;
        if (opened)
            apply_line();
    }
    return true;
}

const struct usb_cdc_line_coding *console_line(void) {
    return &line;
}

bool console_can_accept(void) {
    return tx_head - tx_tail <= sizeof tx - PACKET_SIZE;
}

void console_write(const uint8_t *data, size_t n) {
    if (!opened || !n || n > PACKET_SIZE || !console_can_accept())
        return;
    unsigned head = tx_head;
    for (size_t i = 0; i < n; i++)
        tx[(head + i) % sizeof tx] = data[i];
    tx_head = head + n;
    usart_enable_tx_interrupt(UART);
}

size_t console_read(uint8_t *data, size_t capacity) {
    size_t n = 0;
    while (n < capacity && rx_tail != rx_head) {
        data[n++] = rx[rx_tail % sizeof rx];
        rx_tail++;
    }
    return n;
}
