"""RootGuard boot tests: SPEC.md section 6.3, plus anti-rollback, fuses and rgOS.

Every malicious image is signed with the right key unless the test is about signatures,
so only the check under test can stop it. A rejected boot must never reach rgOS.
"""
import re

import pytest

from conftest import BUILD


# ---- valid boot and measured boot -------------------------------------------------

def test_valid_boot_reaches_rgos(lab, host_measurement):
    b = lab.boot(BUILD / "image.flash", until=r"heartbeat: beat 1", timeout=6)
    assert "RG OK" in b and b.fail is None
    assert b.booted_os
    assert "heartbeat: beat 1" in b


def test_measurement_matches_host(lab, host_measurement):
    """The ROM's measurement and the one rgOS attests both equal the host tool's."""
    b = lab.boot(BUILD / "image.flash", until=r"attest: boot measurement", linger=0.2)
    assert f"RG measurement {host_measurement}" in b
    assert f"attest: boot measurement {host_measurement}" in b


def test_measurement_depends_on_image(lab, host_measurement):
    """A different (validly signed) image gives a different measurement."""
    b = lab.boot(lab.image("v7", fw_version=7), until=r"attest: boot measurement", linger=0.2)
    m = b.find(r"RG measurement ([0-9a-f]{64})")
    assert m and m.group(1) != host_measurement
    assert f"attest: boot measurement {m.group(1)}" in b


# ---- header parser (signed with the right key) ------------------------------------

PARSER_CASES = [
    # name,              mkimage fields,                          expected failure
    ("bad_magic",        dict(magic="XXXX"),                      "E_MAGIC"),
    ("bad_version",      dict(hdr_version=2),                     "E_VERSION"),
    ("bad_hdr_size",     dict(hdr_size=64),                       "E_SIZE"),
    ("size_zero",        dict(payload_size=0),                    "E_SIZE"),
    ("size_overflow",    dict(payload_size=0xFFFFFFFF),           "E_SIZE"),
    ("size_over_1mib",   dict(payload_size=0x100001),             "E_SIZE"),
    ("load_into_rom",    dict(load=0x80000000),                   "E_LOADADDR"),
    ("load_below_ram",   dict(load=0x1000),                       "E_LOADADDR"),
    ("addr_wrap",        dict(load=0xFFFFFFFFFFFFF000),           "E_LOADADDR"),
    ("load_past_top",    dict(load=0x87DFFFF0),                   "E_LOADADDR"),
    ("entry_past_end",   dict(entry=0x100000),                    "E_ENTRY"),
    ("entry_misaligned", dict(entry=2),                           "E_ENTRY"),
    ("reserved_nonzero", dict(reserved_byte=31),                  "E_RESERVED"),
    ("reserved_first",   dict(reserved_byte=0),                   "E_RESERVED"),
]


@pytest.mark.parametrize("name,fields,want", PARSER_CASES, ids=[c[0] for c in PARSER_CASES])
def test_parser_rejects(lab, name, fields, want):
    b = lab.boot(lab.image(name, **fields))
    assert b.fail == want, b.out[-400:]
    assert not b.booted_os


def test_blank_flash(lab):
    b = lab.boot(lab.blank_flash())
    assert b.fail == "E_MAGIC" and not b.booted_os


def test_truncated_image(lab):
    """The header claims 64 KiB more payload than was written. QEMU's firmware flash is a
    fixed 32 MiB, so the claimed bytes exist (erased, 0xFF) and the size check can't fire:
    the signature check is what stops it. (The parser's storage-length check is covered by
    the fuzzer and the proof.)"""
    size = (BUILD / "os.bin").stat().st_size
    b = lab.boot(lab.image("truncated", payload_size=size + 0x10000))
    assert b.fail == "E_SIG" and not b.booted_os


# ---- signatures --------------------------------------------------------------------

def test_unsigned(lab, dev_key_id):
    b = lab.boot(lab.image("unsigned", key=None, key_id=hex(dev_key_id)))
    assert b.fail == "E_SIG" and not b.booted_os


def flip(offset, bit=0x04):
    def patch(data):
        data[offset] ^= bit
    return patch


@pytest.mark.parametrize("offset,what", [(128 + 40, "payload"), (128 + 1000, "payload_late"),
                                        (12, "fw_version"), (16, "load_addr")])
def test_bad_signature_after_one_bit_flip(lab, offset, what):
    """Every case still parses (load_addr's bit 2 keeps it in the window), so only the
    signature check can stop it."""
    b = lab.boot(lab.image(f"flip_{what}", patch=flip(offset)))
    assert b.fail == "E_SIG" and not b.booted_os


