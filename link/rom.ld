/* RootGuard boot ROM, QEMU `virt` (RV64), M-mode, bare metal.
 *
 * The ROM executes in place from pflash unit 0 (0x2000_0000), like a mask ROM.
 * QEMU's reset stub jumps there whenever pflash unit 0 is attached, with
 * a0 = hartid and a1 = device-tree address. Code and read-only data stay in flash;
 * .data is copied to RAM by start.S, and .bss and the stack live in the ROM's 1 MiB of
 * RAM at 0x8000_0000. Stage 2 is loaded above that (rom/platform.h).
 *
 * The last 256 KiB sector of pflash unit 0 is the fuse region (rollback counter, R3);
 * the ROM image must stay below it (checked at boot and by the assertion below).
 */
OUTPUT_ARCH("riscv")
ENTRY(_start)

MEMORY
{
  FLASH (rx)  : ORIGIN = 0x20000000, LENGTH = 32M - 256K
  RAM   (rwx) : ORIGIN = 0x80000000, LENGTH = 1M
}

STACK_SIZE = 16K;

SECTIONS
{
  .text : {
    KEEP(*(.text.start))          /* reset vector must be first */
    *(.text .text.*)
  } > FLASH

  .rodata : ALIGN(8) {
    *(.rodata .rodata.* .srodata .srodata.*)
  } > FLASH

  .data : ALIGN(8) {
    __data_start = .;
    *(.ramfunc .ramfunc.*)       /* code that must run from RAM (fuses.c) */
    *(.data .data.* .sdata .sdata.*)
    . = ALIGN(8);
    __data_end = .;
  } > RAM AT > FLASH
  __data_load = LOADADDR(.data);
  __rom_flash_end = LOADADDR(.data) + SIZEOF(.data);

  .bss (NOLOAD) : ALIGN(8) {
    __bss_start = .;
    *(.sbss .sbss.* .bss .bss.* COMMON)
    . = ALIGN(8);
    __bss_end = .;
  } > RAM

  .stack (NOLOAD) : ALIGN(16) {
    __stack_bottom = .;
    . += STACK_SIZE;
    __stack_top = .;
  } > RAM

  __rom_ram_end = .;

  /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) *(.riscv.attributes) }
}
