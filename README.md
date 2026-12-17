# Tang Primer JTAG and UART

Firmware for the **GD32F150G8** on the original Sipeed Tang Primer (Anlogic EG4S20BG256, 24 MHz oscillator). Program or scan the FPGA and keep a serial terminal open through the same USB cable. No button press is needed for this workflow.

| Mode | USB ID | Interfaces | openFPGALoader cable |
|---|---|---|---|
| Normal boot | `1209:c0ca` | DirtyJTAG v2 and CDC ACM | `-c dirtyJtag` |
| Compatibility | `0547:1002` | Anlogic JTAG only, GPIO up to 500 kHz | `-c anlogicCable` |
| Existing dapboot | `1209:db42` | DFU application download | Use dfu-util |

**Status** — The new libopencm3 implementation has passed native tests and emulated Arm tests. Electrical timing, USB enumeration, FPGA programming, UART reliability and mode switching still need a board test. The compatibility target is openFPGALoader's Anlogic driver. The proprietary Tang Dynasty programmer is unverified.

## Build

Install GNU Make, Arm GNU bare-metal GCC and binutils with newlib headers, Python 3 and a native C compiler for the tests. The repository includes the [libopencm3 sources and local changes](vendor/README.md). Building works offline.

```sh
make -j4
make test
# Optional, after installing Python unicorn 2.x
make test-arm
```

Choose the TCK/TDI drive type at build time. Plain `make` builds both variants. Each directory also contains the ELF and linker map. None of the Make targets writes to hardware.

| Target | Application | When to use |
|---|---|---|
| `make open-drain` | `build/open-drain/primer.bin` | Board pull-ups R37/R38 (4.7 kΩ to Vb0) set the high level. Start at 100 kHz. |
| `make push-pull` | `build/push-pull/primer.bin` | Faster rising edges. **Only use while Bank 0 (Vb0) stays at 3.3 V.** |

The drive setting applies to both USB modes and survives GPIO/SPI pin switching. TMS is always push-pull. Check all signal voltages if you have modified the board. The firmware cannot detect Vb0.

## Install or recover

