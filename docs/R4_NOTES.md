# R4 — fuzzing the header parser, then hardening it

**Setup:** clang 21.1.8, libFuzzer with AddressSanitizer and UndefinedBehaviorSanitizer (both fatal), WSL2 Ubuntu 26.04, one core per fuzzer. `rom/parse.c` is compiled unchanged for the host.

Ubuntu 26.04's clang picks an incomplete GCC 16 folder that has no `libstdc++`, so libFuzzer fails to link. The Makefile passes `--gcc-install-dir` to point clang at GCC 15's folder instead.

## The harness (`fuzz/fuzz_parse.c`, `fuzz/input.h`)

Each input is a header buffer of any length, copied into an exact-size heap block so ASan catches any over-read. The input also carries a policy (RAM window, flash size, trusted key) in one of three modes:
- the ROM's real policy;
- raw random 64-bit values;
- a **boundary** policy derived from the header itself, with small signed offsets, so every edge is one byte-flip away.

Crashes and undefined behaviour aren't the only findings. On every call, an independent oracle written with 128-bit arithmetic checks the parser's contract:
- on error, the output struct is untouched;
- on success, the payload fits in flash after the header, `[load, load+size)` is inside the RAM window, the entry point is inside the payload and 4-byte aligned, the key ID matches, the reserved bytes are zero, and every output field equals the header field.

So a header that is wrongly accepted is a finding even if nothing crashes.

## Does the harness find bugs? (`make fuzz-mutants`)

A clean fuzz run means something only if the harness can catch real mistakes. `fuzz/mutants.py` builds six deliberately broken copies of the parser (never committed), fuzzes each for up to 60 s, and fails if any survives:

| mutant | bug introduced |
|---|---|
| `range_overflow` | RAM check written as `base + len <= hi`, which overflows |
| `storage_no_header` | flash-size check forgets the 128-byte header |
| `entry_off_by_one` | entry point may equal the payload size |
| `short_header` | accepts headers of 64 to 127 bytes |
| `reserved_skip` | ignores the first reserved byte |
| `inverted_window` | a RAM window with `hi < lo` is no longer rejected |

**This check found two weaknesses in my first harness:**
1. The first version (real or random policy only) let `storage_no_header` and `inverted_window` survive 60 s. The oracle caught both instantly on hand-made inputs. The problem was search: random 64-bit policies almost never land in the 128-byte band where the flash-size check matters, and a broken check gives the fuzzer no comparison to steer by. **Fix:** the boundary-policy mode in `fuzz/input.h`.
2. With that fixed, `entry_off_by_one` survived one 60 s run after being caught in 0.4 s in another, so it was luck. **Fix:** `-use_value_profile=1`, which rewards inputs that bring the two sides of a comparison closer together.

With both fixes, three runs in a row caught 6/6, the slowest after 11.5 s. `short_header` is worth noting: every field it reads lies in the first 64 bytes, so it never reads out of bounds and ASan alone would have missed it. Only the contract oracle catches it.

The first 30-minute runs had already started with the weak harness. I stopped them and restarted all of them with the fixed one; the results below are from the fixed harness only.

## v0: what the fuzzer found

| run | time | inputs | rate | coverage (edges / features) | findings |
|---|---|---|---|---|---|
| v0, contract oracle | 30 min | 487,555,985 | 270,714 /s | 70 / 1,926 | **none** |

No crash, no sanitizer report, no contract violation. (An earlier 60 s run with the first harness, 65.6 million inputs, was clean too.)

**Why nothing:** v0 was written with the overflow-safe forms from the start (`ram_hi - size` instead of `load + size`, and the flash-size check as a subtraction). Following the spec's honesty rule, I didn't plant bugs to make the story better. The value of this milestone is the harness and the evidence that it works (the mutant table above), not a bug count. `fuzz/findings/` holds no reproducers because there were none.

## v1: hardening (`rom/parse.c`)

v1 checks exactly what v0 did, but it is organized so each part can be checked separately, and proven in R5:
1. **decode:** the only code that reads raw header bytes, into a local struct;
2. **validate:** checks on the decoded integers only; one overflow-safe helper, `range_within(base, len, lo, hi)`, covers both the flash-size and the RAM-window checks, and never computes `base + len`;
3. **publish:** the output is written once, from validated values, only on `RG_OK`.

It also rejects null pointers, which v0 didn't check.

**Equivalence with v0:** `fuzz/fuzz_diff.c` runs v1 and the v0 reference copy (`fuzz/ref/parse_v0.c`) on every input and aborts on any difference in status or output. The QEMU boot suite (36 checks) also passes unchanged on the v1 ROM.

| run | time | inputs | rate | coverage (edges / features) | findings |
|---|---|---|---|---|---|
| v1, contract oracle | 30 min | 484,405,967 | 268,965 /s | 63 / 1,799 | **none** |
| v1 vs v0, differential | 30 min | 402,225,380 | 223,334 /s | 79 / 2,737 | **no difference** |

Both meet the spec's bar of at least 30 min and at least 10^8 executions. The three runs went in parallel, one core each; rates are lower than the 1 M/s single run because of value profiling and the larger corpus.

## Reproduce

```
make fuzz FUZZ_SECS=1800     # v1 with the contract oracle
make fuzz-diff FUZZ_SECS=1800
make fuzz-mutants            # harness check: must report 6/6
```
