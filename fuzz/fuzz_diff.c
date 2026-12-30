/* Differential harness: v1 (rom/parse.c) against the v0 reference copy
 * (fuzz/ref/parse_v0.c, built with its symbols renamed to *_v0). Same input layout as
 * fuzz_parse.c (input.h). Any difference in status, or in the output on RG_OK, aborts. */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "input.h"
#include "parse.h"

rg_status_t rg_parse_header_v0(const uint8_t *, size_t, const rg_policy_t *, rg_image_t *);

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  rg_policy_t pol;
  uint8_t *hdr;
  size_t len;
  if (!fuzz_input(data, size, &pol, &hdr, &len)) return 0;
  rg_image_t a, b;
  memset(&a, 0x5A, sizeof a);
  memset(&b, 0x5A, sizeof b);
  rg_status_t s1 = rg_parse_header(hdr, len, &pol, &a);
  rg_status_t s0 = rg_parse_header_v0(hdr, len, &pol, &b);
  if (s1 != s0 || memcmp(&a, &b, sizeof a) != 0) abort();
  free(hdr);
  return 0;
}
