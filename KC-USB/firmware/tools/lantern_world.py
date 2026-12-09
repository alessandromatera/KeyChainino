#!/usr/bin/env python3
"""
lantern_world.py - builds LANTERN's world.

The world is one 240 x 220 map, a tile per pixel (20 x 18 screens), laid out
below with a few carving helpers and fixed seeds, so every run gives the same
map. The script

  - lays out the regions, the gates, the things to find and the enemies;
  - plays it through with a solver: everything must be reachable, in the
    intended order (sword, lantern, pick, raft, three shards, the Heart),
    with no step that needs lava;
  - writes src/games/lantern_world.h (the map and the tables) and
    docs/lantern-world.png (the map, 4 px a tile, a grid line every 20: a pixel
    of the game's own map).

  python3 tools/lantern_world.py        from firmware/

Tiles (the letters used here; the header's T_* order is TILES below):
  #  rock            ,  grass          "  flower         :  path
  T  tree            ~  water          =  bridge         .  cave floor
  _  temple floor    L  lava           t  torch          g  gloom
  %  bramble         c  cracked rock   D  locked door    G  the shard gate
  (X and R are rock too: X touches nothing open, R only a roofed place)
"""
import math
import os
import random
import sys

W, H = 240, 220
g = [['#'] * W for _ in range(H)]
objs = []    # dicts: kind, x, y, arg, w, h
spawns = []  # (x, y, kind)

TILES = ',":T~=#X._Ltg%cDGR'  # X = rock with no open neighbour (never drawn); R = rock seen only from inside
WALK = set(',":=._')
OUT_FLOOR = set(',":')
SOLID_ROCK = set('#X')


def inb(x, y):
    return 1 <= x <= W - 2 and 1 <= y <= H - 2


def put(x, y, ch, over=None):
    if inb(x, y) and (over is None or g[y][x] in over):
        g[y][x] = ch


def rect(x0, y0, x1, y1, ch, over=None):
    for y in range(y0, y1 + 1):
        for x in range(x0, x1 + 1):
            put(x, y, ch, over)


def blob(cx, cy, rx, ry, ch, seed, rough=0.16, over=None):
    """An ellipse with a wavy edge."""
    r = random.Random(seed)
    p = [r.uniform(0, 6.28) for _ in range(3)]
    for y in range(int(cy - ry * 1.4) - 1, int(cy + ry * 1.4) + 2):
        for x in range(int(cx - rx * 1.4) - 1, int(cx + rx * 1.4) + 2):
            dx, dy = (x - cx) / rx, (y - cy) / ry
            a = math.atan2(dy, dx)
            k = 1 + rough * (0.5 * math.sin(3 * a + p[0]) + 0.3 * math.sin(5 * a + p[1]) +
                             0.2 * math.sin(9 * a + p[2]))
            if dx * dx + dy * dy <= k * k:
                put(x, y, ch, over)


def tunnel(pts, ch, w=2, seed=0, over=None):
    """A passage w wide through the points (top-left of the brush), wandering
    a little between them."""
    r = random.Random(seed)
    x, y = pts[0]
    for (tx, ty) in pts[1:]:
        while True:
            rect(x, y, x + w - 1, y + w - 1, ch, over)
            if (x, y) == (tx, ty):
                break
            ax, ay = abs(tx - x), abs(ty - y)
            if r.random() * (ax + ay) < ax:
                x += 1 if tx > x else -1
            else:
                y += 1 if ty > y else -1


def obj(kind, x, y, arg=0, w=1, h=1):
    objs.append(dict(kind=kind, x=x, y=y, arg=arg, w=w, h=h))


def thing(kind, x, y, arg=0, floor=None):
    """Something to walk onto: its tile must be floor (made so if it isn't)."""
    if g[y][x] not in WALK:
        assert floor, f'{kind} at {x},{y} is on {g[y][x]!r}'
        g[y][x] = floor
    obj(kind, x, y, arg)


def gate(kind, x, y, w, h, under):
    ch = {'bramble': '%', 'crack': 'c', 'door': 'D', 'sgate': 'G'}[kind]
    rect(x, y, x + w - 1, y + h - 1, ch)
    obj(kind, x, y, TILES.index(under), w, h)


def scatter(kind, n, x0, y0, x1, y1, floors, seed, apart=5):
    r = random.Random(seed)
    placed, tries = 0, 0
    while placed < n and tries < 4000:
        tries += 1
        x, y = r.randint(x0, x1), r.randint(y0, y1)
        if g[y][x] not in floors:
            continue
        if any(abs(x - sx) + abs(y - sy) < apart for (sx, sy, _) in spawns):
            continue
        if any(abs(x - o['x']) + abs(y - o['y']) < 4 for o in objs if o['kind'] in ('shrine', 'mural')):
            continue
        spawns.append((x, y, kind))
        placed += 1
    assert placed == n, f'only {placed} of {n} {kind} fit in {x0},{y0}-{x1},{y1}'


