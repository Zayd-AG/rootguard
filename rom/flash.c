#include "flash.h"

#include "lib.h"
#include "platform.h"

/* Platform assumption for the proof (docs/R5_NOTES.md): the firmware flash
 * [RG_FLASH_BASE, +RG_FLASH_SIZE) is readable memory. That is a fact about QEMU virt's
 * memory map, not something C code can prove, so flash_copy states it as a
 * precondition (predicate flash_mapped) instead of assuming it silently. */
/*@ predicate flash_mapped =
      \valid_read((const uint8_t *)RG_FLASH_BASE + (0 .. RG_FLASH_SIZE - 1));
*/

/*@ assigns \nothing;
    ensures \result == (const uint8_t *)RG_FLASH_BASE;
*/
const uint8_t *flash_base(void) { return (const uint8_t *)RG_FLASH_BASE; }

/*@ assigns \nothing;
    ensures \result == RG_FLASH_SIZE;
*/
size_t flash_size(void) { return RG_FLASH_SIZE; }

/*@ requires flash_mapped;
    requires off + len <= RG_FLASH_SIZE ==> \valid(dst + (0 .. len - 1));
    requires off + len <= RG_FLASH_SIZE ==> \separated(dst + (0 .. len - 1),
               (const uint8_t *)RG_FLASH_BASE + (0 .. RG_FLASH_SIZE - 1));
    assigns dst[0 .. len - 1];
    ensures \result == 0 || \result == -1;
    // in unbounded integers: success exactly when the range is inside the flash
    ensures \result == 0 <==> off + len <= RG_FLASH_SIZE;
    ensures \result == 0 ==> \forall integer k; 0 <= k < len ==>
              dst[k] == \old(((const uint8_t *)RG_FLASH_BASE)[off + k]);
*/
int flash_copy(uint8_t *dst, size_t off, size_t len) {
  if (off > RG_FLASH_SIZE || len > RG_FLASH_SIZE - off) return -1;
  rg_memcpy(dst, flash_base() + off, len);
  return 0;
}
