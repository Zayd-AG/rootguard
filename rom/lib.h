/* Freestanding memory helpers, byte-typed so Frama-C/WP can prove them in its typed
 * memory model (no void * casts). The standard memcpy/memset that GCC may emit calls
 * to (struct copies, zero-initialised arrays) are in libc_shim.c. */
#ifndef RG_LIB_H
#define RG_LIB_H

#include <stddef.h>
#include <stdint.h>

void rg_memcpy(uint8_t *dst, const uint8_t *src, size_t n);
void rg_memset(volatile uint8_t *dst, uint8_t c, size_t n);

#endif
