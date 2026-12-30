#include "lib.h"

/*@ requires \valid(dst + (0 .. n - 1));
    requires \valid_read(src + (0 .. n - 1));
    requires \separated(dst + (0 .. n - 1), src + (0 .. n - 1));
    assigns dst[0 .. n - 1];
    ensures \forall integer k; 0 <= k < n ==> dst[k] == \old(src[k]);
*/
void rg_memcpy(uint8_t *dst, const uint8_t *src, size_t n) {
  /*@ loop invariant 0 <= i <= n;
      loop invariant \forall integer k; 0 <= k < i ==> dst[k] == src[k];
      loop assigns i, dst[0 .. n - 1];
      loop variant n - i;
  */
  for (size_t i = 0; i < n; ++i) dst[i] = src[i];
}

/* volatile stores so that zeroing secrets or a rejected image is never optimised out */
/*@ requires \valid(dst + (0 .. n - 1));
    assigns dst[0 .. n - 1];
*/
void rg_memset(volatile uint8_t *dst, uint8_t c, size_t n) {
  /*@ loop invariant 0 <= i <= n;
      loop assigns i, dst[0 .. n - 1];
      loop variant n - i;
  */
  for (size_t i = 0; i < n; ++i) dst[i] = c;
}
