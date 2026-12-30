# RootGuard: secure-boot ROM for QEMU `virt` (RV64, M-mode, bare metal).
#   make          build the ROM, the test stage 2, and the flash images
#   make run      boot the ROM (build/rom.flash) with build/image.flash (Ctrl-A then X to quit)
#   make debug    same, halted at reset, waiting for gdb on :1234
#   make gdb      attach gdb-multiarch to `make debug` (other terminal)
#   make check    boot tests: valid image + malformed images (tests/smoke.sh)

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
              rom/verify.c rom/fuses.c rom/vendor/monocypher.c rom/vendor/monocypher-ed25519.c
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

.PHONY: all run debug gdb check clean disasm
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
