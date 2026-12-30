/* Freestanding memory helpers. GCC may emit calls to memcpy/memset even with
 * -fno-builtin (struct copies, zero-initialised arrays), so lib.c defines those too. */
#ifndef RG_LIB_H
#define RG_LIB_H

#include <stddef.h>

void *rg_memcpy(void *dst, const void *src, size_t n);
void *rg_memset(void *dst, int c, size_t n);

#endif
