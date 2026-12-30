#!/usr/bin/env python3
"""Record real QEMU boots and render them as docs/demo.gif (make demo-gif).

Each scenario boots the actual ROM in QEMU and records the UART output with the time
each chunk arrived. The GIF replays those recordings, with two edits, both stated in the
GIF's caption bar: pauses longer than MAX_GAP are shortened, and each scenario's final
screen is held so it can be read. Nothing is typed or drawn that QEMU didn't print,
apart from the caption bar and colour (red for RG FAIL / PANIC, green for RG OK).
An asciinema v2 recording of the same output is written next to the GIF's build files
(build/demo/demo.cast).

Scenarios: a valid signed image boots rgOS; the same image with one payload bit flipped;
a rollback (v3 boots and raises the fuse counter, then v2 is refused on that board).
"""
import json
import os
import re
import selectors
import subprocess
import sys
import time
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tests"))
from conftest import BUILD, QEMU, Lab  # noqa: E402

COLS, ROWS = 104, 36
FONT = "/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf"
FONT_PX = 14
MAX_GAP = 0.6          # seconds: longer pauses are shortened to this
MIN_FRAME = 0.05       # coalesce output arriving within 50 ms into one frame
HOLD = 2.5             # seconds to hold each scenario's last screen

BG, FG, DIM = (24, 26, 33), (220, 223, 228), (130, 136, 150)
RED, GREEN, CAP_BG, CAP_FG = (255, 110, 100), (120, 220, 130), (52, 58, 74), (255, 255, 255)


def record(flash, device, seconds, until=None):
    """Boot and return [(t, text)] chunks, t in seconds since QEMU started."""
    p = subprocess.Popen(
        [QEMU, "-machine", "virt", "-nographic", "-bios", "none",
         "-drive", f"if=pflash,unit=0,format=raw,file={device.path}",
         "-drive", f"if=pflash,unit=1,format=raw,file={flash}"],
        stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, stdin=subprocess.DEVNULL)
    sel = selectors.DefaultSelector()
    sel.register(p.stdout, selectors.EVENT_READ)
    t0 = time.monotonic()
    chunks, seen, stop_at = [], "", t0 + seconds
    while True:
        now = time.monotonic()
        if now >= stop_at:
            break
        if sel.select(timeout=stop_at - now):
            data = os.read(p.stdout.fileno(), 4096)
            if not data:
                break
            text = data.decode(errors="replace").replace("\r", "")
            chunks.append((time.monotonic() - t0, text))
            seen += text
            if until and re.search(until, seen):
                stop_at = min(stop_at, time.monotonic() + 0.3)
    p.terminate()
    p.wait()
    return chunks


def scenarios():
    lab = Lab(BUILD / "demo")
    (BUILD / "demo").mkdir(parents=True, exist_ok=True)
    out = []
    dev = lab.device("valid")
    out.append(("1/3  Valid signed image: ROM verifies and measures it, boots rgOS",
                record(BUILD / "image.flash", dev, 4.6)))
    tampered = lab.image("tampered", patch=lambda d: d.__setitem__(128 + 40, d[128 + 40] ^ 1))
    out.append(("2/3  Same image, one payload bit flipped after signing",
                record(tampered, lab.device("tampered"), 4, until=r"RG FAIL E_\w+\n")))
    v3, v2 = lab.image("v3", fw_version=3), lab.image("v2", fw_version=2)
    board = lab.device("board")
    a = record(v3, board, 4, until=r"rgOS: start")
    b = record(v2, board, 4, until=r"RG FAIL E_\w+\n")
    gap = (a[-1][0] if a else 0) + 0.8
    marker = [(gap - 0.01, "\n------ same board, reboot with an older (v2) signed image ------\n")]
    out.append(("3/3  Rollback: v3 boots and raises the fuse counter; then v2 on that board",
                a + marker + [(t + gap, s) for t, s in b]))
    return out


