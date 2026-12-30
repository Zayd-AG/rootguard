#!/usr/bin/env bash
# R1 boot smoke tests: boot the ROM in QEMU against a valid image and a set of
# malformed ones, and check the UART output. The full pytest suite comes in R7.
set -uo pipefail
cd "$(dirname "$0")/.."

QEMU=${QEMU:-qemu-system-riscv64}
PY=${PYTHON:-python3}
T=build/test
mkdir -p "$T"
pass=0 fail=0

# boot NAME FLASH_FILE: run QEMU for up to 3 s, store UART output in $T/NAME.log
boot() {
  timeout 3 "$QEMU" -machine virt -nographic -bios none \
    -drive if=pflash,unit=0,format=raw,file=build/rom.flash \
    -drive if=pflash,unit=1,format=raw,file="$2" > "$T/$1.log" 2>&1
}

# expect NAME WANT [ABSENT]: WANT must appear; ABSENT (if given) must not
expect() {
  local name=$1 want=$2 absent=${3:-}
  if grep -q "$want" "$T/$name.log" && { [ -z "$absent" ] || ! grep -q "$absent" "$T/$name.log"; }; then
    printf "PASS  %-16s %s\n" "$name" "$want"; pass=$((pass + 1))
  else
    printf "FAIL  %-16s wanted '%s'%s\n" "$name" "$want" "${absent:+, without '$absent'}"
    sed 's/^/      | /' "$T/$name.log" | tail -6; fail=$((fail + 1))
  fi
}

# case NAME WANT [mkimage overrides...]: build an image, boot it, check WANT
case_() {
  local name=$1 want=$2; shift 2
  $PY tools/mkimage.py --payload build/stage2.bin -o "$T/$name.bin" "$@" 2>/dev/null
  $PY tools/mkflash.py "$T/$name.bin" "$T/$name.flash"
  boot "$name" "$T/$name.flash"
  expect "$name" "$want" "hello from stage 2"
}

# valid image: boots stage 2
boot valid build/image.flash
expect valid "hello from stage 2"
expect valid "RG OK"

# blank (erased) flash
$PY tools/mkflash.py --blank "$T/blank.flash"; boot blank "$T/blank.flash"
expect blank "RG FAIL E_MAGIC" "hello from stage 2"

case_ bad_magic      "RG FAIL E_MAGIC"     --magic XXXX
case_ bad_version    "RG FAIL E_VERSION"   --hdr-version 2
case_ bad_hdr_size   "RG FAIL E_SIZE"      --hdr-size 64
case_ size_zero      "RG FAIL E_SIZE"      --payload-size 0
case_ size_max_u32   "RG FAIL E_SIZE"      --payload-size 0xFFFFFFFF
case_ size_over_1mib "RG FAIL E_SIZE"      --payload-size 0x100001
case_ load_in_rom    "RG FAIL E_LOADADDR"  --load 0x80000000
case_ load_wraps     "RG FAIL E_LOADADDR"  --load 0xFFFFFFFFFFFFF000
case_ load_past_top  "RG FAIL E_LOADADDR"  --load 0x87DFFFF0
case_ entry_past_end "RG FAIL E_ENTRY"     --entry 0x100000
case_ entry_misalign "RG FAIL E_ENTRY"     --entry 2
case_ wrong_key      "RG FAIL E_KEY"       --key-id 7
case_ reserved_set   "RG FAIL E_RESERVED"  --reserved-byte 31

echo "---- $pass passed, $fail failed"
[ "$fail" -eq 0 ]
