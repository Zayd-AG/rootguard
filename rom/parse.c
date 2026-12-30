/* RootGuard image header parser, v1 (hardened after fuzzing v0; see docs/R4_NOTES.md).
 *
 * Structure, so each step can be checked on its own (and proven in R5):
 *   1. decode: the only code that reads raw header bytes, into a local rg_raw_t;
 *   2. validate: checks on decoded integers only, with an overflow-safe range helper;
 *   3. publish: *out is written once, from the validated values, only on RG_OK.
 * v0 (git history, up to the R3 commit) did the same checks inline on the raw bytes.
 */
#include "parse.h"

typedef struct {
  uint8_t magic_ok;
  uint8_t reserved_zero;
  uint16_t hdr_version;
  uint16_t hdr_size;
  uint32_t payload_size;
  uint32_t fw_version;
  uint64_t load_addr;
  uint32_t entry_offset;
  uint32_t key_id;
} rg_raw_t;

static uint16_t le16(const uint8_t *p) {
  return (uint16_t)((uint16_t)p[0] | (uint16_t)((uint16_t)p[1] << 8));
}

static uint32_t le32(const uint8_t *p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
         ((uint32_t)p[3] << 24);
}

static uint64_t le64(const uint8_t *p) {
  return (uint64_t)le32(p) | ((uint64_t)le32(p + 4) << 32);
}

/* 1 iff [base, base + len) lies inside [lo, hi). Never computes base + len, so it
 * cannot overflow; an inverted window contains nothing. */
static int range_within(uint64_t base, uint64_t len, uint64_t lo, uint64_t hi) {
  if (hi < lo) return 0;
  if (len > hi - lo) return 0;
  return base >= lo && base - lo <= (hi - lo) - len;
}

/* Reads exactly bytes [0, RG_HDR_SIZE) of hdr; the caller has checked the length. */
static void decode(const uint8_t *hdr, rg_raw_t *r) {
  r->magic_ok = hdr[0] == 'R' && hdr[1] == 'G' && hdr[2] == 'F' && hdr[3] == 'W';
  r->hdr_version = le16(hdr + RG_OFF_HDR_VERSION);
  r->hdr_size = le16(hdr + RG_OFF_HDR_SIZE);
  r->payload_size = le32(hdr + RG_OFF_PAYLOAD_SZ);
  r->fw_version = le32(hdr + RG_OFF_FW_VERSION);
  r->load_addr = le64(hdr + RG_OFF_LOAD_ADDR);
  r->entry_offset = le32(hdr + RG_OFF_ENTRY);
  r->key_id = le32(hdr + RG_OFF_KEY_ID);
  uint8_t acc = 0;
  for (unsigned i = 0; i < RG_RESERVED_LEN; ++i) acc |= hdr[RG_OFF_RESERVED + i];
  r->reserved_zero = acc == 0;
}

rg_status_t rg_parse_header(const uint8_t *hdr, size_t hdr_len,
                            const rg_policy_t *policy, rg_image_t *out) {
  if (hdr == 0 || policy == 0 || out == 0) return RG_E_SIZE;
  if (hdr_len < RG_HDR_SIZE) return RG_E_SIZE;

  rg_raw_t r;
  decode(hdr, &r);
  /* From here on, only r is used: no raw header byte is read again. */

  if (!r.magic_ok) return RG_E_MAGIC;
  if (r.hdr_version != RG_HDR_VERSION) return RG_E_VERSION;
  if (r.hdr_size != RG_HDR_SIZE) return RG_E_SIZE;
  if (r.payload_size == 0 || r.payload_size > RG_MAX_PAYLOAD) return RG_E_SIZE;
  /* header then payload, from offset 0 of storage */
  if (!range_within(0, (uint64_t)RG_HDR_SIZE + r.payload_size, 0, policy->storage_len))
    return RG_E_SIZE;
  if (!range_within(r.load_addr, r.payload_size, policy->ram_lo, policy->ram_hi))
    return RG_E_LOADADDR;
  if (r.entry_offset >= r.payload_size || (r.entry_offset & 3u) != 0) return RG_E_ENTRY;
  if (r.key_id != policy->key_id) return RG_E_KEY;
  if (!r.reserved_zero) return RG_E_RESERVED;

  rg_image_t img = {
      .payload_size = r.payload_size,
      .fw_version = r.fw_version,
      .load_addr = r.load_addr,
      .entry_offset = r.entry_offset,
      .key_id = r.key_id,
  };
  *out = img;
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
