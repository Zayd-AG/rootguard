# RootGuard

A bare-metal RISC-V secure-boot ROM in C. It loads a firmware image from flash, checks its Ed25519 signature, enforces anti-rollback with one-way fuses, and measures the image before handing off to **rgOS**, a small preemptive RTOS. The attacker-facing image parser is fuzzed and then **formally proved** free of runtime errors with Frama-C.

It runs on QEMU `virt` (RV64, M-mode, no libc, no OS). The ROM executes in place from flash, like a mask ROM.

![RootGuard boots: a valid image, a tampered image, and a rollback attempt](docs/demo.gif)

*A replay of real QEMU output, recorded by `tools/record_demo.py` (pauses over 0.6 s shortened). It shows three boots:*
1. *A valid signed image boots rgOS, which prints the measurement the ROM handed it.*
2. *The same image with one bit flipped is refused with `E_SIG`.*
3. *A v3 image raises the fuse counter, then a v2 image on the same board is refused with `E_ROLLBACK`.*

| | |
|---|---|
| Formal proof | **451 / 451** Frama-C/WP goals: parser, flash reader, memory helpers, fuse writer |
| Fuzzing | **1.37 billion** inputs over three 30-min runs (ASan + UBSan + a contract oracle), no findings; the harness catches 6 / 6 planted bugs |
| Boot tests | **34** pytest + QEMU tests (malformed, tampered, wrongly signed and rolled-back images, plus rgOS checks), ~30 s |
| rgOS | 60 s demo run: **16 / 16** checks; priority inheritance cuts a forced inversion from **104 ticks to 4** |
| CI | build + tests, 60 s fuzz smoke, `make prove` (GitHub Actions, Ubuntu 24.04) |

## Threat model

| | |
|---|---|
| **Trusted** | the ROM, the public key built into it, and the fuse region (written only by the ROM, and only upward) |
| **Attacker controls** | all of the firmware flash: every header field, the payload, the signature, the sizes and offsets |
| **Properties** | **P1** only images signed by the trusted key run. **P2** an image older than the fuse counter never runs. **P3** no input makes the ROM read or write outside its buffers, or fault. **P4** the measurement given to stage 2 is the hash of exactly the bytes that run. **P5** no time-of-check/time-of-use gap: the ROM checks the RAM copy it will run, not the flash. |
| **Out of scope** | fault injection, side channels, a stolen signing key, DMA from other bus masters |

## Boot flow

```mermaid
flowchart TD
    A[reset: ROM runs from flash] --> B[copy the 128-byte header to RAM once]
    B --> C{parse the RAM copy<br/>magic, version, sizes,<br/>load window, entry, key ID,<br/>reserved bytes}
    C -- bad --> F
    C -- ok --> D[copy the payload to RAM<br/>at the validated address]
    D --> E{Ed25519 over header 0..64<br/>and the RAM copy}
    E -- bad --> F
    E -- ok --> G{fw_version vs fuse counter}
    G -- older --> F
    G -- newer --> H[raise the counter:<br/>only ever clears bits]
    G -- equal --> I
    H --> I[measurement =<br/>BLAKE2b of 0^32 and BLAKE2b of header and payload]
    I --> J[jump to the payload,<br/>a0 = pointer to measurement]
    J --> K[rgOS: attest task prints the measurement]
    F[RG FAIL code:<br/>wipe the RAM window, halt; never jumps]
```

Image format: a 128-byte little-endian header (`RGFW` magic, versions, payload size, firmware version, load address, entry offset, key ID, 32 reserved bytes that must be zero, a 64-byte signature), then the payload. The signature covers header bytes 0–63 and the payload. See `SPEC.md` section 4.

## How it was verified

### Fuzzing (R4)

The harness is `fuzz/fuzz_parse.c`. Each run feeds the parser arbitrary header bytes of any length, plus arbitrary platform policies, under ASan and UBSan. An independent oracle, written with 128-bit arithmetic, checks the parser's whole contract on every input. So a header that is wrongly *accepted* counts as a finding, even if nothing crashes.

