#include "flash.h"

#include "lib.h"
#include "platform.h"

const uint8_t *flash_base(void) { return (const uint8_t *)RG_FLASH_BASE; }

size_t flash_size(void) { return RG_FLASH_SIZE; }

int flash_copy(void *dst, size_t off, size_t len) {
  if (off > RG_FLASH_SIZE || len > RG_FLASH_SIZE - off) return -1;
  rg_memcpy(dst, flash_base() + off, len);
  return 0;
}
