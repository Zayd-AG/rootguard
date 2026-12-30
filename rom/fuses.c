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

#define CFI_POLL_MAX     (1u << 20)   /* QEMU is ready at once; real NOR takes microseconds */
#define CFI_TIMED_OUT    0x80000000u  /* not a status bit: "never became ready" */

static volatile uint32_t *const fuse = (volatile uint32_t *)RG_FUSE_BASE;

/* Platform assumption for the proof (docs/R5_NOTES.md): the fuse sector is mapped,
 * writable memory. A fact about QEMU virt's memory map, stated as a precondition. */
/*@ predicate fuse_mapped = \valid(fuse + (0 .. FUSE_WORDS - 1)); */

/*@ requires fuse_mapped;
    assigns \nothing;
    ensures \result <= RG_FUSE_MAX;
*/
uint32_t rg_fuse_read(void) {
  /*@ loop invariant 0 <= i <= FUSE_WORDS;
      loop assigns i;
      loop variant FUSE_WORDS - i;
  */
  for (uint32_t i = 0; i < FUSE_WORDS; ++i) {
    uint32_t w = fuse[i];
    if (w == 0) continue;               /* all 32 bits of this word are blown */
    /* Blown bits fill each word from bit 0: the value is the index of the lowest
     * bit still 1 (w != 0, so the loop stops before n reaches 32). */
    uint32_t n = 0;
    /*@ loop invariant 0 <= n <= 32;
        loop assigns n;
        loop variant 32 - n;
    */
    while (n < 32u && (w & (1u << n)) == 0) ++n;
    return i * 32u + n;
  }
  return RG_FUSE_MAX;
}

/* Program one word. While the device is in command mode, reads of pflash unit 0
 * return status instead of the array, and the ROM itself lives in that flash. So
 * this routine runs from RAM (.ramfunc goes into .data, copied by start.S), is never
 * inlined into flash code, and calls nothing. Interrupts are off for the whole boot.
 * Returns the device's error bits, or CFI_TIMED_OUT if it never became ready; 0 is
 * success.
 *
 * The ghost parameter `old` exists only for the proof: it is the word's value as the
 * caller read it, and the precondition says the new value only clears bits of it
 * (a bit that is 0 stays 0). This is the ROM's only write path into the fuse sector,
 * and the ROM issues no erase command anywhere, so the counter can only go up. QEMU's
 * flash model does not enforce this itself (docs/R3_NOTES.md); this proof is what does. */
/*@ requires \valid(addr);
    requires (value & old) == value;   // every bit set in value is set in old
    assigns *addr;
*/
__attribute__((section(".ramfunc"), noinline))
static uint32_t cfi_program_word(volatile uint32_t *addr, uint32_t value)
    /*@ ghost (uint32_t old) */ {
  uint32_t st = 0;
  *addr = CFI_PROGRAM;
  *addr = value;
  uint32_t polls = 0;
  /*@ loop invariant 0 <= polls <= CFI_POLL_MAX;
      loop assigns polls, st, *addr;
      loop variant CFI_POLL_MAX - polls;
  */
  while (polls < CFI_POLL_MAX) {
    *addr = CFI_READ_STATUS;
    st = *addr;
    ++polls;
    if ((st & CFI_SR_READY) == CFI_SR_READY) break;
  }
  int ready = (st & CFI_SR_READY) == CFI_SR_READY;
  *addr = CFI_CLEAR_STATUS;
  *addr = CFI_READ_ARRAY;               /* back to array mode before returning */
  /*@ assigns \nothing; */
  __asm__ volatile("fence" ::: "memory");
  return ready ? (st & CFI_SR_ERRORS) : CFI_TIMED_OUT;
}

/*@ requires fuse_mapped;
    assigns fuse[0 .. FUSE_WORDS - 1];
    ensures \result == 0 || \result == -1;
    behavior too_big:
      assumes value > RG_FUSE_MAX;
      assigns \nothing;
      ensures \result == -1;
    behavior in_range:
      assumes value <= RG_FUSE_MAX;
    complete behaviors;
    disjoint behaviors;
*/
int rg_fuse_raise(uint32_t value) {
  if (value > RG_FUSE_MAX) return -1;
  uint32_t cur = rg_fuse_read();
  if (cur >= value) return 0;

  /* Blow bits [cur, value), one word at a time. A bit only ever goes 1 -> 0: the new
   * word is always (old & ~mask), so a bit that is already blown stays blown. */
  /*@ loop invariant cur / 32 <= i;
      loop invariant i <= FUSE_WORDS;
      loop assigns i, fuse[0 .. FUSE_WORDS - 1];
      loop variant FUSE_WORDS - i;
  */
  for (uint32_t i = cur / 32u; i * 32u < value; ++i) {
    uint32_t lo = i * 32u;
    uint32_t from = i == cur / 32u ? cur % 32u : 0u;
    uint32_t to = value - lo < 32u ? value - lo : 32u;
    uint32_t mask = (to == 32u ? 0xFFFFFFFFu : ((1u << to) - 1u)) & ~((1u << from) - 1u);
    uint32_t old = fuse[i];
    uint32_t want = old & ~mask;
    if (want == old) continue;
    if (cfi_program_word(&fuse[i], want) /*@ ghost (old) */ != 0) return -1;
    if (fuse[i] != want) return -1;      /* read back in array mode */
  }
  return rg_fuse_read() >= value ? 0 : -1;
}
