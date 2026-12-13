# KC-USB firmware (WCH CH592X).
#
#   make            build build/kcusb.{elf,bin,hex,uf2} and print the sizes: our bootloader, the system and the
#                   stock games. kcusb.uf2 is the file for the board's drive (hold Down, plug in USB, drop it on
#                   the drive); kcusb.bin is the whole flash from address 0, for WCH's ROM bootloader (B + USB)
#   make flash      upload kcusb.bin with tools/wch_flash.py: it waits, then hold B and plug in USB
#   make test       build and run the host tests (test/), on this computer, no board
#   make clean
#
#   make bootloader the bootloader alone (boot/), into build/bootloader/
#   make updater    the firmware update's RAM program alone (updater/), into build/updater/: every image carries
#                   it, and the USB link's UPDATE copies it to RAM
#   RADIO=0         the image without the radio (and so without the two-player games), into build/noradio/
#   KC_API=0        the system without the KC API and the library (the stock games linked in), into
#                   build/nolib/: for size comparisons
#   STOCK_LIB=0     the stock games linked into the system instead of placed as game files, into build/linked/
#   BOOT=0          the games from address 0 with no bootloader, into build/noboot/
#   PICTURES=1      the Pictures firmware (pictures/): a picture book for small children in place of the menu and the
#                   games, its drawings sent from the Kids drawing board (https://kids.keychainino.com/) over the USB
#                   link (INFO says fw=pictures). Behind the bootloader like the games, without the KC API and the
#                   radio, into build/pictures/: it goes on by the link's UPDATE or the drive, and the stock image
#                   brings the games back the same way. pictures/gen.mjs writes its data (pictures_data.*) from
#                   pictures/art/ when that changed (Node).
#
# The toolchain: xPack's riscv-none-elf-gcc 14 (https://xpack-dev-tools.github.io/riscv-none-elf-gcc-xpack/).
# On the PATH it is found; otherwise give its prefix: make TOOLCHAIN=/path/to/bin/riscv-none-elf-

XPACK := $(HOME)/.local/xPacks/riscv-none-elf-gcc/xpack-riscv-none-elf-gcc-14.2.0-3/bin/
TOOLCHAIN ?= $(if $(shell command -v riscv-none-elf-gcc 2>/dev/null),,$(XPACK))riscv-none-elf-
CC  := $(TOOLCHAIN)gcc
CXX := $(TOOLCHAIN)g++
OBJCOPY := $(TOOLCHAIN)objcopy
OBJDUMP := $(TOOLCHAIN)objdump
SIZE := $(TOOLCHAIN)size

# The games go behind our bootloader (BOOT=1, the default)
BOOT ?= 1
ifeq ($(filter 0 1,$(BOOT)),)
$(error BOOT=0 for the games from 0 with no bootloader, or leave it out)
endif
PICTURES ?= 0
ifeq ($(filter 0 1,$(PICTURES)),)
$(error PICTURES=1 for the Pictures firmware, or leave it out)
endif
ifeq ($(PICTURES)|$(BOOT),1|0)
$(error PICTURES=1 goes behind the bootloader (BOOT=1))
endif
# The KC API: the table a game file calls and the library of game files, in every build behind the bootloader
# but Pictures, a firmware of its own.
KC_API ?= $(if $(filter 1,$(PICTURES)),0,$(BOOT))
ifeq ($(KC_API)|$(PICTURES),1|1)
$(error PICTURES=1 is a firmware of its own, without the KC API)
endif
ifeq ($(filter 0 1,$(KC_API)),)
$(error KC_API=0 for the system without the KC API, or leave it out)
endif
ifeq ($(KC_API)|$(BOOT),1|0)
$(error KC_API=1 is for the games behind the bootloader (BOOT=1))
endif
# The stock games as game files of the library, not linked into the system (the default with the KC API)
STOCK_LIB ?= $(KC_API)
ifeq ($(filter 0 1,$(STOCK_LIB)),)
$(error STOCK_LIB=1 for the stock games as game files, or leave it out)
endif
ifeq ($(STOCK_LIB)|$(KC_API),1|0)
$(error STOCK_LIB=1 needs the KC API (KC_API=1)))
endif
# Pictures has no radio
ifeq ($(PICTURES),1)
RADIO := 0
endif
RADIO ?= 1
ifeq ($(filter 0 1,$(RADIO)),)
$(error RADIO=0 for the image without the radio, or leave it out)
endif
RADIO_DIR := $(if $(filter 1,$(PICTURES)),pictures,$(if $(filter 0,$(RADIO)),noradio))
# The bootloader's build (rules below), which the full image takes
BL_BUILD := build/bootloader
BL_BIN := $(BL_BUILD)/kcboot.bin
# The updater's build (rules below), which the images behind the bootloader carry
UPD_BUILD := build/updater
UPD_BIN := $(UPD_BUILD)/kcupd.bin
BUILD := build$(if $(RADIO_DIR),/$(RADIO_DIR))$(if $(filter 0,$(BOOT)),/noboot)$(if $(filter 0|1|,$(KC_API)|$(BOOT)|$(filter 1,$(PICTURES))),/nolib)$(if $(filter 0|1,$(STOCK_LIB)|$(KC_API)),/linked)
FINAL := $(BUILD)/kcusb
# STOCK_LIB: the system alone is built into system/, and kcusb.* is the system with the games (rules below)
TARGET := $(BUILD)$(if $(filter 1,$(STOCK_LIB)),/system)/kcusb

