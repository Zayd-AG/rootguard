# R3 — anti-rollback fuses: design and findings

## Design

The rollback counter lives in the last 256 KiB sector of pflash unit 0 (`0x21FC_0000`). That is the same flash device the ROM executes from, and the attacker controls only unit 1.

**Thermometer encoding, like real eFuses.** Erased flash reads as 1. The counter is the index of the first bit still 1, counted from bit 0 of the first 32-bit word, so the sector holds versions 0 to 2,097,152 (one bit each). Raising the counter clears bits with the CFI "program word" command (`0x40`). The ROM never sends an erase command (`0x20`/`0xD0`), and every word it programs is `old & ~mask`, so it never writes a 1 over a 0.

I picked this over the spec's alternative, an append-only log of version records, because reading it is one scan with no parsing, and "raise to N" is idempotent. If power is lost halfway, the next boot simply finishes the job.

**The write routine runs from RAM.** While the device is in command mode, reads of unit 0 return status words instead of the array, so the ROM can't fetch its own instructions. `cfi_program_word` is placed in `.ramfunc`, which the linker puts in `.data`. `start.S` copies it to `0x8000_0000` and runs `fence.i`. The routine is `noinline`, calls nothing, and returns the device to read-array mode (`0xFF`) before returning. Interrupts are off for the whole boot.

**Boot order:** check the signature, then the rollback check (`fw_version < counter` → `E_ROLLBACK`), then raise the counter if the image is newer, then measure and jump. An image with an equal version boots and changes nothing. A newer one raises the counter *before* it runs, so a crash in the new image can't let the old one back in. A version beyond the sector's capacity is refused with `E_FUSE` without writing anything.

## Finding: QEMU's flash does not enforce one-way bits

Test in gdb: boot v2 (fuse word `0xFFFFFFFC`), then boot v3 with a hardware breakpoint on `cfi_program_word` and change its `value` argument to `0xFFFFFFFF` before it runs.

| | fuse word on disk | ROM output |
|---|---|---|
| after the v2 boot | `0xFFFFFFFC` (counter 2) | `RG OK` |
| forced write of all ones | `0xFFFFFFFF` (counter 0) | `RG FAIL E_FUSE` |

QEMU's `pflash_cfi01` stores the programmed value as given. It doesn't AND the new value with the old one the way real NOR flash does, because real NOR flash physically can't turn a 0 back into 1 without erasing the whole block. So on QEMU, the counter only goes up because **the ROM's code never writes a 1 over a 0**. The emulated device doesn't enforce it. The ROM's readback check caught the bad write and halted rather than booting.

What this means for the security claims:
- P2 holds as long as the ROM code is correct. On real NOR flash or real eFuses, the hardware would also enforce it.
- The proof work in R5 should cover `rg_fuse_raise`'s "new word = old & ~mask" invariant, not only the parser.

## Tests (`make check`, part of 36 checks)

Each test boots on its own copy of `build/rom.flash`, so every test starts with the counter at 0. The rollback sequence reuses one device file across QEMU restarts:

| boot | image | expected |
|---|---|---|
| 1 | v3 | counter 0 → 3, boots |
| 2 | v2 | `RG FAIL E_ROLLBACK` |
| 3 | v3 | boots, counter unchanged |
| 4 | v5 | counter 3 → 5, boots |
| 5 | v3 | `RG FAIL E_ROLLBACK` |
| 6 | unsigned v9 | `RG FAIL E_SIG`, counter never read or raised |
| 7 | v5 | boots, counter still 5 |
| 8 | v2^21 + 1 | `RG FAIL E_FUSE`, nothing written |
| 9 | v5 | counter still 5 |

A separate fresh device boots v100 twice: the counter goes 0 → 100, the second boot changes nothing, and the sector's first 16 bytes are exactly 96 blown bits plus 4 more (`00000000 00000000 00000000 f0ffffff`).