def colour(line):
    if "RG FAIL" in line or "PANIC" in line:
        return RED
    if line.startswith("RG OK") or line.startswith("rgOS: start"):
        return GREEN
    if line.startswith("------"):
        return DIM
    return FG


class Screen:
    def __init__(self):
        self.lines = [""]

    def feed(self, text):
        for ch in text:
            if ch == "\n":
                self.lines.append("")
            elif ch.isprintable():
                if len(self.lines[-1]) < COLS:
                    self.lines[-1] += ch
        self.lines = self.lines[-ROWS:]


def main():
    font = ImageFont.truetype(FONT, FONT_PX)
    cw = round(font.getlength("M"))
    lh = FONT_PX + 4
    pad, cap_h = 10, 2 * lh + 12
    W, H = COLS * cw + 2 * pad, cap_h + ROWS * lh + 2 * pad
    note = "Replay of real QEMU UART output, recorded by tools/record_demo.py; pauses over 0.6 s shortened"

    # One fixed palette for every frame (per-frame adaptive palettes lose the colours):
    # quantize a reference image that has every colour, anti-aliased, on the background.
    ref = Image.new("RGB", (W, 6 * lh), BG)
    rd = ImageDraw.Draw(ref)
    rd.rectangle([0, 0, W, lh], fill=CAP_BG)
    rd.text((pad, 0), "Mg0x RG OK", font=font, fill=CAP_FG)
    for k, c in enumerate((FG, DIM, RED, GREEN, (170, 176, 190))):
        rd.text((pad, (k + 1) * lh), "Mg0x RG FAIL E_SIG rgOS", font=font, fill=c)
    palette = ref.quantize(colors=64, method=Image.Quantize.MEDIANCUT)

    frames, durations, cast = [], [], []
    clock = 0.0
    for caption, chunks in scenarios():
        scr = Screen()
        last_t, pending = 0.0, ""
        groups = []                                   # (time, text) with small chunks merged
        for t, s in chunks:
            if groups and t - groups[-1][0] < MIN_FRAME:
                groups[-1] = (groups[-1][0], groups[-1][1] + s)
            else:
                groups.append((t, s))
        for i, (t, s) in enumerate(groups):
            scr.feed(s)
            nxt = groups[i + 1][0] if i + 1 < len(groups) else None
            dur = HOLD if nxt is None else min(max(nxt - t, MIN_FRAME), MAX_GAP)
            img = Image.new("RGB", (W, H), BG)
            d = ImageDraw.Draw(img)
            d.rectangle([0, 0, W, cap_h], fill=CAP_BG)
            d.text((pad, 6), caption, font=font, fill=CAP_FG)
            d.text((pad, 6 + lh), note, font=font, fill=(170, 176, 190))
            for r, line in enumerate(scr.lines):
                d.text((pad, cap_h + pad + r * lh), line, font=font, fill=colour(line))
            frames.append(img.quantize(palette=palette, dither=Image.Dither.NONE))
            durations.append(int(dur * 1000))
            cast.append([round(clock, 3), "o", s.replace("\n", "\r\n")])
            clock += dur
        cast.append([round(clock, 3), "o", "\x1b[2J\x1b[H"])

    out = ROOT / "docs" / "demo.gif"
    frames[0].save(out, save_all=True, append_images=frames[1:], duration=durations,
                   loop=0, optimize=True, disposal=1)
    with open(BUILD / "demo" / "demo.cast", "w") as f:
        f.write(json.dumps({"version": 2, "width": COLS, "height": ROWS,
                            "title": "RootGuard boots (replay; long pauses shortened)"}) + "\n")
        for ev in cast:
            f.write(json.dumps(ev) + "\n")
    print(f"{out}: {len(frames)} frames, {sum(durations) / 1000:.1f} s, "
          f"{out.stat().st_size // 1024} KiB")


if __name__ == "__main__":
    main()
