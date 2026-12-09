#!/usr/bin/env python3
"""pack_icon.py — turn 12x12 ASCII art ('#' lit, '.' dark) into the packed
rows gfx::drawIconP() reads (bit x of word y = pixel x, y).

  python3 tools/pack_icon.py art.txt      # blocks separated by a blank line,
                                          # first line of a block = its name
Prints one C array per block. Rows missing at the bottom are dark.
"""
import sys

def pack(rows):
    words = []
    for r in rows[:12]:
        w = 0
        for x, ch in enumerate(r[:12]):
            if ch == '#':
                w |= 1 << x
        words.append(w)
    words += [0] * (12 - len(words))
    return words

def main(path):
    blocks = open(path).read().strip().split('\n\n')
    for b in blocks:
        lines = b.strip('\n').split('\n')
        name, rows = lines[0].strip(), lines[1:]
        w = pack(rows)
        body = ', '.join('0x%03X' % v for v in w[:6]) + ',\n  ' + ', '.join('0x%03X' % v for v in w[6:])
        print('const uint16_t %s[12] PROGMEM = {\n  %s\n};' % (name, body))

if __name__ == '__main__':
    main(sys.argv[1])
