/* Shared input decoding for the parser fuzz harnesses (fuzz_parse.c, fuzz_diff.c).
 *
 * byte 0, mode (low 2 bits):
 *   0  the ROM's real policy; header = bytes 1..
 *   1  raw fuzzed policy: bytes 1..28 = ram_lo, ram_hi, storage_len (u64), key_id (u32);
 *      header = bytes 29..
 *   2,3 boundary policy derived from the header itself, so every edge is a small
 *      mutation away: bytes 1..3 are signed deltas d0, d1, d2 and
 *        storage_len = 128 + payload_size + d0
 *        ram_lo      = load_addr + d1
 *        ram_hi      = load_addr + payload_size + d2     (u64, wrapping)
 *        key_id      = the header's key_id
 *      header = bytes 4..
 *      Added after the first harness let two of six deliberately broken parsers
 *      survive (docs/R4_NOTES.md): random 64-bit policies almost never hit the
 *      128-byte storage edge or an inverted RAM window.
 *
 * The header is copied into an exact-size heap block (caller frees it), so
 * AddressSanitizer catches any read past its end. Returns 0 if the input is too short.
 */
#ifndef RG_FUZZ_INPUT_H
#define RG_FUZZ_INPUT_H

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "parse.h"

static uint64_t rd(const uint8_t *p, int n) {
  uint64_t v = 0;
  for (int i = n - 1; i >= 0; --i) v = (v << 8) | p[i];
  return v;
}

/* Header field, or 0 if the header is too short to hold it. */
static uint64_t field(const uint8_t *h, size_t len, size_t off, int n) {
  return len >= off + (size_t)n ? rd(h + off, n) : 0;
}

static int fuzz_input(const uint8_t *data, size_t size, rg_policy_t *pol, uint8_t **hdr,
                      size_t *len) {
  if (size < 1) return 0;
  rg_policy_t p = {0x80200000ull, 0x87E00000ull, 32ull << 20, 0x66ed8da1u};
  size_t off = 1;
  unsigned mode = data[0] & 3u;
  if (mode == 1) {
    if (size < 29) return 0;
    p.ram_lo = rd(data + 1, 8);
    p.ram_hi = rd(data + 9, 8);
    p.storage_len = rd(data + 17, 8);
    p.key_id = (uint32_t)rd(data + 25, 4);
    off = 29;
  } else if (mode >= 2) {
    if (size < 4) return 0;
    off = 4;
  }
  *len = size - off;
  *hdr = malloc(*len ? *len : 1);
  if (*len) memcpy(*hdr, data + off, *len);
  if (mode >= 2) {
    uint64_t psz = field(*hdr, *len, RG_OFF_PAYLOAD_SZ, 4);
    uint64_t load = field(*hdr, *len, RG_OFF_LOAD_ADDR, 8);
    p.storage_len = RG_HDR_SIZE + psz + (uint64_t)(int64_t)(int8_t)data[1];
    p.ram_lo = load + (uint64_t)(int64_t)(int8_t)data[2];
    p.ram_hi = load + psz + (uint64_t)(int64_t)(int8_t)data[3];
    p.key_id = (uint32_t)field(*hdr, *len, RG_OFF_KEY_ID, 4);
  }
  *pol = p;
  return 1;
}

#endif
