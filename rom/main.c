/* RootGuard ROM, R0: bring-up. Prints the banner and the reset-time machine state,
 * then halts. The secure-boot flow (SPEC.md 5.1) replaces the halt in R1/R2. */
#include <stdint.h>

#include "platform.h"
#include "uart.h"

#define csr_read(name)                                   \
  ({                                                     \
    uint64_t v_;                                         \
    __asm__ volatile("csrr %0, " #name : "=r"(v_));      \
    v_;                                                  \
  })

extern char __rom_end[], __stack_top[];

static void put_kv(const char *k, uint64_t v) {
  uart_puts("  ");
  uart_puts(k);
  uart_puts(" = ");
  uart_put_hex(v);
  uart_puts("\n");
}

/* misa.MXL is in the top two bits; extensions are bits 0..25 ('A'..'Z'). */
static void put_isa(uint64_t misa) {
  uart_puts("  isa     = rv");
  uart_put_dec((misa >> 62) == 2 ? 64 : (misa >> 62) == 1 ? 32 : 128);
  for (int i = 0; i < 26; ++i)
    if (misa & (1UL << i)) uart_putc((char)('a' + i));
  uart_puts("\n");
}

__attribute__((noreturn)) static void halt(void) {
  for (;;) __asm__ volatile("wfi");
}

__attribute__((noreturn)) void rom_main(uint64_t hartid, uint64_t dtb) {
  uart_init();
  uart_puts("\nRootGuard ROM v0\n");
  put_kv("hartid ", hartid);
  put_kv("dtb    ", dtb);
  put_isa(csr_read(misa));
  put_kv("mstatus", csr_read(mstatus));
  put_kv("mtvec  ", csr_read(mtvec));
  put_kv("rom_end", (uint64_t)(uintptr_t)__rom_end);
  if ((uint64_t)(uintptr_t)__rom_end > RG_ROM_BASE + RG_ROM_SIZE) {
    uart_puts("RG FAIL ROM_TOO_BIG\n");
    halt();
  }
  uart_puts("RG HALT (no image loader yet)\n");
  halt();
}

/* Called from rom_trap_entry in start.S: any trap in the ROM is fatal. */
__attribute__((noreturn)) void rom_trap(uint64_t mcause, uint64_t mepc, uint64_t mtval) {
  uart_puts("\nRG FAIL TRAP\n");
  put_kv("mcause ", mcause);
  put_kv("mepc   ", mepc);
  put_kv("mtval  ", mtval);
  halt();
}