def torch(x, y):
    """A torch in the nearest rock next to open floor, near (x, y)."""
    best = None
    for yy in range(y - 3, y + 4):
        for xx in range(x - 3, x + 4):
            if not inb(xx, yy) or g[yy][xx] != '#':
                continue
            if not any(g[yy + b][xx + a] in WALK for a, b in ((1, 0), (-1, 0), (0, 1), (0, -1))):
                continue
            d = abs(xx - x) + abs(yy - y)
            if best is None or d < best[0]:
                best = (d, xx, yy)
    assert best, f'no wall for a torch near {x},{y}'
    g[best[2]][best[1]] = 't'


def maze(x0, y0, cols, rows, seed, ch='.', braid=0.12):
    """A maze of 2 x 2 cells, 3 apart (walls a pixel thick), cut into a block
    of rock; a few walls taken out so it has loops. Returns cell -> its
    top-left pixel, and places to hide things: the dead ends, farthest from
    cell (0, 0) first, then the other cells."""
    r = random.Random(seed)
    rect(x0 - 1, y0 - 1, x0 + 3 * cols - 1, y0 + 3 * rows - 1, '#')
    at = lambda i, j: (x0 + 3 * i, y0 + 3 * j)
    links = {(i, j): set() for i in range(cols) for j in range(rows)}

    def join(a, b):
        links[a].add(b)
        links[b].add(a)
        (ax, ay), (bx, by) = at(*a), at(*b)
        rect(min(ax, bx), min(ay, by), max(ax, bx) + 1, max(ay, by) + 1, ch)

    seen, stack = {(0, 0)}, [(0, 0)]
    while stack:
        i, j = stack[-1]
        opts = [(i + a, j + b) for a, b in ((1, 0), (-1, 0), (0, 1), (0, -1))
                if (i + a, j + b) in links and (i + a, j + b) not in seen]
        if not opts:
            stack.pop()
            continue
        n = r.choice(opts)
        join((i, j), n)
        seen.add(n)
        stack.append(n)
    for (i, j) in list(links):
        for n in ((i + 1, j), (i, j + 1)):
            if n in links and n not in links[(i, j)] and r.random() < braid:
                join((i, j), n)
    dist, todo = {(0, 0): 0}, [(0, 0)]
    for c in todo:
        for n in links[c]:
            if n not in dist:
                dist[n] = dist[c] + 1
                todo.append(n)
    ends = sorted((c for c in links if len(links[c]) == 1 and c != (0, 0)), key=lambda c: -dist[c])
    ends += sorted((c for c in links if c not in ends and c != (0, 0)), key=lambda c: -dist[c])  # then the far cells
    return at, [at(*c) for c in ends]


# ---------------------------------------------------------------------------
#  The regions
# ---------------------------------------------------------------------------

# --- the Hearth: the meadow you start in ---
blob(120, 162, 32, 21, ',', 1)
for (hx, hy, hw, hh) in ((98, 150, 5, 4), (132, 149, 5, 4), (104, 172, 6, 4), (136, 169, 5, 3), (110, 145, 4, 3)):
    rect(hx, hy, hx + hw - 1, hy + hh - 1, '#')
tunnel([(120, 160), (104, 162), (89, 162)], ':', 1, 2, over=',')
tunnel([(120, 160), (120, 141)], ':', 1, 3, over=',')
tunnel([(120, 160), (151, 162)], ':', 1, 4, over=',')
tunnel([(120, 160), (130, 168), (140, 176)], ':', 1, 5, over=',')

# --- the crossroads, north of it, over a stream ---
blob(120, 104, 24, 17, ',', 6)
tunnel([(119, 143), (119, 118)], ',', 3, 7)
tunnel([(120, 143), (120, 100)], ':', 1, 8, over=',')
tunnel([(120, 104), (143, 104)], ':', 1, 9, over=',')
tunnel([(120, 100), (120, 88)], ':', 1, 10, over=',')
tunnel([(120, 104), (102, 98)], ':', 1, 11, over=',')

# --- the cellar: the first dark, and the sword ---
tunnel([(140, 176), (143, 186), (148, 194)], '.', 2, 12, over='#')
blob(152, 198, 7, 5, '.', 13)
tunnel([(146, 200), (134, 204)], '.', 2, 14)
blob(128, 205, 6, 4, '.', 15)

# --- the forest, west, behind brambles ---
blob(46, 170, 38, 36, ',', 16)
rect(85, 128, 89, 216, '#')
tunnel([(82, 162), (91, 162)], ',', 2, 17)
gate('bramble', 87, 162, 1, 2, ',')
r = random.Random(18)
tree = {}
for y in range(130, 212):
    for x in range(3, 85):
        tree[(x, y)] = r.random() < 0.44
