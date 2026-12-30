#!/usr/bin/env python3
"""Build a RootGuard firmware image: 128-byte v1 header + payload (SPEC.md section 4).

R1 writes an all-zero signature; tools/sign_image.py fills it in from R2 on.
Every header field can be overridden, so the same tool builds malformed images for
tests (e.g. --payload-size 0xFFFFFFFF, --load 0xFFFFFFFFFFFFF000, --reserved-byte 5).

  mkimage.py --payload build/stage2.bin --load 0x80200000 -o build/image.bin
"""
import argparse
import struct
import sys

HDR_SIZE = 128
FMT = "<4sHHIIQII32s64s"  # magic, hdr_version, hdr_size, payload_size, fw_version,
                          # load_addr, entry_offset, key_id, reserved, signature
assert struct.calcsize(FMT) == HDR_SIZE


def build_header(*, magic=b"RGFW", hdr_version=1, hdr_size=HDR_SIZE, payload_size,
                 fw_version, load_addr, entry_offset, key_id, reserved=bytes(32),
                 signature=bytes(64)) -> bytes:
    return struct.pack(FMT, magic, hdr_version, hdr_size, payload_size, fw_version,
                       load_addr, entry_offset, key_id, reserved, signature)


def main() -> int:
    num = lambda s: int(s, 0)
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--payload", required=True, help="raw payload binary")
    ap.add_argument("--load", type=num, default=0x80200000, help="load address")
    ap.add_argument("--entry", type=num, default=0, help="entry offset into the payload")
    ap.add_argument("--fw-version", type=num, default=1)
    ap.add_argument("--key-id", type=num, default=1)
    ap.add_argument("-o", "--out", required=True)
    bad = ap.add_argument_group("overrides for malformed test images")
    bad.add_argument("--magic", default="RGFW")
    bad.add_argument("--hdr-version", type=num, default=1)
    bad.add_argument("--hdr-size", type=num, default=HDR_SIZE)
    bad.add_argument("--payload-size", type=num,
                     help="value written to the header (default: real payload length)")
    bad.add_argument("--reserved-byte", type=num,
                     help="set this reserved byte (0..31) to 0x01")
    bad.add_argument("--truncate", type=num,
                     help="cut the output to this many bytes")
    a = ap.parse_args()

    payload = open(a.payload, "rb").read()
    reserved = bytearray(32)
    if a.reserved_byte is not None:
        reserved[a.reserved_byte] = 1
    hdr = build_header(
        magic=a.magic.encode()[:4].ljust(4, b"\0"), hdr_version=a.hdr_version,
        hdr_size=a.hdr_size,
        payload_size=len(payload) if a.payload_size is None else a.payload_size,
        fw_version=a.fw_version, load_addr=a.load, entry_offset=a.entry,
        key_id=a.key_id, reserved=bytes(reserved))
    out = hdr + payload
    if a.truncate is not None:
        out = out[:a.truncate]
    open(a.out, "wb").write(out)
    print(f"{a.out}: header {HDR_SIZE} B + payload {len(payload)} B, "
          f"load {a.load:#x}, entry +{a.entry:#x}", file=sys.stderr)
    return 0


if __name__ == "__main__":
    sys.exit(main())