def test_signature_bytes_flipped(lab):
    b = lab.boot(lab.image("flip_sig", patch=flip(64 + 5, 0x80)))
    assert b.fail == "E_SIG" and not b.booted_os


def test_wrong_key(lab):
    """Signed with another key, honest key_id: refused before the signature check."""
    b = lab.boot(lab.image("wrong_key", key="other"))
    assert b.fail == "E_KEY" and not b.booted_os


def test_wrong_key_claiming_rom_key_id(lab, dev_key_id):
    b = lab.boot(lab.image("wrong_key_lies", key="other", sign_args=["--keep-key-id"],
                           key_id=hex(dev_key_id)))
    assert b.fail == "E_SIG" and not b.booted_os


# ---- anti-rollback -----------------------------------------------------------------

def fuses(b):
    m = b.find(r"fuses   = 0x([0-9a-f]{16})")
    return int(m.group(1), 16) if m else None


def test_rollback_sequence(lab, dev_key_id):
    """One board, several boots: the counter lives in its flash."""
    img = {v: lab.image(f"v{v}", fw_version=v) for v in (2, 3, 5)}
    dev = lab.device("board")

    b = lab.boot(img[3], dev)
    assert b.booted_os and "fuses-> = 0x0000000000000003" in b
    b = lab.boot(img[2], dev)                       # older image after a v3 boot
    assert b.fail == "E_ROLLBACK" and not b.booted_os
    b = lab.boot(img[3], dev)                       # same version: boots, no change
    assert b.booted_os and "fuses->" not in b
    b = lab.boot(img[5], dev)
    assert b.booted_os and "fuses-> = 0x0000000000000005" in b
    b = lab.boot(img[3], dev)                       # v3 is now too old too
    assert b.fail == "E_ROLLBACK" and fuses(b) == 5

    # a rejected image never touches the counter
    b = lab.boot(lab.image("v9_unsigned", key=None, fw_version=9, key_id=hex(dev_key_id)), dev)
    assert b.fail == "E_SIG" and "fuses" not in b
    b = lab.boot(img[5], dev)
    assert b.booted_os and fuses(b) == 5 and "fuses->" not in b

    # a version past the fuse sector's capacity (2^21 bits) is refused, counter untouched
    b = lab.boot(lab.image("vmax", fw_version=0x200001), dev)
    assert b.fail == "E_FUSE"
    b = lab.boot(img[5], dev)
    assert fuses(b) == 5


def test_new_board_fuses_are_erased(lab):
    """A new board (a copy of build/rom.flash) has an erased fuse sector: counter 0."""
    dev = lab.device("fresh")
    assert dev.fuse_bytes(4096) == b"\xff" * 4096
    b = lab.boot(lab.image("v1", fw_version=1), dev)
    assert fuses(b) == 0 and "fuses-> = 0x0000000000000001" in b


def test_fuse_bits_span_words(lab):
    """Version 100 blows bits 0..99 (thermometer code): three full words and 4 bits."""
    dev = lab.device("big")
    img = lab.image("v100", fw_version=100)
    b = lab.boot(img, dev)
    assert fuses(b) == 0 and "fuses-> = 0x0000000000000064" in b
    b = lab.boot(img, dev)
    assert fuses(b) == 100 and "fuses->" not in b
    assert dev.fuse_bytes().hex() == "000000000000000000000000f0ffffff"


# ---- rgOS --------------------------------------------------------------------------

def test_rgos_stack_canary(lab):
    """A task recursing into its guard words halts the system, naming the task."""
    b = lab.boot(lab.image("overflow", payload="os_overflow.bin"),
                 until=r"rgOS PANIC", timeout=6, linger=0.1)
    assert "overflow: recursing past the end of my stack" in b
    assert "rgOS PANIC stack canary: overflow" in b
    assert "beat 3" not in b


@pytest.mark.parametrize("payload,max_wait,min_wait,peak", [
    ("os_inversion.bin", 9, 0, 6),         # priority inheritance: about pi_low's 5 ticks
    ("os_inversion_nopi.bin", 200, 100, 1),  # without: pi_mid's 100 ticks as well
], ids=["with_inheritance", "without_inheritance"])
def test_priority_inversion(lab, payload, max_wait, min_wait, peak):
    b = lab.boot(lab.image(payload.split(".")[0], payload=payload),
                 until=r"pi_low: held", timeout=6, linger=0.2)
    waited = b.find(r"pi_high: waited (\d+) ticks")
    assert waited, b.out[-400:]
    assert min_wait <= int(waited.group(1)) <= max_wait
    assert re.search(rf"ran at priority up to {peak}, now back at 1", b.out)
    assert "PANIC" not in b