for _ in range(2):
    nt = {}
    for (x, y) in tree:
        n = sum(tree.get((x + a, y + b), True) for a in (-1, 0, 1) for b in (-1, 0, 1))
        nt[(x, y)] = n >= 5
    tree = nt
for (x, y), t in tree.items():
    if t:
        put(x, y, 'T', over=',')
blob(30, 187, 5, 4, '~', 19, over=',T')
blob(30, 187, 1, 1, ',', 20)
FOREST_PATHS = [
    [(83, 162), (64, 165), (50, 160), (44, 146), (42, 137)],
    [(50, 160), (40, 176), (40, 196), (26, 202)],
    [(64, 165), (70, 190), (58, 202)],
    [(44, 146), (24, 152), (14, 168)],
]
for i, pts in enumerate(FOREST_PATHS):
    tunnel(pts, ':', 1, 21 + i, over=',T')
tunnel([(44, 146), (62, 142)], ',', 1, 26, over=',T')
tunnel([(14, 168), (17, 182)], ',', 1, 27, over=',T')
tunnel([(70, 190), (76, 178)], ',', 1, 28, over=',T')

# --- the Hollow (the first dungeon), north of the forest ---
rect(3, 126, 84, 133, '#')
tunnel([(42, 136), (42, 122)], '.', 2, 29)
rect(42, 133, 43, 136, ',')
blob(42, 119, 7, 4, '.', 30)
blob(14, 112, 6, 6, '.', 31)
tunnel([(36, 119), (26, 116), (19, 114)], '.', 2, 32)
blob(66, 110, 7, 7, '.', 33)
tunnel([(48, 118), (60, 114)], '.', 2, 34)
tunnel([(43, 116), (43, 105)], '.', 1, 35)
gate('door', 43, 110, 1, 1, '.')
warren, warren_ends = maze(22, 84, 14, 7, 36)
rect(43, 102, 44, 105, '.')
blob(40, 74, 10, 5, '.', 37)
tunnel([(43, 84), (43, 78)], '.', 2, 38)
blob(12, 75, 5, 6, '.', 39)
tunnel([(30, 74), (17, 75)], '.', 2, 40)
blob(70, 74, 7, 7, '.', 41)
tunnel([(49, 74), (64, 74)], '.', 1, 42)
gate('door', 56, 74, 1, 1, '.')

# --- the mountains, north-west, behind the gloom ---
rect(3, 62, 112, 65, '#')
blob(60, 54, 50, 7, ',', 43, rough=0.1)
r = random.Random(44)
for _ in range(60):
    x, y = r.randint(12, 108), r.randint(49, 59)
    blob(x, y, r.choice((1, 1, 2)), 1, '#', r.random(), over=',')
tunnel([(98, 97), (95, 90)], '.', 2, 45)
tunnel([(95, 90), (95, 70)], '.', 2, 46)
tunnel([(95, 70), (92, 59)], '.', 2, 47)
rect(95, 76, 96, 79, 'g')
tunnel([(92, 59), (76, 54), (56, 56), (40, 51), (30, 49)], ':', 1, 48)
tunnel([(76, 54), (104, 52)], ',', 1, 49)
tunnel([(40, 51), (14, 55)], ',', 1, 50)

# --- the Mine (the second dungeon) ---
rect(3, 41, 114, 45, '#')
tunnel([(30, 49), (30, 36)], '.', 2, 51)
rect(30, 45, 31, 49, ',')
blob(30, 33, 7, 4, '.', 52)
blob(60, 34, 9, 4, '.', 53)
tunnel([(36, 33), (52, 34)], '.', 2, 54)
tunnel([(30, 30), (30, 15)], '.', 1, 55)
gate('door', 30, 24, 1, 1, '.')
blob(22, 15, 8, 5, '.', 56)
rect(29, 13, 61, 15, '.')
for x in range(34, 58):
    if x not in (40, 41, 50):
        put(x, 13, 'L')
    if x not in (37, 45, 46, 54):
        put(x, 15, 'L')
blob(68, 14, 8, 6, '.', 57)
tunnel([(75, 14), (91, 14)], '.', 1, 58)
gate('door', 82, 14, 1, 1, '.')
blob(98, 13, 8, 6, '.', 59)
shafts, shaft_ends = maze(80, 24, 9, 5, 60)
tunnel([(68, 33), (80, 33)], '.', 2, 61)
tunnel([(24, 33), (13, 33)], '.', 1, 62)
blob(10, 33, 3, 3, '.', 63)
gate('crack', 18, 33, 1, 1, '.')
blob(18, 16, 1, 1, 'L', 64, over='.')
for (x, y) in ((62, 36), (63, 36), (94, 17), (103, 9), (103, 17)):
    put(x, y, 'L', over='.')

