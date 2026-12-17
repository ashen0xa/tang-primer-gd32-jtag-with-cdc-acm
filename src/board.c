// SPDX-License-Identifier: MIT
#include "board.h"
#include <libopencm3/cm3/cortex.h>
#include <libopencm3/cm3/nvic.h>
#include <libopencm3/cm3/scb.h>
#include <libopencm3/cm3/systick.h>
#include <libopencm3/gd32/gpio.h>
#include <libopencm3/gd32/rcc.h>

#define USER_KEY GPIO1
#define USB_PULLUP GPIO3
#define POWER_BACKUP_WRITE (1u << 8)
#define DAPBOOT_MAGIC 0x544f4f42u
#define LEGACY_ONCE 0x414e4c47u
#define BOOT_FLAG MMIO32(BACKUP_REGS_BASE)
#define MODE_FLAG MMIO32(BACKUP_REGS_BASE + 4)

static volatile uint32_t uptime;
void sys_tick_handler(void) {
    uptime++;
}
uint32_t millis(void) {
    return uptime;
}

static void sleep_ms(uint32_t ms) {
    uint32_t start = millis();
    while ((uint32_t)(millis() - start) < ms) {
    }
}

static void clock_init(void) {
    // dapboot may enter with PLL running. Move to IRC8M before changing it.
    rcc_osc_on(RCC_HSI);
    rcc_wait_for_osc_ready(RCC_HSI);
    rcc_set_sysclk_source(RCC_CFGR_SW_SYSCLKSEL_HSICLK);
    while (rcc_system_clock_source() != RCC_CFGR_SWS_SYSCLKSEL_HSICLK) {
    }
    rcc_periph_clock_disable(RCC_USB);
    rcc_osc_off(RCC_PLL);
    while (RCC_CR & RCC_CR_PLLRDY) {
    }
    rcc_osc_off(RCC_HSE);
    while (RCC_CR & RCC_CR_HSERDY) {
    }
    RCC_CR |= RCC_CR_HSEBYP; // U5 is a 24 MHz oscillator on PF0
    RCC_CFGR3 = 0;
    static const struct rcc_clock_scale clock = {
        .use_hse = true,
        .pll_hse_prediv = RCC_CFGR2_PREDIV_DIV2,
        .pllmul = RCC_CFGR_PLLMUL_PLL_CLK_MUL6,
        .hpre = RCC_CFGR_HPRE_SYSCLK_NODIV,
        .ppre1 = RCC_CFGR_PPRE1_HCLK_DIV2,
        .ppre2 = RCC_CFGR_PPRE2_HCLK_NODIV,
        .adcpre = RCC_CFGR_ADCPRE_PCLK2_DIV8,
        .usbpre = RCC_CFGR_USBPRE_PLL_CLK_DIV1_5,
        .ahb_frequency = CORE_HZ,
        .apb1_frequency = CORE_HZ / 2,
        .apb2_frequency = CORE_HZ,
    };
    rcc_clock_setup_pll(&clock);
    while (rcc_system_clock_source() != RCC_CFGR_SWS_SYSCLKSEL_PLLCLK) {
    }
}

static void backup_flags(enum mode mode) {
    MMIO32(POWER_CONTROL_BASE) |= POWER_BACKUP_WRITE;
    (void)MMIO32(POWER_CONTROL_BASE);
    MODE_FLAG = mode == ANLOGIC ? LEGACY_ONCE : 0;
    BOOT_FLAG = mode == DFU ? DAPBOOT_MAGIC : 0;
    MMIO32(POWER_CONTROL_BASE) &= ~POWER_BACKUP_WRITE;
}

enum mode board_init(void) {
    cm_disable_interrupts();
    SCB_VTOR = 0x08002000u;
    for (unsigned i = 0; i < NVIC_IRQ_COUNT; i++) {
        nvic_disable_irq(i);
        nvic_clear_pending_irq(i);
    }
    clock_init();
    rcc_periph_clock_enable(RCC_GPIOA);
    rcc_periph_clock_enable(RCC_GPIOB);
    rcc_periph_clock_enable(RCC_PWR);
    gpio_clear(GPIOB, USB_PULLUP);
    gpio_mode_setup(GPIOB, GPIO_MODE_OUTPUT, GPIO_PUPD_NONE, USB_PULLUP);
    gpio_mode_setup(GPIOA, GPIO_MODE_INPUT, GPIO_PUPD_PULLUP, USER_KEY);
    enum mode mode = MODE_FLAG == LEGACY_ONCE ? ANLOGIC : DIRTY;
    backup_flags(DIRTY); // the next ordinary reset always returns to DirtyJTAG
    systick_set_clocksource(STK_CSR_CLKSOURCE_AHB);
    systick_set_reload(TICKS_PER_MS - 1);
    systick_clear();
    systick_interrupt_enable();
    systick_counter_enable();
    cm_enable_interrupts();
    rcc_periph_clock_enable(RCC_USB);
    rcc_periph_reset_pulse(RST_USB);
    sleep_ms(50);
    return mode;
}

void board_attach(void) {
    gpio_set(GPIOB, USB_PULLUP);
}

bool board_button(void) {
    return !gpio_get(GPIOA, USER_KEY);
}

void board_reboot(enum mode next) {
    gpio_clear(GPIOB, USB_PULLUP);
    backup_flags(next);
    sleep_ms(100);
    scb_reset_system();
}

void serial_number(char out[25]) {
    const uint32_t uid[] = {DESIG_UNIQUE_ID0, DESIG_UNIQUE_ID1, DESIG_UNIQUE_ID2};
    for (unsigned i = 0; i < 24; i++)
        out[i] = "0123456789ABCDEF"[(uid[i / 8] >> (28 - 4 * (i % 8))) & 15];
    out[24] = 0;
}
