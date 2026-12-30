#include "fuses.h"

#include "platform.h"

_Static_assert(RG_FUSE_SIZE_BYTES == RG_FUSE_SIZE, "fuses.h and platform.h disagree");

#define FUSE_WORDS (RG_FUSE_SIZE_BYTES / 4u)

/* Intel/Sharp CFI command set (QEMU virt: pflash_cfi01, 4-byte bank of two x16
 * devices, so each command is repeated in both halves of the word). */
#define CFI_PROGRAM      0x00400040u
#define CFI_READ_STATUS  0x00700070u
#define CFI_CLEAR_STATUS 0x00500050u
#define CFI_READ_ARRAY   0x00FF00FFu
#define CFI_SR_READY     0x00800080u  /* SR.7 on both devices */
#define CFI_SR_ERRORS    0x003A003Au  /* SR.5 erase/SR.4 program/SR.3 Vpp/SR.1 locked */

static volatile uint32_t *const fuse = (volatile uint32_t *)RG_FUSE_BASE;

uint32_t rg_fuse_read(void) {
  for (uint32_t i = 0; i < FUSE_WORDS; ++i) {
    uint32_t w = fuse[i];
    if (w == 0) continue;               /* all 32 bits of this word are blown */
    uint32_t n = 0;
    while (!(w & 1u)) { w >>= 1; ++n; }  /* blown bits fill each word from bit 0 */
    return i * 32u + n;
  }
  return RG_FUSE_MAX;
}

/* Program one word. While the device is in command mode, reads of pflash unit 0
 * return status instead of the array, and the ROM itself lives in that flash. So
 * this routine runs from RAM (.ramfunc goes into .data, copied by start.S), is never
 * inlined into flash code, and calls nothing. Interrupts are off for the whole boot.
 * Returns the device status (0 errors expected). */
__attribute__((section(".ramfunc"), noinline))
static uint32_t cfi_program_word(volatile uint32_t *addr, uint32_t value) {
  uint32_t st;
  *addr = CFI_PROGRAM;
  *addr = value;
  do {
    *addr = CFI_READ_STATUS;
    st = *addr;
  } while ((st & CFI_SR_READY) != CFI_SR_READY);
  *addr = CFI_CLEAR_STATUS;
  *addr = CFI_READ_ARRAY;               /* back to array mode before returning */
  __asm__ volatile("fence" ::: "memory");
  return st & CFI_SR_ERRORS;
}

int rg_fuse_raise(uint32_t value) {
  if (value > RG_FUSE_MAX) return -1;
  uint32_t cur = rg_fuse_read();
  if (cur >= value) return 0;

  /* Blow bits [cur, value), one word at a time. A bit only ever goes 1 -> 0: the new
   * word is always (old & ~mask), so a bit that is already blown stays blown. */
  for (uint32_t i = cur / 32u; i * 32u < value; ++i) {
    uint32_t lo = i * 32u, hi = lo + 32u;
    uint32_t from = cur > lo ? cur - lo : 0;
    uint32_t to = value < hi ? value - lo : 32u;
    uint32_t mask = (to == 32u ? 0xFFFFFFFFu : ((1u << to) - 1u)) & ~((1u << from) - 1u);
    uint32_t old = fuse[i];
    uint32_t want = old & ~mask;
    if (want == old) continue;
    if (cfi_program_word(&fuse[i], want) != 0) return -1;
    if (fuse[i] != want) return -1;      /* read back in array mode */
  }
  return rg_fuse_read() >= value ? 0 : -1;
}
