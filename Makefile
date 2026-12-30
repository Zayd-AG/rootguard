# RootGuard: secure-boot ROM for QEMU `virt` (RV64, M-mode, bare metal).
#   make          build the ROM, the test stage 2, and the flash images
#   make run      boot the ROM (build/rom.flash) with build/image.flash (Ctrl-A then X to quit)
#   make debug    same, halted at reset, waiting for gdb on :1234
#   make gdb      attach gdb-multiarch to `make debug` (other terminal)
#   make check    boot tests: valid image + malformed images (tests/smoke.sh)
#   make fuzz     fuzz the header parser on the host (FUZZ_SECS, default 60)
#   make fuzz-diff     differential fuzz: v1 parser against the v0 reference
#   make fuzz-mutants  check the harness catches deliberately broken parsers
#   make prove    Frama-C/WP proof of parse.c, flash.c, lib.c, fuses.c (Docker)

CROSS   ?= riscv64-unknown-elf-
CC      := $(CROSS)gcc
OBJCOPY := $(CROSS)objcopy
OBJDUMP := $(CROSS)objdump
SIZE    := $(CROSS)size
QEMU    ?= qemu-system-riscv64
GDB     ?= gdb-multiarch
PYTHON  ?= python3

ARCH    := -march=rv64imac_zicsr_zifencei -mabi=lp64 -mcmodel=medany
CFLAGS  := $(ARCH) -O2 -g -std=c11 -Wall -Wextra -Werror \
           -ffreestanding -fno-builtin -fno-common -fno-pic -fno-stack-protector \
           -ffunction-sections -fdata-sections -Irom -Ibuild/gen
# Monocypher is vendored unmodified: same target flags, but not held to our warnings.
VENDOR_CFLAGS := $(filter-out -Werror -Wextra,$(CFLAGS))
ASFLAGS := $(ARCH) -g
LDFLAGS := $(ARCH) -nostdlib -nostartfiles -static -Wl,--gc-sections \
           -Wl,--no-warn-rwx-segments

ROM_SRC    := rom/start.S rom/main.c rom/uart.c rom/flash.c rom/parse.c rom/lib.c \
              rom/verify.c rom/fuses.c rom/libc_shim.c rom/vendor/monocypher.c rom/vendor/monocypher-ed25519.c
STAGE2_SRC := stage2/start.S stage2/main.c rom/uart.c
ROM_OBJ    := $(patsubst %,build/%.o,$(ROM_SRC))
STAGE2_OBJ := $(patsubst %,build/s2/%.o,$(STAGE2_SRC))

LOAD_ADDR ?= 0x80200000
# Development signing key: generated on first build, git-ignored (keys/*.key).
KEY       ?= keys/dev
KEY_H     := build/gen/rg_key.h
# The ROM runs from pflash unit 0 (QEMU's reset stub jumps there); no -kernel.
QEMU_ARGS := -machine virt -nographic -bios none \
  -drive if=pflash,unit=0,format=raw,file=build/rom.flash \
  -drive if=pflash,unit=1,format=raw,file=build/image.flash

.PHONY: all run debug gdb check clean disasm fuzz fuzz-diff fuzz-mutants prove
.SECONDARY:

all: build/rom.flash build/image.flash

build/%.S.o: %.S
	@mkdir -p $(dir $@)
	$(CC) $(ASFLAGS) -c $< -o $@

