#!/usr/bin/env python3
"""size_report.py — flash and RAM per module of a firmware ELF.

    python3 tools/size_report.py ELF [ELF2] [-n TOP]

A module is a symbol's first namespace (display::, engine::, usbdev:: ...); a name outside any namespace is its
own row (libgcc's __udivdi3, an interrupt handler, memcpy). Columns, in bytes: code and constants in flash, code
in RAM (.highcode, .drive: it takes its flash image too), variables in RAM (with a value or zeroed). With two
ELFs: each module's change from the first to the second. LTO inlines small functions into their callers, so a
module's code is what is left of it after that (the main loop holds much of menu::, input::, engine::).
One-shot: reads the ELF(s), prints, exits.
"""
import os
import re
import subprocess
import sys

BIN = os.environ.get('TOOLCHAIN') or os.path.expanduser(
    '~/.local/xPacks/riscv-none-elf-gcc/xpack-riscv-none-elf-gcc-14.2.0-3/bin/riscv-none-elf-')
RAM_LO, RAM_HI = 0x20000000, 0x20008000
COLS = ('flash', 'ram code', 'ram data')


def modules(elf):
    out = subprocess.run([BIN + 'readelf', '-sW', '-C', elf], capture_output=True, text=True, check=True).stdout
    mods, seen = {}, set()
    for line in out.splitlines():
        p = line.split(None, 7)
        if len(p) != 8 or not p[0].endswith(':') or p[3] not in ('FUNC', 'OBJECT') or p[6] in ('UND', 'ABS'):
            continue
        addr, size, name = int(p[1], 16), int(p[2], 0), p[7]
        if not size or (addr, name) in seen:
            continue
        seen.add((addr, name))
        base = name.replace('(anonymous namespace)', '(anon)')
        if base.startswith('_ZN') or base.startswith('_ZZN'):  # a name readelf left mangled (an LTO clone's)
            m = re.match(r'_Z+N(\d+)', base)
            base = (base[m.end():m.end() + int(m.group(1))] if m else base) + '::'
            base = base.replace('_GLOBAL__N_1', '(anon)')
        base = re.sub(r'\(([^a)][^)]*)?\).*$', '', base)  # no argument list (its types hold :: too)
        mod = base.split('::')[0] if '::' in base else base.split('.')[0]
        ram = RAM_LO <= addr < RAM_HI
        col = 'flash' if not ram else ('ram code' if p[3] == 'FUNC' else 'ram data')
        row = mods.setdefault(mod, dict.fromkeys(COLS, 0))
        row[col] += size
    return mods


def main():
    args = sys.argv[1:]
    top = 40
    if '-n' in args:
        i = args.index('-n')
        top = int(args[i + 1])
        del args[i:i + 2]
    if not args:
        print(__doc__.strip().split('\n\n')[1].strip())
        return 2
    a = modules(args[0])
    b = modules(args[1]) if len(args) > 1 else None
    rows = b if b is not None else a
    total = lambda r: sum(r.values())
    names = sorted(set(a) | set(b or {}), key=lambda m: -total(rows.get(m, dict.fromkeys(COLS, 0))))
    print(f'{"module":28s} ' + ' '.join(f'{c:>9s}' for c in COLS) + ('   change (flash, ram code, ram data)' if b else ''))
    sums = dict.fromkeys(COLS, 0)
    for m in names:
        r = rows.get(m, dict.fromkeys(COLS, 0))
        for c in COLS:
            sums[c] += r[c]
    for m in names[:top]:
        r = rows.get(m, dict.fromkeys(COLS, 0))
        line = f'{m[:28]:28s} ' + ' '.join(f'{r[c]:9d}' for c in COLS)
        if b is not None:
            o = a.get(m, dict.fromkeys(COLS, 0))
            d = [r[c] - o[c] for c in COLS]
            if any(d):
                line += '   ' + ', '.join(f'{x:+d}' for x in d)
        print(line)
    print(f'{"(all, in symbols)":28s} ' + ' '.join(f'{sums[c]:9d}' for c in COLS))
    return 0


if __name__ == '__main__':
    sys.exit(main())
