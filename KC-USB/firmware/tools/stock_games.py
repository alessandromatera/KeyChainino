#!/usr/bin/env python3
"""stock_games.py — the stock games built as game files of the library.

  stock_games.py OUT_DIR [--radio 0|1] [--only NAME ...] [--jobs N]

For each row of stockgames/games.txt: src/games/game_*.cpp as it stands (the same headers, the same code as
the system links in for the host tests and the `nolib` build) compiled with GCC, with stockgames/wrap.cpp (the
header: KcGame format 2) and the stubs (thunks.S, from src/stockabi.txt) linked on its own three times (at
KC_LINK_BASE, 4 KB above, 56 KB below: tools/kc_game.py fixups turns the three into the fix-ups) into
OUT_DIR/<NAME>.kcg, with <NAME>.elf (the link at KC_LINK_BASE, for the symbols) and OUT_DIR/stock.list, the
.kcg files' names in the menu's order, beside the list (bare names since 2026-11-26: build/ syncs between
Macs with different home folders, and an absolute path from one is missing on the other; readers take each
line's last part, so a list from before still reads). A game is rebuilt only when it, a header, the tools or the flags changed.
One-shot: builds, exits.
"""
import concurrent.futures
import hashlib
import os
import re
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
FW = os.path.abspath(os.path.join(HERE, ".."))
sys.path.insert(0, HERE)
import kc_game  # noqa: E402

X = os.path.expanduser("~/.local/xPacks/riscv-none-elf-gcc/xpack-riscv-none-elf-gcc-14.2.0-3")
T = os.environ.get("TOOLCHAIN") or X + "/bin/riscv-none-elf-"  # the Makefile's TOOLCHAIN, or xPack's
ARCH = ["-march=rv32imac_zicsr_zifencei", "-mabi=ilp32"]
A = kc_game.A
UP, DOWN = kc_game.UP, kc_game.DOWN

def rows():
    out = []
    for line in open(os.path.join(FW, "stockgames", "games.txt")):
        line = line.split("#")[0].strip()
        if not line:
            continue
        f = line.split()
        name, src, gdef, slot, kind, keep, tag, item = f
        out.append(dict(name=name, src=src, gdef=gdef, slot=int(slot), kind={"GAME": 0, "TOOL": 1, "TWO": 2}[kind],
                        keep=0 if keep == "-" else int(keep), tag=0 if tag == "-" else int(tag, 0),
                        item=0xFF if item == "-" else int(item)))
    return out

def run(cmd, **kw):
    r = subprocess.run(cmd, capture_output=True, text=True, **kw)
    if r.returncode:
        sys.exit(f"{' '.join(cmd[:3])} ...: {r.stdout}{r.stderr}")
    return r

def tree_stamp():
    """The newest change among everything a game's build depends on."""
    newest = 0
    for sub in ("src", "stockgames", "updater"):
        for root, _, files in os.walk(os.path.join(FW, sub)):
            for f in files:
                if f.endswith((".h", ".cpp", ".c", ".S", ".in", ".txt")):
                    newest = max(newest, os.path.getmtime(os.path.join(root, f)))
    for f in ("tools/stock_games.py", "tools/stock_abi.py", "tools/kc_game.py"):
        newest = max(newest, os.path.getmtime(os.path.join(FW, f)))
    return newest