| run | inputs (30 min each) | findings |
|---|---|---|
| v0, the first parser | 487,555,985 | none |
| v1, the hardened parser | 484,405,967 | none |
| v1 vs v0, differential | 402,225,380 | no difference |

**No bugs were found in v0, and none were planted to make a better story.** v0 already used overflow-safe comparisons. v1 restructures the same checks into decode, validate and publish steps, so that they can be proved. The differential run shows the two parsers agree on every input it tried.

A clean result only means something if the harness can find bugs, so `make fuzz-mutants` checks that it can. It builds six deliberately broken parsers (an overflowing range check, an off-by-one entry check, a skipped reserved byte, and others) and fuzzes each one. All 6 are caught, each in under 12 s. That check exposed two weaknesses in my first harness, which I fixed before the runs above. Details are in [docs/R4_NOTES.md](docs/R4_NOTES.md).

### Formal proof (R5)

`make prove` runs Frama-C 34.0 WP with RTE in the official Docker image, using Alt-Ergo 2.4.3. **All 451 goals are proved** ([proof/REPORT.txt](proof/REPORT.txt)).

- `rom/parse.c`: **no runtime error for any input bytes, length or policy.** The functional contract is proved in unbounded integer arithmetic, so wrap-around can't hide anything. On `RG_OK`:
  - the payload fits in flash after the header;
  - `[load, load + size)` lies inside the RAM window;
  - the entry point is inside the payload and 4-byte aligned;
  - the key ID matches and the reserved bytes are zero.

  On any error, the output is untouched.
- `rom/flash.c` and `rom/lib.c`: `flash_copy` succeeds exactly when `off + len` fits in flash, and copies those bytes.
- `rom/fuses.c`: **every write to the fuse flash only clears bits**, so the rollback counter can only go up. This matters because R3 found that QEMU's flash model doesn't enforce one-way bits itself: a write of all ones reset the counter, and only the ROM's read-back caught it. The proof makes that property hold in the code.