build/rom/vendor/%.c.o: rom/vendor/%.c rom/vendor/*.h
	@mkdir -p $(dir $@)
	$(CC) $(VENDOR_CFLAGS) -c $< -o $@

build/%.c.o: %.c rom/*.h $(KEY_H)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

build/s2/%.S.o: %.S
	@mkdir -p $(dir $@)
	$(CC) $(ASFLAGS) -c $< -o $@

build/s2/%.c.o: %.c rom/*.h $(KEY_H)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

build/rom.elf: $(ROM_OBJ) link/rom.ld
	$(CC) $(LDFLAGS) -Wl,-T,link/rom.ld -Wl,-Map,build/rom.map $(ROM_OBJ) -o $@
	@$(SIZE) $@

build/stage2.elf: $(STAGE2_OBJ) link/stage2.ld
	$(CC) $(LDFLAGS) -Wl,-T,link/stage2.ld $(STAGE2_OBJ) -o $@

build/stage2.bin: build/stage2.elf
	$(OBJCOPY) -O binary $< $@

keys/%.key keys/%.pub:
	$(PYTHON) tools/gen_keys.py keys/$*

$(KEY_H): $(KEY).pub tools/gen_keys.py
	$(PYTHON) tools/gen_keys.py --header $< $@

build/image.unsigned.bin: build/stage2.bin tools/mkimage.py
	$(PYTHON) tools/mkimage.py --payload $< --load $(LOAD_ADDR) -o $@

build/image.bin: build/image.unsigned.bin $(KEY).key tools/sign_image.py
	$(PYTHON) tools/sign_image.py --key $(KEY).key $< -o $@ > build/image.measurement

build/image.flash: build/image.bin tools/mkflash.py
	$(PYTHON) tools/mkflash.py $< $@

build/rom.bin: build/rom.elf
	$(OBJCOPY) -O binary $< $@

# ROM image at offset 0; the rest, including the fuse sector, is erased (0xFF).
# Rebuilding the ROM flash therefore also resets the fuses, like a new device.
build/rom.flash: build/rom.bin tools/mkflash.py
	$(PYTHON) tools/mkflash.py $< $@

# ---- host fuzzing (clang + libFuzzer). Ubuntu 26.04's clang picks an incomplete GCC 16
# directory with no libstdc++, so point it at GCC 15's.
FUZZ_CC    ?= clang
FUZZ_GCC   ?= /usr/lib/gcc/x86_64-linux-gnu/15
FUZZ_FLAGS := --gcc-install-dir=$(FUZZ_GCC) -g -O1 \
              -fsanitize=fuzzer,address,undefined -fno-sanitize-recover=all -Irom
FUZZ_SECS  ?= 60
FUZZ_RUN    = -dict=fuzz/parse.dict -use_value_profile=1 -max_total_time=$(FUZZ_SECS) -print_final_stats=1

build/fuzz/seeds: fuzz/make_seeds.py
	$(PYTHON) fuzz/make_seeds.py $@ && touch $@

build/fuzz/fuzz_parse: fuzz/fuzz_parse.c fuzz/input.h rom/parse.c rom/parse.h
	@mkdir -p $(dir $@)
	$(FUZZ_CC) $(FUZZ_FLAGS) fuzz/fuzz_parse.c rom/parse.c -o $@

build/fuzz/fuzz_diff: fuzz/fuzz_diff.c fuzz/input.h rom/parse.c fuzz/ref/parse_v0.c rom/parse.h
	@mkdir -p $(dir $@)
	$(FUZZ_CC) $(FUZZ_FLAGS) -c fuzz/ref/parse_v0.c -Drg_parse_header=rg_parse_header_v0 \
	  -Drg_status_name=rg_status_name_v0 -o build/fuzz/parse_v0.o
	$(FUZZ_CC) $(FUZZ_FLAGS) fuzz/fuzz_diff.c rom/parse.c build/fuzz/parse_v0.o -o $@

fuzz: build/fuzz/fuzz_parse build/fuzz/seeds
	@mkdir -p build/fuzz/corpus build/fuzz/artifacts
	build/fuzz/fuzz_parse $(FUZZ_RUN) -artifact_prefix=build/fuzz/artifacts/ \
	  build/fuzz/corpus build/fuzz/seeds

fuzz-diff: build/fuzz/fuzz_diff build/fuzz/seeds
	@mkdir -p build/fuzz/corpus_diff build/fuzz/artifacts
	build/fuzz/fuzz_diff $(FUZZ_RUN) -artifact_prefix=build/fuzz/artifacts/diff- \
	  build/fuzz/corpus_diff build/fuzz/seeds

fuzz-mutants: build/fuzz/seeds
	$(PYTHON) fuzz/mutants.py 60

# ---- formal proof (Frama-C 34.0 + Alt-Ergo 2.4.3 in the official Docker image).
# proof/why3.conf fixes the image's Alt-Ergo detection (see the file and docs/R5_NOTES.md).
FRAMAC_IMAGE ?= framac/frama-c:34.0
PROVE_FILES  := rom/parse.c rom/flash.c rom/lib.c rom/fuses.c
PROVE_FLAGS  := -wp -wp-rte -wp-prover alt-ergo -wp-timeout 60 -wp-par 12 -wp-cache none \
                -cpp-extra-args=-Irom

prove:
	@mkdir -p build
	docker run --rm -e WHY3CONFIG=/src/proof/why3.conf -v "$(CURDIR)":/src -w /src \
	  $(FRAMAC_IMAGE) frama-c $(PROVE_FLAGS) $(PROVE_FILES) -then -report \
	  > build/prove.log 2>&1
	$(PYTHON) proof/summarize.py build/prove.log > proof/REPORT.txt
	@cat proof/REPORT.txt

disasm: build/rom.elf
	$(OBJDUMP) -d $< > build/rom.dis

run: all
	$(QEMU) $(QEMU_ARGS)

debug: all
	$(QEMU) $(QEMU_ARGS) -s -S

gdb: build/rom.elf
	$(GDB) -q -x tools/gdbinit build/rom.elf

check: all keys/other.key
	bash tests/smoke.sh

clean:
	rm -rf build