# --- the lake, east: the cove, the island and its temple ---
blob(198, 142, 36, 58, '~', 65, rough=0.1)
tunnel([(96, 131), (166, 131)], '~', 2, 66, over='#,')
rect(119, 131, 121, 132, '=')
tunnel([(150, 162), (165, 162)], ',', 2, 67, over='#')
gate('crack', 156, 162, 1, 2, ',')
tunnel([(143, 104), (168, 104)], ',', 2, 68, over='#')
blob(169, 105, 3, 4, ',', 69, over='#~')
blob(198, 140, 25, 30, ',', 70, rough=0.1)
rect(180, 118, 216, 162, '#')
rect(181, 119, 215, 161, '_')
rect(181, 154, 215, 154, '#')    # the entry hall | the middle
put(198, 154, '_')
put(198, 162, '_')
tunnel([(198, 163), (198, 169)], ':', 1, 71)
rect(181, 140, 215, 153, '#')    # the middle: a corridor, the crypt west, the treasury east
rect(196, 141, 200, 153, '_')
crypt, crypt_ends = maze(181, 141, 5, 4, 72, ch='_')
rect(181, 152, 195, 153, '#')
put(195, 145, '_')
rect(202, 141, 215, 153, '_')
put(201, 147, 'g')
for (x, y) in ((205, 144), (211, 144), (205, 150), (211, 150)):
    rect(x, y, x + 1, y + 1, '#')
gate('door', 198, 140, 1, 1, '_')
rect(199, 119, 199, 139, '#')    # the north: the hall | the sanctum
gate('door', 199, 129, 1, 1, '_')
rect(186, 119, 186, 124, '#')    # the key nook, behind gloom
rect(181, 124, 186, 124, '#')
put(183, 124, 'g')
for (x, y) in ((185, 129), (192, 129), (185, 135), (192, 135), (192, 123)):
    rect(x, y, x + 1, y + 1, '#')
blob(198, 93, 3, 2, ',', 73)
blob(224, 176, 2, 2, ',', 74)
blob(172, 180, 2, 2, ',', 75)

# --- the Dark Heart, north-east, behind the shard gate ---
tunnel([(119, 88), (119, 58)], '.', 3, 76)
rect(119, 84, 121, 88, ',')
gate('sgate', 119, 78, 3, 1, '.')
blob(126, 58, 8, 5, '.', 77)
blob(150, 52, 7, 7, '.', 78)
tunnel([(132, 58), (144, 54)], '.', 2, 79)
blob(156, 22, 9, 7, '.', 80)
tunnel([(150, 46), (152, 28)], '.', 2, 81)
tunnel([(156, 53), (162, 53)], '.', 2, 82)
tunnel([(162, 53), (174, 53)], '.', 2, 83)
rect(166, 53, 167, 54, 'g')
tangle, tangle_ends = maze(174, 44, 8, 10, 84)
blob(186, 16, 7, 6, '.', 85)
tunnel([(164, 22), (180, 18)], '.', 2, 86)
blob(206, 30, 6, 5, '.', 87)
tunnel([(192, 16), (202, 27)], '.', 2, 88)
tunnel([(195, 44), (197, 40), (202, 34)], '.', 2, 89)
blob(220, 50, 10, 13, '.', 90, rough=0.06)
tunnel([(211, 31), (215, 39)], '.', 2, 91)
for (x, y) in ((152, 19), (153, 19), (160, 25), (161, 25), (155, 26), (184, 13), (189, 19)):
    put(x, y, 'L', over='.')
for (x, y) in ((214, 43), (226, 43), (214, 57), (226, 57)):  # pillars of light in the Heart's hall
    put(x, y, 't', over='.')

# flowers
r = random.Random(92)
for y in range(H):
    for x in range(W):
        if g[y][x] == ',' and x > 88 and r.random() < 0.035:
            g[y][x] = '"'

# two cottages by the start (2026-11-22: the first screen was the dark meadow with the shrine and a sign, two faint
# dots, and a newcomer saw nothing to go by; these put the village on it. Laid after the flowers,
# so the rest of the world is as it was)
for (hx, hy, hw, hh) in ((115, 165, 3, 3), (124, 156, 3, 2)):
    rect(hx, hy, hx + hw - 1, hy + hh - 1, '#')

# ---------------------------------------------------------------------------
#  Things
# ---------------------------------------------------------------------------
START = (120, 163)
PIC = dict(goal=0, sword=1, lantern=2, pick=3, raft=4, key=5, heart=6, shard=7, gem=8, sun=9)
ITEM = dict(sword=0, lantern=1, pick=2, raft=3)

