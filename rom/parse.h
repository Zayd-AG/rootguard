/* RootGuard firmware image header (format v1, SPEC.md section 4) and its parser.
 *
 * The parser is the ROM's attacker-facing surface: every byte it reads comes from
 * flash, which the attacker controls. It is built for the ROM and, unchanged, for the
 * host fuzzer (R4) and Frama-C (R5), so it depends on nothing but <stdint.h>/<stddef.h>.
 *
 * On RG_OK the caller gets a validated rg_image_t and must use only that afterwards,
 * never the raw header bytes.
 */
#ifndef RG_PARSE_H
#define RG_PARSE_H

#include <stddef.h>
#include <stdint.h>

typedef enum {
  RG_OK = 0,
  RG_E_MAGIC,
  RG_E_VERSION,
  RG_E_SIZE,
  RG_E_LOADADDR,
  RG_E_ENTRY,
  RG_E_KEY,
  RG_E_RESERVED,
  RG_E_SIG,
  RG_E_ROLLBACK,
} rg_status_t;

/* Header layout (little-endian). */
#define RG_HDR_SIZE        128u
#define RG_HDR_VERSION     1u
#define RG_SIGNED_HDR_LEN  64u          /* signature covers header[0..64) || payload */
#define RG_MAX_PAYLOAD     (1u << 20)   /* 1 MiB */

#define RG_OFF_MAGIC       0
#define RG_OFF_HDR_VERSION 4
#define RG_OFF_HDR_SIZE    6
#define RG_OFF_PAYLOAD_SZ  8
#define RG_OFF_FW_VERSION  12
#define RG_OFF_LOAD_ADDR   16
#define RG_OFF_ENTRY       24
#define RG_OFF_KEY_ID      28
#define RG_OFF_RESERVED    32
#define RG_RESERVED_LEN    32
#define RG_OFF_SIGNATURE   64
#define RG_SIGNATURE_LEN   64

/* Platform policy, passed in rather than hard-coded so the host fuzzer and the proof
 * can use the same parser. */
typedef struct {
  uint64_t ram_lo;       /* payload must load inside [ram_lo, ram_hi) */
  uint64_t ram_hi;
  uint64_t storage_len;  /* bytes of flash holding header + payload */
  uint32_t key_id;       /* the key this ROM trusts */
} rg_policy_t;

/* The only view of the image the rest of the ROM may use. */
typedef struct {
  uint32_t payload_size;   /* 1 .. RG_MAX_PAYLOAD; header + payload fit in flash */
  uint32_t fw_version;     /* not yet checked against the fuses (done after the signature) */
  uint64_t load_addr;      /* [load_addr, load_addr + payload_size) inside [ram_lo, ram_hi) */
  uint32_t entry_offset;   /* < payload_size, 4-byte aligned */
  uint32_t key_id;
} rg_image_t;

/* Parse and validate a header. `hdr` has hdr_len readable bytes (at least RG_HDR_SIZE
 * are needed); the ROM passes its RAM copy of the header, so the fields it validates
 * are the bytes the signature covers. Writes *out only on RG_OK. Does not check the
 * signature or the rollback counter. */
rg_status_t rg_parse_header(const uint8_t *hdr, size_t hdr_len,
                            const rg_policy_t *policy, rg_image_t *out);

const char *rg_status_name(rg_status_t st);

#endif
