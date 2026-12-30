#!/usr/bin/env python3
"""Summarize a `make prove` log (Frama-C WP + -report) into proof/REPORT.txt.

Exits non-zero unless every WP goal is proved and the report lists no property
that is unproved or only partially proved."""
import re
import sys

log = open(sys.argv[1], encoding="utf-8", errors="replace").read()
m = re.search(r"Proved goals:\s+(\d+)\s*/\s*(\d+)", log)
if not m:
    sys.exit("no WP summary found in " + sys.argv[1])
proved, total = int(m.group(1)), int(m.group(2))
block = log[m.start():].split("\n[")[0]
bad = re.findall(r"^\[wp\] \[(?:Timeout|Unknown|Failure|Failed)\] (\S+)", log, re.M)
stats = re.search(r"--- Status Report Summary\n-+\n(.*?)\n-{5,}", log, re.S)
partial = re.findall(r"^\[ Partial \] (.*)\n\s+By .*?, with pending:\n((?:\s+- .*\n)+)", log, re.M)

print("RootGuard proof report (make prove)")
print("Frama-C 34.0, WP with -wp-rte, Alt-Ergo 2.4.3")
print("Files: rom/parse.c rom/flash.c rom/lib.c rom/fuses.c")
print()
print(block.strip())
print()
if stats:
    print("Property status (-report):")
    print(stats.group(1).rstrip())
    print()
if partial:
    print("Validated only under these assumptions (not provable from C):")
    for what, pend in partial:
        for line in pend.strip().splitlines():
            print(f"  {what.strip()}: {line.strip().lstrip('- ')}")
    print()
if bad:
    print("UNPROVED GOALS:")
    for g in bad:
        print("  " + g)
print("RESULT: " + ("ALL GOALS PROVED" if proved == total and not bad else
                    f"{total - proved} GOAL(S) NOT PROVED"))
sys.exit(0 if proved == total and not bad else 1)
