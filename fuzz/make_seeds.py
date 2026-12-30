#!/usr/bin/env python3
"""Write the seed corpus for fuzz_parse: valid headers and near-misses, in both modes.

  make_seeds.py OUT_DIR

Byte 0 = 0 uses the ROM's real policy (key_id 0x66ed8da1); byte 0 = 1 prefixes a
fuzzed policy (here: the same values, so the seed still parses); byte 0 = 2 derives a
boundary policy from the header with zero deltas (see input.h).
"""
import os
import struct
import sys

KEY_ID = 0x66ED8DA1
POLICY = struct.pack("<QQQI", 0x80200000, 0x87E00000, 32 << 20, KEY_ID)


def header(size=0x159, ver=1, load=0x80200000, entry=0, key=KEY_ID, **kw):
    h = struct.pack("<4sHHIIQII32s64s", kw.get("magic", b"RGFW"), kw.get("hv", 1),
                    kw.get("hs", 128), size, ver, load, entry, key, bytes(32), bytes(64))
    return h


def main() -> int:
    out = sys.argv[1]
    os.makedirs(out, exist_ok=True)
    seeds = {
        "valid": header(),
        "max_payload": header(size=1 << 20),
        "load_at_top": header(size=0x1000, load=0x87E00000 - 0x1000),
        "entry_last": header(size=0x100, entry=0xFC),
        "size_wrap": header(size=0xFFFFFFFF),
        "load_wrap": header(load=0xFFFFFFFFFFFFF000),
        "short": header()[:100],
        "bad_magic": header(magic=b"RGFX"),
    }
    for name, h in seeds.items():
        for mode, prefix in ((0, b"\x00"), (1, b"\x01" + POLICY), (2, b"\x02\x00\x00\x00")):
            with open(os.path.join(out, f"{name}_{mode}"), "wb") as f:
                f.write(prefix + h)
    return 0


if __name__ == "__main__":
    sys.exit(main())
