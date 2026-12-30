/* Signature check and measured boot, both over the RAM copy of the image (P4, P5). */
#ifndef RG_VERIFY_H
#define RG_VERIFY_H

#include <stddef.h>
#include <stdint.h>

/* Ed25519 check of hdr[64..128) over hdr[0..64) || payload[0..size).
 * Returns 0 if the signature is valid for `pubkey`, -1 otherwise. */
int rg_verify(const uint8_t hdr[128], const uint8_t *payload, size_t size,
              const uint8_t pubkey[32]);

/* measurement = BLAKE2b-256(0^32 || BLAKE2b-256(hdr[0..128) || payload)):
 * one PCR-style extend from an all-zero starting value. */
void rg_measure(const uint8_t hdr[128], const uint8_t *payload, size_t size,
                uint8_t out[32]);

#endif
