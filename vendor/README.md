# libopencm3 integration

The first commit imports the files needed from [libopencm3 at a3977e14519e](https://github.com/libopencm3/libopencm3/tree/a3977e14519e4cff8d1feb96445655465797908b). This is a source subset, including the two generated GD32F1x0 NVIC files. The firmware Makefile compiles those sources directly. There are no submodules or downloads. To regenerate the IRQ files, run the following from a full checkout at the pinned revision and copy the generated nvic.h and vector_nvic.c alongside the matching irq.json and rcc.c.

```sh
./scripts/irq2nvic_h ./include/libopencm3/gd32/f1x0/irq.json
```

Local changes on 2026-12-17 are isolated in the commits after the import.

- Select the existing SPI v1, USART v2 and USB FS v1 drivers for GD32F1X0. The GD32 memory map, clock driver, GPIO and NVIC remain selected. Add the USART clock helper for the board's APB clock selection.
- Route logical OUT 8 to physical slot 7 for Anlogic. Both cannot be used at once. The callback gets slot 7 and reads that slot. Endpoint halt/status operations on address 8 also use slot 7. Reset software NAK state on bus reset and reconfiguration.
- Check configuration descriptor indices and guard interface requests before SET_CONFIGURATION.

The upstream library is LGPL-3.0-or-later. Original headers and license texts are included. The bundle supplies the source and build instructions for rebuilding and relinking with modified library code. No Anlogic binary, dapboot binary or third-party JTAG firmware source is included.

The experimental USB diagnostic branch checks the completion bits on data
endpoints and counts conflicts with ISTR.DIR. The Arm test deliberately injects
a conflicting DIR bit. This tests a failure mechanism, without establishing
that the silicon produced that condition on a physical board.

Single-buffer data OUT reception combines clearing CTR_RX and changing
STAT_RX to VALID in one endpoint register write after consuming the packet.
Forced NAK and endpoint zero retain their previous handling. Polling also
leaves the controller register untouched when the SOF mask is unchanged.