thing('shrine', 120, 160)
thing('shrine', 120, 106)
thing('shrine', 48, 150, floor=',')
thing('shrine', 36, 52, floor=',')
thing('shrine', 198, 167, floor=',')
thing('shrine', 126, 59)
thing('shrine', 40, 74)
thing('shrine', 66, 12)
thing('shrine', 206, 30)

thing('mural', 123, 158, PIC['goal'], floor=',')
thing('mural', 138, 174, PIC['sword'], floor=',')
thing('mural', 104, 100, PIC['lantern'], floor=',')
thing('mural', 148, 164, PIC['pick'], floor=',')
thing('mural', 162, 105, PIC['raft'])
thing('mural', 122, 92, PIC['shard'], floor=',')

thing('chest', 125, 206, ITEM['sword'])
thing('chest', 10, 75, ITEM['lantern'])
thing('chest', 71, 16, ITEM['pick'])
thing('chest', 164, 163, ITEM['raft'], floor=',')

thing('key', 12, 112)
thing('key', *warren_ends[0])
thing('key', 64, 35)
thing('key', *shaft_ends[0])
thing('key', *crypt_ends[0])
thing('key', 182, 120)

thing('heart', 17, 182, floor=',')
thing('heart', 9, 33)
thing('heart', 224, 176)
thing('heart', *tangle_ends[0])

for (x, y, f) in ((26, 202, ','), (58, 202, ','), (62, 142, ','), (76, 178, ','), (30, 187, None),
                  (68, 108, None), warren_ends[1] + (None,), warren_ends[2] + (None,), (14, 55, ','),
                  (104, 52, ','), (18, 12, None), shaft_ends[1] + (None,), (100, 10, None),
                  (198, 93, None), (172, 180, None), (213, 142, None), (203, 152, None), (183, 160, None),
                  crypt_ends[1] + (None,), (154, 199, None), (158, 18, None), (188, 14, None),
                  tangle_ends[1] + (None,), tangle_ends[2] + (None,)):
    thing('gem', x, y, floor=f)

for (x, y) in ((42, 114), (14, 105), (66, 102), (34, 70), (46, 70), (12, 68), (70, 66), (30, 28), (60, 29),
               (22, 9), (68, 7), (98, 6), (126, 52), (150, 44), (156, 14), (186, 9), (206, 24), (220, 36),
               (220, 64), (152, 192), (128, 200)):
    torch(x, y)
for (x, y) in ((190, 162), (206, 162), (180, 130), (216, 130), (188, 154), (208, 154), (199, 122), (199, 136),
               (190, 118), (208, 118), (180, 148), (216, 148)):
    assert g[y][x] == '#', (x, y)
    g[y][x] = 't'

BOSS = [(70, 74), (98, 13), (207, 128), (220, 50)]  # top-left of each 2 x 2
for i, (x, y) in enumerate(BOSS):
    rect(x - 1, y - 1, x + 2, y + 2, '_' if i == 2 else '.', over='._L')
    spawns.append((x, y, f'boss{i}'))

scatter('slime', 14, 6, 136, 83, 208, OUT_FLOOR, 100, apart=8)
scatter('bat', 3, 6, 136, 83, 208, OUT_FLOOR, 119, apart=12)
scatter('slime', 4, 6, 104, 74, 124, '.', 101)
scatter('bat', 5, 6, 104, 74, 124, '.', 102)
scatter('bat', 5, 22, 84, 64, 104, '.', 120, apart=8)
scatter('slime', 4, 22, 84, 64, 104, '.', 121, apart=8)
scatter('knight', 2, 30, 70, 50, 78, '.', 103)
scatter('slime', 3, 100, 90, 142, 118, OUT_FLOOR, 104)
scatter('knight', 2, 100, 90, 142, 100, OUT_FLOOR, 105, apart=8)
scatter('knight', 5, 12, 48, 108, 60, OUT_FLOOR, 106, apart=12)
scatter('bat', 3, 12, 48, 108, 60, OUT_FLOOR, 122, apart=12)
scatter('bat', 6, 8, 8, 76, 38, '.', 107)
scatter('spitter', 4, 50, 8, 76, 38, '.', 108)
scatter('knight', 3, 8, 8, 76, 38, '.', 109)
scatter('slime', 4, 80, 24, 106, 38, '.', 123, apart=8)
scatter('bat', 3, 80, 24, 106, 38, '.', 124, apart=8)
scatter('slime', 3, 176, 164, 220, 169, OUT_FLOOR, 110)
scatter('knight', 5, 181, 119, 198, 139, '_', 111)
scatter('wisp', 5, 181, 119, 215, 161, '_', 112, apart=8)
scatter('spitter', 3, 181, 141, 215, 161, '_', 113)
scatter('knight', 2, 202, 141, 215, 153, '_', 125)
scatter('knight', 6, 122, 8, 212, 64, '.', 114, apart=10)
scatter('wisp', 7, 140, 8, 212, 76, '.', 115, apart=10)
scatter('bat', 6, 140, 8, 212, 76, '.', 116, apart=8)
scatter('spitter', 4, 140, 8, 212, 40, '.', 117)
scatter('slime', 5, 122, 8, 212, 76, '.', 118, apart=8)

