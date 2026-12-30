/* libFuzzer harness for rg_parse_header() (rom/parse.c, built unchanged for the host).
 *
 * Input layout and policy modes: see input.h.
 *
 * Besides crashes and UB (ASan + UBSan, both fatal), every call is checked against the
 * parser's contract with an independent oracle in 128-bit arithmetic, so a wrong
 * accept is a finding even if nothing crashes:
 *   - on any error, *out is untouched;
 *   - on RG_OK: 1 <= size <= 1 MiB, header + payload fit in storage, [load, load+size)
 *     lies inside [ram_lo, ram_hi), entry < size and 4-aligned, key_id matches, the
 *     reserved bytes are zero, and every output field equals the header field.
 */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "input.h"
#include "parse.h"

typedef unsigned __int128 u128;

static void check(int ok) {
  if (!ok) abort();  /* contract violation: libFuzzer saves the input as a crash */
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  rg_policy_t pol;
  uint8_t *hdr;
  size_t len;
  if (!fuzz_input(data, size, &pol, &hdr, &len)) return 0;

  rg_image_t out, before;
  memset(&out, 0xA5, sizeof out);
  before = out;
  rg_status_t st = rg_parse_header(hdr, len, &pol, &out);

  if (st != RG_OK) {
    check(memcmp(&out, &before, sizeof out) == 0);
  } else {
    check(len >= RG_HDR_SIZE);
    const uint8_t *h = hdr;
    check(memcmp(h, "RGFW", 4) == 0);
    check(rd(h + RG_OFF_HDR_VERSION, 2) == RG_HDR_VERSION);
    check(rd(h + RG_OFF_HDR_SIZE, 2) == RG_HDR_SIZE);
    uint64_t psz = rd(h + RG_OFF_PAYLOAD_SZ, 4), load = rd(h + RG_OFF_LOAD_ADDR, 8);
    uint64_t entry = rd(h + RG_OFF_ENTRY, 4);
    check(psz >= 1 && psz <= RG_MAX_PAYLOAD);
    check((u128)RG_HDR_SIZE + psz <= (u128)pol.storage_len);
    check(load >= pol.ram_lo && (u128)load + psz <= (u128)pol.ram_hi);
    check(entry < psz && entry % 4 == 0);
    check(rd(h + RG_OFF_KEY_ID, 4) == pol.key_id);
    for (unsigned i = 0; i < RG_RESERVED_LEN; ++i) check(h[RG_OFF_RESERVED + i] == 0);
    check(out.payload_size == psz && out.load_addr == load && out.entry_offset == entry);
    check(out.fw_version == rd(h + RG_OFF_FW_VERSION, 4) && out.key_id == pol.key_id);
  }
  free(hdr);
  return 0;
}
