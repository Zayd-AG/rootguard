#!/usr/bin/env python3
"""Pad a file to a 32 MiB QEMU pflash image (QEMU requires the exact device size).

Unused space is 0xFF, like erased NOR flash.

  mkflash.py build/image.bin build/image.flash     # image at offset 0
  mkflash.py --blank build/fuses.flash              # all 0xFF
"""
import argparse
import sys

FLASH_SIZE = 32 * 1024 * 1024


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("input", nargs="?")
    ap.add_argument("output")
    ap.add_argument("--blank", action="store_true", help="no input: all 0xFF")
    a = ap.parse_args()
    if a.blank == (a.input is not None):
        ap.error("give either an input file or --blank")

    data = b"" if a.blank else open(a.input, "rb").read()
    if len(data) > FLASH_SIZE:
        print(f"{a.input}: {len(data)} B does not fit in {FLASH_SIZE} B", file=sys.stderr)
        return 1
    with open(a.output, "wb") as f:
        f.write(data)
        f.write(b"\xff" * (FLASH_SIZE - len(data)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
