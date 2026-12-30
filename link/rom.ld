/* RootGuard boot ROM, QEMU `virt` (RV64), M-mode, bare metal.
 *
 * QEMU with `-bios none -kernel rom.elf` loads this ELF at its link addresses and its
 * reset stub at 0x1000 jumps to 0x8000_0000 with a0 = hartid, a1 = device-tree address.
 * The ROM owns the first 1 MiB of DRAM (code, data, stack). Stage 2 is loaded higher
 * (RAM window defined in rom/platform.h), never on top of this region.
 */
OUTPUT_ARCH("riscv")
ENTRY(_start)

MEMORY
{
  ROM (rwx) : ORIGIN = 0x80000000, LENGTH = 1M
}

STACK_SIZE = 16K;

SECTIONS
{
  .text : {
    KEEP(*(.text.start))          /* reset vector must be first */
    *(.text .text.*)
  } > ROM

  .rodata : ALIGN(8) {
    *(.rodata .rodata.* .srodata .srodata.*)
  } > ROM

  .data : ALIGN(8) {
    *(.data .data.* .sdata .sdata.*)
  } > ROM

  .bss (NOLOAD) : ALIGN(8) {
    __bss_start = .;
    *(.sbss .sbss.* .bss .bss.* COMMON)
    . = ALIGN(8);
    __bss_end = .;
  } > ROM

  .stack (NOLOAD) : ALIGN(16) {
    __stack_bottom = .;
    . += STACK_SIZE;
    __stack_top = .;
  } > ROM

  __rom_end = .;

  /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) *(.riscv.attributes) }
}
