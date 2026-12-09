#!/usr/bin/env python3
"""ram_calls.py — what the code in RAM reaches in flash, read off an ELF's disassembly.

Two things the CH592 makes matter:
  - while the flash takes a command (flashctl.cpp: an erase, a page program) the CPU can't read it at all, so
    everything that runs then (flashctl's own functions and its idle hook: display::service() and the scan
    step in the games, leds::service() in the bootloader and the updater) must stay in RAM, code and data:
    a jump or a load into flash there hangs or reads garbage. That is the check (exit 1 if it fails);
  - elsewhere a call from RAM into flash only costs time (8.2 cycles a word, 26 a taken branch: RAM code that
    calls into flash on its hot path runs at flash speed there). Listed with --all.

    python3 tools/ram_calls.py ELF [--all] [--quiet] [--root NAME ...]

Run by make after every link of the games, the bootloader and the updater (--quiet: one line, or the
failures); a failure stops the build.

The roots are every RAM function whose name starts with flashctl:: (more with --root, a prefix of the
demangled name). From them the tool follows every call and tail call (jal, j, jalr/jr with objdump's
target) and reports any that leaves RAM, and any flash address formed in them (lui + addi/load/store on the
same register, or auipc's annotated address): a constant table the compiler left in flash. Calls through a
register it can't follow are reported as "indirect". One-shot: reads the ELF, prints, exits.
"""
import os
import re
import subprocess
import sys

# the toolchain's prefix: the Makefile passes its TOOLCHAIN (the xPack's by default, as there)
BIN = os.environ.get('TOOLCHAIN') or os.path.expanduser(
    '~/.local/xPacks/riscv-none-elf-gcc/xpack-riscv-none-elf-gcc-14.2.0-3/bin/riscv-none-elf-')
RAM_LO, RAM_HI = 0x20000000, 0x20008000
FLASH_HI = 0x80000  # CodeFlash 0-0x6FFFF, DataFlash 0x70000-0x77FFF (the ROM's bootloader past it)

# Constants the code forms with lui + addi that are not addresses, though a flash table may lie there: the
# matrix's port A lines (board.h LINE_MASK_A_EXPECTED, 0xFC30), which the scan step forms; in the tree's build
# of 2026-11-28 a table (kcrom::STATE0) came to cover 0xFC30 and the mask read as its address. A real table's
# address is still caught where it's read or written (the load / store check below takes every address).
def _not_addresses():
    here = os.path.dirname(os.path.abspath(__file__))
    with open(os.path.join(here, '..', 'src', 'board.h')) as f:
        m = re.search(r'#define\s+LINE_MASK_A_EXPECTED\s+(0x[0-9A-Fa-f]+)', f.read())
    return {int(m.group(1), 16)} if m else set()


NOT_ADDRESSES = _not_addresses()

REG = r'(zero|ra|sp|gp|tp|t[0-6]|s[0-9]|s1[01]|a[0-7])'
LOADSTORE = re.compile(r'^' + REG + r',(-?\d+)\(' + REG + r'\)$')
ADDI = re.compile(r'^' + REG + r',' + REG + r',(-?\d+)$')
LUI = re.compile(r'^' + REG + r',(0x[0-9a-f]+|\d+)$')
DEST = re.compile(r'^' + REG + r'\b')


def symbols(elf):
    """[(addr, size, kind, name)] sorted, from readelf (demangled); kind 'f' a function, 'o' a data object.
    (nm can't tell them apart: our linker script puts the constants in .text, so nm calls them all 't'.)"""
    out = subprocess.run([BIN + 'readelf', '-sW', '-C', elf], capture_output=True, text=True, check=True).stdout
    syms = []
    for line in out.splitlines():
        p = line.split(None, 7)
        if len(p) == 8 and p[0].endswith(':') and p[3] in ('FUNC', 'OBJECT', 'NOTYPE'):
            kind = {'FUNC': 'f', 'OBJECT': 'o'}.get(p[3], 'n')
            syms.append((int(p[1], 16), int(p[2], 0), kind, p[7]))
    syms.sort()
    return syms


