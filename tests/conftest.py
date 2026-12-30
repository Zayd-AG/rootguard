"""Shared fixtures for the RootGuard QEMU tests (run with `make test`).

Each boot runs the real ROM in QEMU `virt` against a 32 MiB firmware flash built by the
host tools, reads the UART until an expected line (or a timeout), then stops QEMU.
A boot gets its own copy of the ROM flash, so its fuse counter starts at zero, unless
the test passes a `Device` to keep the fuses across boots.
"""
import os
import re
import selectors
import shutil
import subprocess
import sys
import time
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parent.parent
BUILD = ROOT / "build"
TOOLS = ROOT / "tools"
QEMU = os.environ.get("QEMU", "qemu-system-riscv64")
sys.path.insert(0, str(TOOLS))

from gen_keys import key_id  # noqa: E402

FAIL_RE = re.compile(r"RG FAIL (E_\w+)")


def run(*args):
    subprocess.run([sys.executable, *map(str, args)], check=True, cwd=ROOT,
                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)


class Boot:
    def __init__(self, out: str):
        self.out = out.replace("\r", "")

    @property
    def fail(self):
        m = FAIL_RE.search(self.out)
        return m.group(1) if m else None

    @property
    def booted_os(self):
        return "rgOS: start" in self.out

    def __contains__(self, s):
        return s in self.out

    def find(self, pattern):
        m = re.search(pattern, self.out, re.M)
        return m


class Device:
    """A board: a ROM flash file whose fuse sector persists across boots."""

    def __init__(self, path: Path):
        self.path = path
        shutil.copy(BUILD / "rom.flash", path)

    def fuse_bytes(self, n=16):
        with open(self.path, "rb") as f:
            f.seek(0x1FC0000)
            return f.read(n)


class Lab:
    def __init__(self, tmp: Path):
        self.tmp = tmp
        self.n = 0

    def device(self, name="dev") -> Device:
        return Device(self.tmp / f"{name}.rom.flash")

    def image(self, name, key="dev", payload="os.bin", sign_args=(), patch=None, **fields) -> Path:
        """Build, sign (unless key is None) and flash an image; return the flash file.
        fields become mkimage.py options (fw_version=3 -> --fw-version 3).
        patch(bytearray) may edit the signed image before it is flashed."""
        u, b, fl = (self.tmp / f"{name}.{ext}" for ext in ("u.bin", "bin", "flash"))
        args = ["--payload", BUILD / payload, "-o", u]
        for k, v in fields.items():
            args += ["--" + k.replace("_", "-"), str(v)]
        run(TOOLS / "mkimage.py", *args)
        if key is None:
            shutil.copy(u, b)
        else:
            run(TOOLS / "sign_image.py", "--key", ROOT / "keys" / f"{key}.key", *sign_args, u, "-o", b)
        if patch:
            data = bytearray(b.read_bytes())
            patch(data)
            b.write_bytes(data)
        run(TOOLS / "mkflash.py", b, fl)
        return fl

    def blank_flash(self) -> Path:
        fl = self.tmp / "blank.flash"
        run(TOOLS / "mkflash.py", "--blank", fl)
        return fl

    def boot(self, flash: Path, device: Device = None, until=r"RG FAIL E_\w+\r?\n|rgOS: start",
             timeout=4.0, linger=0.05) -> Boot:
        """Boot until `until` matches the output (then `linger` more seconds) or timeout."""
        dev = device or self.device(f"boot{self.n}")
        self.n += 1
        p = subprocess.Popen(
            [QEMU, "-machine", "virt", "-nographic", "-bios", "none",
             "-drive", f"if=pflash,unit=0,format=raw,file={dev.path}",
             "-drive", f"if=pflash,unit=1,format=raw,file={flash}"],
            stdout=subprocess.PIPE, stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL)
        sel = selectors.DefaultSelector()
        sel.register(p.stdout, selectors.EVENT_READ)
        buf, deadline, matched = b"", time.monotonic() + timeout, None
        pat = re.compile(until.encode())
        try:
            while True:
                now = time.monotonic()
                end = deadline if matched is None else min(deadline, matched + linger)
                if now >= end:
                    break
                if sel.select(timeout=end - now):
                    chunk = os.read(p.stdout.fileno(), 4096)
                    if not chunk:
                        break
                    buf += chunk
                    if matched is None and pat.search(buf):
                        matched = time.monotonic()
        finally:
            # SIGTERM, not SIGKILL: QEMU then exits cleanly and the fuse writes in the
            # device's flash file are kept for the next boot.
            p.terminate()
            try:
                p.wait(timeout=5)
            except subprocess.TimeoutExpired:
                p.kill()
                p.wait()
            sel.close()
        return Boot(buf.decode(errors="replace"))


@pytest.fixture
def lab(tmp_path):
    return Lab(tmp_path)


@pytest.fixture(scope="session")
def dev_key_id():
    return key_id((ROOT / "keys" / "dev.pub").read_bytes())


@pytest.fixture(scope="session")
def host_measurement():
    return (BUILD / "image.measurement").read_text().strip()
