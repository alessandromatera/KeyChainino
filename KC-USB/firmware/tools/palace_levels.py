#!/usr/bin/env python3
"""palace_levels.py — PALACE's levels: the maps, a check of each, a solver that
proves each can be finished, and src/games/palace_levels.h (the tiles, the guards, and for the host tests
the solver's route, which test_game_palace.cpp plays through the real game).

Run:  python3 tools/palace_levels.py          (from firmware/; writes src/games/palace_levels.h, prints
      each level's map and its route). One-shot.

The rules here are the game's (game_palace.cpp): change one, change both.

A level is a grid of rooms; a room is 12 tiles across and 3 floors down. A map line is one floor of a row of
rooms (12 chars a room); line g is global floor g (the room row g // 3). The characters:
  ' ' a gap (no floor)          '_' floor                   '#' wall (solid: floor and headroom)
  '^' spikes                    '~' loose floor             'x' a chopper
  '*' a potion (heals one)      '+' a big potion (one more pip for good)
  '=' the exit door (two '=' side by side)                  'z' the exit's plate
  'a'..'f' a plate              'A'..'F' its gate (the same letter)
  '1'..'9' a guard of that skill, on floor                  '>' '<' the start, facing right / left
Outside the map (and a room left all '#') is wall.

Moves (one tile = one column; the hero stands at a tile (gx, gk) of the level):
  run       Left / Right held: a tile each RUN_MS; off an edge you fall; into spikes you die
  step      B held + Left / Right pressed: one tile, never off an edge, safe on spikes; facing the other
            way it only turns
  jump      A standing: two tiles on (over a one-tile gap); A while running: four tiles on (over three)
  climb     Up under a gap with a floor beside it above: hang, then (Up held) pull up onto that floor
  hang      Down at an edge: hang from it; Down again drops, Up climbs back
  fall      a row each FALL_MS; one floor is safe, two cost a pip, three kill; Up held grabs a ledge

Up and down the game's screen follows the hero, his floor the middle one of three: the floor above (the way up)
and the floor below (where a drop lands) are always in sight, whichever room they are in (until 2026-11-22 the screen
was the room, and a top floor's way up showed only as a dot blinking on the top row, from 2026-11-21).
"""
import os, sys, heapq

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, '..', 'src', 'games', 'palace_levels.h')

