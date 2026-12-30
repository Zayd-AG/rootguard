# R5 — formal proof with Frama-C/WP

**Result: 451 / 451 proof goals proved.** Every property is validated: 208 completely, and 2 under one stated assumption about inline assembly (see below). `make prove` reruns it in about 20 s and writes `proof/REPORT.txt`.

**Setup:** the official image `framac/frama-c:34.0`: Frama-C 34.0 (Selenium), Why3 1.8.2, Alt-Ergo 2.4.3. The flags are `-wp -wp-rte`: WP proves every ACSL contract, and the RTE plugin adds a goal for every possible runtime error (out-of-bounds or invalid memory access, signed overflow, undefined shift, division by zero).

## What is proved

| file | goals | what the contracts say |
|---|---|---|
| `rom/parse.c` | 238 | **No runtime error for any input bytes, any length, any policy**, and the functional contract below |
| `rom/flash.c` + `rom/lib.c` | 51 | `flash_copy` succeeds **exactly when** `off + len <= flash size` (in unbounded integers), and then copies those bytes; `rg_memcpy` copies; `rg_memset` writes only its range |
| `rom/fuses.c` | 162 | no runtime error; a version past capacity is refused with no write; **every write to fuse flash only clears bits** |

**Parser contract (`rg_parse_header`).** On `RG_OK`, in mathematical integers, so wrap-around can't hide anything:
- `1 <= payload_size <= 1 MiB` and `128 + payload_size <= storage_len`;
- `ram_lo <= load_addr` and `load_addr + payload_size <= ram_hi`;
- `entry_offset < payload_size` and `entry_offset % 4 == 0`;
- the magic, header version, header size, key ID and all-zero reserved bytes match;
- every output field equals its little-endian header field.

On any error, the output struct is untouched. Contracts for the helpers (`le16/32/64`, `range_within`, `decode`) are proved separately.

**The fuse counter can only go up.** R3 showed that QEMU's flash model will let a written 0 go back to 1. The proof closes that gap in code. `cfi_program_word` is the ROM's only write path into the fuse sector. It takes a *ghost* parameter `old` (it exists only for the proof; GCC sees a comment), and its precondition is `(value & old) == value`: every bit set in the new word was already set. WP proves that the one call site, in `rg_fuse_raise`, always meets it. The ROM never issues an erase command (a `grep` for `0x20`/`0xD0` CFI commands finds none). Together these mean no code path can lower the counter.

## Assumptions (what is *not* proved)

1. **Memory map.** `flash_copy` requires `flash_mapped` (the firmware flash is readable), and `rg_fuse_read`/`rg_fuse_raise` require `fuse_mapped` (the fuse sector is writable). These are facts about QEMU virt's address map, not something C code can prove, so they are written as preconditions rather than assumed silently. (Frama-C's `-absolute-valid-range` is used by its Eva plugin but not by WP.)
2. **Inline assembly.** The `fence` in `cfi_program_word` carries the statement contract `assigns \nothing`. Frama-C can't look inside `asm`, so this is the source of the 2 "locally validated" properties in the report.
3. **Callers are not verified.** `main.c` (the boot flow), `verify.c`, `uart.c`, `start.S` and the linker script are outside the proof. The proof says what the four files do *if called as their preconditions require*; the boot flow does call them that way, but that is checked by review and the QEMU tests, not by WP.
4. **Monocypher is trusted, not verified** (SPEC.md 6.2). It's an audited library, vendored unmodified.
5. **Hardware behaviour.** The fuse proof covers what the ROM *writes*. That the device stores it, and that `RG_FUSE_MAX` matches the sector size, rest on the CFI device and a `_Static_assert`.
6. **Termination.** Every loop has a proved variant, including the flash status poll, which is now bounded (2^20 polls, then `E_FUSE`) instead of waiting forever.

The spec mentions `ct.c` (a constant-time compare). RootGuard has no such file: the only secret-dependent comparison is the signature check, inside Monocypher. The "toy function first" step was `range_within`, the overflow-safe range helper.

## Changes made for the proof

All are behaviour-preserving. Each was rechecked with the 36 QEMU boot tests, 5-minute v1 and v1-vs-v0 differential fuzz runs, and the 6/6 mutant check.
- **Parser:** bytes are assembled with `+` and `*` instead of `|` and `<<`; the reserved-byte check sets a flag per byte instead of OR-ing the bytes; the alignment test is `% 4u` instead of `& 3u`. Alt-Ergo 2.4 reasons well about arithmetic and poorly about bit operations.
- **Memory helpers:** they now take `uint8_t *` instead of `void *`, because WP's typed memory model rejects `void *` to `uint8_t *` casts. The standard `memcpy`/`memset` (needed only for compiler-generated calls) moved to `rom/libc_shim.c`, which is outside proof scope and only forwards to the proved helpers.
- **Fuses:** the status poll is bounded; the bit scan is a bounded loop.

## Tooling problems found along the way

- **Ubuntu 26.04 doesn't package Frama-C or Alt-Ergo**, so I used the official Docker image.
- **The image's Alt-Ergo reports its version as `2.4.3-free`.** Why3 1.8.2 expects plain digits, so its detection fails, and its fallback driver produces syntax Alt-Ergo 2.4.3 rejects. The result was 9 goals reported as `Failure` (the prover crashing), not as unproved. `proof/why3.conf` declares the prover with the driver Why3 lists for 2.4.0–2.4.3, which fixed all 9.
- **A pure bit-logic goal** (`((old & ~mask) & ~old) == 0`) timed out even with WP's `wp:bitwised` tactic, because of how WP models `~` on unsigned values. Restating the same property without complement, as `(value & old) == value`, is discharged by WP's own simplifier.

## Reproduce

```
make prove        # needs Docker; prints and writes proof/REPORT.txt, exits non-zero on any unproved goal
```