def build_one(g, out, flags, thunks_o, rename):
    n = g["name"]
    d = os.path.join(out, "obj", n)
    os.makedirs(d, exist_ok=True)
    kcg = os.path.join(out, n + ".kcg")
    defs = [f"-DSTOCK_NAME=\"{n.replace('_', ' ')}\"", f"-DSTOCK_DEF={g['gdef']}", f"-DSTOCK_KIND={g['kind']}", f"-DSTOCK_SLOT={g['slot']}",
            f"-DSTOCK_STATE={g['tag']}", f"-DSTOCK_ITEM={g['item']}"]
    # game_tennis.cpp holds two games: the other's GameDef (and its code) is left out of this file by the linker's --gc-sections
    run([T + "g++"] + flags + ["-c", os.path.join(FW, "src", "games", g["src"]), "-o", d + "/game.o"], cwd=FW)
    run([T + "g++"] + flags + defs + ["-c", os.path.join(FW, "stockgames", "wrap.cpp"), "-o", d + "/wrap.o"], cwd=FW)
    run([T + "objcopy", "--redefine-syms=" + rename, d + "/game.o"])
    scripts = {}
    for tag, at in (("", A["KC_LINK_BASE"]), ("up", UP), ("down", DOWN)):
        ld = f"{d}/stock{tag}.ld"
        run([T + "gcc", "-E", "-P", "-x", "c", f"-I{FW}/src", f"-DKC_LINK_AT={at:#x}", f"-DKC_KEEP_AT={g['keep']}",
             os.path.join(FW, "stockgames", "kc_stock.ld.in"), "-o", ld])
        elf = f"{d}/game{tag}.elf"
        run([T + "g++"] + ARCH + ["-nostdlib", "-nostartfiles", "-T", ld, "-Wl,--gc-sections", f"-Wl,-Map={d}/game{tag}.map",
                                  d + "/game.o", d + "/wrap.o", thunks_o, "-lgcc", "-o", elf])
        run([T + "objcopy", "-O", "binary", elf, f"{d}/game{tag}.bin"])
        scripts[tag] = f"{d}/game{tag}.bin"
    r = run([sys.executable, os.path.join(HERE, "kc_game.py"), "fixups", scripts[""], scripts["up"], scripts["down"], kcg])
    run(["cp", f"{d}/game.elf", os.path.join(out, n + ".elf")])
    c = run([sys.executable, os.path.join(HERE, "kc_game.py"), "check", kcg])
    return c.stdout.strip()

def main():
    args = sys.argv[1:]
    if not args or args[0].startswith("-"):
        sys.exit(__doc__)
    out = os.path.abspath(args[0])
    radio, only, jobs = "1", [], os.cpu_count() or 4
    i = 1
    while i < len(args):
        if args[i] == "--radio":
            radio = args[i + 1]; i += 2
        elif args[i] == "--jobs":
            jobs = int(args[i + 1]); i += 2
        elif args[i] == "--only":
            only = args[i + 1:]; break
        else:
            sys.exit(__doc__)
    os.makedirs(out, exist_ok=True)
    # the stubs and the rename map, from the ABI list
    thunks_s, thunks_o, rename = out + "/thunks.S", out + "/thunks.o", out + "/rename.txt"
    run([sys.executable, os.path.join(HERE, "stock_abi.py"), "thunks", thunks_s])
    run([sys.executable, os.path.join(HERE, "stock_abi.py"), "rename", rename])
    run([T + "gcc"] + ARCH + ["-c", thunks_s, "-o", thunks_o])
    flags = ARCH + [
                    "-DKC_BOOT=1", "-DKC_USB_LINK=1", "-DKC_API=1", "-DKC_STOCK_LIB=1", "-DKC_STOCK_FILE=1"]
    if radio == "1":
        flags.append("-DKC_RADIO=1")
    flags += ["-Os", "-ffunction-sections", "-fdata-sections", "-msmall-data-limit=0", "-mcmodel=medlow",
              "-fno-tree-loop-distribute-patterns", "-fsigned-char", "-Wall", "-I.", "-Isrc", "-Isrc/games", "-Iupdater",
              "-std=gnu++17", "-fno-exceptions", "-fno-rtti",
              "-fno-threadsafe-statics", "-fno-use-cxa-atexit"]
    stamp = tree_stamp()
    todo, ordered = [], []
    for g in rows():
        if g["gdef"] == "GAME_TENNIS2" and radio != "1":
            continue  # TENNIS FOR TWO needs the radio
        if only and g["name"] not in only:
            continue
        ordered.append(g)
        kcg = os.path.join(out, g["name"] + ".kcg")
        if not os.path.exists(kcg) or os.path.getmtime(kcg) < stamp:
            todo.append(g)
    results = {}
    with concurrent.futures.ThreadPoolExecutor(max_workers=jobs) as ex:
        futs = {ex.submit(build_one, g, out, flags, thunks_o, rename): g["name"] for g in todo}
        for f in concurrent.futures.as_completed(futs):
            results[futs[f]] = f.result()
    for g in ordered:
        if g["name"] in results:
            print(results[g["name"]])
    with open(os.path.join(out, "stock.list"), "w") as f:
        for g in ordered:
            f.write(g["name"] + ".kcg\n")
    print(f"stock games: {len(ordered)} ({len(todo)} built) in {out}")

if __name__ == "__main__":
    main()