# ---------------------------------------------------------------- the levels
# Each: (name, map lines). Lines are padded with '#' to the level's width.
LEVELS = [
    ('the cells', [
        # room row 0 (floors 0-2): the exit's corridor, the guard's hall, two upper rooms
        "############" "____________" "____________" "############",
        "#==_________" "____ ____1z_" "____________" "############",
        "############" "__________*_" "__ _________" "____________",
        # room row 1 (floors 3-5): the cell, the climb, the jumps, the spikes and the plate
        "#___________" "____________" "______~_____" "__A_______ #",
        "#___________" "________ ___" "___ ___   __" "___^___a___#",
        "#>__________" "__________##" "______^^^___" "___________#",
    ]),
    ('the halls', [
        # room row 0: the drop (hang from the edge: two floors is too far), the big potion above it, the
        # choppers' hall, a guard, the hole down
        "#>________  " "############" "____________" "____________",
        "#_+_______  " "############" "______ _____" "____________",
        "#___________" "___x____x___" "________2___" "_____ ######",
        # room row 1: loose floor to run over, a shaft to hang down, spikes, a plate, the gate and a guard,
        # the exit
        "############" "############" "____^____ __" "~~~_________",
        "#___________" "____________" "_________ __" "____________",
        "#==_____z___" "___2_____A__" "__^__a______" "____________",
    ]),
    ('the tower', [
        # room row 0: the exit's plate by the hole you come up through, a jump, the climb, a chopper, the door
        "############" "############" "############",
        "############" "############" "__==__x___ #",
        "############" "_z_ ________" "___________#",
        # room row 1: a guard (3), the plate a, two climbs, a loose bridge, the gate A, a potion; the way up
        "############" "________*___" "__________ #",
        "# __________" "___~~~~_____" "___A_______#",
        "#___a_______" "______3_____" "__________ #",
        # room row 2: spikes, a climb by the wall, a chopper under the gap you can't climb from (stood on a blade), the climb up
        "# __________" "____ _______" "___________#",
        "#___________" "____x_______" "__________ #",
        "#>__________" "____^_______" "___________#",
    ]),
    ('the gatehouse', [
        # room row 0: a guard (4), a chopper, a loose bridge (stopped on, a floor down), the plate a at the end; down the one-way shaft
        # (hang from its edge: two floors), a potion up a climb
        "____________" "____________" "____________" "____________",
        "____________" "____________" "__*______ __" "____________",
        "###### _a___" "____~~~_____" "_____x______" "____4_____ #",
        # room row 1: the door behind the gate A at the start, spikes, a guard (3), the exit's plate, the plate b, its gate, spikes for a running jump
        "_____# #____" "## ____^^^__" "___B________" "___________#",
        "_______ ___#" "____________" "_____b___*__" "__z_______ #",
        "#==_A_>_____" "_____^______" "______3_____" "___________#",
    ]),
    ('the pit', [
        # room row 0: hang down the two-floor drop, or a running jump to the big potion; a guard (4), the hole down
        "#>_______  _" "+____ ______" "____________",
        "#__*_____  _" "_______ ____" "____________",
        "#___________" "____________" "____4_____ _",
        # room row 1: a loose bridge over a guard (4) (its debris hits him), down through holes, spikes for a running jump
        "#__ ________" "___~~~~_____" "____________",
        "#___________" "_____4______" "_________ __",
        "#___ _______" "____^^______" "____________",
        # room row 2: two choppers, the two-floor shaft (hang from its edge), the exit's plate, the door
        "#___________" "___x___x____" "__ _________",
        "#___________" "____________" "__ _____*___",
        "#==_________" "____z_______" "____________",
    ]),
    ('the bridges', [
        # room row 0: running jumps over spike pits, a loose bridge (three: jumpable when fallen), a guard (4), a chopper
        # before a jump, the shaft down (hang from its edge)
        "#___________" "____________" "____________" "____________" "____________",
        "#>______   _" "__~~~_______" "_____4______" "__x___   ___" "__________ _",
        "#_______^^^_" "__^^^_______" "____________" "______^^^___" "__________ _",
        # room row 1: the exit's plate, spikes for a running jump, a guard (5), two choppers, the door
        "#___________" "____________" "____*____ __" "___^^^______" "__z_________",
        "#_______ ___" "__x__x______" "_____5______" "____________" "____________",
        "#==_________" "____________" "____________" "____________" "____________",
    ]),
    ('the cistern', [
        # room row 0: a climb, a chopper, a guard (5), the exit's plate, the climb by the wall, a chopper, the door
        "____________" "____________" "____________",
        "#==_________" "_____x______" "__________ #",
        "#_ _________" "____x_______" "______5___z#",
        # room row 1: the cell: walled on the right, gated on the left; drop in from above onto its plate, out by its gate; three climbs
        "# __________" "____________" "____________",
        "#_ _________" "____# ___ __" "____________",
        "#___________" "___A_a_#____" "__________ #",
        # room row 2: spikes, a guard (5), three climbs in a row, a potion off the way
        "____________" "____________" "_________ _#",
        "____________" "______*_____" "________ ___",
        "#>____^_____" "_____5______" "____________",
    ]),
    ('the barracks', [
        # room row 0: the big potion up an optional climb, a loose bridge, two guards (6, 6), a potion between, the exit's plate
        "____________" "____ __+____" "____________" "____________",
        "# __________" "____________" "___~~~______" "______==___#",
        "#_z_________" "*____6______" "______6_____" "________ __#",
        # room row 1: a guard (5), a potion, a chopper, spikes, three climbs in a row
        "____________" "____________" "____________" "_________ _#",
        "____________" "____________" "____________" "__________ #",
        "#>__________" "______5___*_" "___x____^___" "___________#",
    ]),
    ('the choppers', [
        # room row 0: never reached
        "____________" "____________" "____________" "____________" "____________",
        "____________" "____________" "____________" "____________" "____________",
        "____________" "____________" "____________" "____________" "____________",
        # room row 1: start in the middle: the plate b and the exit's plate past two choppers and a guard (6) on the right, the plate a past spikes on the left, then a guard (7) and the door behind both gates
        "____________" "#_ _____7___" "__AB==#_____" "____________" "____________",
        "#____ ______" "____________" "___ ________" "__x__x__x___" "__________ #",
        "#a__________" "____^^______" "____>_______" "__x___x_____" "____6____bz#",
    ]),
    ('the roofs', [
        # room row 0: running jumps over spike pits, a guard (7), the exit's plate, three climbs up to here
        "#==___   ___" "___   ___   " "__z___7_____" "________ #__",
        "#_____^^^___" "___^^^___^^^" "____________" "_______ ____",
        "____________" "____________" "____________" "______ _____",
        # room row 1: running jumps over spike pits, a guard (7), a potion up a climb, a chopper
        "____________" "________ *__" "____________" "___ _x______",
        "#>___   ____" "___   ______" "______7_____" "____________",
        "#____^^^____" "___^^^______" "____________" "___________#",
    ]),
    ('the vaults', [
        # room row 0: a guard (8), a chopper, the plate b at the end of the top floor, the way down: a two-floor shaft between walls
        # (hang from its edge; never climbed back)
        "____________" "____________" "____________" "____________",
        "#____ __b__ " "____________" "____________" "____________",
        "____# #___#_" "____x_______" "_____8______" "_________ _#",
        # room row 1: the vault: the door behind the gate B, a loose bridge, climbs up the right, the way back from the shaft
        "#___________" "_____ ______" "____________" "__________ #",
        "#___________" "__*______ __" "____________" "___________#",
        "#_ _________" "___~~~______" "__B_==_#____" "____________",
        # room row 2: spikes, a guard (7), the exit's plate, the plate a on a ledge above the way (a climb, a drop back), the gate A, three climbs
        "# __________" "____________" "____________" "## ___a____#",
        "#___________" "___A________" "____x_______" "__________ #",
        "#>__________" "_____^______" "____7_______" "______z____#",
    ]),
    ('the throne', [
        # room row 0: a potion, the exit's plate, then the hall: the last guard (9), the duel; the door beyond
        "____________" "____________" "____________",
        "# __*____z__" "______9_____" "______==___#",
        "#___________" "____*_______" "________ __#",
        # room row 1: a chopper, spikes for a running jump, three climbs in a row, a potion
        "____________" "____________" "_________ _#",
        "____________" "____________" "__________ #",
        "#>____x_____" "____^^^_____" "___________#",
    ]),
]


