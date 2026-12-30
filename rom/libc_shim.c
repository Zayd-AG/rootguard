/* The standard memcpy/memset, which GCC may emit calls to even with -fno-builtin
 * (struct copies, zero-initialised arrays). They take void * by definition, so they
 * live here, outside the proof scope (docs/R5_NOTES.md), and only forward to the
 * proved byte helpers in lib.c. */
#include <stddef.h>
#include <stdint.h>

#include "lib.h"

void *memcpy(void *dst, const void *src, size_t n) {
  rg_memcpy((uint8_t *)dst, (const uint8_t *)src, n);
  return dst;
}

void *memset(void *dst, int c, size_t n) {
  rg_memset((volatile uint8_t *)dst, (uint8_t)c, n);
  return dst;
}
