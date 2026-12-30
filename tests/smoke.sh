#!/usr/bin/env bash
# Boot smoke tests: boot the ROM in QEMU against a valid signed image and a set of
# malformed or badly signed ones, and check the UART output. The full pytest suite
# comes in R7. Run via `make check` (it builds the ROM, images and both keys first).
set -uo pipefail
cd "$(dirname "$0")/.."

QEMU=${QEMU:-qemu-system-riscv64}
PY=${PYTHON:-python3}
T=build/test
mkdir -p "$T"
pass=0 fail=0
DEV_ID=$($PY -c 'import sys; sys.path.insert(0, "tools"); from gen_keys import key_id; print(hex(key_id(open("keys/dev.pub","rb").read())))')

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
    printf "PASS  %-20s %s\n" "$name" "$want"; pass=$((pass + 1))
  else
    printf "FAIL  %-20s wanted '%s'%s\n" "$name" "$want" "${absent:+, without '$absent'}"
    sed 's/^/      | /' "$T/$name.log" | tail -6; fail=$((fail + 1))
  fi
}

# image NAME KEY SIGN_ARGS -- MKIMAGE_ARGS: build $T/NAME.flash, signed with KEY
# ("none" = leave the all-zero signature)
image() {
  local name=$1 key=$2; shift 2
  local sign_args=()
  while [ "$#" -gt 0 ] && [ "$1" != "--" ]; do sign_args+=("$1"); shift; done
  shift
  $PY tools/mkimage.py --payload build/stage2.bin -o "$T/$name.u.bin" "$@" 2>/dev/null
  if [ "$key" = none ]; then cp "$T/$name.u.bin" "$T/$name.bin"
  else $PY tools/sign_image.py --key "keys/$key.key" "${sign_args[@]}" "$T/$name.u.bin" -o "$T/$name.bin" > /dev/null
  fi
}

flash() { $PY tools/mkflash.py "$T/$1.bin" "$T/$1.flash"; }

# case_ NAME WANT [mkimage overrides...]: a correctly signed image with a bad field
case_() {
  local name=$1 want=$2; shift 2
  image "$name" dev -- "$@"; flash "$name"; boot "$name" "$T/$name.flash"
  expect "$name" "$want" "hello from stage 2"
}

# ---- valid image: boots stage 2, and both sides report the host-computed measurement
boot valid build/image.flash
expect valid "RG OK"
expect valid "hello from stage 2"
want_m=$(cat build/image.measurement)
expect valid "RG measurement $want_m"
expect valid "stage 2 attests $want_m"

# ---- blank (erased) flash
$PY tools/mkflash.py --blank "$T/blank.flash"; boot blank "$T/blank.flash"
expect blank "RG FAIL E_MAGIC" "hello from stage 2"

# ---- header fields (signed with the right key, so only the parser can stop them)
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
case_ reserved_set   "RG FAIL E_RESERVED"  --reserved-byte 31

# ---- signatures
image unsigned none -- --key-id "$DEV_ID"; flash unsigned; boot unsigned "$T/unsigned.flash"
expect unsigned "RG FAIL E_SIG" "hello from stage 2"

# one flipped payload bit after signing
image bad_sig_payload dev --; $PY - "$T/bad_sig_payload.bin" <<'EOF'
import sys; p = sys.argv[1]; b = bytearray(open(p, "rb").read()); b[128 + 40] ^= 0x01; open(p, "wb").write(b)
EOF
flash bad_sig_payload; boot bad_sig_payload "$T/bad_sig_payload.flash"
expect bad_sig_payload "RG FAIL E_SIG" "hello from stage 2"

# fw_version raised after signing (a signed header field)
image bad_sig_header dev --; $PY - "$T/bad_sig_header.bin" <<'EOF'
import sys; p = sys.argv[1]; b = bytearray(open(p, "rb").read()); b[12] ^= 0x02; open(p, "wb").write(b)
EOF
flash bad_sig_header; boot bad_sig_header "$T/bad_sig_header.flash"
expect bad_sig_header "RG FAIL E_SIG" "hello from stage 2"

# signed with another key, honest key_id: rejected before the signature check
image wrong_key other --; flash wrong_key; boot wrong_key "$T/wrong_key.flash"
expect wrong_key "RG FAIL E_KEY" "hello from stage 2"

# signed with another key, but claiming the ROM's key_id: the signature check stops it
image wrong_key_lies other --keep-key-id -- --key-id "$DEV_ID"; flash wrong_key_lies
boot wrong_key_lies "$T/wrong_key_lies.flash"
expect wrong_key_lies "RG FAIL E_SIG" "hello from stage 2"

echo "---- $pass passed, $fail failed"
[ "$fail" -eq 0 ]