# ---------------------------------------------------------------- the model
class Level:
    def __init__(self, name, lines):
        self.name = name
        w = max(len(l) for l in lines)
        assert w % 12 == 0 and len(lines) % 3 == 0, f'{name}: rooms are 12 x 3 ({w} x {len(lines)})'
        self.lines = [l.ljust(w, '#') for l in lines]
        self.W, self.K = w, len(lines)
        self.RW, self.RH = w // 12, len(lines) // 3
        self.start = None
        self.guards = []
        self.loose = []
        self.gates = {}
        self.plates = {}
        for k, l in enumerate(self.lines):
            for x, c in enumerate(l):
                if c in '<>':
                    assert self.start is None, f'{name}: two starts'
                    self.start = (x, k, 1 if c == '>' else -1)
                elif c in '123456789': self.guards.append((x, k, int(c)))
                elif c == '~': self.loose.append((x, k))
                elif c in 'ABCDEF': self.gates[c] = (x, k)
                elif c in 'abcdef': self.plates[c] = (x, k)
        assert self.start, f'{name}: no start'
        assert '=' in ''.join(self.lines) and 'z' in ''.join(self.lines), f'{name}: no exit or no exit plate'
        for c in self.gates: assert c.lower() in self.plates, f'{name}: gate {c} has no plate'
        for c in self.plates: assert c.upper() in self.gates, f'{name}: plate {c} has no gate'
        assert len(self.loose) <= 16, f'{name}: at most 16 loose tiles'
        assert sum(l.count('*') + l.count('+') for l in self.lines) <= 8, f'{name}: at most 8 potions'
        self.check()

    def ch(self, x, k):
        if x < 0 or k < 0 or x >= self.W or k >= self.K: return '#'
        return self.lines[k][x]

    def check(self):
        """What the game counts on: a tile above a wall has floor (you never fall into a wall), the floor
        under the level's last row is closed, an exit door is two tiles in one room."""
        n = self.name
        for k in range(self.K):
            for x in range(self.W):
                c = self.ch(x, k)
                if c == '#' and k > 0:
                    assert self.ch(x, k - 1) not in ' ~', f'{n}: a gap (or loose floor) above the wall at ({x},{k})'
                if k == self.K - 1:
                    assert c != ' ', f'{n}: a gap in the level\'s bottom floor at x {x}'
                if c == '=' and self.ch(x - 1, k) != '=':
                    assert self.ch(x + 1, k) == '=' and (x + 1) // 12 == x // 12, f'{n}: the exit door at ({x},{k})'
        # a hole (or loose floor) in a room's bottom floor drops you into the room below (its top floor is in
        # sight, a floor under it isn't): the landing must never kill (no spikes there, not three floors down)
        for k in range(2, self.K - 1, 3):
            for x in range(self.W):
                if self.ch(x, k) in ' ~':
                    _, res = fall(self, x, 4 * k, frozenset(self.loose), frozenset('ABCDEF'))
                    assert res != 'dead', f'{n}: falling through ({x},{k}) into the room below kills'