SCENES = [  # name, x, y, items carried, ms to wait: tools/lantern_scenes.sh draws them
    ('the Hearth', 120, 163, 0, 300), ('the stream', 120, 134, 0, 300), ('brambles', 90, 162, 0, 300),
    ('the forest', 50, 160, 1, 300), ('the pond', 36, 186, 1, 300), ('cellar, candle', 152, 198, 0, 300),
    ('Hollow, candle', 42, 119, 1, 300), ('the Warren', 37, 91, 1, 300), ('Hollow hall, lantern', 40, 76, 3, 300),
    ('the gloom', 95, 82, 1, 300), ('mountains', 60, 55, 3, 300), ('Mine, lava', 44, 14, 3, 300),
    ('the cove', 164, 162, 7, 300), ('on the lake', 196, 174, 15, 300), ('temple hall', 198, 158, 15, 300),
    ('temple, north', 190, 132, 15, 300), ('the shard gate', 120, 80, 15, 300), ('the Tangle', 186, 59, 15, 300),
    ('lava cave', 156, 22, 15, 300), ("the Heart's hall", 217, 54, 15, 900),
]

# rock that touches nothing open is never seen (X); rock that touches only
# roofed places is seen only from inside (R)
was = [row[:] for row in g]
for y in range(H):
    for x in range(W):
        if was[y][x] != '#':
            continue
        near = [was[y + b][x + a] for a in (-1, 0, 1) for b in (-1, 0, 1) if 0 <= x + a < W and 0 <= y + b < H]
        if all(c == '#' for c in near):
            g[y][x] = 'X'
        elif not any(c in ',":T~=%' for c in near):
            g[y][x] = 'R'

# ---------------------------------------------------------------------------
#  The solver
# ---------------------------------------------------------------------------
ENEMY = ['slime', 'bat', 'knight', 'spitter', 'wisp', 'boss0', 'boss1', 'boss2', 'boss3']
GATE_CH = {'bramble': '%', 'crack': 'c', 'door': 'D', 'sgate': 'G'}
gates = [o for o in objs if o['kind'] in GATE_CH]


def gate_at(x, y):
    for i, o in enumerate(gates):
        if o['x'] <= x < o['x'] + o['w'] and o['y'] <= y < o['y'] + o['h']:
            return i
    raise AssertionError(f'gate tile at {x},{y} belongs to no gate')


def solve(verbose=True):
    have, keys, shards, opened, taken, dead = set(), 0, 0, set(), set(), set()
    order = []
    quest = []  # the way through, for the tests' bot: (op, x, y, from x, from y)
    while True:
        seen = {START}
        todo = [START]
        touch = set()
        came = {}
        while todo:
            x, y = todo.pop()
            for a, b in ((1, 0), (-1, 0), (0, 1), (0, -1)):
                nx, ny = x + a, y + b
                if (nx, ny) in seen:
                    continue
                c = g[ny][nx]
                if c in GATE_CH.values():
                    gi = gate_at(nx, ny)
                    if gi not in opened:
                        touch.add(gi)
                        came.setdefault(gi, (nx, ny, x, y))
                        continue
                    c = '.'
                ok = c in WALK or (c == '~' and 'raft' in have) or (c == 'g' and 'lantern' in have)
                if ok:
                    seen.add((nx, ny))
                    todo.append((nx, ny))
        new = []
        for i, o in enumerate(objs):
            if (o['x'], o['y']) not in seen or i in taken:
                continue
            k = o['kind']
            if k in ('chest', 'key', 'gem', 'heart'):
                quest.append((0, o['x'], o['y'], 0, 0))
            if k == 'chest':
                taken.add(i)
                name = [n for n, v in ITEM.items() if v == o['arg']][0]
                have.add(name)
                new.append(name)
            elif k == 'key':
                taken.add(i)
                keys += 1
                new.append('key')
            elif k in ('gem', 'heart'):
                taken.add(i)
        if 'sword' in have:
            for i, (x, y, k) in enumerate(spawns):
                if k.startswith('boss') and i not in dead and (x, y) in seen:
                    dead.add(i)
                    quest.append((2, x, y, ENEMY.index(k), 0))
                    if k == 'boss3':
                        new.append('the Heart')
                    else:
                        shards += 1
                        new.append('shard')
        for gi in sorted(touch):
            k = gates[gi]['kind']
            if (k == 'bramble' and 'sword' in have) or (k == 'crack' and 'pick' in have) or \
               (k == 'sgate' and shards == 3):
                opened.add(gi)
                quest.append((1,) + came[gi])
                new.append(k)
            elif k == 'door' and keys > 0 and not new:
                keys -= 1
                opened.add(gi)
                quest.append((1,) + came[gi])
                new.append('door')
                break  # one door at a time: see what it gives before the next
        if not new:
            break
        order.append(new)
    if verbose:
        for i, n in enumerate(order):
            print(f'  round {i + 1}: {", ".join(n)}')
    flat = [n for rnd in order for n in rnd if n not in ('key', 'door', 'bramble', 'crack')]
    ix = flat.index
    assert ix('sword') < ix('lantern') < ix('pick') < ix('raft') < ix('sgate') < ix('the Heart'), f'order is {flat}'
    assert flat.count('shard') == 3 and flat[-1] == 'the Heart', f'order is {flat}'
    missing = [o for i, o in enumerate(objs) if o['kind'] in ('gem', 'heart', 'key', 'chest') and i not in taken]
    assert not missing, f'never reached: {missing}'
    assert len(opened) == len(gates), 'a gate never opens'
    for o in objs:
        if o['kind'] in ('shrine', 'mural'):
            assert (o['x'], o['y']) in seen, f'{o} is cut off'
    for (x, y, k) in spawns:
        assert (x, y) in seen, f'spawn {k} at {x},{y} is cut off'
    return seen, quest


