/* QEMU `virt` memory map used by RootGuard (see SPEC.md section 3). */
#ifndef RG_PLATFORM_H
#define RG_PLATFORM_H

#define RG_UART0_BASE   0x10000000UL  /* NS16550A */
#define RG_CLINT_BASE   0x02000000UL
#define RG_FUSE_BASE    0x20000000UL  /* pflash unit 0: rollback counter, boot log */
#define RG_FLASH_BASE   0x22000000UL  /* pflash unit 1: firmware image (attacker-controlled) */
#define RG_FLASH_SIZE   0x02000000UL  /* 32 MiB per pflash unit */

#define RG_ROM_BASE     0x80000000UL  /* ROM code, data, stack: first 1 MiB of DRAM */
#define RG_ROM_SIZE     0x00100000UL
#define RG_RAM_LO       0x80200000UL  /* stage-2 load window: [RAM_LO, RAM_HI) */
#define RG_RAM_HI       0x88000000UL  /* top of QEMU's default 128 MiB */

#endif
