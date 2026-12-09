# KC-USB simulator (see README.md).
#
#   make              build index.html: the KC-USB's board (board.json) with the stock firmware built in
#                     (../firmware/build/kcusb.bin: make in ../firmware first). KC Studio's simulator is a copy.
#   make test         the firmware on the simulated chip: the games, the bootloader, the USB link with a computer on
#                     the cable, the firmware update over it (needs make RADIO=0 in ../firmware too); then the page in
#                     headless Chrome
#   make test-kcapi   the KC API: game files from the library, every example built with GCC
#                     and run on the simulated board. About 3 minutes.
#   make test-pictures  the Pictures firmware (make PICTURES=1 in ../firmware) seen and heard as a person would, and
#                     its USB link
#   make riscv-tests  the official RISC-V ISA tests on the CPU core (fetched once into test/riscv-tests/)

FIRMWARE ?= ../firmware/build/kcusb.bin

index.html: src/*.mjs src/template.html board.json $(FIRMWARE) tools/build.mjs ../web/src/board-art.mjs ../web/src/kc-game.mjs
	node tools/build.mjs $(FIRMWARE)

test: index.html
	node --test test/firmware.test.mjs test/boot.test.mjs test/usblink.test.mjs test/update.test.mjs
	node test/page-check.mjs

test-kcapi:
	$(MAKE) -C ../firmware
	$(MAKE) -C ../studio/api -s all-examples
	node --test test/kcapi.test.mjs
	node tools/kc_examples.mjs ../studio/api/build/gcc

test-pictures:
	$(MAKE) -s -C ../firmware PICTURES=1
	node --test test/pictures-fw.test.mjs

riscv-tests:
	test/riscv-tests.sh

.PHONY: test riscv-tests test-kcapi test-pictures
