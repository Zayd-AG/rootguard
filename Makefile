# RootGuard: secure-boot ROM for QEMU `virt` (RV64, M-mode, bare metal).
#   make          build build/rom.elf
#   make run      boot it in QEMU (Ctrl-A then X to quit)
#   make debug    boot halted at reset, waiting for gdb on :1234
#   make gdb      attach gdb-multiarch to `make debug` (other terminal)
#   make check    boot headless for 2 s and check the banner (used by tests/CI)

CROSS   ?= riscv64-unknown-elf-
CC      := $(CROSS)gcc
OBJDUMP := $(CROSS)objdump
SIZE    := $(CROSS)size
QEMU    ?= qemu-system-riscv64
GDB     ?= gdb-multiarch

ARCH    := -march=rv64imac_zicsr -mabi=lp64 -mcmodel=medany
CFLAGS  := $(ARCH) -O2 -g -std=c11 -Wall -Wextra -Werror \
           -ffreestanding -fno-builtin -fno-common -fno-pic -fno-stack-protector \
           -ffunction-sections -fdata-sections -Irom
ASFLAGS := $(ARCH) -g
LDFLAGS := $(ARCH) -nostdlib -nostartfiles -static -Wl,-T,link/rom.ld \
           -Wl,--gc-sections -Wl,--no-warn-rwx-segments -Wl,-Map,build/rom.map

ROM_SRC := rom/start.S rom/main.c rom/uart.c
ROM_OBJ := $(patsubst rom/%,build/rom/%.o,$(ROM_SRC))

QEMU_ARGS := -machine virt -nographic -bios none -kernel build/rom.elf

.PHONY: all run debug gdb check clean disasm

all: build/rom.elf

build/rom/%.S.o: rom/%.S | build/rom
	$(CC) $(ASFLAGS) -c $< -o $@

build/rom/%.c.o: rom/%.c rom/*.h | build/rom
	$(CC) $(CFLAGS) -c $< -o $@

build/rom.elf: $(ROM_OBJ) link/rom.ld
	$(CC) $(LDFLAGS) $(ROM_OBJ) -o $@
	@$(SIZE) $@

build/rom:
	mkdir -p $@

disasm: build/rom.elf
	$(OBJDUMP) -d $< > build/rom.dis

run: build/rom.elf
	$(QEMU) $(QEMU_ARGS)

debug: build/rom.elf
	$(QEMU) $(QEMU_ARGS) -s -S

gdb: build/rom.elf
	$(GDB) -q -x tools/gdbinit build/rom.elf

check: build/rom.elf
	timeout 2 $(QEMU) $(QEMU_ARGS) > build/boot.log 2>&1 || true
	grep -q "RootGuard ROM v0" build/boot.log && echo "boot banner OK"

clean:
	rm -rf build
