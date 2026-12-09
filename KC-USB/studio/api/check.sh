#!/bin/sh
# studio/api/check.sh: checks that kc.h and every example are valid C++ for the host's clang (a
# quick look) and our GCC (make's), warnings as errors; then a
# round of each on the computer against a stand-in for the system (test/kc_host.cpp). Quick: the
# game files themselves are built by the Makefile here and run on the simulated board by
# `make test-kcapi` in simulator/. Last, every piece of code in the code guide (guide_check.py).
#
#   sh check.sh          all three (the page's clang only if ~/opt/kc-llvm/out/llvm.wasm is built)
#
# One-shot: prints what fails, exits 0 when all pass.
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
ABI="$HERE/../../firmware/src"  # kcabi.h
FILES=$(find "$HERE/examples" -name '*.cpp' | sort)
N=$(echo "$FILES" | wc -l | tr -d ' ')
WARN="-Wall -Wextra -Werror -Wno-unused-parameter"
CXXF="-std=gnu++17 -fno-exceptions -fno-rtti -fsyntax-only"
ARCH="-march=rv32imac_zicsr_zifencei -mabi=ilp32"
X="$HOME/.local/xPacks/riscv-none-elf-gcc/xpack-riscv-none-elf-gcc-14.2.0-3"

echo "host clang++: $N examples"
for f in $FILES; do clang++ $CXXF $WARN -D_ANSI_SOURCE -DKC_STANDIN -I"$HERE" -I"$ABI" "$f"; done  # _ANSI_SOURCE: no POSIX wait() etc., as on the KC; KC_STANDIN: no table on a Mac

if [ -x "$X/bin/riscv-none-elf-g++" ]; then
  echo "riscv GCC 14.2 (make's): $N examples"
  for f in $FILES; do "$X/bin/riscv-none-elf-g++" $ARCH $CXXF $WARN -fsigned-char -I"$HERE" -I"$ABI" "$f"; done
else
  echo "riscv GCC: not found at $X (skipped)"
fi

OUT="${TMPDIR:-/tmp}/kc-api-check"
mkdir -p "$OUT"
echo "on the computer: a round each, up to 30 s of random presses, 3 seeds, with the sanitizers:"
for f in $FILES; do
  clang++ -std=gnu++17 -D_ANSI_SOURCE -DKC_STANDIN -g -O1 -fsanitize=address,undefined -fno-sanitize-recover=all -Wno-unused-parameter \
    -I"$HERE" -I"$ABI" "$f" "$HERE/test/kc_host.cpp" -o "$OUT/run"
  for seed in 1 2 3; do "$OUT/run" 1500 $seed; done
done
rm -rf "$OUT"
echo "the code guide's code (guides/code-guide.md):"
python3 "$HERE/guide_check.py"
echo "PASS"
