#!/usr/bin/env python3
"""stock_abi.py — the stock games' calls into the system, made from src/stockabi.txt.

  stock_abi.py table OUT_DIR   OUT_DIR/stocktable.S (the system's: .word <symbol> per entry, kc_stock_table) and
                               OUT_DIR/stockabi.h (KC_STOCK_COUNT)
  stock_abi.py thunks OUT.S    a game file's stubs: __kcthunk_<n> loads the table's address from KC_API_PTR (0x4120),
                               then entry `stock` of it, then that entry n, and jumps. Absolute addresses: nothing to relocate
  stock_abi.py rename OUT.txt  the objcopy --redefine-syms map of the game objects: <mangled> __kcthunk_<n>
  stock_abi.py index SYMBOL    the entry's number
  stock_abi.py check ELF       every entry is a function of the system's ELF (nm type T/t/W): a variable there
                               (engine::twoDraw until 2026-11-26) links, but the game's stores to it land on the
                               stub in flash and the system never sees them. Exits 1 naming it

The stubs are named by index, not by the function, so a game object linked beside the system (the simulator's
merged symbols) never meets the system's own. A `.reserved` line keeps its number with nothing behind it (the table
holds 0, no stub, no rename). One-shot: reads, writes, exits.
"""
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.join(HERE, "..", "src")


RESERVED = ".reserved"
# the toolchain's prefix: the Makefile's TOOLCHAIN, else xPack's usual place, else riscv-none-elf- on the PATH
_XPACK = os.path.expanduser("~/.local/xPacks/riscv-none-elf-gcc/xpack-riscv-none-elf-gcc-14.2.0-3/bin/riscv-none-elf-")
NM = (os.environ.get("TOOLCHAIN") or (_XPACK if os.path.exists(_XPACK + "nm") else "riscv-none-elf-")) + "nm"


def symbols():
    out = []
    for line in open(os.path.join(SRC, "stockabi.txt")):
        line = line.split("#")[0].strip()
        if line:
            out.append(line)
    named = [s for s in out if s != RESERVED]
    if len(set(named)) != len(named):
        sys.exit("stockabi.txt: a symbol twice: " + ", ".join(s for s in set(named) if named.count(s) > 1))
    return out


def abi():
    text = open(os.path.join(SRC, "kcabi.h")).read()
    return {k: int(v, 0) for k, v in re.findall(r"#define (KC_\w+) KC_N\((0x[0-9A-Fa-f]+|\d+)\)", text)}


def field_offset():
    """KcApi::stock's byte offset: the two words, then every function pointer before it (kcabi.h)."""
    text = open(os.path.join(SRC, "kcabi.h")).read()
    body = text[text.index("struct KcApi {"):text.index("const void* const* stock;")]
    entries = len(re.findall(r"\(\*\w+\)\(", body))
    return 4 * (2 + entries)


def main():
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    cmd, arg = sys.argv[1], sys.argv[2]
    syms = symbols()
    if cmd == "table":
        os.makedirs(arg, exist_ok=True)
        with open(os.path.join(arg, "stocktable.S"), "w") as f:
            f.write("/* made by tools/stock_abi.py from src/stockabi.txt */\n"
                    "  .section .rodata.kcstock, \"a\"\n  .balign 4\n  .globl kc_stock_table\n")
            for s in syms:  # weak: the two-player calls don't exist in a build without the radio (nobody calls them: no TENNIS FOR TWO)
                if s != RESERVED:
                    f.write(f"  .weak {s}\n")
            f.write("kc_stock_table:\n")
            for s in syms:
                f.write("  .word 0\n" if s == RESERVED else f"  .word {s}\n")
        with open(os.path.join(arg, "stockabi.h"), "w") as f:
            f.write(f"/* made by tools/stock_abi.py from src/stockabi.txt */\n#define KC_STOCK_COUNT {len(syms)}u\n"
                    "extern \"C\" const void* const kc_stock_table[];\n")
    elif cmd == "thunks":
        a = abi()
        off = field_offset()
        with open(arg, "w") as f:
            f.write("/* made by tools/stock_abi.py: a game file's stubs into the system's stock table (KcApi::stock) */\n")
            for i in range(len(syms)):
                if syms[i] == RESERVED:
                    continue
                f.write(f"  .section .text.kcthunk{i}, \"ax\"\n  .balign 4\n  .globl __kcthunk_{i}\n__kcthunk_{i}:\n"
                        f"  lui t0, %hi({a['KC_API_PTR']:#x})\n  lw t0, %lo({a['KC_API_PTR']:#x})(t0)\n"
                        f"  lw t0, {off}(t0)\n  lw t0, {4 * i}(t0)\n  jr t0\n")
    elif cmd == "rename":
        with open(arg, "w") as f:
            for i, s in enumerate(syms):
                if s != RESERVED:
                    f.write(f"{s} __kcthunk_{i}\n")
    elif cmd == "index":
        print(syms.index(arg))
    elif cmd == "check":
        import subprocess
        types = {}
        for line in subprocess.run([NM, arg], capture_output=True, text=True, check=True).stdout.splitlines():
            p = line.split()
            if len(p) == 3:
                types[p[2]] = p[1]
        # weak and missing: a two-player call in a build without the radio (no TENNIS FOR TWO calls it)
        bad = [f"{s} ({types[s]})" for s in syms if s != RESERVED and s in types and types[s] not in "TtWw"]
        if bad:
            sys.exit("stockabi.txt lists variables, not functions (a game's store would land on its stub, in flash;"
                     " put them in kcabi.h's KcShared): " + ", ".join(bad))
    else:
        sys.exit(__doc__)


if __name__ == "__main__":
    main()