# tile helpers on (level, state of gates / loose)
def floor_at(L, x, k, fallen):
    c = L.ch(x, k)
    if c == ' ': return False
    if c == '~' and (x, k) in fallen: return False
    return True

def free_at(L, x, k, opened):
    """Headroom free: you may stand or move through."""
    c = L.ch(x, k)
    if c == '#': return False
    if c in 'ABCDEF' and c not in opened: return False
    return True

def stand_ok(L, x, k, fallen, opened):
    return free_at(L, x, k, opened) and floor_at(L, x, k, fallen)


def fall(L, x, gy0, fallen, opened):
    """Fall from top row gy0 in column x. Returns (gk, outcome) where outcome is 'ok', 'hurt', 'dead'."""
    gy = gy0
    while True:
        gy += 1
        if gy % 4 == 0:
            k = gy // 4
            if k >= L.K: return None, 'dead'
            if not free_at(L, x, k, opened): return None, 'dead'   # can't happen: check() forbids it
            if floor_at(L, x, k, fallen):
                floors = (gy - gy0) // 4
                if L.ch(x, k) == '^': return k, 'dead'
                return k, 'dead' if floors >= 3 else 'hurt' if floors == 2 else 'ok'


# ---------------------------------------------------------------- the solver
# A state: (gx, gk, face, run, gates opened (frozenset), loose fallen (frozenset), exit open, must)
# run: the last move was a run of a tile in `face`; must: standing on loose floor or a chopper, where you
# can't stop: the next move has to be a run on in `face` or a running jump.
# Moves (the test bot's letters): R L run a tile, r l step (or turn), J standing jump, K running jump,
# U climb up, D hang and drop, E through the exit.

def arrive(L, x, k, how, opened, fallen, exitOpen):
    """Arriving on a standing tile: plates, the exit's plate. Returns (opened, exitOpen, must, ok)."""
    c = L.ch(x, k)
    if c == '^' and how in ('run', 'jump', 'fall'): return opened, exitOpen, False, False
    if c in 'abcdef': opened = opened | {c.upper()}
    if c == 'z': exitOpen = True
    must = c in '~x'
    return opened, exitOpen, must, True

DEAD = 'DEAD'

