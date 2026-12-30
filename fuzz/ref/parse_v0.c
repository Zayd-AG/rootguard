/* REFERENCE COPY of the v0 parser (as committed through R3), used only by
 * fuzz/fuzz_diff.c to check that v1 accepts and rejects exactly what v0 did. Not
 * built into the ROM. Original header comment follows.
 *
 * RootGuard image header parser, v0: the first, straightforward version.
 *
 * Kept as written for the R4 fuzzing comparison (SPEC.md 6.1, "honesty rule"):
 * whatever the fuzzer finds or doesn't find in this version is reported as is.
 */
#include "parse.h"

static uint16_t le16(const uint8_t *p) {
  return (uint16_t)(p[0] | (p[1] << 8));
}

static uint32_t le32(const uint8_t *p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
         ((uint32_t)p[3] << 24);
}

static uint64_t le64(const uint8_t *p) {
  return (uint64_t)le32(p) | ((uint64_t)le32(p + 4) << 32);
}

rg_status_t rg_parse_header(const uint8_t *hdr, size_t hdr_len,
                            const rg_policy_t *policy, rg_image_t *out) {
  const uint8_t *flash = hdr;  /* (R1 parsed straight from flash; R2 passes a RAM copy) */
  if (hdr_len < RG_HDR_SIZE) return RG_E_SIZE;

  if (flash[0] != 'R' || flash[1] != 'G' || flash[2] != 'F' || flash[3] != 'W')
    return RG_E_MAGIC;
  if (le16(flash + RG_OFF_HDR_VERSION) != RG_HDR_VERSION) return RG_E_VERSION;
  if (le16(flash + RG_OFF_HDR_SIZE) != RG_HDR_SIZE) return RG_E_SIZE;

  uint32_t size = le32(flash + RG_OFF_PAYLOAD_SZ);
  if (size == 0 || size > RG_MAX_PAYLOAD) return RG_E_SIZE;
  /* header + payload must fit in the flash (written as a subtraction: no overflow) */
  if (policy->storage_len < RG_HDR_SIZE || policy->storage_len - RG_HDR_SIZE < size)
    return RG_E_SIZE;

  uint64_t load = le64(flash + RG_OFF_LOAD_ADDR);
  if (policy->ram_hi < policy->ram_lo || policy->ram_hi - policy->ram_lo < size)
    return RG_E_LOADADDR;
  if (load < policy->ram_lo || load > policy->ram_hi - size) return RG_E_LOADADDR;

  uint32_t entry = le32(flash + RG_OFF_ENTRY);
  if (entry >= size || entry % 4 != 0) return RG_E_ENTRY;

  uint32_t key_id = le32(flash + RG_OFF_KEY_ID);
  if (key_id != policy->key_id) return RG_E_KEY;

  for (unsigned i = 0; i < RG_RESERVED_LEN; ++i)
    if (flash[RG_OFF_RESERVED + i] != 0) return RG_E_RESERVED;

  out->payload_size = size;
  out->fw_version = le32(flash + RG_OFF_FW_VERSION);
  out->load_addr = load;
  out->entry_offset = entry;
  out->key_id = key_id;
  return RG_OK;
}

const char *rg_status_name(rg_status_t st) {
  switch (st) {
    case RG_OK:          return "OK";
    case RG_E_MAGIC:     return "E_MAGIC";
    case RG_E_VERSION:   return "E_VERSION";
    case RG_E_SIZE:      return "E_SIZE";
    case RG_E_LOADADDR:  return "E_LOADADDR";
    case RG_E_ENTRY:     return "E_ENTRY";
    case RG_E_KEY:       return "E_KEY";
    case RG_E_RESERVED:  return "E_RESERVED";
    case RG_E_SIG:       return "E_SIG";
    case RG_E_ROLLBACK:  return "E_ROLLBACK";
  }
  return "E_UNKNOWN";
}
