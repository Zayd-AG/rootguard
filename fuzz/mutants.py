#!/usr/bin/env python3
"""Check that the fuzz harness can find bugs: build deliberately broken copies of
rom/parse.c, fuzz each one, and fail if any survives.

  mutants.py [SECONDS_PER_MUTANT]     (run from the repo root; `make fuzz-mutants`)

The broken copies live only in build/fuzz/mutants/ and are never committed. A clean
fuzz run on the real parser means something only if every mutant here is caught.
"""
import os
import re
import subprocess
import sys
import time

MUTANTS = {
    # [load, load + size) check rewritten with the overflowing addition
    "range_overflow": ("return base >= lo && base - lo <= (hi - lo) - len;",
                       "return base >= lo && base + len <= hi;"),
    # storage check forgets the 128-byte header in front of the payload
    "storage_no_header": ("range_within(0, (uint64_t)RG_HDR_SIZE + r.payload_size, 0,",
                          "range_within(0, (uint64_t)r.payload_size, 0,"),
    # entry may equal the payload size (one past the end)
    "entry_off_by_one": ("r.entry_offset >= r.payload_size", "r.entry_offset > r.payload_size"),
    # accepts headers shorter than 128 bytes
    "short_header": ("if (hdr_len < RG_HDR_SIZE) return RG_E_SIZE;",
                     "if (hdr_len < 64) return RG_E_SIZE;"),
    # skips the first reserved byte
    "reserved_skip": ("for (unsigned i = 0; i < RG_RESERVED_LEN; ++i)\n    if (hdr",
                      "for (unsigned i = 1; i < RG_RESERVED_LEN; ++i)\n    if (hdr"),
    # an inverted RAM window (hi < lo) is no longer rejected
    "inverted_window": ("  if (hi < lo) return 0;\n", ""),
}

CLANG = ["clang", "--gcc-install-dir=/usr/lib/gcc/x86_64-linux-gnu/15", "-g", "-O1",
         "-fsanitize=fuzzer,address,undefined", "-fno-sanitize-recover=all", "-Irom"]


def main() -> int:
    secs = int(sys.argv[1]) if len(sys.argv) > 1 else 60
    src = open("rom/parse.c").read()
    out = "build/fuzz/mutants"
    os.makedirs(out, exist_ok=True)
    survivors = 0
    for name, (a, b) in MUTANTS.items():
        if src.count(a) != 1:
            sys.exit(f"{name}: pattern not found once in rom/parse.c; update mutants.py")
        c, binary, corpus = f"{out}/{name}.c", f"{out}/{name}", f"{out}/corpus_{name}"
        open(c, "w").write(src.replace(a, b))
        subprocess.run(CLANG + ["fuzz/fuzz_parse.c", c, "-o", binary], check=True)
        os.makedirs(corpus, exist_ok=True)
        t0 = time.time()
        r = subprocess.run([binary, "-dict=fuzz/parse.dict", "-use_value_profile=1",
                            f"-max_total_time={secs}",
                            f"-artifact_prefix={out}/{name}-", corpus, "build/fuzz/seeds"],
                           capture_output=True, text=True)
        dt = time.time() - t0
        log = r.stderr
        if r.returncode == 0:
            survivors += 1
            print(f"SURVIVED  {name:18s} ({secs} s)")
            continue
        how = "contract check" if "in check " in log else \
              (re.search(r"(AddressSanitizer: [\w-]+|runtime error)", log) or [None, "?"])[0]
        print(f"caught    {name:18s} {dt:6.1f} s  by {how}")
    print(f"---- {len(MUTANTS) - survivors}/{len(MUTANTS)} mutants caught")
    return 1 if survivors else 0


if __name__ == "__main__":
    sys.exit(main())
