#include "verify.h"

#include "parse.h"
#include "vendor/monocypher-ed25519.h"
#include "vendor/monocypher.h"

/* Same steps as Monocypher's crypto_ed25519_check(), but hashing the message in two
 * pieces (signed header half, then the payload already copied to RAM), so the ROM
 * never has to place them side by side: h = SHA-512(R || A || M) mod L. */
int rg_verify(const uint8_t hdr[128], const uint8_t *payload, size_t size,
              const uint8_t pubkey[32]) {
  const uint8_t *sig = hdr + RG_OFF_SIGNATURE;
  uint8_t hash[64], h_ram[32];
  crypto_sha512_ctx ctx;
  crypto_sha512_init(&ctx);
  crypto_sha512_update(&ctx, sig, 32);                    /* R */
  crypto_sha512_update(&ctx, pubkey, 32);                 /* A */
  crypto_sha512_update(&ctx, hdr, RG_SIGNED_HDR_LEN);     /* M, part 1 */
  crypto_sha512_update(&ctx, payload, size);              /* M, part 2 (RAM copy) */
  crypto_sha512_final(&ctx, hash);
  crypto_eddsa_reduce(h_ram, hash);
  int r = crypto_eddsa_check_equation(sig, pubkey, h_ram);
  crypto_wipe(&ctx, sizeof ctx);
  crypto_wipe(hash, sizeof hash);
  return r == 0 ? 0 : -1;
}

void rg_measure(const uint8_t hdr[128], const uint8_t *payload, size_t size,
                uint8_t out[32]) {
  uint8_t pcr[64] = {0};  /* [0..32) = previous value (zero), [32..64) = image hash */
  crypto_blake2b_ctx ctx;
  crypto_blake2b_init(&ctx, 32);
  crypto_blake2b_update(&ctx, hdr, RG_HDR_SIZE);
  crypto_blake2b_update(&ctx, payload, size);
  crypto_blake2b_final(&ctx, pcr + 32);
  crypto_blake2b(out, 32, pcr, sizeof pcr);               /* extend */
  crypto_wipe(&ctx, sizeof ctx);
  crypto_wipe(pcr, sizeof pcr);
}
