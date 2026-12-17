# GNU Arm Embedded. The vendored library is built once for both drive options.
PREFIX ?= arm-none-eabi-
CC = $(PREFIX)gcc
HOSTCC ?= cc
PYTHON ?= python3
CM3 = vendor/libopencm3
LIB = $(CM3)/lib
INC = -Isrc -I$(CM3)/include
ARCH = -mcpu=cortex-m3 -mthumb
WARN = -Wall -Wextra -Werror
CFLAGS = $(ARCH) -std=gnu11 -Os -g3 -ffunction-sections -fdata-sections \
         -ffreestanding -fno-builtin -DGD32F1X0 $(INC) -MMD -MP $(WARN)
LINK = $(ARCH) -nostdlib -L$(LIB) -Tapplication.ld -Wl,--gc-sections
CM3_SRC = cm3/vector cm3/scb cm3/systick cm3/nvic gd32/f1x0/rcc \
    stm32/common/rcc_common_all stm32/common/gpio_common_all stm32/common/gpio_common_f0234 \
    stm32/common/spi_common_all stm32/common/spi_common_v1 \
    stm32/common/usart_common_all stm32/common/usart_common_v2 \
    stm32/st_usbfs_v1 stm32/common/st_usbfs_core usb/usb usb/usb_standard usb/usb_control
LIB_OBJS = $(addprefix build/cm3/,$(addsuffix .o,$(CM3_SRC)))
SRC = main board usb descriptors console jtag protocol runtime
.PHONY: all open-drain push-pull clean test
all: open-drain push-pull
build/cm3/%.o: $(LIB)/%.c Makefile
	@mkdir -p $(@D)
	@$(CC) $(CPPFLAGS) $(CFLAGS) -c $< -o $@
define variant
$(1): build/$(1)/primer.bin
build/$(1)/%.o: src/%.c Makefile
	@mkdir -p $$(@D)
	@$(CC) $(CPPFLAGS) $(CFLAGS) -DJTAG_PUSH_PULL=$(2) -c $$< -o $$@
build/$(1)/primer.elf: $$(addprefix build/$(1)/,$$(addsuffix .o,$$(SRC))) $$(LIB_OBJS) application.ld $$(LIB)/cortex-m-generic.ld
	@$(CC) $(LINK) -Wl,-Map=$$(@D)/primer.map $$(filter %.o,$$^) -lgcc -o $$@
	@$(PREFIX)size $$@
build/$(1)/primer.bin: build/$(1)/primer.elf tools/check_image.py
	@$(PREFIX)objcopy -O binary $$< $$@
	@$(PYTHON) tools/check_image.py $$@
endef
$(eval $(call variant,open-drain,0))
$(eval $(call variant,push-pull,1))
clean:
	rm -rf build
-include $(LIB_OBJS:.o=.d) $(wildcard build/*/*.d)

TEST_SRC = tests/test.c src/protocol.c src/jtag.c src/descriptors.c src/usb.c \
           $(LIB)/usb/usb.c $(LIB)/usb/usb_control.c $(LIB)/usb/usb_standard.c
test:
	@mkdir -p build
	$(HOSTCC) -std=gnu11 -O2 -g $(WARN) $(HOSTFLAGS) $(INC) -Itests -I$(LIB)/usb \
	    -DMODEL $(TEST_SRC) -o build/test
	./build/test

.PHONY: test-arm
test-arm: all
	PREFIX=$(PREFIX) $(PYTHON) tests/arm_smoke.py