def name_at(syms, addr):
    best = None
    for a, s, t, n in syms:
        if a > addr:
            break
        if a <= addr < a + max(s, 1):
            best = n if a == addr else f'{n}+{addr - a}'
    return best or hex(addr)


def flash_object(syms, addr):
    """The flash data object (a constant table) holding addr, or None."""
    for a, s, t, n in syms:
        if a > addr:
            break
        if t == 'o' and a <= addr < a + max(s, 1):
            return n
    return None


def functions(elf, syms):
    """{start: (name, [(addr, op, args)])} for every function (a sized code symbol) in RAM."""
    ranges = {a: (n, a + s) for a, s, t, n in syms if t == 'f' and s and RAM_LO <= a < RAM_HI}
    out = subprocess.run([BIN + 'objdump', '-d', '--no-show-raw-insn', elf], capture_output=True, text=True,
                         check=True).stdout
    fns = {a: (n, []) for a, (n, _) in ranges.items()}
    starts = sorted(ranges)
    import bisect
    for line in out.splitlines():
        m = re.match(r'^\s*([0-9a-f]+):\s+(\S+)\s*(.*)$', line)
        if not m:
            continue
        at = int(m.group(1), 16)
        i = bisect.bisect_right(starts, at) - 1
        if i < 0 or at >= ranges[starts[i]][1]:
            continue
        args = re.sub(r'\s*#.*$', '', m.group(3).strip())  # objdump's own guesses (stale registers) dropped
        fns[starts[i]][1].append((at, m.group(2), args, m.group(3)))
    return fns


BRANCHES = {'beq', 'bne', 'blt', 'bge', 'bltu', 'bgeu', 'beqz', 'bnez', 'blez', 'bgez', 'bltz', 'bgtz', 'bgt', 'ble',
            'bgtu', 'bleu'}
CLOBBERED = {'ra', 't0', 't1', 't2', 't3', 't4', 't5', 't6', 'a0', 'a1', 'a2', 'a3', 'a4', 'a5', 'a6', 'a7'}


def scan(ins, syms):
    """-> calls [(at, target or None, kind)], flash reads [(at, addr, how)] in one function's instructions.

    Addresses are followed through registers: lui / auipc set one, addi / mv carry it, a load or store off it
    is an access there. A load from flash is a read; an address formed inside a flash data object (a table
    passed on or indexed later) counts too. Any other write to the register forgets it."""
    calls, refs, val = [], [], {}
    for at, op, args, raw in ins:
        if op in ('jal', 'j', 'jalr', 'jr', 'call', 'tail', 'c.jal', 'c.j', 'c.jr', 'c.jalr'):
            m = re.search(r'(?:^|,)\s*([0-9a-f]+)\s+<', args) or re.search(r'#\s*([0-9a-f]+)\s*<', raw)
            tail = op in ('j', 'jr', 'tail', 'c.j', 'c.jr')
            if op in ('jal', 'j', 'c.jal', 'c.j') and m:
                calls.append((at, int(m.group(1), 16), 'tail' if tail else 'call'))
            elif op in ('jalr', 'jr', 'c.jr', 'c.jalr'):
                mm = re.match(r'^(?:' + REG + r',)?(-?\d+)?\(?' + REG + r'\)?$', args)
                base = mm.group(3) if mm else None
                off = int(mm.group(2) or 0) if mm else 0
                if base in val:
                    calls.append((at, (val[base] + off) & 0xFFFFFFFF, 'tail' if tail else 'call'))
                elif tail and args in ('ra', '0(ra)'):
                    pass  # a return
                else:
                    calls.append((at, None, 'indirect'))
            for r in CLOBBERED:
                val.pop(r, None)
            continue
        if op in BRANCHES:
            continue
        m = LUI.match(args)
        if op in ('lui', 'c.lui') and m:
            val[m.group(1)] = (int(m.group(2), 0) << 12) & 0xFFFFFFFF
            continue
        if op == 'auipc' and m:
            val[m.group(1)] = (at + (int(m.group(2), 0) << 12)) & 0xFFFFFFFF
            continue
        if op in ('mv', 'c.mv'):
            d, s_ = args.split(',')
            if s_ in val:
                val[d] = val[s_]
            else:
                val.pop(d, None)
            continue
        m = ADDI.match(args)
        if op in ('addi', 'c.addi') and m and m.group(2) in val:
            a = (val[m.group(2)] + int(m.group(3))) & 0xFFFFFFFF
            if a < FLASH_HI and a not in NOT_ADDRESSES and flash_object(syms, a):
                refs.append((at, a, 'address of'))
            val[m.group(1)] = a
            continue
        m = LOADSTORE.match(args)
        if m and m.group(3) in val and (op[0] in 'ls' or op.startswith('c.l') or op.startswith('c.s')):
            a = (val[m.group(3)] + int(m.group(2))) & 0xFFFFFFFF
            load = op[0] == 'l' or op.startswith('c.l')
            if a < FLASH_HI:
                refs.append((at, a, 'reads' if load else 'writes'))
            if load:
                val.pop(m.group(1), None)
            continue
        d = DEST.match(args)
        if d:
            val.pop(d.group(1), None)  # the register holds something else now
    return calls, refs


