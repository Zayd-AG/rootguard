# RootGuard: secure-boot ROM for QEMU `virt` (RV64, M-mode, bare metal).
#   make          build the ROM, rgOS (stage 2), and the flash images
#   make run      boot the ROM on build/board.flash (a copy of build/rom.flash whose fuses
#                 persist across runs) with build/image.flash (Ctrl-A then X to quit)
#   make debug    same, halted at reset, waiting for gdb on :1234
#   make gdb      attach gdb-multiarch to `make debug` (other terminal)
#   make test     pytest + QEMU suite (tests/): adversarial boots, rollback, rgOS (8 s demo)
#   make check    same as make test
#   make demo-test     run the rgOS demo in QEMU for DEMO_SECS (default 60) and check it
#   make fuzz     fuzz the header parser on the host (FUZZ_SECS, default 60)
#   make fuzz-diff     differential fuzz: v1 parser against the v0 reference
#   make fuzz-mutants  check the harness catches deliberately broken parsers
#   make prove    Frama-C/WP proof of parse.c, flash.c, lib.c, fuses.c (Docker)
#   make demo-gif record real QEMU boots and render docs/demo.gif (needs python3-pil)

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
OS_SRC     := os/entry.S os/trap.S os/sched.c os/sync.c os/timer.c os/app.c \
              rom/uart.c rom/lib.c rom/libc_shim.c
ROM_OBJ    := $(patsubst %,build/%.o,$(ROM_SRC))
OS_OBJ     := $(patsubst %,build/os/%.o,$(OS_SRC))
# Same OS with an extra task that overflows its stack (for the stack-guard test).
OVF_OBJ    := $(patsubst build/os/os/app.c.o,build/ovf/os/app.c.o,$(OS_OBJ))
# The priority-inversion scenario, with priority inheritance (pi) and without (nopi).
INV_OBJ    := $(patsubst build/os/%,build/inv/%,$(OS_OBJ))
NOPI_OBJ   := $(patsubst build/os/%,build/nopi/%,$(OS_OBJ))

LOAD_ADDR ?= 0x80200000
# Development signing key: generated on first build, git-ignored (keys/*.key).
KEY       ?= keys/dev
KEY_H     := build/gen/rg_key.h
# The ROM runs from pflash unit 0 (QEMU's reset stub jumps there); no -kernel.
QEMU_ARGS := -machine virt -nographic -bios none \
  -drive if=pflash,unit=0,format=raw,file=build/board.flash \
  -drive if=pflash,unit=1,format=raw,file=build/image.flash

.PHONY: all run debug gdb check test smoke demo-test demo-gif clean disasm fuzz fuzz-diff fuzz-mutants prove
.SECONDARY:

all: build/rom.flash build/image.flash build/os_overflow.bin build/os_inversion.bin \
     build/os_inversion_nopi.bin

build/%.S.o: %.S
	@mkdir -p $(dir $@)
	$(CC) $(ASFLAGS) -c $< -o $@

