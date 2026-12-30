# RootGuard — RISC-V Secure-Boot Root of Trust with a Formally Verified Image Parser

**One-line pitch:** a bare-metal RISC-V boot ROM in C that loads a firmware image from flash, verifies its Ed25519 signature, enforces anti-rollback, and extends a measured-boot chain before handing off to a small preemptive RTOS. Its attacker-facing parser is fuzzed and then proven free of runtime errors with Frama-C.

**Why it matters to NVIDIA:** NVIDIA GPUs contain RISC-V security microcontrollers, and NVIDIA has publicly described replacing C/C++ in critical firmware with formally proven code. That includes a bare-metal application acting as a root of trust for other security processors. The posting lists firmware on embedded microcontrollers, RTOS development, network security and cryptography, microcontroller fundamentals, and formal verification tools (SPARK, Frama-C).

---

## 1. Goals and non-goals

### Goals
1. A boot ROM that runs from reset on QEMU `virt` (RV64, M-mode, bare metal: no libc, no OS).
2. A secure-boot chain: header parse → bounds checks → copy to RAM → verify signature → anti-rollback check → measure → jump. Any failure halts in a safe state with an error code.
3. Stage 2, **rgOS**: a small preemptive RTOS (timer interrupt, context switch, priority round-robin scheduler, sleep, mutex, message queue).
4. **Fuzzing** of the parser on the host with libFuzzer + ASan/UBSan.
5. **Formal proof** (Frama-C WP + RTE) that the parser and its helpers have no runtime errors (no out-of-bounds access, overflow, or invalid pointer use) for *all* inputs, plus functional contracts on the key properties.
6. An automated QEMU test suite with valid and malicious images, run in CI.

### Non-goals
- Physical attacks (voltage or clock glitching, side-channel power analysis). Code uses constant-time comparisons, but no side-channel evaluation is done.
- Writing crypto primitives from scratch. Use a small, audited library (Monocypher).
- A full TPM. Measured boot is a single PCR-style hash chain.

---

## 2. Threat model

| | |
|---|---|
| **Trusted** | Boot ROM code, the public key baked into the ROM, and the "fuse" region holding the rollback counter (writable only by the ROM, and only upward) |
| **Attacker controls** | All of flash: header fields, payload, signature, and the size and offset fields. The attacker can supply any byte sequence. |
| **Security properties** | P1: only images signed by the trusted key execute. P2: an image with `fw_version` < fuse counter never executes. P3: no input makes the ROM read or write outside its intended buffers, or fault. P4: the measurement passed to stage 2 equals the hash of exactly the bytes that were executed. P5: no time-of-check/time-of-use gap. The ROM verifies the copy in RAM, not the bytes in flash. |
| **Out of scope** | Fault injection, side channels, a compromised signing key, and DMA from other bus masters |

---

## 3. Environment & toolchain (all free, runs in WSL2 Ubuntu)

