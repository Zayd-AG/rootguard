#!/usr/bin/env bash
# Boot smoke tests: boot the ROM in QEMU against a valid signed image, a set of
# malformed or badly signed ones, and rollback sequences on one persistent device, and check the UART output. The full pytest suite
# comes in R7. Run via `make check` (it builds the ROM, images and both keys first).
set -uo pipefail
cd "$(dirname "$0")/.."

QEMU=${QEMU:-qemu-system-riscv64}
PY=${PYTHON:-python3}
T=build/test
mkdir -p "$T"
pass=0 fail=0
DEV_ID=$($PY -c 'import sys; sys.path.insert(0, "tools"); from gen_keys import key_id; print(hex(key_id(open("keys/dev.pub","rb").read())))')

# Each boot gets its own copy of the ROM flash (and so a fresh, all-zero fuse counter)
# unless it names a device file to reuse: the fuses persist in that file across boots.
DEV=$(mktemp -d)
trap 'rm -rf "$DEV"' EXIT
new_device() { cp build/rom.flash "$DEV/$1.flash"; }

# boot NAME FLASH_FILE [DEVICE]: run QEMU for up to 3 s, store UART output in $T/NAME.log
boot() {
  local dev=${3:-}
  if [ -z "$dev" ]; then dev=_$1; new_device "$dev"; fi
  timeout 3 "$QEMU" -machine virt -nographic -bios none \
    -drive if=pflash,unit=0,format=raw,file="$DEV/$dev.flash" \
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
  $PY tools/mkimage.py --payload "${PAYLOAD:-build/os.bin}" -o "$T/$name.u.bin" "$@" 2>/dev/null
  if [ "$key" = none ]; then cp "$T/$name.u.bin" "$T/$name.bin"
  else $PY tools/sign_image.py --key "keys/$key.key" "${sign_args[@]}" "$T/$name.u.bin" -o "$T/$name.bin" > /dev/null
  fi
}

flash() { $PY tools/mkflash.py "$T/$1.bin" "$T/$1.flash"; }

# case_ NAME WANT [mkimage overrides...]: a correctly signed image with a bad field
case_() {
  local name=$1 want=$2; shift 2
  image "$name" dev -- "$@"; flash "$name"; boot "$name" "$T/$name.flash"
  expect "$name" "$want" "rgOS: start"
}

# ---- valid image: boots rgOS, and both sides report the host-computed measurement
boot valid build/image.flash
expect valid "RG OK"
expect valid "rgOS: start"
want_m=$(cat build/image.measurement)
expect valid "RG measurement $want_m"
expect valid "attest: boot measurement $want_m"

# ---- blank (erased) flash
$PY tools/mkflash.py --blank "$T/blank.flash"; boot blank "$T/blank.flash"
expect blank "RG FAIL E_MAGIC" "rgOS: start"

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
expect unsigned "RG FAIL E_SIG" "rgOS: start"

# one flipped payload bit after signing
image bad_sig_payload dev --; $PY - "$T/bad_sig_payload.bin" <<'EOF'
import sys; p = sys.argv[1]; b = bytearray(open(p, "rb").read()); b[128 + 40] ^= 0x01; open(p, "wb").write(b)
EOF
flash bad_sig_payload; boot bad_sig_payload "$T/bad_sig_payload.flash"
expect bad_sig_payload "RG FAIL E_SIG" "rgOS: start"

# fw_version raised after signing (a signed header field)
image bad_sig_header dev --; $PY - "$T/bad_sig_header.bin" <<'EOF'
import sys; p = sys.argv[1]; b = bytearray(open(p, "rb").read()); b[12] ^= 0x02; open(p, "wb").write(b)
EOF
flash bad_sig_header; boot bad_sig_header "$T/bad_sig_header.flash"
expect bad_sig_header "RG FAIL E_SIG" "rgOS: start"

# signed with another key, honest key_id: rejected before the signature check
image wrong_key other --; flash wrong_key; boot wrong_key "$T/wrong_key.flash"
expect wrong_key "RG FAIL E_KEY" "rgOS: start"

# signed with another key, but claiming the ROM's key_id: the signature check stops it
image wrong_key_lies other --keep-key-id -- --key-id "$DEV_ID"; flash wrong_key_lies
boot wrong_key_lies "$T/wrong_key_lies.flash"
expect wrong_key_lies "RG FAIL E_SIG" "rgOS: start"