def moves(L, s, player=False):
    """The solver's moves: falls that hurt refused, never stopping on loose floor or a chopper. player=True adds
    what a player can also do, for the dead-end check: falls that cost a pip, moves that kill (DEAD), a step,
    jump or climb onto loose floor or a chopper, waiting on loose floor till it falls ('w')."""
    x, k, face, run, opened, fallen, exitOpen, must = s
    out = []
    def leave(fl):  # leaving a loose tile: it falls behind you
        if L.ch(x, k) == '~': return fl | {(x, k)}
        return fl
    def landed(lab, nx, nk, res, fl, nface, strict):
        """A fall in column nx ended (nk, res). strict: a jump's or a drop's (not onto loose floor or a
        chopper), else a run's (not onto loose floor)."""
        if res == 'dead':
            if player: out.append((lab, DEAD))
            return
        if res == 'hurt' and not player: return
        o2, e2, m2, ok = arrive(L, nx, nk, 'fall', opened, fl, exitOpen)
        if not ok:
            if player: out.append((lab, DEAD))
            return
        if not player and (m2 if strict else L.ch(nx, nk) == '~'): return
        out.append((lab, (nx, nk, nface, False, o2, fl, e2, m2)))
    # run a tile (turns at once)
    for d, lab in ((1, 'R'), (-1, 'L')):
        if must and d != face: continue
        nx = x + d
        if not free_at(L, nx, k, opened): continue
        fl = leave(fallen)
        if not floor_at(L, nx, k, fl):
            nk, res = fall(L, nx, 4 * k, fl, opened)
            landed(lab, nx, nk, res, fl, d, False)
            continue
        o2, e2, m2, ok = arrive(L, nx, k, 'run', opened, fl, exitOpen)
        if ok: out.append((lab, (nx, k, d, True, o2, fl, e2, m2)))
        elif player: out.append((lab, DEAD))
    if not must:
        # careful step (or turn)
        for d, lab in ((1, 'r'), (-1, 'l')):
            if face != d:
                out.append((lab, (x, k, d, False, opened, fallen, exitOpen, False)))
                continue
            nx = x + d
            if not stand_ok(L, nx, k, fallen, opened): continue
            o2, e2, m2, ok = arrive(L, nx, k, 'step', opened, fallen, exitOpen)
            if ok and (player or not m2): out.append((lab, (nx, k, d, False, o2, fallen, e2, m2)))
    # jumps
    for lab, n in (('J', 2), ('K', 4)):
        if lab == 'J' and must: continue
        if lab == 'K' and not run: continue
        fl = leave(fallen)
        lx = x
        for i in range(1, n + 1):
            if not free_at(L, x + face * i, k, opened): break
            lx = x + face * i
        if lx == x: continue
        if floor_at(L, lx, k, fl):
            o2, e2, m2, ok = arrive(L, lx, k, 'jump', opened, fl, exitOpen)
            if ok and (player or not m2): out.append((lab, (lx, k, face, False, o2, fl, e2, m2)))
            elif not ok and player: out.append((lab, DEAD))
        else:
            nk, res = fall(L, lx, 4 * k, fl, opened)
            landed(lab, lx, nk, res, fl, face, True)
    if must:
        if player and L.ch(x, k) == '~':  # wait on it: it falls, and you with it
            fl = fallen | {(x, k)}
            nk, res = fall(L, x, 4 * k, fl, opened)
            landed('w', x, nk, res, fl, face, False)
        return out
    # climb up: the gap above, a floor beside it (face first)
    if k > 0 and free_at(L, x, k - 1, opened) and not floor_at(L, x, k - 1, fallen):
        for d in (face, -face):
            if stand_ok(L, x + d, k - 1, fallen, opened):
                o2, e2, m2, ok = arrive(L, x + d, k - 1, 'climb', opened, fallen, exitOpen)
                if ok and (player or not m2): out.append(('U', (x + d, k - 1, d, False, o2, fallen, e2, m2)))
                break
    # hang down and drop (face first)
    for d in (face, -face):
        nx = x + d
        if free_at(L, nx, k, opened) and not floor_at(L, nx, k, fallen) and free_at(L, nx, k + 1, opened):
            nk, res = fall(L, nx, 4 * k + 3, fallen, opened)
            landed('D', nx, nk, res, fallen, -d, True)
            break
    # the exit
    if exitOpen and L.ch(x, k) == '=':
        out.append(('E', None))
    return out