STOCK_GEN := $(if $(filter 1,$(STOCK_LIB)),$(BUILD)/stocktable.S $(BUILD)/stockabi.h)
SRCS := $(filter-out src/radio_phy.cpp,$(wildcard src/*.cpp)) $(if $(filter 1,$(STOCK_LIB) $(PICTURES)),src/games/registry.cpp,$(wildcard src/games/*.cpp))
# In every build: src/start.S, the vector table and the reset up to main() (src/ch592.ld places them), and
# src/libc.c, the C library functions the firmware calls (memset/memcpy from RAM, a word at a time).
OBJS = $(patsubst src/%.cpp,$(BUILD)/%.o,$(SRCS)) $(BUILD)/start.o $(BUILD)/libc.o $(EXTRA_OBJS) $(RADIO_OBJS) $(BLOB_OBJ) $(if $(filter 1,$(STOCK_LIB)),$(BUILD)/stocktable.o)
# BOOT=1: the bootloader's binary, linked in front of the games (src/kcboot_blob.S),
# and the updater's, in their flash (src/updater_blob.S): the link's UPDATE
BLOB_OBJ := $(if $(filter 1,$(BOOT)),$(BUILD)/kcboot_blob.o $(BUILD)/updater_blob.o)
HDRS := $(STOCK_GEN) $(wildcard src/*.h) $(wildcard src/games/*.h) updater/updater.h $(wildcard pictures/*.h)
# Our linker script (src/ch592.ld): the games from 0 link with it as it is
BASE_LD := src/ch592.ld
# BOOT=1: from 0x4000, the image header at 0x4100, the bootloader at 0 (tools/boot_ld.py)
LDSCRIPT := $(if $(filter 1,$(BOOT)),$(BUILD)/ch592-app$(if $(filter 1,$(KC_API)),-kc).ld,$(BASE_LD))

# The Pictures firmware: pictures/ in place of the menu and the games (main.cpp never gets past pictures::run()),
# with the USB link (below).
ifeq ($(PICTURES),1)
EXTRA_INC := -Ipictures
EXTRA_OBJS := $(BUILD)/pictures.o $(BUILD)/album.o $(BUILD)/show.o $(BUILD)/marquee.o $(BUILD)/pictures_data.o
endif

# The USB core and its serial port (src/usbdev.cpp, src/usbcdc.cpp), and on it the USB link to KC Studio
# (src/usblink.h)
LINK_DEFS := -DKC_USB=1 -DKC_USB_LINK=1
# The radio: src/radio_phy.cpp, the driver. src/radio.cpp and src/link.cpp are in every build but compile their
# radio parts only with KC_RADIO, so a build without the radio has none of it.
ifeq ($(RADIO),1)
RADIO_OBJS := $(BUILD)/radio_phy.o
endif

ARCH := -march=rv32imac_zicsr_zifencei -mabi=ilp32
DEFS := $(if $(filter 1,$(RADIO)),-DKC_RADIO=1) $(if $(filter 1,$(BOOT)),-DKC_BOOT=1) $(if $(filter 1,$(KC_API)),-DKC_API=1) \
  $(if $(filter 1,$(STOCK_LIB)),-DKC_STOCK_LIB=1) $(if $(filter 1,$(PICTURES)),-DKC_PICTURES=1) $(LINK_DEFS) $(EXTRA_DEFS)
COMMON := $(ARCH) $(DEFS) -Os -g -flto -ffunction-sections -fdata-sections \
  -msmall-data-limit=8 -fno-tree-loop-distribute-patterns -fsigned-char \
  -Wall -I. -Isrc -Isrc/games -Iupdater -I$(BUILD) $(EXTRA_INC)
# no-tree-loop-distribute-patterns: never turn a loop into a memset/memcpy
# call, which would run from flash inside the RAM-only flash routines.
CFLAGS := $(COMMON) -std=gnu11
CXXFLAGS := $(COMMON) -std=gnu++17 -fno-exceptions -fno-rtti \
  -fno-threadsafe-statics -fno-use-cxa-atexit
# _eusrstack: the stack's top, 64 bytes under the end of the 26 KB of RAM (src/keep.h's area)
LDFLAGS := $(ARCH) -flto=auto -Os -nostdlib -T $(LDSCRIPT) -Wl,--gc-sections -Wl,--defsym=_eusrstack=0x200067C0 \
  -Wl,-Map=$(TARGET).map -Wl,--print-memory-usage

all: $(FINAL).bin

$(BUILD):
	mkdir -p $(BUILD) $(BUILD)/games $(BUILD)/system

$(BUILD)/stocktable.S $(BUILD)/stockabi.h: src/stockabi.txt tools/stock_abi.py src/kcabi.h | $(BUILD)
	python3 tools/stock_abi.py table $(BUILD)

$(BUILD)/stocktable.o: $(BUILD)/stocktable.S | $(BUILD)
	$(CC) $(ARCH) -c $< -o $@

$(BUILD)/ch592-app.ld: $(BASE_LD) tools/boot_ld.py | $(BUILD)
	python3 tools/boot_ld.py app $< $@

$(BUILD)/ch592-app-kc.ld: $(BASE_LD) tools/boot_ld.py src/kcabi.h | $(BUILD)
	python3 tools/boot_ld.py app-kc $< $@

$(BUILD)/%.o: src/%.cpp $(HDRS) | $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/start.o: src/start.S | $(BUILD)
	$(CC) $(ARCH) -c $< -o $@

$(BUILD)/pictures.o $(BUILD)/album.o $(BUILD)/show.o $(BUILD)/marquee.o $(BUILD)/pictures_data.o: $(BUILD)/%.o: pictures/%.cpp pictures/pictures_data.h $(HDRS) | $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@

# The Pictures firmware's data, from its art (committed, so a build needs Node only after the art changed)
# (make 3.81 has no grouped targets: the header follows the .cpp)
pictures/pictures_data.cpp: pictures/gen.mjs pictures/art/pictures.mjs pictures/art/tunes.mjs pictures/art/uids.json
	node pictures/gen.mjs
	touch pictures/pictures_data.h pictures/pictures_data.cpp
pictures/pictures_data.h: pictures/pictures_data.cpp ;

# no LTO: what nothing calls is left out, and what the compiler calls on its own is always there
$(BUILD)/libc.o: src/libc.c | $(BUILD)
	$(CC) $(filter-out -flto,$(CFLAGS)) -c $< -o $@

$(BUILD)/kcboot_blob.o: src/kcboot_blob.S $(BL_BIN) | $(BUILD)
	$(CC) $(ARCH) -DKCBOOT_BIN='"$(BL_BIN)"' -c $< -o $@

$(BUILD)/updater_blob.o: src/updater_blob.S $(UPD_BIN) | $(BUILD)
	$(CC) $(ARCH) -DKCUPD_BIN='"$(UPD_BIN)"' -c $< -o $@

# BOOT=1: the header sealed in the ELF itself (length, sum and commit, and
# the end word, tools/kc_image.py), so the ELF, the .bin and the .hex all carry it.
$(TARGET).elf: $(OBJS) $(LDSCRIPT) $(if $(filter 1,$(BOOT)),tools/kc_image.py) tools/ram_calls.py
	$(CXX) $(OBJS) $(LDFLAGS) -lgcc -o $@
	TOOLCHAIN=$(TOOLCHAIN) python3 tools/ram_calls.py $@ --quiet || (rm -f $@; false)
ifeq ($(BOOT),1)
	$(OBJCOPY) -O binary $@ $(BUILD)/unsealed.bin
	python3 tools/kc_image.py header $(BUILD)/unsealed.bin $(BUILD)/header.bin $(BUILD)/end.bin
	$(OBJCOPY) --update-section .kc_header=$(BUILD)/header.bin --update-section .kc_end=$(BUILD)/end.bin $@
	rm -f $(BUILD)/unsealed.bin $(BUILD)/header.bin $(BUILD)/end.bin
endif

$(TARGET).bin: $(TARGET).elf
	$(OBJCOPY) -O binary $< $@
	$(OBJCOPY) -O ihex $< $(TARGET).hex
	$(OBJDUMP) -d -S $< > $(TARGET).lst
	$(SIZE) $<
ifeq ($(BOOT),1)
	python3 tools/kc_image.py uf2 $@ $(TARGET).uf2
	python3 tools/kc_image.py check $@
	python3 tools/kc_image.py check $(TARGET).uf2
endif

# --- the stock games as game files (STOCK_LIB=1) ------------------------------------------------------------
# kcusb.bin / .uf2 / .hex / .elf: the system (system/kcusb.*) with the games' files placed from KC_LIB_BASE in the
# menu's order (stockgames/games.txt); the ELF is the system's with the games' segments and symbols (for the simulator).
ifeq ($(STOCK_LIB),1)
STOCK_DIR := $(BUILD)/stockgames

stockgames:
	TOOLCHAIN=$(TOOLCHAIN) python3 tools/stock_games.py $(STOCK_DIR) --radio $(RADIO)

$(FINAL).bin: $(TARGET).bin stockgames tools/kc_game.py tools/elf_merge.py
	python3 tools/stock_abi.py check $(TARGET).elf
	python3 tools/kc_game.py image $(TARGET).bin $$(sed 's|.*/||; s|^|$(STOCK_DIR)/|' $(STOCK_DIR)/stock.list) $@
	python3 tools/kc_game.py uf2 $(TARGET).uf2 $$(sed 's|.*/||; s|^|$(STOCK_DIR)/|' $(STOCK_DIR)/stock.list) $(FINAL).uf2
	python3 tools/elf_merge.py $(TARGET).elf $(STOCK_DIR) $(FINAL).elf
	$(OBJCOPY) -I binary -O ihex $@ $(FINAL).hex
	python3 tools/kc_image.py check $@
	python3 tools/kc_image.py check $(FINAL).uf2
endif

# --- the bootloader (boot/) ---------------------------------------------------------------------------------
# Its own build, with LTO as the games': the drive's code goes to RAM by attribute (DRIVE, boot/ram.h;
# USBDEV_FAST/USBDEV_CODE, src/usbdev.h; the .drive section, tools/boot_ld.py), as LTO's partitions lose the
# object files' names; the C library functions without LTO, as the games'. The same start-up (src/start.S), C
# library functions (src/libc.c), flash commands (src/flashctl.cpp) and USB core (src/usbdev.cpp, the drive its
# class: boot/usbmsc.cpp) as the games, the first 16 KB of the flash.

BL_SRCS := $(wildcard boot/*.cpp)
BL_OBJS := $(patsubst boot/%.cpp,$(BL_BUILD)/%.o,$(BL_SRCS)) $(BL_BUILD)/flashctl.o $(BL_BUILD)/usbdev.o $(BL_BUILD)/start.o $(BL_BUILD)/libc.o
# The code's flags again at the link, where LTO makes the code (a function's own options travel with it,
# the target's needn't).
BL_CODEGEN := -Os -g -flto -ffunction-sections -fdata-sections -msmall-data-limit=0 -fno-tree-loop-distribute-patterns -fsigned-char
BL_COMMON := $(ARCH) -DKC_BOOTLOADER=1 -DKC_USB=1 $(BL_CODEGEN) \
  -Wall -Wextra -Wno-unused-parameter -I. -Isrc -Iboot
BL_LDFLAGS := $(ARCH) $(filter-out -flto,$(BL_CODEGEN)) -flto=auto -nostdlib -T $(BL_BUILD)/boot.ld -Wl,--gc-sections \
  -Wl,--defsym=_eusrstack=0x200067C0 -Wl,-Map=$(BL_BUILD)/kcboot.map -Wl,--print-memory-usage
BL_HDRS := $(wildcard boot/*.h) src/kcboot.h src/kcrom.h src/board.h src/board_id.h src/chip.h src/ch592.h src/sys.h \
  src/flashctl.h src/usbdev.h src/version.h

bootloader: $(BL_BIN)

$(BL_BUILD):
	mkdir -p $(BL_BUILD)

$(BL_BUILD)/boot.ld: src/ch592.ld tools/boot_ld.py | $(BL_BUILD)
	python3 tools/boot_ld.py boot $< $@

$(BL_BUILD)/%.o: boot/%.cpp $(BL_HDRS) | $(BL_BUILD)
	$(CXX) $(BL_COMMON) -std=gnu++17 -fno-exceptions -fno-rtti -fno-threadsafe-statics -fno-use-cxa-atexit -c $< -o $@

$(BL_BUILD)/flashctl.o $(BL_BUILD)/usbdev.o: $(BL_BUILD)/%.o: src/%.cpp $(BL_HDRS) | $(BL_BUILD)
	$(CXX) $(BL_COMMON) -std=gnu++17 -fno-exceptions -fno-rtti -fno-threadsafe-statics -fno-use-cxa-atexit -c $< -o $@

$(BL_BUILD)/start.o: src/start.S | $(BL_BUILD)
	$(CC) $(ARCH) -c $< -o $@

# no LTO, as the games' (above)
$(BL_BUILD)/libc.o: src/libc.c | $(BL_BUILD)
	$(CC) $(filter-out -flto,$(BL_COMMON)) -std=gnu11 -c $< -o $@

$(BL_BUILD)/kcboot.elf: $(BL_OBJS) $(BL_BUILD)/boot.ld tools/ram_calls.py
	$(CXX) $(BL_OBJS) $(BL_LDFLAGS) -lgcc -o $@
	TOOLCHAIN=$(TOOLCHAIN) python3 tools/ram_calls.py $@ --quiet || (rm -f $@; false)

$(BL_BIN): $(BL_BUILD)/kcboot.elf
	$(OBJCOPY) -O binary $< $@
	$(OBJDUMP) -d -S $< > $(BL_BUILD)/kcboot.lst
	$(SIZE) $<

# --- the updater (updater/, updater/updater.h) --------------------------------------------------------------
# Its own build, as the bootloader's: no LTO, no start.S (updater.ld, main.cpp's _start), linked at KCUPD_BASE in
# RAM. The bootloader's drive writer, flash window and pictures, the games' flash commands (src/flashctl.cpp) and
# their USB port polled (src/usbdev.cpp and src/usbcdc.cpp, KC_UPDATER).

UPD_SRCS := updater/main.cpp updater/stream.cpp boot/uf2.cpp boot/flash.cpp boot/leds.cpp src/flashctl.cpp src/usbdev.cpp src/usbcdc.cpp
UPD_OBJS := $(addprefix $(UPD_BUILD)/,$(notdir $(UPD_SRCS:.cpp=.o)))
UPD_COMMON := $(ARCH) -DKC_UPDATER=1 \
  -DKC_USB=1 -DKC_USB_LINK=1 -DKC_BOOT=1 -Os -g -ffunction-sections -fdata-sections -msmall-data-limit=0 \
  -fno-tree-loop-distribute-patterns -ffreestanding -fsigned-char -fno-asynchronous-unwind-tables -fno-unwind-tables \
  -Wall -Wextra -Wno-unused-parameter -I. -Isrc -Iboot -Iupdater
UPD_HDRS := $(wildcard updater/*.h) $(wildcard boot/*.h) src/usbcdc.h src/usbdev.h src/flashctl.h src/kcboot.h src/board.h src/board_id.h \
  src/chip.h src/ch592.h src/sys.h src/hw.h src/version.h

updater: $(UPD_BIN)

$(UPD_BUILD):
	mkdir -p $(UPD_BUILD)

$(UPD_BUILD)/%.o: updater/%.cpp $(UPD_HDRS) | $(UPD_BUILD)
	$(CXX) $(UPD_COMMON) -std=gnu++17 -fno-exceptions -fno-rtti -fno-threadsafe-statics -fno-use-cxa-atexit -c $< -o $@
$(UPD_BUILD)/%.o: boot/%.cpp $(UPD_HDRS) | $(UPD_BUILD)
	$(CXX) $(UPD_COMMON) -std=gnu++17 -fno-exceptions -fno-rtti -fno-threadsafe-statics -fno-use-cxa-atexit -c $< -o $@
$(UPD_BUILD)/usbcdc.o $(UPD_BUILD)/usbdev.o $(UPD_BUILD)/flashctl.o: $(UPD_BUILD)/%.o: src/%.cpp $(UPD_HDRS) | $(UPD_BUILD)
	$(CXX) $(UPD_COMMON) -std=gnu++17 -fno-exceptions -fno-rtti -fno-threadsafe-statics -fno-use-cxa-atexit -c $< -o $@

# Checked after the link (tools/kc_image.py updater): the header the games read, where they expect it.
$(UPD_BIN): $(UPD_OBJS) updater/updater.ld tools/kc_image.py tools/ram_calls.py
	$(CXX) $(UPD_OBJS) $(ARCH) -Os -nostdlib -T updater/updater.ld -Wl,--gc-sections \
	  -Wl,-Map=$(UPD_BUILD)/kcupd.map -Wl,--print-memory-usage -lgcc -o $(UPD_BUILD)/kcupd.elf
	TOOLCHAIN=$(TOOLCHAIN) python3 tools/ram_calls.py $(UPD_BUILD)/kcupd.elf --quiet || (rm -f $(UPD_BUILD)/kcupd.elf; false)
	$(OBJCOPY) -O binary -j .image $(UPD_BUILD)/kcupd.elf $@
	$(OBJDUMP) -d -S $(UPD_BUILD)/kcupd.elf > $(UPD_BUILD)/kcupd.lst
	$(SIZE) $(UPD_BUILD)/kcupd.elf
	python3 tools/kc_image.py updater $@

# The ROM path (tools/wch_flash.py): it waits for WCH's ROM bootloader (hold B, plug in USB), writes, verifies,
# restarts, and exits. kcusb.bin is the whole flash from 0 (bootloader + games): the ROM path erases from address 0.
FLASH_WAIT ?= 180
flash: $(FINAL).bin
	python3 tools/wch_flash.py $(FINAL).bin --jumped --wait $(FLASH_WAIT)

# --- host tests ---------------------------------------------------------------------------------------------

HOST_CXX ?= c++
# The bootloader's portable parts (the drive's writer, disk, mass storage and pictures) run in the host tests
# too (test/test_boot.cpp); KC_BOOT=1 so Down + USB's hand-off is tested.
BL_HOST_SRCS := boot/uf2.cpp boot/ghostfat.cpp boot/msc.cpp boot/leds.cpp updater/stream.cpp
# the host tests link the games in, whatever STOCK_LIB says
HOST_SRCS := $(filter-out src/hw_ch592.cpp src/main.cpp src/radio_phy.cpp,$(wildcard src/*.cpp) $(wildcard src/games/*.cpp)) \
  $(BL_HOST_SRCS) $(wildcard test/*.cpp)
HOST_FLAGS := -std=gnu++17 -g -O1 -DKC_HOST -DKC_STOCK_LIB=0 -DKC_RADIO=1 -DKC_BOOT=1 -DKC_USB_LINK=1 $(if $(filter 1,$(KC_API)),-DKC_API=1) \
  -Itest -Isrc -Isrc/games -Iboot -Iupdater -fsigned-char \
  -Wall -fsanitize=address,undefined -fno-sanitize-recover=undefined

$(BUILD)/host_tests: $(HOST_SRCS) $(HDRS) test/*.h $(wildcard boot/*.h) $(wildcard updater/*.h) | $(BUILD)
	$(HOST_CXX) $(HOST_FLAGS) $(HOST_SRCS) -o $@

test: $(BUILD)/host_tests
	$(BUILD)/host_tests $(T)

# A host tool (tools/level_dump.cpp): the host tests' sources and flags, no sanitizers, the tool's own main
# (test_main.cpp's renamed): make build/host/level_dump. tools/level_dump.sh runs it.
HOST_TOOL_FLAGS := $(filter-out -fsanitize% -fno-sanitize%,$(HOST_FLAGS)) -w
$(BUILD)/host/%: tools/%.cpp $(HOST_SRCS) $(HDRS) test/*.h $(wildcard boot/*.h) $(wildcard updater/*.h)
	mkdir -p $(BUILD)/host
	$(HOST_CXX) $(HOST_TOOL_FLAGS) -Dmain=host_tests_main -c test/test_main.cpp -o $(BUILD)/host/test_main.o
	$(HOST_CXX) $(HOST_TOOL_FLAGS) $(filter-out test/test_main.cpp,$(HOST_SRCS)) $(BUILD)/host/test_main.o $< -o $@

clean:
	rm -rf build

.PHONY: all flash test clean bootloader updater stockgames
