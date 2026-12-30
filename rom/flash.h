/* Read-only, bounds-checked access to the firmware flash (pflash unit 1).
 * QEMU's pflash is memory-mapped and readable in place while in read-array mode. */
#ifndef RG_FLASH_H
#define RG_FLASH_H

#include <stddef.h>
#include <stdint.h>

/* The whole flash as a read-only byte view (for the parser). */
const uint8_t *flash_base(void);
size_t flash_size(void);

/* Copy flash[off .. off+len) to dst. Returns 0 on success, -1 if the range is not
 * entirely inside the flash (checked without overflow). */
int flash_copy(uint8_t *dst, size_t off, size_t len);

#endif