COST = {'R': 1, 'L': 1, 'r': 3, 'l': 3, 'J': 5, 'K': 7, 'U': 4, 'D': 4, 'E': 1}

def solve(L):
    sx, sk, sf = L.start
    s0 = (sx, sk, sf, False, frozenset(), frozenset(), False, False)
    dist = {s0: 0}
    prev = {}
    pq = [(0, 0, s0)]
    n = 0
    tick = 1
    while pq:
        d, _, s = heapq.heappop(pq)
        if dist.get(s, 1 << 30) < d: continue
        n += 1
        for lab, t in moves(L, s):
            if t is None:  # out through the exit
                path = [('E', s)]
                while s in prev:
                    lab2, ps = prev[s]
                    path.append((lab2, s))
                    s = ps
                path.reverse()
                return path, n
            nd = d + COST[lab]
            if nd < dist.get(t, 1 << 30):
                dist[t] = nd
                prev[t] = (lab, s)
                heapq.heappush(pq, (nd, tick, t)); tick += 1
    return None, n


def dead_ends(L):
    """Every state a player can reach (moves with player=True). Returns (states, stuck, only_death): stuck
    ones reach neither the exit nor a death (the player could only quit the game: never allowed);
    only_death ones can't reach the exit but can die (and so start the level again): listed for review."""
    sx, sk, sf = L.start
    s0 = (sx, sk, sf, False, frozenset(), frozenset(), False, False)
    seen = {s0}
    order = [s0]
    edges = {}
    i = 0
    while i < len(order):
        s = order[i]
        i += 1
        succ = [t for _, t in moves(L, s, player=True)]
        edges[s] = succ
        for t in succ:
            if t is not None and t != DEAD and t not in seen:
                seen.add(t)
                order.append(t)
    rev = {}
    for s, succ in edges.items():
        for t in succ:
            if t is not None and t != DEAD: rev.setdefault(t, []).append(s)
    def back(goal):
        got = {s for s, succ in edges.items() if any(goal(t) for t in succ)}
        stack = list(got)
        while stack:
            t = stack.pop()
            for s in rev.get(t, ()):
                if s not in got:
                    got.add(s)
                    stack.append(s)
        return got
    out = back(lambda t: t is None)
    escape = back(lambda t: t is None or t == DEAD)
    stuck = [s for s in order if s not in escape]
    only_death = [s for s in order if s in escape and s not in out]
    return len(order), stuck, only_death

def check_guards(L):
    """A guard fights in his room on his floor: at least 6 tiles of plain floor round him there (no spikes,
    loose floor, chopper, gap, wall or gate between), and no loose floor or chopper on that floor of the room
    (the hero is knocked back a tile when hit, and the test bot steps back to its route)."""
    assert len(L.guards) <= 6, f'{L.name}: at most 6 guards'
    for gx, gk, sk in L.guards:
        r0 = gx // 12 * 12
        row = [L.ch(x, gk) for x in range(r0, r0 + 12)]
        assert not any(c in '~x' for c in row), f'{L.name}: loose floor or a chopper on the floor of the guard at ({gx},{gk})'
        plain = lambda c: c not in ' #^~xABCDEF'
        a = b = gx - r0
        while a > 0 and plain(row[a - 1]): a -= 1
        while b < 11 and plain(row[b + 1]): b += 1
        assert b - a + 1 >= 6, f'{L.name}: the guard at ({gx},{gk}) has {b - a + 1} tiles to fight on (6 at least)'

# ---------------------------------------------------------------- out
TILE = {' ': 0, '_': 1, '#': 2, '^': 3, '~': 4, 'x': 5, '*': 6, '+': 7, '=': 8, 'z': 9}
# plates 10..15 (a..f), gates 16..21 (A..F); guards and the start stand on floor (1)

def tile_code(c):
    if c in TILE: return TILE[c]
    if c in 'abcdef': return 10 + ord(c) - ord('a')
    if c in 'ABCDEF': return 16 + ord(c) - ord('A')
    if c in '123456789<>': return 1
    raise ValueError(c)