# ---- anti-rollback: one device, several boots; the counter lives in its flash file
for v in 2 3 5; do image "v$v" dev -- --fw-version "$v"; flash "v$v"; done
new_device rb
boot rb1_v3 "$T/v3.flash" rb
expect rb1_v3 "fuses-> = 0x0000000000000003"
expect rb1_v3 "rgOS: start"
boot rb2_v2 "$T/v2.flash" rb            # older image after a v3 boot
expect rb2_v2 "RG FAIL E_ROLLBACK" "rgOS: start"
boot rb3_v3 "$T/v3.flash" rb            # same version again: still boots, no change
expect rb3_v3 "rgOS: start" "fuses->"
boot rb4_v5 "$T/v5.flash" rb
expect rb4_v5 "fuses-> = 0x0000000000000005"
boot rb5_v3 "$T/v3.flash" rb            # v3 is now too old as well
expect rb5_v3 "RG FAIL E_ROLLBACK" "rgOS: start"
expect rb5_v3 "fuses   = 0x0000000000000005"

# a rejected image never touches the counter: unsigned v9, then v3 must still be judged at 5
image v9_unsigned none -- --fw-version 9 --key-id "$DEV_ID"; flash v9_unsigned
boot rb6_v9_unsigned "$T/v9_unsigned.flash" rb
expect rb6_v9_unsigned "RG FAIL E_SIG" "fuses"
boot rb7_v5 "$T/v5.flash" rb
expect rb7_v5 "rgOS: start" "fuses->"

# a version past the end of the fuse sector (2^21 bits) is refused, counter untouched
image vmax dev -- --fw-version 0x200001; flash vmax
boot rb8_vmax "$T/vmax.flash" rb
expect rb8_vmax "RG FAIL E_FUSE" "rgOS: start"
boot rb9_v5 "$T/v5.flash" rb
expect rb9_v5 "fuses   = 0x0000000000000005"

# a fresh device accepts a version that spans many fuse words (bits 0..99 blown)
image v100 dev -- --fw-version 100; flash v100
new_device big
boot big1 "$T/v100.flash" big
expect big1 "fuses-> = 0x0000000000000064"
boot big2 "$T/v100.flash" big
expect big2 "fuses   = 0x0000000000000064" "fuses->"
[ "$(xxd -s 0x1FC0000 -l 16 -p "$DEV/big.flash")" = "000000000000000000000000f0ffffff" ] \
  && { echo "PASS  fuse_bits            100 bits blown, rest erased"; pass=$((pass + 1)); } \
  || { echo "FAIL  fuse_bits            $(xxd -s 0x1FC0000 -l 16 -p "$DEV/big.flash")"; fail=$((fail + 1)); }

# ---- rgOS stack guard: an extra task recurses into its stack's canary words; the kernel
# halts with a panic naming it, before the neighbouring stack is touched
PAYLOAD=build/os_overflow.bin image overflow dev --; flash overflow; boot overflow "$T/overflow.flash"
expect overflow "rgOS PANIC stack canary: overflow"
expect overflow "overflow: recursing past the end of my stack" "beat 3"

# ---- priority inversion: pi_low holds a lock pi_high wants while pi_mid burns 100 ticks.
# With inheritance pi_high gets the lock in about pi_low's 5 ticks of work; without it,
# pi_high waits out pi_mid too. Both builds run, so the test shows the fix is what matters.
PAYLOAD=build/os_inversion.bin image inv_pi dev --; flash inv_pi; boot inv_pi "$T/inv_pi.flash"
expect inv_pi "pi_high: waited [0-9] ticks for the lock" "PANIC"
expect inv_pi "pi_low: held the lock for 5 ticks of CPU; ran at priority up to 6, now back at 1"
PAYLOAD=build/os_inversion_nopi.bin image inv_nopi dev --; flash inv_nopi; boot inv_nopi "$T/inv_nopi.flash"
expect inv_nopi "pi_high: waited 1[0-9][0-9] ticks for the lock (priority inheritance off)" "PANIC"
expect inv_nopi "ran at priority up to 1, now back at 1"

echo "---- $pass passed, $fail failed"
[ "$fail" -eq 0 ]
