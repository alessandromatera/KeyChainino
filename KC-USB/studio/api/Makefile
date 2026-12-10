# studio/api/Makefile: a game written on the KC API (kc.h) built into a game file, the way KC Studio
# will build it in the browser, on a computer.
#
#   make GAME=examples/09.Complete/1.Catch.cpp            with make's GCC: build/gcc/<file>.kcg
#   make all-examples                                     every example, one game file each
#   make clean
#
# A game file (.kcg) is the game's flash as linked at KC_LINK_BASE (0x60000): its header, code and
# constants, then its variables' starting values; then its fix-ups (firmware/src/kcabi.h), which
# move it to wherever in the library it is installed. They come from two more links, 4 KB above
# and 56 KB below: tools/kc_game.py fixups finds the words that moved by 4 KB, and checks that
# they move the first link into the third exactly. With it come the .elf, the listing and the map.
# To run one: installed over the USB link (firmware/tools/kc_link.py --game), or put in one flash
# image with the system built with the KC API: firmware/tools/kc_game.py image (README.md here).
#
# One-shot: each make builds and exits.

HERE := $(abspath .)
FW := $(abspath ../../firmware)
X := $(HOME)/.local/xPacks/riscv-none-elf-gcc/xpack-riscv-none-elf-gcc-14.2.0-3
# the toolchain: riscv-none-elf-gcc on the PATH, else xPack's usual place, or make T=/path/to/bin/riscv-none-elf-
T ?= $(if $(shell command -v riscv-none-elf-gcc 2>/dev/null),,$(X)/bin/)riscv-none-elf-
CC ?= gcc
ifeq ($(CC),cc)
CC := gcc
endif
ifeq ($(filter gcc studio,$(CC)),)
$(error CC=gcc (make's GCC, the default))
endif
OUT := $(HERE)/build/$(CC)
ARCH := -march=rv32imac_zicsr_zifencei -mabi=ilp32
# No small data (the gp register is the system's), no exceptions, no RTTI; warnings on, as KC
# Studio shows them. medlow (both compilers' default, said here): addresses as lui + addi, never
# relative to the code, so the fix-ups (kcabi.h) are the only words that change when it moves.
CXXFLAGS := $(ARCH) -mcmodel=medlow -std=gnu++17 -Os -ffunction-sections -fdata-sections -msmall-data-limit=0 -fsigned-char \
  -fno-exceptions -fno-rtti -fno-threadsafe-statics -fno-use-cxa-atexit -Wall -Wextra -Wno-unused-parameter \
  -I$(HERE) -I$(FW)/src
LIBGCC := $(shell $(T)gcc $(ARCH) -print-libgcc-file-name)
LD_SCRIPT := $(OUT)/kc_game.ld
# The two more links for the fix-ups: 4 KB above KC_LINK_BASE (0x60000), and 56 KB below.
LD_UP := $(OUT)/kc_game_up.ld
LD_DOWN := $(OUT)/kc_game_down.ld
COMPILE = $(T)g++ $(CXXFLAGS) -c $(1) -o $(2)
LINK = $(T)g++ $(ARCH) -nostdlib -nostartfiles -T $(4) -Wl,--gc-sections -Wl,-Map=$(3) $(1) -lgcc -o $(2)
BINARY = $(T)objcopy -O binary $(1) $(2)

NAME = $(basename $(notdir $(GAME)))

all:
ifeq ($(GAME),)
	@echo "make GAME=examples/<folder>/<file>.cpp   (or: make all-examples)"
else
	@$(MAKE) --no-print-directory game GAME=$(abspath $(GAME)) CC=$(CC)
endif

$(OUT):
	mkdir -p $(OUT)

$(LD_SCRIPT): $(HERE)/kc_game.ld.in $(FW)/src/kcabi.h | $(OUT)
	$(T)gcc -E -P -x c -I$(FW)/src $< -o $@
$(LD_UP): $(HERE)/kc_game.ld.in $(FW)/src/kcabi.h | $(OUT)
	$(T)gcc -E -P -x c -I$(FW)/src -DKC_LINK_AT=0x61000 $< -o $@
$(LD_DOWN): $(HERE)/kc_game.ld.in $(FW)/src/kcabi.h | $(OUT)
	$(T)gcc -E -P -x c -I$(FW)/src -DKC_LINK_AT=0x52000 $< -o $@

game: $(LD_SCRIPT) $(LD_UP) $(LD_DOWN)
	$(call COMPILE,$(GAME),$(OUT)/$(NAME).o)
	$(call LINK,$(OUT)/$(NAME).o,$(OUT)/$(NAME).elf,$(OUT)/$(NAME).map,$(LD_SCRIPT))
	$(call LINK,$(OUT)/$(NAME).o,$(OUT)/$(NAME).up.elf,$(OUT)/$(NAME).up.map,$(LD_UP))
	$(call LINK,$(OUT)/$(NAME).o,$(OUT)/$(NAME).down.elf,$(OUT)/$(NAME).down.map,$(LD_DOWN))
	$(call BINARY,$(OUT)/$(NAME).elf,$(OUT)/$(NAME).bin)
	$(call BINARY,$(OUT)/$(NAME).up.elf,$(OUT)/$(NAME).up.bin)
	$(call BINARY,$(OUT)/$(NAME).down.elf,$(OUT)/$(NAME).down.bin)
	python3 $(FW)/tools/kc_game.py fixups $(OUT)/$(NAME).bin $(OUT)/$(NAME).up.bin $(OUT)/$(NAME).down.bin $(OUT)/$(NAME).kcg
	rm -f $(OUT)/$(NAME).up.* $(OUT)/$(NAME).down.* $(OUT)/$(NAME).bin
	$(T)objdump -d -S $(OUT)/$(NAME).elf > $(OUT)/$(NAME).lst
	python3 $(FW)/tools/kc_game.py check $(OUT)/$(NAME).kcg

all-examples: $(LD_SCRIPT) $(LD_UP) $(LD_DOWN)
	@for f in $(sort $(wildcard $(HERE)/examples/*/*.cpp)); do \
	  $(MAKE) --no-print-directory -s game GAME=$$f CC=$(CC) || exit 1; \
	done

clean:
	rm -rf $(HERE)/build

.PHONY: all game all-examples clean