print('LANTERN world: solving')
reach, QUEST = solve()

# ---------------------------------------------------------------------------
#  The header
# ---------------------------------------------------------------------------
KIND = ['bramble', 'crack', 'door', 'sgate', 'chest', 'key', 'gem', 'heart', 'shrine', 'mural']
objs.sort(key=lambda o: KIND.index(o['kind']))
n_gates = sum(o['kind'] in GATE_CH for o in objs)
n_flagged = sum(o['kind'] not in ('shrine', 'mural') for o in objs)
assert n_flagged <= 120, n_flagged
assert len(spawns) <= 250, len(spawns)

here = os.path.dirname(os.path.abspath(__file__))
out = os.path.join(here, '..', 'src', 'games', 'lantern_world.h')
with open(out, 'w') as f:
    f.write('/* lantern_world.h - LANTERN\'s world. Written by tools/lantern_world.py: edit that, not this. */\n')
    f.write(f'#define LW {W}\n#define LH {H}\n#define LSECT {W // 12}  // the map screen: a pixel for this many\n')
    f.write('enum : uint8_t { ' + ', '.join(
        f'T_{n}' for n in ('GRASS', 'FLOWER', 'PATH', 'TREE', 'WATER', 'BRIDGE', 'ROCK', 'ROCKIN', 'CAVE',
                           'TILE', 'LAVA', 'TORCH', 'GLOOM', 'BRAMBLE', 'CRACK', 'DOOR', 'SGATE', 'ROCKD')) + ' };\n')
    f.write('enum : uint8_t { ' + ', '.join(f'O_{k.upper()}' for k in KIND) + ' };\n')
    f.write('enum : uint8_t { ' + ', '.join(f'E_{k.upper()}' for k in ENEMY) + ', E_NONE };\n')
    f.write(f'#define N_OBJS {len(objs)}\n#define N_GATES {n_gates}\n#define N_FLAGGED {n_flagged}\n')
    f.write(f'#define N_SPAWNS {len(spawns)}\n#define START_X {START[0]}\n#define START_Y {START[1]}\n')
    f.write(f'#define N_GEMS {sum(o["kind"] == "gem" for o in objs)}\n')
    f.write('struct LObj { uint8_t x, y, kind, arg, w, h; };\n')
    f.write('static const LObj OBJS[N_OBJS] PROGMEM = {\n')
    for o in objs:
        f.write(f'    {{{o["x"]}, {o["y"]}, O_{o["kind"].upper()}, {o["arg"]}, {o["w"]}, {o["h"]}}},\n')
    f.write('};\nstruct LSpawn { uint8_t x, y, kind; };\n')
    f.write('static const LSpawn SPAWNS[N_SPAWNS] PROGMEM = {\n')
    for (x, y, k) in spawns:
        f.write(f'    {{{x}, {y}, E_{k.upper()}}},\n')
    f.write('};\nstatic const uint8_t LMAP[LW * LH] PROGMEM = {\n')
    for y in range(H):
        f.write('    ' + ','.join(str(TILES.index(c)) for c in g[y]) + ',\n')
    f.write('};\n')
    # a walkable pixel beside lava, and the way to it (for the tests)
    lava = next((x, y, a, b) for (x, y) in sorted(reach) for a, b in ((0, -1), (0, 1), (1, 0), (-1, 0))
                if g[y + b][x + a] == 'L')
    f.write('#ifdef LANTERN_TEST_DATA\n')
    f.write(f'#define LAVA_X {lava[0]}\n#define LAVA_Y {lava[1]}\n#define LAVA_DX {lava[2]}\n#define LAVA_DY {lava[3]}\n')
    f.write('/* The way through, as the solver found it: 0 walk to (x, y); 1 open the gate at (x, y), reached\n'
            '   from (a, b); 2 kill the boss of kind a that lives at (x, y). */\n')
    f.write('struct LStep { uint8_t op, x, y, a, b; };\n')
    f.write(f'static const LStep QUEST[{len(QUEST)}] = {{\n')
    for q in QUEST:
        f.write('    {%d, %d, %d, %d, %d},\n' % q)
    f.write('};\nstruct LScene { const char* name; uint8_t x, y, items; uint16_t ms; };\n')
    f.write(f'static const LScene LSCENES[{len(SCENES)}] = {{\n')
    for (n, x, y, it, ms) in SCENES:
        assert (x, y) in reach, f'scene {n} stands in a wall'
        f.write(f'    {{"{n}", {x}, {y}, {it}, {ms}}},\n')
    f.write('};\n#endif\n')