def main():
    args = sys.argv[1:]
    if not args or args[0].startswith('-'):
        print(__doc__.strip().split('\n\n')[2].strip())
        return 2
    elf, show_all, quiet = args[0], '--all' in args, '--quiet' in args
    roots = ['flashctl::'] + [args[i + 1] for i, a in enumerate(args) if a == '--root' and i + 1 < len(args)]
    syms = symbols(elf)
    fns = functions(elf, syms)
    info = {a: scan(ins, syms) for a, (n, ins) in fns.items()}

    start = [a for a, (n, _) in fns.items() if any(n.startswith(r) for r in roots)]
    seen, todo, bad = set(), list(start), []
    while todo:
        a = todo.pop()
        if a in seen:
            continue
        seen.add(a)
        calls, refs = info[a]
        n = fns[a][0]
        for at, tgt, kind in calls:
            if tgt is None:
                bad.append(f'{n}: an indirect {kind} at {at:x}')
            elif RAM_LO <= tgt < RAM_HI:
                f = max((s for s in fns if s <= tgt), default=None)
                if f is not None:
                    todo.append(f)
            else:
                bad.append(f'{n}: {kind} into flash at {at:x} -> {name_at(syms, tgt)}')
        for at, addr, how in refs:
            bad.append(f'{n}: {how} flash at {at:x}: {addr:#x} {name_at(syms, addr)}')
    if quiet and not bad:
        print(f'{elf}: the flash-command path stays in RAM ({len(seen)} functions): OK')
        return 0
    print(f'{elf}: {len(fns)} functions in RAM; while the flash takes a command, {len(seen)} reachable from '
          f'{", ".join(roots)}')
    for a in sorted(seen):
        print(f'  {a:08x} {fns[a][0]}')
    for b in bad:
        print('  FLASH: ' + b)
    print('the flash-command path stays in RAM: OK' if not bad else f'{len(bad)} reach(es) into flash: FAILED')

    if show_all:
        print('\nevery RAM function that calls into flash or reads it (time, not correctness):')
        for a in sorted(fns):
            calls, refs = info[a]
            out = [f'{kind} {name_at(syms, t)}' for _, t, kind in calls if t is not None and not RAM_LO <= t < RAM_HI]
            out += [f'{how} {name_at(syms, r)}' for _, r, how in refs]
            out += ['indirect call' for _, t, kind in calls if t is None]
            if out:
                uniq = sorted(set(out), key=out.index)
                print(f'  {fns[a][0]}: ' + '; '.join(uniq))
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
