/* rgOS (stage 2), linked at the start of the ROM's load window (RG_RAM_LO in
 * rom/platform.h). Flattened to a raw binary that becomes the signed payload; .bss
 * (task stacks included) and the kernel stack are NOLOAD, so the payload stays small
 * and entry.S zeroes them. */
OUTPUT_ARCH("riscv")
ENTRY(_start)

MEMORY
{
  RAM (rwx) : ORIGIN = 0x80200000, LENGTH = 8M
}

SECTIONS
{
  .text : { KEEP(*(.text.start)) *(.text .text.*) } > RAM
  .rodata : ALIGN(8) { *(.rodata .rodata.* .srodata .srodata.*) } > RAM
  .data : ALIGN(8) { *(.data .data.* .sdata .sdata.*) } > RAM
  .bss (NOLOAD) : ALIGN(16) {
    __bss_start = .;
    *(.sbss .sbss.* .bss .bss.* COMMON)
    . = ALIGN(16);
    __bss_end = .;
  } > RAM
  .kstack (NOLOAD) : ALIGN(16) { . += 8K; __kstack_top = .; } > RAM

  /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) *(.riscv.attributes) }
}
