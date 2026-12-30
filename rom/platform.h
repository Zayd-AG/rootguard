/* QEMU `virt` memory map used by RootGuard (see SPEC.md section 3). */
#ifndef RG_PLATFORM_H
#define RG_PLATFORM_H

#define RG_UART0_BASE   0x10000000UL  /* NS16550A */
#define RG_CLINT_BASE   0x02000000UL

/* pflash unit 0: the ROM itself (execute in place) + the fuse sector at its end.
 * Only the ROM can write here; the attacker controls pflash unit 1 only. */
#define RG_ROMFLASH_BASE 0x20000000UL
#define RG_FUSE_BASE     0x21FC0000UL  /* last 256 KiB sector of unit 0 */
#define RG_FUSE_SIZE     0x00040000UL

/* pflash unit 1: the firmware image (attacker-controlled). */
#define RG_FLASH_BASE   0x22000000UL
#define RG_FLASH_SIZE   0x02000000UL  /* 32 MiB */

/* DRAM: the ROM's own .data/.bss/stack, then the stage-2 load window. */
#define RG_ROM_RAM_BASE 0x80000000UL
#define RG_ROM_RAM_SIZE 0x00100000UL  /* 1 MiB */
#define RG_RAM_LO       0x80200000UL  /* stage-2 load window: [RAM_LO, RAM_HI) */
#define RG_RAM_HI       0x87E00000UL  /* QEMU puts the device tree at 0x87E00000, the
                                         last 2 MiB of the default 128 MiB: keep out */
#define RG_KEY_ID       1u            /* replaced by the generated key header in R2 */

#endif
