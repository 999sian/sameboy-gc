#---------------------------------------------------------------------------------
# SameBoy GC test tool: the stand-in GBA BIOS for Dolphin (see stub_bios.s
# and README.md here). Needs devkitARM.
#
#   make -C tests/gba-link OUT=<dir>     -> <dir>/stub_bios.bin
#---------------------------------------------------------------------------------

DEVKITPRO ?= /opt/devkitpro
DEVKITARM ?= $(DEVKITPRO)/devkitARM
PREFIX    := $(DEVKITARM)/bin/arm-none-eabi-

OUT ?= build
SRC := $(dir $(abspath $(lastword $(MAKEFILE_LIST))))

CFLAGS  := -mcpu=arm7tdmi -marm -O2 -std=gnu11 -Wall -Wextra -ffreestanding -fno-common
LDFLAGS := -nostdlib -nostartfiles -T $(SRC)stub_bios.ld -Wl,--no-warn-rwx-segments

.PHONY: all
all: $(OUT)/stub_bios.bin

$(OUT)/stub_bios.bin: $(OUT)/stub_bios.elf
	@$(PREFIX)objcopy -O binary $< $@
	@test $$(stat -c %s $@) -eq 16384

$(OUT)/stub_bios.elf: $(SRC)stub_bios.s $(SRC)stub_main.c $(SRC)stub_bios.ld
	@mkdir -p $(OUT)
	@$(PREFIX)gcc $(CFLAGS) $(LDFLAGS) -o $@ $(SRC)stub_bios.s $(SRC)stub_main.c -lgcc
