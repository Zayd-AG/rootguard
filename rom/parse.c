/* RootGuard image header parser, v1 (hardened after fuzzing v0; see docs/R4_NOTES.md).
 *
 * Structure, so each step can be checked on its own:
 *   1. decode: the only code that reads raw header bytes, into a local rg_raw_t;
 *   2. validate: checks on decoded integers only, with an overflow-safe range helper;
 *   3. publish: *out is written once, from the validated values, only on RG_OK.
 * v0 (git history, up to the R3 commit) did the same checks inline on the raw bytes.
 *
 * The ACSL contracts (the comments starting with @) are proved by Frama-C/WP with
 * -wp-rte, which adds a goal for every possible runtime error: `make prove`,
 * docs/R5_NOTES.md. Byte assembly uses + and * rather than | and <<, and the reserved
 * check is a plain loop, so the provers reason about arithmetic, not bit operations.
 */
#include "parse.h"

/*@ logic integer LE16(uint8_t *p) = p[0] + 256 * p[1];
    logic integer LE32(uint8_t *p) =
      p[0] + 256 * p[1] + 65536 * p[2] + 16777216 * p[3];
    logic integer LE64(uint8_t *p) = LE32(p) + 4294967296 * LE32(p + 4);

    predicate reserved_zero(uint8_t *h) =
      \forall integer j; 0 <= j < RG_RESERVED_LEN ==> h[RG_OFF_RESERVED + j] == 0;
*/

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

/*@ requires \valid_read(p + (0 .. 1));
    assigns \nothing;
    ensures \result == LE16(p);
*/
static uint16_t le16(const uint8_t *p) {
  return (uint16_t)(p[0] + 256u * p[1]);
}

/*@ requires \valid_read(p + (0 .. 3));
    assigns \nothing;
    ensures \result == LE32(p);
*/
static uint32_t le32(const uint8_t *p) {
  return (uint32_t)p[0] + 256u * p[1] + 65536u * p[2] + 16777216u * p[3];
}

/*@ requires \valid_read(p + (0 .. 7));
    assigns \nothing;
    ensures \result == LE64(p);
*/
static uint64_t le64(const uint8_t *p) {
  return (uint64_t)le32(p) + 4294967296ull * le32(p + 4);
}

/* 1 iff [base, base + len) lies inside [lo, hi). Never computes base + len, so it
 * cannot overflow; an inverted window contains nothing. */
/*@ assigns \nothing;
    ensures \result == 0 || \result == 1;
    ensures \result == 1 <==> (lo <= hi && lo <= base && base + len <= hi);
*/
static int range_within(uint64_t base, uint64_t len, uint64_t lo, uint64_t hi) {
  if (hi < lo) return 0;
  if (len > hi - lo) return 0;
  return base >= lo && base - lo <= (hi - lo) - len;
}

/* Reads exactly bytes [0, RG_HDR_SIZE) of hdr; the caller has checked the length. */
/*@ requires \valid_read(hdr + (0 .. RG_HDR_SIZE - 1));
    requires \valid(r);
    requires \separated(r, hdr + (0 .. RG_HDR_SIZE - 1));
    assigns *r;
    ensures r->magic_ok != 0 <==>
            (hdr[0] == 'R' && hdr[1] == 'G' && hdr[2] == 'F' && hdr[3] == 'W');
    ensures r->hdr_version == LE16(hdr + RG_OFF_HDR_VERSION);
    ensures r->hdr_size == LE16(hdr + RG_OFF_HDR_SIZE);
    ensures r->payload_size == LE32(hdr + RG_OFF_PAYLOAD_SZ);
    ensures r->fw_version == LE32(hdr + RG_OFF_FW_VERSION);
    ensures r->load_addr == LE64(hdr + RG_OFF_LOAD_ADDR);
    ensures r->entry_offset == LE32(hdr + RG_OFF_ENTRY);
    ensures r->key_id == LE32(hdr + RG_OFF_KEY_ID);
    ensures r->reserved_zero != 0 <==> reserved_zero(hdr);
*/
static void decode(const uint8_t *hdr, rg_raw_t *r) {
  r->magic_ok = hdr[0] == 'R' && hdr[1] == 'G' && hdr[2] == 'F' && hdr[3] == 'W';
  r->hdr_version = le16(hdr + RG_OFF_HDR_VERSION);
  r->hdr_size = le16(hdr + RG_OFF_HDR_SIZE);
  r->payload_size = le32(hdr + RG_OFF_PAYLOAD_SZ);
  r->fw_version = le32(hdr + RG_OFF_FW_VERSION);
  r->load_addr = le64(hdr + RG_OFF_LOAD_ADDR);
  r->entry_offset = le32(hdr + RG_OFF_ENTRY);
  r->key_id = le32(hdr + RG_OFF_KEY_ID);
  r->reserved_zero = 1;
  /*@ loop invariant 0 <= i <= RG_RESERVED_LEN;
      loop invariant r->reserved_zero != 0 <==>
        (\forall integer j; 0 <= j < i ==> hdr[RG_OFF_RESERVED + j] == 0);
      loop invariant r->magic_ok == \at(r->magic_ok, LoopEntry);
      loop invariant r->hdr_version == \at(r->hdr_version, LoopEntry);
      loop invariant r->hdr_size == \at(r->hdr_size, LoopEntry);
      loop invariant r->payload_size == \at(r->payload_size, LoopEntry);
      loop invariant r->fw_version == \at(r->fw_version, LoopEntry);
      loop invariant r->load_addr == \at(r->load_addr, LoopEntry);
      loop invariant r->entry_offset == \at(r->entry_offset, LoopEntry);
      loop invariant r->key_id == \at(r->key_id, LoopEntry);
      loop assigns i, r->reserved_zero;
      loop variant RG_RESERVED_LEN - i;
  */
  for (unsigned i = 0; i < RG_RESERVED_LEN; ++i)
    if (hdr[RG_OFF_RESERVED + i] != 0) r->reserved_zero = 0;
}