**What the proof assumes**, all stated explicitly:
- the flash and fuse regions are mapped (a fact about the platform's memory map);
- an inline `fence` writes no memory;
- callers meet the preconditions.

**What it doesn't cover:** Monocypher (trusted, vendored unmodified), the boot-flow glue in `main.c`, `start.S`, the UART, and rgOS. Details are in [docs/R5_NOTES.md](docs/R5_NOTES.md).

### Boot tests (R7)

`make test` runs 34 pytest tests that build, sign and flash images, boot them in QEMU, and read the UART:
- **Header attacks** (each signed with the right key, so only the parser can stop it): bad magic, version or header size; zero, 1 MiB + 1 and `0xFFFFFFFF` sizes; a load address in the ROM, below RAM, wrapping past 2^64 or past the top of the window; an entry point past the end or misaligned; nonzero reserved bytes; blank flash.
- **Signature attacks:** unsigned; one flipped bit in the payload, the header or the signature; a different key, with an honest key ID and with the ROM's key ID.
- **Truncated image:** it ends in `E_SIG`, not `E_SIZE`. QEMU's flash is a fixed 32 MiB, so the bytes the header claims exist (erased).
- **Rollback:** on one persistent board: newer, older, equal and unsigned versions; a version past the fuse capacity; a new board's counter starting at zero; the exact fuse bits after version 100.
- **Measured boot:** the ROM's measurement and the one rgOS attests both equal the host signing tool's.
- **rgOS:** stack-canary trip, priority inversion with and without inheritance, and an 8 s demo run checked line by line.

## rgOS (R6)

rgOS is about 5 KB. It is a preemptive priority kernel with a 10 ms CLINT tick and round-robin among equal priorities:
- `os/trap.S` is the single path that saves and restores task registers, for both timer preemption and `ecall` yields.
- Sleep, a mutex with **priority inheritance**, and a blocking message queue with timeouts.
- Stack canaries checked on every trap and tick, and painted stacks that report how deep each task got.
- No heap.

The demo runs these tasks:
- `attest` prints the boot measurement it received from the ROM.
- `producer` and `consumer` exchange messages, including bursts that fill the queue.
- `heartbeat` shares a priority with `spinner`, a task that never yields, so the heartbeat runs only because of preemption.
- `monitor` reports switch counts and stack use.

`make demo-test` runs it for 60 s and checks the log: 16/16 checks pass, with no drift and no canary trips. In a forced priority inversion, the high-priority task waits **4 ticks with inheritance and 104 without**. Both cases are boot tests. Details are in [docs/R6_NOTES.md](docs/R6_NOTES.md).

## Things I found along the way

- **QEMU's NOR flash model lets a programmed 0 go back to 1.** Real NOR flash can't do that. So on QEMU the rollback counter is one-way only because the ROM's code makes it so. This is now proved, and the ROM's read-back catches a bad write ([R3](docs/R3_NOTES.md)).
- **The mutant check found holes in my first fuzz harness.** Random policies almost never hit the narrow edges; a boundary-policy mode and value profiling fixed that. I restarted the 30-minute runs on the fixed harness ([R4](docs/R4_NOTES.md)).
- **Frama-C's Docker image can't detect its own Alt-Ergo.** Why3 can't parse the version string `2.4.3-free`, which made 9 goals fail as prover crashes, not as unproved goals. `proof/why3.conf` fixes it ([R5](docs/R5_NOTES.md)).
- **Making code provable meant rewriting some of it.** Bit tricks became arithmetic, `void *` helpers became `uint8_t *`, and an unbounded flash-status poll became bounded. Each change was rechecked with the boot tests, the differential fuzzer and the mutants.
- **QEMU's UART runs at about 4,000 characters per second.** Higher-priority printing therefore delays the heartbeat by 2–12 ticks. The demo check measures drift and bounded lateness, not exact timing ([R6](docs/R6_NOTES.md)).
- **`make run` was writing fuses into the build output.** QEMU writes fuse updates back into the flash file it boots, and `make run` booted `build/rom.flash` directly. The tests copy that file as a "new board", so they were starting at counter 1 without noticing. `make run` now boots a separate copy, and a test checks that a new board starts at 0.

## Limitations

- Only QEMU: no real board yet. The fuse region is ordinary NOR flash that only the ROM writes to. It is not real eFuses, and nothing in hardware stops other code from writing it.
- Monocypher is trusted, not verified. The boot-flow glue (`main.c`) and rgOS are tested, not proved.
- rgOS runs every task in M-mode. A stack canary catches overflow into the guard words, but not a write that jumps past them. That would need PMP with U-mode tasks, a stretch goal.
- rgOS's deadlocks (a lock cycle) aren't detected. A single measurement chain is not a TPM.
- No side-channel or fault-injection evaluation (out of scope).

## Build and run

Everything runs in WSL2 Ubuntu (or Ubuntu 24.04+):

```
sudo apt install gcc-riscv64-unknown-elf qemu-system-misc python3-cryptography python3-pytest clang
make              # ROM, rgOS, signed image (dev keys are generated into keys/, git-ignored)
make run          # boot it (Ctrl-A then X to quit)
make test         # 34 pytest + QEMU tests, ~30 s
make demo-test    # 60 s rgOS run, checked
make fuzz FUZZ_SECS=60    # also: make fuzz-diff, make fuzz-mutants
make prove        # Frama-C/WP in Docker; writes proof/REPORT.txt
make demo-gif     # re-record docs/demo.gif (needs python3-pil)
```

## Layout

```
rom/        boot ROM: start.S, main.c (boot flow), parse.c (proved), flash.c, fuses.c,
            verify.c (Ed25519, BLAKE2b), lib.c, uart.c; vendor/ = Monocypher 4.0.3
os/         rgOS: entry.S, trap.S, sched.c, sync.c, timer.c, app.c (demo)
link/       linker scripts for the ROM (execute in place) and rgOS
tools/      gen_keys.py, mkimage.py, sign_image.py, mkflash.py, record_demo.py
fuzz/       libFuzzer harness, contract oracle, differential v0 reference, mutants
proof/      Why3 config, proof report, report summarizer
tests/      pytest + QEMU suite (conftest.py, test_boot.py, test_demo.py, check_demo.py)
docs/       per-milestone notes (R0-R6) and the demo GIF
SPEC.md     the design spec and milestone checklist
```