def show(L, route=None):
    marks = {}
    if route:
        for i, (lab, s) in enumerate(route):
            if s and lab != 'E': marks[(s[0], s[1])] = lab
    for k, l in enumerate(L.lines):
        if k % 3 == 0: print('  +' + '+'.join(['-' * 12] * L.RW) + '+')
        row = ''.join(l[x] if (x, k) not in marks or l[x] not in ' _' else '.' for x in range(L.W))
        print('  |' + '|'.join(row[i:i + 12] for i in range(0, L.W, 12)) + '|')
    print('  +' + '+'.join(['-' * 12] * L.RW) + '+')

def main():
    levels = [Level(n, lines) for n, lines in LEVELS]
    out = ['/* palace_levels.h: written by tools/palace_levels.py (the maps are there); do not edit.',
           '   Included by game_palace.cpp (namespace palace) and its test. */', '']
    out.append(f'#define N_LEVELS {len(levels)}')
    for i, L in enumerate(levels):
        route, n = solve(L)
        print(f'level {i + 1}: {L.name}: {L.RW} x {L.RH} rooms, {len(L.guards)} guards, {len(L.loose)} loose, '
              f'{len(L.gates)} gates; searched {n} states')
        if not route:
            show(L)
            sys.exit(f'level {i + 1} ({L.name}) cannot be finished')
        print('  route: ' + ''.join(lab for lab, _ in route))
        check_guards(L)
        ns, stuck, only_death = dead_ends(L)
        where = lambda ss: sorted({(t[0] // 12 + 1, t[1] // 3 + 1, t[0] % 12 + 1, t[1] % 3 + 1) for t in ss})
        if stuck:
            show(L)
            sys.exit(f'level {i + 1} ({L.name}): {len(stuck)} of {ns} states are stuck (no exit, no death): '
                     f'(room across, room down, column, floor) {where(stuck)[:12]}')
        print(f'  {ns} player states, none stuck; {len(only_death)} can only die (the exit lost): '
              f'{where(only_death)[:10]}{" ..." if len(where(only_death)) > 10 else ""}')
        show(L, route)
        tiles = [tile_code(c) for l in L.lines for c in l]
        out.append(f'static const uint8_t TILES_{i}[] PROGMEM = {{')
        for k in range(L.K):
            out.append('    ' + ', '.join(str(t) for t in tiles[k * L.W:(k + 1) * L.W]) + ',')
        out.append('};')
        g = [v for (x, k, sk) in L.guards for v in (x, k, sk)]
        out.append(f'static const uint8_t GUARDS_{i}[] PROGMEM = {{{", ".join(map(str, g)) or "0"}}};')
        out.append('#ifdef KC_HOST')
        out.append(f'/* the solver\'s route: a move letter, then where the hero stands after it (gx, gk, face) */')
        r = []
        for lab, s in route:
            if lab == 'E': r += [f"'E'", '0', '0', '0']
            else: r += [f"'{lab}'", str(s[0]), str(s[1]), '1' if s[2] > 0 else '0']
        out.append(f'static const uint8_t ROUTE_{i}[] = {{{", ".join(r)}, 0}};')
        out.append('#endif')
    out.append('')
    out.append('static const LevelDef LEVELS[N_LEVELS] PROGMEM = {')
    for i, L in enumerate(levels):
        sx, sk, sf = L.start
        out.append(f'    {{TILES_{i}, GUARDS_{i}, {L.RW}, {L.RH}, {sx}, {sk}, {0 if sf > 0 else 1}, {len(L.guards)}}},')
    out.append('};')
    out.append('#ifdef KC_HOST')
    out.append('static const uint8_t* const ROUTES[N_LEVELS] = {' + ', '.join(f'ROUTE_{i}' for i in range(len(levels))) + '};')
    out.append('#endif')
    open(OUT, 'w').write('\n'.join(out) + '\n')
    print(f'wrote {os.path.relpath(OUT)}')

if __name__ == '__main__':
    main()
