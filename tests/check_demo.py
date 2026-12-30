#!/usr/bin/env python3
"""Check a captured rgOS demo run (make demo-test).

usage: check_demo.py LOG SECONDS MEASUREMENT

Checks, on the UART log of a boot that ran for SECONDS:
  - the ROM accepted the image and rgOS started; no panic, no fault
  - attest printed the measurement the host computed when signing
  - heartbeat kept a 1 s grid (beats numbered 1, 2, 3, ... at 1.00 s, 2.01 s, ...)
    while spinner, same priority and never yielding, kept counting: preemption works
  - every value the producer sent was received once, in order, and only after it was
    sent (the interleaving the priorities imply), with no consumer timeouts
  - the monitor's periodic report (every 10 s) shows the queue's full-queue path was
    taken and every canary intact
"""
import re
import sys

log_path, secs, want_m = sys.argv[1], int(sys.argv[2]), sys.argv[3]
text = open(log_path, encoding="utf-8", errors="replace").read().replace("\r", "")
lines = text.splitlines()
fails = []
checks = 0


def check(ok, what):
    global checks
    checks += 1
    print(("PASS  " if ok else "FAIL  ") + what)
    if not ok:
        fails.append(what)


LINE = re.compile(r"^\[\s*(\d+)\.(\d\d)\] (\w+): (.*)$")
events = []
for ln in lines:
    m = LINE.match(ln)
    if m:
        t = int(m.group(1)) * 100 + int(m.group(2))
        events.append((t, m.group(3), m.group(4)))

check("RG OK" in text and "rgOS: start" in text, "ROM accepted the image and rgOS started")
check("PANIC" not in text and "rgOS fault" not in text, "no panic or fault")
check(f"attest: boot measurement {want_m}" in text, "attest printed the host-computed measurement")

beats = [(t, int(re.match(r"beat (\d+), spinner at (\d+)", msg).group(1)),
          int(re.match(r"beat (\d+), spinner at (\d+)", msg).group(2)))
         for t, who, msg in events if who == "heartbeat"]
check(len(beats) >= secs - 2, f"heartbeat: {len(beats)} beats in {secs} s")
check([b[1] for b in beats] == list(range(1, len(beats) + 1)), "heartbeat numbered 1, 2, 3, ...")
# The grid starts when heartbeat first runs (a few ticks after boot). Lateness is how
# far a beat's print is behind its grid point. It is late whenever higher-priority tasks
# print on the same tick: QEMU's UART output here runs at roughly 4,000 chars/s, so two
# producer/consumer lines cost ~2 ticks and a burst ~10. How often a beat shares a tick
# with them depends on the tasks' start phases, so the check bounds lateness and drift
# rather than counting on-time beats.
if beats:
    origin = min(t - 100 * n for t, n, _ in beats)
    late = [t - 100 * n - origin for t, n, _ in beats]
    srt = lambda xs: sorted(xs)[len(xs) // 2]
    head, tail = late[:10], late[-10:]
    check(max(late) <= 15 and srt(tail) <= srt(head) + 1,
          f"heartbeat on a fixed 1 s grid: lateness max {max(late)} ticks, "
          f"median {srt(late)}; first-10 median {srt(head)}, last-10 median {srt(tail)} (no drift)")
spins = [s for _, _, s in beats]
check(len(spins) >= 2 and all(b > a for a, b in zip(spins, spins[1:])),
      "spinner kept running between beats (preemption at equal priority)")

sent = [int(msg.split()[1]) for _, who, msg in events if who == "producer" and msg.startswith("sent ")]
got = [int(msg.split()[1]) for _, who, msg in events if who == "consumer" and msg.startswith("got ")]
check(len(sent) >= secs * 2 - 4, f"producer sent {len(sent)} values")
check(sent == list(range(1, len(sent) + 1)), "producer values 1, 2, 3, ... with no gaps")
check(got == sent[:len(got)] and len(sent) - len(got) <= 4,
      f"consumer got all {len(got)} in order (at most a queue's worth in flight at the end)")
check(not any(who == "consumer" and ("OUT OF ORDER" in msg or msg == "timeout")
              for _, who, msg in events), "no consumer timeouts or out-of-order values")
order_ok = True
seen_sent = set()
for _, who, msg in events:
    if who == "producer" and msg.startswith("sent "):
        seen_sent.add(int(msg.split()[1]))
    if who == "consumer" and msg.startswith("got ") and int(msg.split()[1]) not in seen_sent:
        order_ok = False
check(order_ok, "each 'got n' is printed after 'sent n' (producer outranks consumer)")

mon = [msg for _, who, msg in events if who == "monitor"]
if secs >= 10:
    check(len(mon) >= secs // 10 - 1, f"monitor reported {len(mon)} times (every 10 s)")
if mon:
    last = mon[-1]
    m = re.search(r"queue blocked sends (\d+) recvs (\d+)", last)
    check(m is not None and int(m.group(1)) > 0, "producer blocked on a full queue (burst path)")
    check(m is not None and int(m.group(2)) > 0, "consumer blocked on an empty queue")
    used = dict((k, int(v)) for k, v in re.findall(r" (\w+)=(\d+)", last))
    check("canaries ok" in last and len(used) == 7 and max(used.values()) < 4096 - 64,
          "stack use reported for 7 tasks, all clear of the guard: " +
          " ".join(f"{k}={v}" for k, v in used.items()))
elif secs >= 10:
    check(False, "monitor report present")

print(f"---- {checks - len(fails)} passed, {len(fails)} failed")
sys.exit(1 if fails else 0)
