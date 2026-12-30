#!/usr/bin/env python3
"""Sign a RootGuard image in place of its zero signature, and print its measurement.

Ed25519 over header[0..64) || payload (SPEC.md section 4); the signature goes in
header[64..128). The header's key_id is set to the signing key's id first.
Also prints the measured-boot value the ROM must report:

  measurement = BLAKE2b-256( 0^32 || BLAKE2b-256(header[0..128) || payload) )

  sign_image.py --key keys/dev.key build/image.bin -o build/image.signed.bin
  sign_image.py --measure build/image.signed.bin        # just print the measurement
"""
import argparse
import hashlib
import struct
import sys

from cryptography.hazmat.primitives import serialization
from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey

from gen_keys import key_id

HDR = 128
SIGNED_HDR = 64
OFF_KEY_ID = 28


def measurement(image: bytes) -> bytes:
    inner = hashlib.blake2b(image, digest_size=32).digest()
    return hashlib.blake2b(bytes(32) + inner, digest_size=32).digest()


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("image")
    ap.add_argument("--key", help="raw 32-byte Ed25519 seed (from gen_keys.py)")
    ap.add_argument("-o", "--out")
    ap.add_argument("--measure", action="store_true", help="only print the measurement")
    ap.add_argument("--keep-key-id", action="store_true",
                    help="keep the header's key_id instead of setting it to the signer's "
                         "(test images that lie about which key signed them)")
    a = ap.parse_args()

    img = bytearray(open(a.image, "rb").read())
    if len(img) < HDR:
        sys.exit(f"{a.image}: shorter than a header")
    if not a.measure:
        if not (a.key and a.out):
            ap.error("--key and -o are required to sign")
        sk = Ed25519PrivateKey.from_private_bytes(open(a.key, "rb").read())
        pub = sk.public_key().public_bytes(serialization.Encoding.Raw,
                                           serialization.PublicFormat.Raw)
        if not a.keep_key_id:
            struct.pack_into("<I", img, OFF_KEY_ID, key_id(pub))
        # sign exactly what the ROM verifies: the first 64 header bytes, then the payload
        img[SIGNED_HDR:HDR] = sk.sign(bytes(img[:SIGNED_HDR]) + bytes(img[HDR:]))
        open(a.out, "wb").write(img)
    print(measurement(bytes(img)).hex())
    return 0


if __name__ == "__main__":
    sys.exit(main())
