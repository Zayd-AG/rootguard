# R0 — bring-up notes

**Setup:** QEMU 10.2.1 (`qemu-system-riscv64 -machine virt -bios none`), `riscv64-unknown-elf-gcc` 14.2, `gdb-multiarch` 17.1, WSL2 Ubuntu 26.04.

**Toolchain note:** on Ubuntu 26.04 the RISC-V emulator is in its own package, `qemu-system-riscv`. It is no longer part of `qemu-system-misc`.

## What runs at reset (seen in gdb, `make debug` + `make gdb`)

QEMU doesn't start at `_start`. *(R0 loaded the ROM into DRAM with `-kernel`; from R1 on, the ROM runs from pflash unit 0 and the stub jumps to `0x20000000` instead. See the design note in SPEC.md section 3.)* The hart begins at a **6-instruction reset stub at `0x1000`**, which QEMU generates:

```
0x1000: auipc t0,0x0          # t0 = 0x1000
0x1004: addi  a2,t0,40        # a2 = address of the "fw_dynamic" info block
0x1008: csrr  a0,mhartid      # a0 = hart id
0x100c: ld    a1,32(t0)       # a1 = device-tree address (0x87e00000 here)
0x1010: ld    t0,24(t0)       # t0 = kernel entry = 0x80000000
0x1014: jr    t0
```

That is how `rom_main(hartid, dtb)` gets its arguments for free.

| CSR | at reset | meaning |
|---|---|---|
| `pc` | `0x1000` | QEMU reset stub, then `0x80000000` (`_start`) |
| `mhartid` | `0x0` | single hart (default `-smp 1`) |
| `mstatus` | `0xa_0000_0000` | SXL = UXL = 2 (S- and U-mode are 64-bit); MIE = 0, so interrupts are already off; MPP = 0 |
| `mtvec` | `0x0` | **no trap vector**: a trap before `_start` sets it would jump to address 0, which is unmapped. `start.S` installs `rom_trap_entry` in its third instruction. |
| `misa` | `0x8000_0000_0014_11ad` | MXL = 2 (RV64); extensions A C D F H I M S U → `rv64acdfhimsu` |

After 5 instructions of `_start`, `mtvec` = `0x8000004c` (`rom_trap_entry`).

**Why the ROM clears `mie` and `mstatus.MIE` anyway:** they are already 0 on QEMU, but a real core or a warm reset may differ. The ROM must not depend on reset values it can set itself.

## Boot output (`make check`)

```
RootGuard ROM v0
  hartid  = 0x0000000000000000
  dtb     = 0x0000000087e00000
  isa     = rv64acdfhimsu
  mstatus = 0x0000000a00000000
  mtvec   = 0x000000008000004c
  rom_end = 0x0000000080004450
RG HALT (no image loader yet)
```

ROM image size: 1,091 bytes of code and data, plus a 16 KiB stack. It ends at `0x80004450`, well inside its 1 MiB region. The ROM checks this at boot and fails with `ROM_TOO_BIG` if it ever grows past it.
