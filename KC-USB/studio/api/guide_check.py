#!/usr/bin/env python3
"""studio/api/guide_check.py: every piece of code in the code guide (guides/code-guide.md) compiled, so
what a reader copies into KC Studio builds there.

Each ```cpp block in the guide follows a comment that says how to check it:

  <!-- check: file -->     a whole file: compiled as it is (a missing setup() or loop() is added)
  <!-- check: top -->      lines at file level (a constant picture, a struct): put after a GAME() line
  <!-- check: loop -->     statements: put inside loop(), after the top blocks above it and with the
                           names the guide leaves the reader (x, y, light, ...) declared first
  <!-- check: listing -->  a list of calls with their meaning, not code: only each call's name is
                           checked against kc.h

A block with no comment is an error, so a new example can't go in unchecked. Compiled by the host's
clang (with kc.h's stand-in) and, when it is built, KC Studio's own clang (WebAssembly, RISC-V, the
page's compiler), warnings as errors but unused variables.

  python3 guide_check.py [GUIDE.md]   one-shot: prints what fails, exits 0 when all pass
"""
import os, re, subprocess, sys, tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
GUIDE = os.path.join(HERE, "..", "..", "guides", "code-guide.md")
ABI = os.path.join(HERE, "..", "..", "firmware", "src")
XPACK = os.path.expanduser("~/.local/xPacks/riscv-none-elf-gcc/xpack-riscv-none-elf-gcc-14.2.0-3")
LLVM = os.path.expanduser("~/opt/kc-llvm/out/llvm.wasm")
KCC = os.path.join(HERE, "..", "compiler", "kcc.mjs")

# What the guide's fragments name and leave to the reader.
FREE = """int x = 6, y = 6, x0 = 0, y0 = 0, x1 = 11, y1 = 11, width = 3, height = 2, radius = 3, xRight = 11;
int light = FULL, b = BUTTON_A, n = 0;
"""
WARN = ["-Wall", "-Wextra", "-Werror", "-Wno-unused-parameter", "-Wno-unused-variable",
        "-Wno-unused-but-set-variable", "-Wno-unused-const-variable"]
CXXF = ["-std=gnu++17", "-fno-exceptions", "-fno-rtti", "-fsyntax-only"]
ARCH = ["-march=rv32imac_zicsr_zifencei", "-mabi=ilp32"]

def blocks(text):
    """(line, kind, code) for every ```cpp block; kind None when no check comment precedes it."""
    out, lines, i = [], text.split("\n"), 0
    while i < len(lines):
        if lines[i].strip() == "```cpp":
            kind = None
            j = i - 1
            while j >= 0 and not lines[j].strip():
                j -= 1
            m = re.fullmatch(r"<!-- check: (\w+) -->", lines[j].strip()) if j >= 0 else None
            if m:
                kind = m.group(1)
            k = i + 1
            while lines[k].strip() != "```":
                k += 1
            out.append((i + 1, kind, "\n".join(lines[i + 1:k])))
            i = k
        i += 1
    return out

def source(kind, code, tops=""):
    if kind == "file":
        s = code + "\n"
        if not re.search(r"\bvoid setup\s*\(", code):
            s += "void setup() {}\n"
        if not re.search(r"\bvoid loop\s*\(", code):
            s += "void loop() {}\n"
        return s
    if kind == "top":
        return '#include <kc.h>\nGAME("GUIDE");\n' + code + "\nvoid setup() {}\nvoid loop() {}\n"
    if kind == "loop":
        return ('#include <kc.h>\nGAME("GUIDE");\n' + tops + "\n" + FREE + "struct Saved { uint8_t level; uint16_t best; };\n"
                "Saved s = {1, 0};\nvoid setup() {}\nvoid loop() {\n" + code + "\n}\n")
    raise ValueError(kind)

def listing_names(code):
    """The calls a listing names: the identifier before each '(' at a line's start or after spaces."""
    names = set()
    for line in code.split("\n"):
        line = line.split("//")[0]
        for m in re.finditer(r"(?:^|\s)([a-zA-Z_]\w*)\(", line):
            names.add(m.group(1))
    return names

def compilers():
    cs = [("host clang++", ["clang++"] + CXXF + WARN + ["-D_ANSI_SOURCE", "-DKC_STANDIN", "-I" + HERE, "-I" + ABI])]
    if os.path.isfile(LLVM) and os.path.isfile(KCC):  # KCC: not in the public repository
        cs.append(("KC Studio's clang", ["node", "--no-warnings", KCC, "clang++", "--target=riscv32-unknown-elf"] + ARCH
                   + CXXF + WARN + ["-fsigned-char", "-nostdinc", "-isystem", "/usr/include",
                                    "-isystem", os.path.join(XPACK, "riscv-none-elf", "include"), "-I" + HERE, "-I" + ABI]))
    return cs

def main():
    text = open(sys.argv[1] if len(sys.argv) > 1 else GUIDE, encoding="utf-8").read()
    kch = open(os.path.join(HERE, "kc.h"), encoding="utf-8").read()
    bs = blocks(text)
    fails = 0
    cs = compilers()
    os.makedirs(os.path.join(HERE, "build"), exist_ok=True)
    tops = ""
    # inside the folder: KC Studio's clang (WASI) sees only the files under the current directory's tree
    with tempfile.TemporaryDirectory(dir=os.path.join(HERE, "build")) as tmp:
        for line, kind, code in bs:
            where = "code-guide.md:%d" % line
            if kind is None:
                print("%s: no <!-- check: ... --> comment before the block" % where)
                fails += 1
                continue
            if kind == "listing":
                missing = [n for n in sorted(listing_names(code)) if not re.search(r"\b%s\b" % re.escape(n), kch)]
                if missing:
                    print("%s: not in kc.h: %s" % (where, ", ".join(missing)))
                    fails += 1
                continue
            try:
                src = source(kind, code, tops)
                if kind == "top":
                    tops += code + "\n"
            except ValueError:
                print("%s: unknown check '%s'" % (where, kind))
                fails += 1
                continue
            path = os.path.join(tmp, "block%d.cpp" % line)
            open(path, "w", encoding="utf-8").write(src)
            for name, cmd in cs:
                r = subprocess.run(cmd + [path], capture_output=True, text=True, cwd=HERE)
                if r.returncode:
                    print("%s (%s, %s):\n%s" % (where, kind, name, (r.stdout + r.stderr).strip()))
                    fails += 1
    print("%d blocks, %d compilers: %s" % (len(bs), len(cs), "FAIL (%d)" % fails if fails else "PASS"))
    return 1 if fails else 0

if __name__ == "__main__":
    sys.exit(main())