print(f'  {out}: {len(objs)} objects ({n_flagged} flagged), {len(spawns)} spawns')

# the brightest screen, in BR_MAX pixels' worth (the scan dims past about 9)
COST = {'R': 0, ',': 0.003, '"': 1 / 32, ':': 1 / 32, 'T': 1 / 16, '~': 0.025, '=': 1 / 16, '#': 1 / 8, 't': 0.5,
        'L': 0.25, 'c': 1 / 8, 'D': 0.25, 'G': 0.3, '%': 1 / 16, 'g': 0.02}
worst = (0, 0, 0)
for y in range(0, H - 11):
    for x in range(0, W - 11):
        if (x + 6, y + 6) not in reach:
            continue
        c = sum(COST.get(g[yy][xx], 0) for yy in range(y, y + 12) for xx in range(x, x + 12))
        if c > worst[0]:
            worst = (c, x + 6, y + 6)
print(f'  brightest daylight screen: {worst[0]:.1f} full pixels\' worth, standing at {worst[1]},{worst[2]}')

# ---------------------------------------------------------------------------
#  The picture
# ---------------------------------------------------------------------------
try:
    from PIL import Image, ImageDraw
except ImportError:
    sys.exit(0)
S = 4
COL = {',': (34, 60, 30), '"': (90, 110, 50), ':': (120, 100, 70), 'T': (20, 110, 40), '~': (40, 80, 160),
       '=': (150, 110, 60), '#': (120, 120, 120), 'X': (255, 255, 255), '.': (14, 14, 22), '_': (30, 26, 44),
       'L': (255, 90, 20), 't': (255, 220, 80), 'g': (110, 40, 150), '%': (150, 200, 40), 'c': (200, 160, 160),
       'D': (220, 150, 40), 'G': (255, 255, 255), 'R': (120, 120, 140)}
img = Image.new('RGB', (W * S, H * S), (255, 255, 255))
d = ImageDraw.Draw(img)
for x in range(0, W, W // 12):
    d.line([x * S, 0, x * S, H * S], fill=(225, 225, 225))
for y in range(0, H, W // 12):
    d.line([0, y * S, W * S, y * S], fill=(225, 225, 225))
for y in range(H):
    for x in range(W):
        if g[y][x] != 'X':
            d.rectangle([x * S, y * S, x * S + S - 1, y * S + S - 1], fill=COL[g[y][x]])
OC = {'chest': (255, 200, 0), 'key': (255, 255, 120), 'gem': (0, 255, 255), 'heart': (255, 60, 120),
      'shrine': (0, 0, 0), 'mural': (180, 180, 255)}
for o in objs:
    if o['kind'] in OC:
        x, y = o['x'], o['y']
        d.ellipse([x * S - 2, y * S - 2, x * S + S + 1, y * S + S + 1], outline=OC[o['kind']], width=2)
for (x, y, k) in spawns:
    big = k.startswith('boss')
    d.rectangle([x * S + 1, y * S + 1, x * S + (2 * S if big else S) - 2, y * S + (2 * S if big else S) - 2],
                fill=(255, 0, 0) if big else (255, 120, 120))
d.rectangle([START[0] * S, START[1] * S, START[0] * S + S - 1, START[1] * S + S - 1], fill=(255, 0, 255))
png = os.path.join(here, '..', 'docs', 'lantern-world.png')
img.save(png)
print(f'  {png}')