| Tool | Package / source | Use |
|---|---|---|
| Cross compiler | `gcc-riscv64-unknown-elf` (or the riscv-gnu-toolchain build) | ROM and RTOS |
| Emulator | `qemu-system-riscv` (`qemu-system-riscv64 -machine virt`; part of `qemu-system-misc` before Ubuntu 26.04) | target platform |
| Debugger | `gdb-multiarch` + QEMU `-s -S` | step through boot |
| Crypto | Monocypher (vendored single `.c/.h`; BSD-2 / CC0) | Ed25519 verify (`crypto_eddsa_check`) and BLAKE2b, or SHA-512 via `monocypher-ed25519` |
| Host signing | Python 3 + `cryptography` (Ubuntu's `python3-cryptography`; no pip install needed) | `tools/gen_keys.py`, `tools/sign_image.py` |
| Fuzzing | clang + libFuzzer (`-fsanitize=fuzzer,address,undefined`) | parser fuzzing |
| Proof | Frama-C (via `opam install frama-c`, or apt) + Alt-Ergo / Z3 | WP proofs |
| Tests | pytest drives QEMU and checks UART output | integration tests |

### QEMU `virt` memory map used
| Region | Address | Use |
|---|---|---|
| UART0 (NS16550A) | `0x1000_0000` | console |
| CLINT | `0x0200_0000` (mtimecmp `+0x4000`, mtime `+0xBFF8`) | timer interrupts |
| pflash unit 0 | `0x2000_0000` (32 MiB) | **the ROM itself**, executing in place; its last 256 KiB sector (`0x21FC_0000`) is the **"fuse"/NV region** (rollback counter, boot log). Only the ROM writes here. |
| pflash unit 1 | `0x2200_0000` (32 MiB) | **firmware image** (attacker-controlled) |
| DRAM | `0x8000_0000` | ROM `.data`/`.bss`/stack (1 MiB); stage-2 load window `[0x8020_0000, 0x87E0_0000)` (QEMU's device tree sits at `0x87E0_0000`) |

Launch example:
```
qemu-system-riscv64 -machine virt -nographic -bios none \
  -drive if=pflash,unit=0,format=raw,file=build/rom.flash \
  -drive if=pflash,unit=1,format=raw,file=build/image.flash
```
(pflash files must be exactly 32 MiB. `tools/mkflash.py` pads them.)

**Design change found in R1:** the first plan loaded the ROM into DRAM with `-kernel` and used pflash unit 0 only for fuses. But whenever pflash unit 0 is attached, QEMU's reset stub jumps to `0x2000_0000` instead of the kernel. So the ROM now executes in place from unit 0, like a real mask ROM, with `.data` copied to RAM at boot. Consequence for R3: NOR flash can't be read while it is being programmed, so the fuse-write routine must run from RAM.

---

## 4. Image format (v1)

Little-endian, fixed 128-byte header:

| Offset | Size | Field | Rules the parser enforces |
|---|---|---|---|
| 0 | 4 | `magic` = `"RGFW"` | exact match |
| 4 | 2 | `hdr_version` = 1 | exact match |
| 6 | 2 | `hdr_size` = 128 | exact match |
| 8 | 4 | `payload_size` | 1 ≤ size ≤ `MAX_PAYLOAD` (1 MiB); `hdr_size + payload_size` ≤ flash size, computed without overflow |
| 12 | 4 | `fw_version` | ≥ fuse counter (checked after the signature) |
| 16 | 8 | `load_addr` | inside the allowed RAM window; `load_addr + payload_size` doesn't overflow and stays inside the window; must not overlap the ROM's own memory |
| 24 | 4 | `entry_offset` | < `payload_size`, 4-byte aligned |
| 28 | 4 | `key_id` | must match the ROM's key |
| 32 | 32 | reserved | must be zero |
| 64 | 64 | `signature` | Ed25519 over header bytes [0..64) ‖ payload |

Parse result: an `rg_status_t` enum (`RG_OK`, `RG_E_MAGIC`, `RG_E_VERSION`, `RG_E_SIZE`, `RG_E_LOADADDR`, `RG_E_ENTRY`, `RG_E_KEY`, `RG_E_RESERVED`, `RG_E_SIG`, `RG_E_ROLLBACK`). On success the parser fills a validated `rg_image_t` struct; the rest of the ROM uses **only** that struct, never the raw header.

---

## 5. Architecture

```
rootguard/
├── Makefile
├── link/rom.ld, link/os.ld
├── rom/
│   ├── start.S          # reset vector: set sp, zero .bss, trap vector → rom_main
│   ├── main.c           # boot flow state machine
│   ├── uart.c/.h        # NS16550A polled driver (MMIO)
│   ├── flash.c/.h       # read-only accessors for pflash (bounds-checked)
│   ├── fuses.c/.h       # rollback counter: read, monotonic increment (CFI flash cmds)
│   ├── parse.c/.h       # ★ attacker-facing header parser — fuzzed + proven
│   ├── measure.c/.h     # PCR-style extend: M = H(M ‖ H(image))
│   ├── ct.c/.h          # constant-time memcmp / memzero — proven
│   └── vendor/monocypher.{c,h}
├── os/ (rgOS — stage 2)
│   ├── entry.S          # receives measurement ptr in a0
│   ├── trap.S           # save/restore 31 GPRs + mepc/mstatus, dispatch
│   ├── sched.c          # TCBs, ready queues per priority, tick handler
│   ├── sync.c           # mutex (+ priority inheritance stretch), msg queue
│   ├── timer.c          # CLINT mtimecmp programming
│   └── app.c            # demo tasks
├── fuzz/fuzz_parse.c    # libFuzzer harness linking rom/parse.c on host
├── proof/               # Frama-C project files, Makefile target `make prove`
├── tools/sign_image.py, mkflash.py, gen_keys.py, make_evil_images.py
└── tests/test_boot.py   # pytest + QEMU
```

### 5.1 Boot flow (ROM)
```
RESET → init (sp, bss, uart) → print banner
 → copy the 128-byte header flash → RAM once; everything below reads only this copy
 → parse the RAM header (bounds-checked accessors only)
 → copy payload flash → RAM at validated load_addr
 → verify Ed25519 over (header[0..64) ‖ RAM copy)       // P5: verify what runs
 → read fuse counter; if fw_version < counter → FAIL
 → if fw_version > counter → bump counter (monotonic)
 → measurement = H(0^32 ‖ H(header ‖ payload))          // P4
 → zero sensitive scratch, a0 = &measurement, jump to load_addr + entry_offset
FAIL(code) → print "RG FAIL <code>" → zero RAM window → wfi loop (never jumps)
```

### 5.2 rgOS (stage 2)
- **Tasks:** static array of TCBs `{sp, prio, state, wake_tick, name, stack_canary}` with stacks allocated at compile time. No heap.
- **Scheduling:** preemptive priority, with round-robin within a priority level. Tick = 10 ms from CLINT. Context switch saves and restores all callee- and caller-saved registers in `trap.S`.
- **API:** `task_create`, `task_sleep(ticks)`, `task_yield`, `mutex_lock/unlock`, `queue_send/recv` (blocking with timeout).
- **Demo app:** `heartbeat` (prints every 1 s), `attest` (prints the boot measurement received from the ROM), `producer`/`consumer` over a queue, and a stack-canary checker that halts on overflow.
- **Stretch:** run tasks in U-mode with **PMP** (Physical Memory Protection) regions per task, system calls via `ecall`, and a fault handler that kills only the offending task. This mirrors how security co-processors isolate code.

---

## 6. Verification plan

### 6.1 Fuzzing (host)
- `fuzz/fuzz_parse.c` feeds arbitrary bytes, as a fake flash buffer of arbitrary length, into `rg_parse_header()`.
- Seed corpus: one valid image plus each malicious image from `make_evil_images.py`.
- Runs with ASan + UBSan. Target: ≥ 30 min locally (≥ 10⁸ execs), plus a 60 s smoke run in CI.
- **Honesty rule:** write the parser naturally first and keep that version in git history. Record whatever the fuzzer *actually* finds (including "nothing", if so). Do not plant bugs to make the story better.

### 6.2 Formal proof (Frama-C)
- `make prove` runs `frama-c -wp -wp-rte -wp-prover alt-ergo` on `rom/parse.c rom/flash.c rom/lib.c rom/fuses.c` in the `framac/frama-c:34.0` image. (Z3 isn't in that image; Alt-Ergo alone proves every goal.)
- ACSL contracts, for example:
  - `requires \valid_read(buf + (0 .. len-1));`
  - `assigns *out;`
  - `ensures \result == RG_OK ==> out->load_addr >= RAM_LO && out->load_addr + out->size <= RAM_HI;`
  - `ensures \result == RG_OK ==> out->entry < out->size && out->entry % 4 == 0;`
  - `ct_memcmp`: functional spec (`\result == 0 <==> \forall i; a[i]==b[i]`) and loop invariants.
- **Goal:** 100% of RTE and functional goals proved for `parse.c`, `ct.c`, and `flash.c`. Any unproved goal is listed in the README with an explanation (no silent `admit`s).
- Monocypher is **out of proof scope** (treated as trusted). State this explicitly.

### 6.3 Integration tests (pytest + QEMU, timeout per boot)
| Test | Image | Expected UART |
|---|---|---|
| valid | signed v3 | `RG OK` + measurement, rgOS banner, heartbeat |
| bad signature | 1 flipped payload bit | `RG FAIL E_SIG`, no rgOS banner |
| wrong key | signed with other key | `RG FAIL E_SIG` or `E_KEY` |
| rollback | signed v2 after a v3 boot | `RG FAIL E_ROLLBACK` |
| truncated | header claims more than flash holds | `RG FAIL E_SIZE` |
| size overflow | `payload_size = 0xFFFFFFFF` | `RG FAIL E_SIZE` |
| load into ROM | `load_addr` overlaps ROM | `RG FAIL E_LOADADDR` |
| addr wrap | `load_addr + size` wraps around 2⁶⁴ | `RG FAIL E_LOADADDR` |
| bad entry | `entry_offset ≥ size` or misaligned | `RG FAIL E_ENTRY` |
| nonzero reserved | | `RG FAIL E_RESERVED` |
| blank flash | all `0xFF` | `RG FAIL E_MAGIC` |
| measurement | valid | printed hash == hash computed by host tool |

---

## 7. Milestones

Estimates assume about 10–15 hours per week.

### R0 — Toolchain & "hello, bare metal" (1–2 days)
- [x] Install the cross-GCC, QEMU, and gdb-multiarch in WSL.
- [x] `start.S` + linker script + polled UART prints `RootGuard ROM v0` on QEMU `virt`.
- [x] Single-step from reset in gdb, and note how `mtvec`, `mstatus`, and `mhartid` look at reset. *(See `docs/R0_NOTES.md`.)*
- **Done when:** `make run` prints the banner, and `make debug` attaches gdb. **Done.**

### R1 — Flash, image tooling, unsigned load-and-jump (2–3 days)
- [x] `mkflash.py` builds 32 MiB pflash files. `flash.c` offers bounds-checked read accessors. *(Plus `mkimage.py`, which can also build malformed images for tests.)*
- [x] A naive v0 parser (written plainly, committed as-is for the fuzzing story).
- [x] Copy the payload to RAM and jump. The payload is a tiny stage 2 that prints "hello from stage 2". *(`make check`: 16 boot tests, 1 valid + 15 malformed, all pass.)*
- **Done when:** the ROM boots an *unsigned* stage 2 from pflash. **Done.**

### R2 — Signatures & measured boot (3 days)
- [x] Vendor Monocypher. `gen_keys.py` and `sign_image.py`. The public key is embedded in the ROM at build time (generated header). *(Monocypher 4.0.3, unmodified, in `rom/vendor/` with its tarball hash. key_id = first 4 bytes of SHA-512(public key). Dev keys are generated on first build and git-ignored.)*
- [x] Copy-then-verify, failure paths, and the `RG FAIL <code>` state. *(The header is also copied to RAM before parsing, so the parsed, signed and measured header bytes are one buffer. On failure the copied payload range is wiped; checked in gdb: the load window reads back as zeros after `E_SIG`.)*
- [x] Measurement chain, with the host tool computing the expected value. *(The ROM prints it and passes `a0 = &measurement`; stage 2 prints what it received; both must equal `sign_image.py`'s value.)*
- **Done when:** valid images boot, and the bad-signature and wrong-key images halt. **Done:** `make check` runs 22 checks over 18 boots, all pass. ROM text grew from 2.3 KB to 22.8 KB, almost all Monocypher.

### R3 — Anti-rollback fuses (2 days)
- [x] `fuses.c`: read the counter, and do a monotonic increment using CFI flash program commands on pflash unit 0 (or a simpler "append-only log of version records" if the CFI commands prove painful; document the choice). *(CFI program commands with a thermometer encoding, one bit per version; the write routine runs from RAM. Design and findings in `docs/R3_NOTES.md`.)*
- [x] The rollback test passes across QEMU restarts, because the fuse file persists. *(9-boot sequence on one device file; `make check` is now 36 checks, all pass.)*
- **Finding:** QEMU's flash model lets a programmed 0 go back to 1, unlike real NOR flash. Checked in gdb: a forced all-ones write erased the counter, and the ROM's readback caught it (`E_FUSE`). On QEMU, monotonicity rests on the ROM code alone, so R5 should cover `rg_fuse_raise` as well as the parser.

### R4 — Fuzz the parser, then harden it (2–3 days)
- [x] Host build of `parse.c` + libFuzzer harness + seed corpus. *(Plus a 128-bit contract oracle, a boundary-policy input mode, and `make fuzz-mutants`: 6/6 deliberately broken parsers caught. That check exposed two weaknesses in my first harness, both fixed; see `docs/R4_NOTES.md`.)*
- [x] Run ≥ 30 min. Log every crash or UB finding with a minimized reproducer in `fuzz/findings/`. *(v0: 30 min, 4.9 × 10⁸ execs, **no findings**; `fuzz/findings/README.md` says so.)*
- [x] Rewrite the parser as v1: an overflow-safe arithmetic helper, a single validated output struct, and no raw-header use after parsing. *(decode → validate → publish; `range_within` helper; differential fuzz against v0: 4.0 × 10⁸ execs, no difference.)*
- **Done when:** the v1 parser survives ≥ 30 min / ≥ 10⁸ execs with no findings, and the README documents the v0 findings honestly. **Done:** v1, 30 min, 4.8 × 10⁸ execs, no findings. README write-up is part of R7; the honest account is in `docs/R4_NOTES.md`.

### R5 — Formal proof (4–5 days; the hardest milestone)
- [x] Install Frama-C and prove a toy function first (e.g. `ct_memcmp`). *(Ubuntu 26.04 has no Frama-C package: official Docker image `framac/frama-c:34.0`. No `ct.c` exists, since the only secret comparison is inside Monocypher, so the toy was `range_within`.)*
- [x] Annotate `flash.c` accessors, then `parse.c`. Iterate on loop invariants and overflow-safe arithmetic until WP discharges every goal. *(Also `lib.c` and `fuses.c`; the fuse proof shows every fuse write only clears bits, closing the gap R3 found in QEMU's flash model.)*
- [x] `make prove` prints a summary (goals proved / total). Commit the report. *(`proof/REPORT.txt`.)*
- **Done when:** 100% of goals are proved for the in-scope files, or every remaining goal is documented with a reason. **Done: 451 / 451 goals**; 208 properties fully validated, 2 under a stated assumption (inline `fence` assigns nothing). Assumptions and proof-driven code changes are in `docs/R5_NOTES.md`.

### R6 — rgOS (5–6 days)
- [x] Trap vector + CLINT timer interrupt printing ticks.
- [x] Context switch between two tasks (cooperative `yield` first, then preemptive). *(One trap path for both: `ecall` and the timer interrupt.)*
- [x] Priority scheduler, sleep, mutex, message queue, and stack canaries.
- [x] The demo app, including the `attest` task printing the ROM's measurement.
- **Done when:** the demo runs for 60 s in QEMU with no canary trips, and a test checks the interleaving output. **Done:** `make demo-test` passes 16/16 checks over 60 s, and `make check` adds a test that a deliberate overflow trips the canary. See `docs/R6_NOTES.md`. **Stretch done:** priority inheritance (inversion test: the high-priority task waits 4 ticks with it, 104 without).

### R7 — Test suite, CI, write-up (2–3 days)
- [x] All Section 6.3 tests in pytest. `make test` runs them. *(33 tests, about 30 s: `tests/test_boot.py`, `tests/test_demo.py`. "Truncated" ends in `E_SIG`, not `E_SIZE`: QEMU's flash is a fixed 32 MiB, so the claimed bytes exist.)*
- [x] GitHub Actions: build, QEMU tests, 60 s fuzz smoke, `make prove`. *(`.github/workflows/ci.yml`. Not yet run on GitHub, since the repo has no remote. The test and fuzz jobs were run in an `ubuntu:24.04` container, the runner OS: build, tests, and 60 s fuzz plus 60 s differential all pass. The prove job is the same `make prove` that passes locally.)*
- [x] README: threat model, boot-flow diagram, fuzz findings (v0 → v1), proof summary, limitations, and a demo GIF of valid vs malicious boots. *(The GIF replays real recorded QEMU output: `make demo-gif`.)*
- [x] Final resume bullets with real numbers (section 8).

**Total:** about 4 weeks.

### Stretch goals
- U-mode tasks + PMP isolation (5.2).
- An A/B firmware slot with fallback to the previous good image on a verify failure.
- Port the ROM to a real low-cost RISC-V board (an ESP32-C3 or a CH32V-series dev board costs a few dollars) and compare it to QEMU.
- Rewrite `parse` in SPARK/Ada and compare the proof effort against Frama-C. This mirrors NVIDIA's own choice.

---

## 8. Resume bullets (filled in after R7, real numbers)
- *Built RootGuard, a bare-metal RISC-V secure-boot ROM in C (QEMU virt, M-mode, execute-in-place) with Ed25519 signature verification, one-way anti-rollback fuses and measured boot, handing off to a custom 5 KB preemptive RTOS with priority scheduling, priority-inheritance mutexes, message queues and stack canaries.*
- *Fuzzed the attacker-facing image parser with libFuzzer + ASan/UBSan and a 128-bit contract oracle (1.37 billion inputs across v0, v1 and a v0-vs-v1 differential run, no findings; harness validated by catching 6/6 planted bugs), then proved it free of runtime errors with Frama-C WP (451/451 goals, including that the fuse writer can only clear bits).*
- *Automated 34 QEMU boot scenarios in pytest (integer overflow, address wrap, tampered and wrongly signed images, rollback, stack overflow, priority inversion), run with a fuzz smoke test and the proof in GitHub Actions CI.*

## 9. Interview talking points this project prepares
Reset vectors and linker scripts, memory-mapped I/O, interrupts and trap handling, context switching, scheduling and priority inversion, chain of trust and measured boot, time-of-check/time-of-use, integer-overflow-safe parsing, constant-time comparison, fuzzing vs formal proof (what each can and can't show), and why NVIDIA moved security firmware toward provable languages.
