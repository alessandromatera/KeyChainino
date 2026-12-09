#!/bin/sh
# Build the official RISC-V ISA tests (riscv-tests, pinned commit) for the
# simulator's core and run them: rv32ui, rv32um, rv32ua, rv32uc.
#   ./riscv-tests.sh        (from simulator/test)
# The sources are fetched once into riscv-tests/ (not edited).
set -e
cd "$(dirname "$0")"
COMMIT=3df703cd52d5f0d8224e3c50bf03c6cb70efff98
TC=${TOOLCHAIN:-$HOME/.local/xPacks/riscv-none-elf-gcc/xpack-riscv-none-elf-gcc-14.2.0-3/bin/riscv-none-elf-}
if [ ! -d riscv-tests/isa ]; then
  rm -rf riscv-tests
  git init -q riscv-tests
  git -C riscv-tests fetch -q --depth 1 https://github.com/riscv-software-src/riscv-tests "$COMMIT"
  git -C riscv-tests checkout -q FETCH_HEAD
fi
mkdir -p build
for suite in rv32ui rv32um rv32ua rv32uc; do
  for src in riscv-tests/isa/$suite/*.S; do
    name=$suite-$(basename "$src" .S)
    ${TC}gcc -march=rv32imac_zicsr_zifencei -mabi=ilp32 -nostdlib -nostartfiles -static \
      -Ienv -Iriscv-tests/isa/macros/scalar\
      -T env/link.ld "$src" -o "build/$name.elf" 2>/dev/null || echo "skip $name (does not build for RV32IMAC)"
  done
done
node run-riscv-tests.mjs build/*.elf
