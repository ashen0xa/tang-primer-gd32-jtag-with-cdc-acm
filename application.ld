/* Lichee-Pi dapboot lives at 0x08000000. Limit code to the first 32 KiB.
 * GD32F150G8 uses 8 KiB SRAM. Leave its upper 32 KiB flash area free. */
MEMORY {
    rom (rx)  : ORIGIN = 0x08002000, LENGTH = 24K
    ram (rwx) : ORIGIN = 0x20000000, LENGTH = 8K
}
INCLUDE cortex-m-generic.ld
ASSERT(_ebss + 1536 <= _stack, "not enough stack")
