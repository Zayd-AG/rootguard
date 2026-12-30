/* RootGuard ROM boot flow (SPEC.md 5.1).
 *
 * R1 (this version): parse the header, copy the payload to RAM, jump. No signature,
 * rollback or measurement yet; those are R2 and R3. Every failure ends in rg_fail(),
 * which never jumps.
 */
#include <stdint.h>

#include "flash.h"
#include "lib.h"
#include "parse.h"
#include "platform.h"
#include "uart.h"

#define csr_read(name)                                   \
  ({                                                     \
    uint64_t v_;                                         \
    __asm__ volatile("csrr %0, " #name : "=r"(v_));      \
    v_;                                                  \
  })

extern char __rom_flash_end[], __rom_ram_end[];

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

/* RAM the ROM has written payload bytes into; wiped on any failure. */
static uint64_t g_dirty_lo, g_dirty_len;

__attribute__((noreturn)) static void rg_fail(const char *code) {
  if (g_dirty_len) rg_memset((void *)(uintptr_t)g_dirty_lo, 0, g_dirty_len);
  uart_puts("RG FAIL ");
  uart_puts(code);
  uart_puts("\n");
  halt();
}

__attribute__((noreturn)) void rom_main(uint64_t hartid, uint64_t dtb) {
  uart_init();
  uart_puts("\nRootGuard ROM v0\n");
  put_kv("hartid ", hartid);
  put_kv("dtb    ", dtb);
  put_isa(csr_read(misa));
  put_kv("mstatus", csr_read(mstatus));
  put_kv("mtvec  ", csr_read(mtvec));
  put_kv("rom_end", (uint64_t)(uintptr_t)__rom_flash_end);
  if ((uint64_t)(uintptr_t)__rom_flash_end > RG_FUSE_BASE ||
      (uint64_t)(uintptr_t)__rom_ram_end > RG_ROM_RAM_BASE + RG_ROM_RAM_SIZE)
    rg_fail("ROM_TOO_BIG");

  /* 1. Parse: the only code that reads raw header bytes. */
  const rg_policy_t policy = {.ram_lo = RG_RAM_LO, .ram_hi = RG_RAM_HI, .key_id = RG_KEY_ID};
  rg_image_t img;
  rg_status_t st = rg_parse_header(flash_base(), flash_size(), &policy, &img);
  if (st != RG_OK) rg_fail(rg_status_name(st));
  uart_puts("RG image\n");
  put_kv("size   ", img.payload_size);
  put_kv("version", img.fw_version);
  put_kv("load   ", img.load_addr);
  put_kv("entry  ", img.load_addr + img.entry_offset);

  /* 2. Copy the payload to its (validated) load address. */
  g_dirty_lo = img.load_addr;
  g_dirty_len = img.payload_size;
  if (flash_copy((void *)(uintptr_t)img.load_addr, RG_HDR_SIZE, img.payload_size) != 0)
    rg_fail("E_SIZE");

  /* 3. (R2: verify the signature over the RAM copy. R3: rollback. R2: measure.) */

  /* 4. Hand off. fence.i makes the copied bytes visible to instruction fetch. */
  uart_puts("RG OK (unsigned, R1)\n");
  __asm__ volatile("fence.i" ::: "memory");
  void (*entry)(uint64_t) = (void (*)(uint64_t))(uintptr_t)(img.load_addr + img.entry_offset);
  entry(0);  /* a0 = measurement pointer from R2 on; 0 = none */
  rg_fail("STAGE2_RETURNED");
}

/* Called from rom_trap_entry in start.S: any trap in the ROM is fatal. */
__attribute__((noreturn)) void rom_trap(uint64_t mcause, uint64_t mepc, uint64_t mtval) {
  uart_puts("\nRG FAIL TRAP\n");
  put_kv("mcause ", mcause);
  put_kv("mepc   ", mepc);
  put_kv("mtval  ", mtval);
  halt();
}
