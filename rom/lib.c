#include "lib.h"

#include <stdint.h>

void *rg_memcpy(void *dst, const void *src, size_t n) {
  uint8_t *d = dst;
  const uint8_t *s = src;
  while (n--) *d++ = *s++;
  return dst;
}

/* volatile stores so that zeroing secrets or a rejected image is never optimised out */
void *rg_memset(void *dst, int c, size_t n) {
  volatile uint8_t *d = dst;
  while (n--) *d++ = (uint8_t)c;
  return dst;
}

void *memcpy(void *dst, const void *src, size_t n) { return rg_memcpy(dst, src, n); }
void *memset(void *dst, int c, size_t n) { return rg_memset(dst, c, n); }
