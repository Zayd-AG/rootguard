/* Anti-rollback "fuses" (P2): a monotonic counter in the last sector of pflash unit 0.
 *
 * The sector is a thermometer of one-time bits, like real eFuses. Erased flash reads
 * as 1; the counter is the index of the first bit still 1, counted from bit 0 of the
 * first 32-bit word. Raising it clears bits (1 -> 0) with CFI program commands. The
 * ROM never issues an erase, so no code path can lower the counter.
 */
#ifndef RG_FUSES_H
#define RG_FUSES_H

#include <stdint.h>

/* Highest value the sector can hold: one bit per version. */
#define RG_FUSE_MAX ((uint32_t)(RG_FUSE_SIZE_BYTES * 8u))
#define RG_FUSE_SIZE_BYTES 0x40000u

uint32_t rg_fuse_read(void);

/* Raise the counter to `value` (no-op if it is already >= value).
 * Returns 0 on success, -1 if value > RG_FUSE_MAX or the flash reports an error or
 * reads back wrong. On success, rg_fuse_read() >= value. */
int rg_fuse_raise(uint32_t value);

#endif