/*@ requires hdr == \null || \valid_read(hdr + (0 .. hdr_len - 1));
    requires policy == \null || \valid_read(policy);
    requires out == \null || \valid(out);
    requires out != \null ==> \separated(out, policy);
    requires out != \null ==> \separated(out, hdr + (0 .. hdr_len - 1));
    assigns *out;

    behavior accepted:
      assumes \true;
      ensures \result == RG_OK ==> hdr != \null && policy != \null && out != \null;
      ensures \result == RG_OK ==> hdr_len >= RG_HDR_SIZE;
      ensures \result == RG_OK ==>
        hdr[0] == 'R' && hdr[1] == 'G' && hdr[2] == 'F' && hdr[3] == 'W';
      ensures \result == RG_OK ==> LE16(hdr + RG_OFF_HDR_VERSION) == RG_HDR_VERSION;
      ensures \result == RG_OK ==> LE16(hdr + RG_OFF_HDR_SIZE) == RG_HDR_SIZE;
      // the payload: 1 .. 1 MiB, and header + payload fit in storage
      ensures \result == RG_OK ==>
        1 <= out->payload_size <= RG_MAX_PAYLOAD &&
        RG_HDR_SIZE + out->payload_size <= policy->storage_len;
      // [load, load + size) inside [ram_lo, ram_hi), in unbounded integers: no wrap
      ensures \result == RG_OK ==>
        policy->ram_lo <= out->load_addr &&
        out->load_addr + out->payload_size <= policy->ram_hi;
      ensures \result == RG_OK ==>
        out->entry_offset < out->payload_size && out->entry_offset % 4 == 0;
      ensures \result == RG_OK ==> out->key_id == policy->key_id;
      ensures \result == RG_OK ==> reserved_zero(hdr);
      // the output is exactly the header's fields
      ensures \result == RG_OK ==>
        out->payload_size == LE32(hdr + RG_OFF_PAYLOAD_SZ) &&
        out->fw_version == LE32(hdr + RG_OFF_FW_VERSION) &&
        out->load_addr == LE64(hdr + RG_OFF_LOAD_ADDR) &&
        out->entry_offset == LE32(hdr + RG_OFF_ENTRY) &&
        out->key_id == LE32(hdr + RG_OFF_KEY_ID);

    behavior rejected:
      assumes \true;
      ensures \result != RG_OK ==>
        out->payload_size == \old(out->payload_size) &&
        out->fw_version == \old(out->fw_version) &&
        out->load_addr == \old(out->load_addr) &&
        out->entry_offset == \old(out->entry_offset) &&
        out->key_id == \old(out->key_id);
*/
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
  if (r.entry_offset >= r.payload_size || r.entry_offset % 4u != 0) return RG_E_ENTRY;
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

/*@ assigns \nothing;
    ensures \result != \null;
*/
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