The [Tang dapboot configuration](https://github.com/Lichee-Pi/dapboot/blob/eb091e3db89ec28e8bace602ab736fd73816be17/src/gd32f150/tang/config.h) places the application at `0x08002000`. The linker leaves 8 KiB for dapboot, confines the application to the next 24 KiB and uses 8 KiB of SRAM. The initial stack pointer is `0x20002000`. These are application images for this layout.

1. Keep a known working application and your verified SWD backup. Check that holding USER while applying USB power enters the expected bootloader. The board's RESET button resets the FPGA.
2. Check that FPGA J13 is an input or high impedance in all designs, including the one loaded at power-up. A serial port probe can assert DTR and cause the GD32 to drive J13.
3. With one matching board connected, close the JTAG and serial clients. Hold USER at power-up to enter dapboot, then release it. Alternatively, run `python3 tools/cable.py legacy-dfu` on the previous Anlogic + CDC implementation, or `python3 tools/cable.py dfu` on this version. The tool requires PyUSB and libusb. The legacy command sends `5a a5` to OUT 08 and is intended only for a known compatible board.
4. Run `dfu-util -l` and verify a single Tang dapboot target at alternate setting 0. Download **one** application. The following example installs the open-drain build. Substitute the push-pull path for a board with fixed 3.3 V Vb0.

```sh
dfu-util -d 1209:db42 -a 0 -D build/open-drain/primer.bin
```

Reconnect normally if needed. For rollback, hold USER at power-up and repeat the download with your previous application. The bootloader selects the destination. Never pass a full flash dump, a bootloader image or an FPGA bitstream to this command. Keep full dumps for SWD recovery.

## Use both interfaces

Give your account access to the USB device and the serial port. Use an openFPGALoader build with DirtyJTAG support. Specify the cable explicitly because the `licheeTang` board preset selects the Anlogic cable on its own.

```sh
python3 tools/cable.py status
openFPGALoader -b licheeTang -c dirtyJtag --freq 100000 --detect
ls -l /dev/serial/by-id/
```

Expect EG4S20 IDCODE `0x0a014c35` ignoring the version nibble. Open the CDC port with DTR asserted, initially at 115200 8N1. A stable by-id path is preferable in scripts. Leave the terminal open during JTAG use. Only interface 0 is claimed by the loader.

The console uses USART0 with a 2048-byte RX ring and 512-byte TX ring. It accepts 1200 to 1000000 baud, 8N1. There is no hardware flow control or BREAK support. DTR low disables the USART and leaves PB6 high impedance. Closing or changing the baud rate clears the queues. The USART interrupt runs during scans, but long slow scans can delay USB servicing. Continuous input exceeding the available buffering will lose bytes.

### Concurrent bench test

In Tang Dynasty target EG4S20BG256, build `fpga/loopback.v` with top module `loopback` and `fpga/loopback.adc`. Check the pin report. Load the resulting bitstream into FPGA SRAM and use pySerial for the bench. Close other terminals before running it.

```sh
openFPGALoader -b licheeTang -c dirtyJtag --freq 100000 -m loopback.bit
python3 tools/bench.py /dev/ttyACM0
# Exercise SPI on a 3.3 V push-pull setup
python3 tools/bench.py /dev/ttyACM0 --freq 4500000
```

The bench checks ten IDCODE scans while sending and comparing 10,240 bytes through the FPGA pads. It leaves the port open for the whole test. Check intermediate speeds and repeat actual SRAM loads before relying on a higher setting.

### Switch modes

After normal startup **hold USER for at least one second and release**. The firmware waits for a stable release before resetting so dapboot sees the key up. Repeat to return. Short presses leave USB alone. USER is also visible to FPGA logic on K16. Mode changes disconnect USB and close the serial connection. An ordinary power cycle returns to DirtyJTAG.

For unattended use, close clients and run the following. The helper waits for the expected USB ID on the same physical port. With multiple devices use `--serial SERIAL` for the helper.

```sh
python3 tools/cable.py anlogic
openFPGALoader -b licheeTang -c anlogicCable --freq 100000 --detect
python3 tools/cable.py dirty
```

The helper sends a vendor request to interface 0 with bmRequestType `0x41`, bRequest `0x52`, zero index and length, and wValue 0 for DirtyJTAG, 1 for Anlogic or 2 for DFU. The selection uses a one-shot RTC backup register across a software reset. Switching does not write flash.

## Implementation

| Signal | GD32 pin | EG4 ball | FPGA direction |
|---|---|---|---|
| TMS | PA4 | A15 | Input |
| TCK / SPI0 SCK | PA5 | C14 | Input |
| TDO / SPI0 MISO | PA6 | E14 | Output |
| TDI / SPI0 MOSI | PA7 | C12 | Input |
| USART0 TX | PB6 AF0 | J13 | UART RX input |
| USART0 RX | PB7 AF0 | H13 | UART TX output |
| USER | PA1, active low | K16 | Input |

The console pins are on Bank 1 at 3.3 V. PA11/PA12 carry USB and PB3 controls the D+ pull-up. The library uses one-based names SPI1 and USART1 for the GD32 peripherals SPI0 and USART0.

- [Protocol](src/protocol.c) validates a whole 64-byte packet before generating clocks. The `DJTAG2` response enables up to 496 bits per transfer. Write-only `NO_READ` scans generate no USB IN packet, including no zero-length packet. The SPI receiver is drained locally. Read scans still return TDO. TRST and SRST are unwired.
- [JTAG](src/jtag.c) and [pin control](src/pins.h) use GPIO through 1 MHz inclusive. Above 1 MHz, SPI mode 0 shifts complete bytes MSB first with TMS held constant. GPIO handles partial bytes, explicit pin changes and the final TAP transition. TCK returns low before switching pin functions.
- [USB](src/usb.c) and [descriptors](src/descriptors.c) put DirtyJTAG on OUT 01 and IN 82, CDC on interfaces 1 and 2 with endpoints 83, 04 and 84. Anlogic uses OUT 06, IN 82 and configuration OUT 08. The driver maps logical endpoint 8 to physical slot 7. The reply queue can hold a full 512-byte Anlogic exchange.
- [Board setup](src/board.c) configures the 24 MHz external oscillator, 72 MHz core/APB2 and 48 MHz USB clock. [Console](src/console.c) owns the USART and interrupt queues.

### Clock selection

The SPI divider rounds down to stay at or below the requested frequency. Both drive variants use the same table. Open-drain rise time depends on board capacitance, so verify edges before trying fast scans.

| Request in MHz | Nominal TCK within a byte |
|---|---|
| Up to 1.000 | GPIO, software delay plus overhead |
| 1.001 to 1.124 | 562.5 kHz |
| 1.125 to 2.249 | 1.125 MHz |
| 2.250 to 4.499 | 2.25 MHz |
| 4.500 to 8.999 | 4.5 MHz |
| 9.000 to 17.999 | 9 MHz |
| 18.000 or more | 18 MHz |

The [openFPGALoader DirtyJTAG driver examined](https://github.com/trabucayre/openFPGALoader/blob/552c8e200093d52a29b058d1438f805ea1080b50/src/dirtyJtag.cpp) caps requests at 16 MHz, giving 9 MHz here. Its displayed frequency precedes divider selection. SPI runs one byte at a time. Byte gaps, interrupts, GPIO tails and USB scheduling reduce sustained throughput.

## Tests and licensing

`make test` exercises 7,936 modeled scans over all lengths from 1 through 496 bits, including write-only transfers, malformed commands, TAP exit, USER debounce, USB control, CDC backpressure and the [Anlogic cable](https://github.com/trabucayre/openFPGALoader/blob/552c8e200093d52a29b058d1438f805ea1080b50/src/anlogicCable.cpp) exchange. `make test-arm` executes both linked Thumb images with simulated peripherals, covering startup, USB slots, UART ISR, SPI loopback and reboot flags. Neither test measures hardware timing.

Original work is under the [MIT license](LICENSE). The bundled libopencm3 subset retains its [LGPL terms](vendor/libopencm3/COPYING.LGPL3). USB IDs are used for compatibility with existing host software. This is an independent firmware project.

## Diagnosing a bulk timeout

Stop the loader at its first failure. Before resetting the board, run
`python3 tools/dirty_probe.py` (PyUSB and libusb). It leaves JTAG alone.
Standard GET_STATUS reports a halt (STALL) but cannot distinguish NAK from
VALID. Version 0x0101 also supplies a read-only snapshot via interface 0
(request 0xc1/0x53, value 0, 24 bytes). Use the script from this checkout.

- RX=NAK, pending=0, paused=0, forced=0 persisting between snapshots is
  unexpected. No OUT buffer is armed and no packet awaits processing.
- RX=NAK, queued=8 and paused=1 means the firmware is applying backpressure.
  Check for unread replies on 0x82. One additional reply may be in flight.
- RX=VALID indicates the device was ready at sampling time. Capture usbmon
  around the first failed transfer to check the actual host traffic.
- dir_mismatch counts contradictory transfer direction and endpoint flags
  on non-control endpoints. The experimental driver uses the slot flags
  if only one direction completed. A nonzero count does not identify the
  cause by itself. ISTR is sampled during the diagnostic control transfer.
- On an unresponsive device, generate OpenOCD commands with
  `python3 tools/dirty_probe.py --swd build/open-drain/primer.elf` using
  the exact ELF for the installed image. Run them in a connected session
  without resetting. They halt the core briefly and then resume it.

Once the probe is responding, run `python3 tools/dirty_probe.py --run 400 600`
(frequencies in kHz). This resets the TAP, checks IDCODE, generates clock
bursts, and exercises write-only transfers in idle. It sends no FPGA
programming instructions. Repeat with `--gap-us 500` to slow host submission
without changing the requested clock within a packet. A timeout can affect
the transfer following the command that got stuck. Never blindly retry
individual JTAG packets because this could issue duplicate clocks.

To reproduce bulk-only failures without touching the TAP, try these on a
responsive device. They work on the older 0x0100 firmware as well. The
0x0101 diagnostic build adds the firmware-side packet count check.

```sh
python3 tools/dirty_probe.py --usb-only mixed
python3 tools/dirty_probe.py --usb-only short
python3 tools/dirty_probe.py --usb-only full
python3 tools/dirty_probe.py --usb-only mixed --gap-us 500
```

Each command sends 4096 STOP packets (4 bytes, 64 bytes or alternating),
then one INFO. Stop at the first failure and retain the printed snapshot.
Recover the device before starting a new comparison. The host gap is an
extra sleep and may be longer than requested. Passing USB-only tests says
nothing about the electrical limit of the JTAG pins.