build/rom/vendor/%.c.o: rom/vendor/%.c rom/vendor/*.h
	@mkdir -p $(dir $@)
	$(CC) $(VENDOR_CFLAGS) -c $< -o $@

build/%.c.o: %.c rom/*.h $(KEY_H)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

build/os/%.S.o: %.S
	@mkdir -p $(dir $@)
	$(CC) $(ASFLAGS) -c $< -o $@

build/os/%.c.o: %.c rom/*.h os/*.h $(KEY_H)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -Ios -c $< -o $@

build/ovf/os/app.c.o: os/app.c rom/*.h os/*.h
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -Ios -DRGOS_DEMO_OVERFLOW -c $< -o $@

build/inv/%.S.o: %.S
	@mkdir -p $(dir $@)
	$(CC) $(ASFLAGS) -c $< -o $@

build/inv/%.c.o: %.c rom/*.h os/*.h $(KEY_H)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -Ios -DRGOS_DEMO_INVERSION -c $< -o $@

build/nopi/%.S.o: %.S
	@mkdir -p $(dir $@)
	$(CC) $(ASFLAGS) -c $< -o $@

build/nopi/%.c.o: %.c rom/*.h os/*.h $(KEY_H)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -Ios -DRGOS_DEMO_INVERSION -DRGOS_NO_PI -c $< -o $@

build/rom.elf: $(ROM_OBJ) link/rom.ld
	$(CC) $(LDFLAGS) -Wl,-T,link/rom.ld -Wl,-Map,build/rom.map $(ROM_OBJ) -o $@
	@$(SIZE) $@

build/os.elf: $(OS_OBJ) link/os.ld
	$(CC) $(LDFLAGS) -Wl,-T,link/os.ld -Wl,-Map,build/os.map $(OS_OBJ) -o $@
	@$(SIZE) $@

build/os_overflow.elf: $(OVF_OBJ) link/os.ld
	$(CC) $(LDFLAGS) -Wl,-T,link/os.ld $(OVF_OBJ) -o $@

build/os_inversion.elf: $(INV_OBJ) link/os.ld
	$(CC) $(LDFLAGS) -Wl,-T,link/os.ld $(INV_OBJ) -o $@

build/os_inversion_nopi.elf: $(NOPI_OBJ) link/os.ld
	$(CC) $(LDFLAGS) -Wl,-T,link/os.ld $(NOPI_OBJ) -o $@

build/%.bin: build/%.elf
	$(OBJCOPY) -O binary $< $@

keys/%.key keys/%.pub:
	$(PYTHON) tools/gen_keys.py keys/$*

$(KEY_H): $(KEY).pub tools/gen_keys.py
	$(PYTHON) tools/gen_keys.py --header $< $@

build/image.unsigned.bin: build/os.bin tools/mkimage.py
	$(PYTHON) tools/mkimage.py --payload $< --load $(LOAD_ADDR) -o $@

build/image.bin: build/image.unsigned.bin $(KEY).key tools/sign_image.py
	$(PYTHON) tools/sign_image.py --key $(KEY).key $< -o $@ > build/image.measurement

build/image.flash: build/image.bin tools/mkflash.py
	$(PYTHON) tools/mkflash.py $< $@

# ROM image at offset 0; the rest, including the fuse sector, is erased (0xFF).
# Rebuilding the ROM flash therefore also resets the fuses, like a new device.
build/rom.flash: build/rom.bin tools/mkflash.py
	$(PYTHON) tools/mkflash.py $< $@

# The board `make run` / `make debug` boot. QEMU writes fuse updates back into this file,
# so it is a copy: build/rom.flash stays a factory-fresh image for the tests. A new ROM
# build gives a new board.
build/board.flash: build/rom.flash
	cp $< $@

# ---- host fuzzing (clang + libFuzzer). Ubuntu 26.04's clang picks an incomplete GCC 16
# directory with no libstdc++, so point it at the system gcc's own (15 there, 13 on the
# Ubuntu 24.04 CI runners).
FUZZ_CC    ?= clang
FUZZ_GCC   ?= $(patsubst %/,%,$(dir $(shell gcc -print-libgcc-file-name)))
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

demo-gif: all
	$(PYTHON) tools/record_demo.py

disasm: build/rom.elf
	$(OBJDUMP) -d $< > build/rom.dis

run: all build/board.flash
	$(QEMU) $(QEMU_ARGS)

debug: all build/board.flash
	$(QEMU) $(QEMU_ARGS) -s -S

gdb: build/rom.elf
	$(GDB) -q -x tools/gdbinit build/rom.elf

DEMO_SECS ?= 60
test: all keys/other.key
	$(PYTHON) -m pytest -q -p no:cacheprovider tests/

check: test

# The original shell version of the boot tests (R1-R6), kept for reference.
smoke: all keys/other.key
	bash tests/smoke.sh

demo-test: all
	@mkdir -p build/test
	cp build/rom.flash build/test/demo_rom.flash
	-timeout $(DEMO_SECS) $(QEMU) -machine virt -nographic -bios none \
	  -drive if=pflash,unit=0,format=raw,file=build/test/demo_rom.flash \
	  -drive if=pflash,unit=1,format=raw,file=build/image.flash > build/test/demo.log 2>&1
	$(PYTHON) tests/check_demo.py build/test/demo.log $(DEMO_SECS) $$(cat build/image.measurement)

clean:
	rm -rf build
