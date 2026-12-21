"""Builds PolyBrick's wild animals: brick-built creatures in moving parts.

    blender -b -P art/creatures/build_creatures.py

Writes art/creatures/creatures.blend (every animal, its parts parented to its body with their origins on the joints,
so you can pose them in Blender), and for the game:
  models/<animal>_<part>_<group>.obj   one mesh per part and colour group, in the animal's own space
  models_far/<animal>_<group>.obj      the whole animal per colour group, without studs, for far away
  models/<animal>.rig.json             the parts, their joints, roles and colours (read by the game)
  glb/<animal>.glb                     the posable animal for viewers
  renders/creatures.png                a lineup

Every animal is made of lattice cells, like the nature models (art/nature/build_nature.py): a cell is one stud across
and one plate tall, scaled by the animal's `scale` (a rabbit is built from small bricks, an elephant from full-size
ones). Cells are (x, y, z): x across (left is negative), y up in plates, z forward (the animal faces +Z), x and z in
studs. The game animates the parts procedurally: legs swing about their hips and bend at the knee, the head and neck
nod, tails sway, and each animal fights in its own way (a lion rakes with a paw, a zebra or horse turns and kicks, an
elephant dips its tusks and throws its head up). Birds (0.21) have two legs and a pair of wings (role "wing"), built
folded along the flanks with the joint at the shoulder: the game swings them out and beats them in the air, and raises
a tom's or peacock's tail (built lying flat behind it) into a fan.
"""
import bpy, bmesh, json, math, os, random

HERE = os.path.dirname(os.path.abspath(__file__))
MODELS = os.path.join(HERE, "models")
MODELS_FAR = os.path.join(HERE, "models_far")
GLB = os.path.join(HERE, "glb")
RENDERS = os.path.join(HERE, "renders")
for d in (MODELS, MODELS_FAR, GLB, RENDERS):
    os.makedirs(d, exist_ok=True)

CELL, PLATE = 0.30, 0.12           # metres at scale 1
STUD_R, STUD_H, STUD_SIDES = 0.09, 0.064, 8

bpy.ops.wm.read_factory_settings(use_empty=True)
scene = bpy.context.scene
scene.unit_settings.system = 'METRIC'


# ---------------------------------------------------------------- cell shapes

def box(x0, y0, z0, nx, ny, nz):
    return {(x, y, z) for x in range(x0, x0 + nx) for y in range(y0, y0 + ny) for z in range(z0, z0 + nz)}


def mirror(cells):
    """The same cells on the other side of x = 0 (cell x covers x..x+1, so it mirrors to -x-1)."""
    return {(-x - 1, y, z) for (x, y, z) in cells}


def sym(cells):
    return cells | mirror(cells)


class Part:
    def __init__(self, name, role, pivot, groups, parent="body", **extra):
        self.name, self.role, self.pivot, self.parent = name, role, pivot, parent
        self.groups = {g: set(c) for g, c in groups.items() if c}   # group -> cells
        self.extra = extra                                          # phase, side, front, axis, leaderOnly

    def cells(self):
        out = set()
        for c in self.groups.values():
            out |= c
        return out


def paint(groups, group, cells):
    """Moves `cells` (where present) from any group of a part into `group`."""
    cells = set(cells)
    moved = set()
    for g in list(groups):
        if g == group:
            continue
        hit = groups[g] & cells
        groups[g] -= hit
        moved |= hit
    groups.setdefault(group, set())
    groups[group] |= moved


def leg_set(xs, zs, height, width, front_z, groups_fn, phases, axis="x", knees=None):
    """Four legs: xs = (left x, right x) of each leg's first column, zs = (front z, back z).

    Legs four plates tall or more get a joint part way down: the upper leg (role "leg") swings from the hip and the
    lower leg (role "shin", its child) bends at the knee in front and at the hock behind, so a foot lifts as it swings
    forward and an animal can fold its legs under it. `knees` = (front, hind) knee heights in plates."""
    parts = []
    names = [("fl", xs[0], zs[0], True, -1), ("fr", xs[1], zs[0], True, 1),
             ("bl", xs[0], zs[1], False, -1), ("br", xs[1], zs[1], False, 1)]
    if knees is None and height >= 4:
        knees = (max(1, round(height * 0.42)), max(1, round(height * 0.5)))
    for (tag, x, z, front, side), phase in zip(names, phases):
        cells = box(x, 0, z, width, height, width)
        groups = groups_fn(cells)
        hip = (x + width / 2, height, z + width / 2)
        if not knees:
            parts.append(Part("leg_" + tag, "leg", hip, groups, phase=phase, side=side, front=front, axis=axis))
            continue
        k = knees[0] if front else knees[1]
        upper = {g: {c for c in cs if c[1] >= k} for g, cs in groups.items()}
        lower = {g: {c for c in cs if c[1] < k} for g, cs in groups.items()}
        parts.append(Part("leg_" + tag, "leg", hip, upper, phase=phase, side=side, front=front, axis=axis))
        parts.append(Part("shin_" + tag, "shin", (x + width / 2, k, z + width / 2), lower, parent="leg_" + tag,
                          side=side, front=front))
    return parts


def two_legs(xs, z, height, width, groups_fn, phases=(0.0, 0.5)):
    """A bird's two legs (role "leg", no knees): xs = (left x, right x) of each leg's first column, z its first row."""
    parts = []
    for (tag, x, side), phase in zip((("l", xs[0], -1), ("r", xs[1], 1)), phases):
        cells = box(x, 0, z, width, height, width)
        hip = (x + width / 2, height, z + width / 2)
        parts.append(Part("leg_" + tag, "leg", hip, groups_fn(cells), phase=phase, side=side, front=False))
    return parts


def wings(x_l, x_r, y, z0, length, thick, group="wing", extra=None):
    """A pair of wings folded along the flanks, one column wide: x_l and x_r are the columns, y the lowest plate, z0 the
    back end. Role "wing", with the joint at the shoulder (the front end, against the body's side). `extra(groups,
    cells, side)` may recolour some cells (wing tips)."""
    out = []
    for tag, x, side in (("l", x_l, -1), ("r", x_r, 1)):
        cells = box(x, y, z0, 1, thick, length)
        shoulder = (x + (1 if side < 0 else 0), y + thick / 2, z0 + length)
        groups = {group: cells}
        if extra:
            extra(groups, cells, side)
        out.append(Part("wing_" + tag, "wing", shoulder, groups, side=side))
    return out


def fan(y, z_back, rx, rz, group, rim=None, rim_from=0.72):
    """A half-ellipse of cells lying flat at plate y, from z = -1 back to z_back: a turkey's or peacock's tail, which
    the game raises into a fan. `rim` colours the outer band."""
    cells, edge = set(), set()
    for x in range(-rx - 1, rx + 1):
        for z in range(z_back, 0):
            u, v = (x + 0.5) / rx, (z + 0.5 - (-1)) / rz
            d = u * u + v * v
            if d <= 1.0:
                (edge if d >= rim_from and rim else cells).add((x, y, z))
    groups = {group: cells}
    if rim:
        groups[rim] = edge
    return groups


def hooves(cells, h=1, group="dark"):
    g = {"fur": set(cells), group: {c for c in cells if c[1] < h}}
    g["fur"] -= g[group]
    return g


# ---------------------------------------------------------------- the animals
# Each returns (scale, parts, colours, gait). Colours are per group; the game reads them from the rig.

TROT = (0.0, 0.5, 0.5, 0.0)


def rabbit():
    body = box(-1, 2, -2, 2, 4, 4) | box(-1, 6, -2, 2, 1, 3)
    head = box(-1, 5, 2, 2, 3, 2)
    ears = box(-1, 8, 2, 1, 5, 1) | box(0, 8, 2, 1, 4, 1)
    eyes = {(-1, 7, 3), (0, 7, 3)}
    belly = {c for c in body if c[1] == 2}
    parts = [
        Part("body", "body", (0, 4, 0), {"fur": body - belly, "light": belly}, parent=None),
        Part("head", "head", (0, 6, 2), {"fur": (head - eyes) | ears, "eyes": eyes, "pink": {(-1, 5, 3), (0, 5, 3)} & head}),
        Part("tail", "tail", (0, 5, -2), {"white": box(-1, 5, -3, 2, 2, 1)}),
    ]
    legs = leg_set((-1, 0), (1, -2), 2, 1, 1, lambda c: {"fur": c}, (0.0, 0.08, 0.5, 0.58))
    for p in legs:
        if not p.extra["front"]:   # big hind feet
            p.groups["fur"] |= box(int(p.pivot[0] - 0.5), 0, -2, 1, 1, 2)
    parts += legs
    paint(parts[1].groups, "pink", {(-1, 5, 3), (0, 5, 3)})
    return 0.35, parts, {"fur": "#9a8068", "light": "#d8ccbc", "eyes": "#1a1414", "pink": "#d89a98", "white": "#f0ece6"}, "hop"


def fox():
    LH = 5
    body = box(-1, LH, -3, 2, 4, 6)
    chest = {c for c in body if c[1] == LH or (c[2] >= 2 and c[1] <= LH + 1)}
    head = box(-1, LH + 3, 3, 2, 3, 2) | box(-1, LH + 3, 5, 2, 2, 1)
    ears = {(-1, LH + 6, 3), (-1, LH + 7, 3), (0, LH + 6, 3), (0, LH + 7, 3)}
    eyes = {(-1, LH + 5, 4), (0, LH + 5, 4)}
    nose = {(-1, LH + 4, 5), (0, LH + 4, 5)}
    muzzle = {(-1, LH + 3, 5), (0, LH + 3, 5), (-1, LH + 3, 4), (0, LH + 3, 4)}
    tail = box(-1, LH + 1, -5, 2, 3, 2) | box(-1, LH, -7, 2, 3, 2)
    tip = {c for c in tail if c[2] == -7}
    parts = [
        Part("body", "body", (0, LH + 2, 0), {"fur": body - chest, "white": chest}, parent=None),
        Part("head", "head", (0, LH + 3, 3), {"fur": head - eyes - nose - muzzle | ears, "eyes": eyes, "dark": nose,
                                               "white": muzzle - nose}),
        Part("tail", "tail", (0, LH + 2, -3), {"fur": tail - tip, "white": tip}),
    ]
    parts += leg_set((-1, 0), (2, -3), LH, 1, 2, lambda c: hooves(c, 2), TROT)
    return 0.45, parts, {"fur": "#ce6e2c", "white": "#eee6da", "dark": "#2a2220", "eyes": "#141010"}, "walk"


def deer():
    LH, BH = 10, 6
    body = box(-1, LH, -3, 2, BH, 6) | box(-1, LH + BH, -3, 2, 1, 2)
    belly = {c for c in body if c[1] == LH}
    neck = box(-1, LH + 3, 3, 2, 5, 2) | box(-1, LH + 8, 4, 2, 2, 1)
    head = box(-1, LH + 9, 4, 2, 3, 3) | box(-1, LH + 9, 7, 2, 2, 1)
    eyes = {(-1, LH + 11, 5), (0, LH + 11, 5)}
    nose = {(-1, LH + 10, 7), (0, LH + 10, 7)}
    ears = {(-2, LH + 11, 4), (1, LH + 11, 4), (-2, LH + 12, 4), (1, LH + 12, 4)}
    antlers = set()
    for side in (-1, 0):
        x = -2 if side == -1 else 1
        antlers |= box(x, LH + 12, 5, 1, 4, 1) | box(x, LH + 15, 4, 1, 3, 1) | box(x, LH + 15, 6, 1, 4, 1)
        antlers |= {(x - 1 if side == -1 else x + 1, LH + 17, 6), (x - 1 if side == -1 else x + 1, LH + 18, 6)}
    tail = box(-1, LH + 3, -4, 2, 3, 1)
    parts = [
        Part("body", "body", (0, LH + 3, 0), {"fur": body - belly, "light": belly}, parent=None),
        Part("neck", "neck", (0, LH + 4, 3.5), {"fur": neck}),
        Part("head", "head", (0, LH + 9, 4.5), {"fur": head - eyes - nose | ears, "eyes": eyes, "dark": nose}, parent="neck"),
        Part("antlers", "decor", (0, LH + 12, 5), {"antler": antlers}, parent="head", leaderOnly=True),
        Part("tail", "tail", (0, LH + 5, -3), {"white": tail}),
    ]
    parts += leg_set((-1, 0), (2, -3), LH, 1, 2, lambda c: hooves(c, 1), TROT)
    return 0.6, parts, {"fur": "#96643e", "light": "#dcc8aa", "eyes": "#141010", "dark": "#2c2220",
                        "antler": "#d8c8a0", "white": "#f2ede4"}, "walk"


def boar():
    LH, BH = 4, 6
    body = box(-1, LH, -3, 2, BH, 6) | box(-1, LH + BH, -2, 2, 1, 4)
    ridge = {c for c in body if c[1] == LH + BH}
    head = box(-1, LH + 1, 3, 2, 4, 2) | box(-1, LH + 1, 5, 2, 3, 1)
    snout = box(-1, LH + 1, 6, 2, 2, 1)
    eyes = {(-1, LH + 4, 4), (0, LH + 4, 4)}
    ears = {(-1, LH + 5, 3), (0, LH + 5, 3)}
    tusks = {(-2, LH + 2, 6), (-2, LH + 3, 6), (1, LH + 2, 6), (1, LH + 3, 6)}
    parts = [
        Part("body", "body", (0, LH + 3, 0), {"fur": body - ridge, "dark": ridge}, parent=None),
        Part("head", "head", (0, LH + 3, 3), {"fur": head - snout - eyes | ears, "pink": snout, "eyes": eyes,
                                               "tusk": tusks}),
        Part("tail", "tail", (0, LH + 5, -3), {"dark": {(-1, LH + 4, -4), (-1, LH + 3, -4)}}),
    ]
    parts += leg_set((-1, 0), (2, -3), LH, 1, 2, lambda c: hooves(c, 1), TROT)
    return 0.75, parts, {"fur": "#5a4638", "dark": "#2a2220", "pink": "#9c7c70", "eyes": "#100c0c", "tusk": "#ece4d0"}, "walk"


def wolf():
    LH, BH = 8, 5
    body = box(-1, LH, -3, 2, BH, 7) | box(-1, LH + BH, 1, 2, 1, 3)
    saddle = {c for c in body if c[1] >= LH + BH - 1 and -2 <= c[2] <= 2}
    belly = {c for c in body if c[1] == LH}
    head = box(-1, LH + 4, 4, 2, 4, 3) | box(-1, LH + 4, 7, 2, 2, 2)
    ears = {(-1, LH + 8, 4), (-1, LH + 9, 4), (0, LH + 8, 4), (0, LH + 9, 4)}
    eyes = {(-1, LH + 6, 6), (0, LH + 6, 6)}
    nose = {(-1, LH + 5, 8), (0, LH + 5, 8)}
    muzzle = {c for c in head if c[2] >= 7 and c[1] == LH + 4}
    tail = box(-1, LH + 2, -5, 2, 3, 2) | box(-1, LH, -6, 2, 3, 1)
    parts = [
        Part("body", "body", (0, LH + 2, 0), {"fur": body - saddle - belly, "dark": saddle, "light": belly}, parent=None),
        Part("head", "head", (0, LH + 4, 4), {"fur": head - eyes - nose - muzzle | ears, "eyes": eyes, "dark": nose,
                                               "light": muzzle}),
        Part("tail", "tail", (0, LH + 3, -3), {"fur": tail}),
    ]
    parts += leg_set((-1, 0), (2, -3), LH, 1, 2, lambda c: {"fur": c}, TROT)
    return 0.55, parts, {"fur": "#7e7c78", "dark": "#4a4846", "light": "#cdc8be", "eyes": "#d8b040"}, "walk"


def bear():
    LH, BH = 5, 8
    body = box(-2, LH, -4, 4, BH, 8) | box(-2, LH + BH, 0, 4, 2, 3)   # a hump over the shoulders
    head = box(-1, LH + 5, 4, 2, 5, 3) | box(-2, LH + 6, 4, 4, 3, 2)
    snout = box(-1, LH + 5, 7, 2, 3, 1)
    nose = {(-1, LH + 7, 7), (0, LH + 7, 7)}
    eyes = {(-2, LH + 8, 5), (1, LH + 8, 5)}
    ears = {(-2, LH + 9, 4), (1, LH + 9, 4), (-2, LH + 10, 4), (1, LH + 10, 4)}
    parts = [
        Part("body", "body", (0, LH + 4, 0), {"fur": body}, parent=None, rear=(0, LH, -3)),
        Part("head", "head", (0, LH + 7, 4), {"fur": head - eyes | ears, "light": snout - nose, "dark": nose, "eyes": eyes}),
        Part("tail", "tail", (0, LH + 6, -4), {"fur": {(-1, LH + 6, -5), (0, LH + 6, -5)}}),
    ]
    parts += leg_set((-2, 0), (2, -4), LH, 2, 2, lambda c: hooves(c, 1), TROT)
    return 0.8, parts, {"fur": "#60402a", "light": "#9c7a5a", "dark": "#1c1412", "eyes": "#100c0c"}, "walk"


def zebra():
    LH, BH = 10, 6
    body = box(-1, LH, -4, 2, BH, 8)
    neck = box(-1, LH + 3, 4, 2, 5, 2) | box(-1, LH + 7, 5, 2, 3, 1)
    mane = {(x, y, z) for (x, y, z) in neck if (z == 4 and y >= LH + 6) or (z == 5 and y >= LH + 9)}
    head = box(-1, LH + 8, 6, 2, 3, 3) | box(-1, LH + 8, 9, 2, 2, 1)
    muzzle = {c for c in head if c[2] >= 8}
    eyes = {(-1, LH + 10, 7), (0, LH + 10, 7)}
    ears = {(-1, LH + 11, 6), (0, LH + 11, 6)}
    tail = box(-1, LH + 3, -5, 1, 4, 1) | {(-1, LH + 1, -5), (-1, LH + 2, -5)}
    stripe = lambda cells: {c for c in cells if (c[2] * 2 + c[1]) % 5 in (0, 1)}
    parts = [
        Part("body", "body", (0, LH + 3, 0), {"white": body - stripe(body), "stripes": stripe(body)}, parent=None),
        Part("neck", "neck", (0, LH + 4, 4.5), {"white": neck - stripe(neck) - mane, "stripes": stripe(neck) | mane}),
        Part("head", "head", (0, LH + 9, 6.5), {"white": head - muzzle - eyes | ears, "stripes": muzzle, "eyes": eyes},
             parent="neck"),
        Part("tail", "tail", (0, LH + 5, -4), {"stripes": tail}),
    ]
    parts += leg_set((-1, 0), (3, -4), LH, 1, 3,
                     lambda c: {"white": c - stripe(c) - {x for x in c if x[1] < 1}, "stripes": stripe(c) | {x for x in c if x[1] < 1}},
                     TROT)
    return 0.7, parts, {"white": "#ecebe6", "stripes": "#1c1a1a", "eyes": "#0c0a0a"}, "walk"


def horse():
    LH, BH = 11, 6
    body = box(-1, LH, -4, 2, BH, 8) | box(-1, LH + BH, 1, 2, 1, 2)          # withers over the shoulders
    belly = set()
    neck = box(-1, LH + 3, 4, 2, 6, 2) | box(-1, LH + 8, 5, 2, 3, 1)
    mane = {(x, y, z) for (x, y, z) in neck if (z == 4 and y >= LH + 6) or (z == 5 and y >= LH + 10)}
    head = box(-1, LH + 9, 6, 2, 3, 3) | box(-1, LH + 9, 9, 2, 2, 1)
    eyes = {(-1, LH + 11, 7), (0, LH + 11, 7)}
    ears = {(-1, LH + 12, 6), (0, LH + 12, 6)}
    blaze = {(-1, LH + 11, 8), (0, LH + 11, 8), (-1, LH + 10, 9), (0, LH + 10, 9)}
    muzzle = {(-1, LH + 9, 9), (0, LH + 9, 9)}
    forelock = {(-1, LH + 12, 7), (0, LH + 12, 7)}
    tail = box(-1, LH + 1, -5, 2, 5, 1) | box(-1, LH - 2, -6, 2, 4, 1)
    parts = [
        Part("body", "body", (0, LH + 3, 0), {"coat": body - belly}, parent=None),
        Part("neck", "neck", (0, LH + 4, 4.5), {"coat": neck - mane, "dark": mane}),
        Part("head", "head", (0, LH + 10, 6.5), {"coat": head - eyes - blaze - muzzle | ears, "white": blaze,
                                                  "dark": muzzle | forelock, "eyes": eyes}, parent="neck"),
        Part("tail", "tail", (0, LH + 5, -4), {"dark": tail}),
    ]
    # Bay: a brown coat with black legs, mane and tail.
    parts += leg_set((-1, 0), (3, -4), LH, 1, 3,
                     lambda c: {"coat": {x for x in c if x[1] >= 4}, "dark": {x for x in c if x[1] < 4}}, TROT)
    return 0.75, parts, {"coat": "#8a5532", "dark": "#231a16", "white": "#efe9e0", "eyes": "#0c0a0a"}, "walk"


def giraffe():
    LH, BH = 16, 7
    body = box(-1, LH, -3, 2, BH, 7) | box(-1, LH + BH, 1, 2, 2, 3)
    neck = set()
    for i in range(7):  # a slanted neck: rises three plates per step, a stud forward every other step
        neck |= box(-1, LH + 4 + i * 3, 3 + i // 2, 2, 4, 2)
    top = LH + 4 + 6 * 3 + 4
    head = box(-1, top - 1, 6, 2, 3, 3) | box(-1, top - 1, 9, 2, 2, 1)
    ossicones = {(-1, top + 2, 6), (0, top + 2, 6), (-1, top + 3, 6), (0, top + 3, 6)}
    eyes = {(-1, top + 1, 7), (0, top + 1, 7)}
    muzzle = {c for c in head if c[2] == 9}
    tail = box(-1, LH + 2, -4, 1, 5, 1)
    rng = random.Random(3)
    spot = lambda cells: {c for c in cells if (c[0] * 7 + c[1] // 2 * 3 + c[2] * 5 + rng.randint(0, 1)) % 4 == 0}
    bs, ns = spot(body), spot(neck)
    parts = [
        Part("body", "body", (0, LH + 3, 0), {"fur": body - bs, "spots": bs}, parent=None),
        Part("neck", "neck", (0, LH + 5, 4), {"fur": neck - ns, "spots": ns}),
        Part("head", "head", (0, top, 7), {"fur": head - eyes - muzzle, "dark": ossicones | muzzle, "eyes": eyes},
             parent="neck"),
        Part("tail", "tail", (0, LH + 6, -3), {"fur": tail - {(-1, LH + 2, -4)}, "dark": {(-1, LH + 2, -4)}}),
    ]
    parts += leg_set((-1, 0), (2, -3), LH, 1, 2, lambda c: {"fur": c - {x for x in c if x[1] < 1}, "dark": {x for x in c if x[1] < 1}}, TROT)
    return 0.75, parts, {"fur": "#d8a85a", "spots": "#8a5428", "dark": "#3c2a1e", "eyes": "#0c0a0a"}, "walk"


def elephant():
    LH, BH = 11, 12
    body = box(-3, LH, -5, 6, BH, 10) | box(-2, LH + BH, -3, 4, 1, 6)
    head = box(-2, LH + 4, 5, 4, 9, 3)
    eyes = {(-2, LH + 10, 6), (1, LH + 10, 6)}
    trunk = box(-1, LH - 6, 8, 2, 13, 1) | box(-1, LH - 7, 9, 2, 2, 1)
    tusks = box(-2, LH + 3, 8, 1, 2, 2) | box(1, LH + 3, 8, 1, 2, 2) | {(-2, LH + 4, 9), (1, LH + 4, 9)}
    ear_l = box(-4, LH + 5, 5, 1, 8, 3) | box(-5, LH + 6, 5, 1, 6, 3)
    ear_r = mirror(ear_l)
    tail = box(-1, LH + 4, -6, 1, 6, 1)
    parts = [
        Part("body", "body", (0, LH + 6, 0), {"skin": body}, parent=None),
        Part("head", "head", (0, LH + 8, 5), {"skin": head - eyes, "eyes": eyes, "tusk": tusks}),
        Part("trunk", "trunk", (0, LH + 6, 8.5), {"skin": trunk}, parent="head"),
        Part("ear_l", "ear", (-4, LH + 9, 5), {"skin": ear_l, }, parent="head", side=-1),
        Part("ear_r", "ear", (4, LH + 9, 5), {"skin": ear_r}, parent="head", side=1),
        Part("tail", "tail", (0, LH + 10, -5), {"skin": tail - {(-1, LH + 4, -6)}, "dark": {(-1, LH + 4, -6)}}),
    ]
    paint(parts[3].groups, "inner", {c for c in ear_l if c[0] == -4 and LH + 7 <= c[1] <= LH + 10})
    paint(parts[4].groups, "inner", {c for c in ear_r if c[0] == 3 and LH + 7 <= c[1] <= LH + 10})
    parts += leg_set((-3, 1), (3, -5), LH, 2, 3, lambda c: {"skin": c - {x for x in c if x[1] < 1}, "dark": {x for x in c if x[1] < 1}}, TROT)
    return 1.0, parts, {"skin": "#807c7c", "eyes": "#141010", "tusk": "#efe8d6", "inner": "#a08a88", "dark": "#4a4646"}, "walk"


def lion():
    LH, BH = 8, 6
    body = box(-1, LH, -4, 2, BH, 8)
    belly = {c for c in body if c[1] == LH}
    head = box(-1, LH + 4, 4, 2, 4, 3) | box(-1, LH + 4, 7, 2, 2, 1)
    eyes = {(-1, LH + 6, 6), (0, LH + 6, 6)}
    nose = {(-1, LH + 5, 7), (0, LH + 5, 7)}
    ears = {(-1, LH + 8, 4), (0, LH + 8, 4)}
    mane = (box(-2, LH + 2, 3, 4, 8, 3) - box(-1, LH + 2, 3, 2, 8, 3)) | box(-1, LH + 8, 3, 2, 2, 3) | box(-1, LH + 2, 3, 2, 2, 1)
    tail = box(-1, LH + 3, -6, 1, 2, 2) | box(-1, LH, -7, 1, 4, 1)
    tuft = {(-1, LH, -7), (-1, LH + 1, -7)}
    parts = [
        Part("body", "body", (0, LH + 3, 0), {"fur": body - belly, "light": belly}, parent=None),
        Part("head", "head", (0, LH + 5, 4), {"fur": head - eyes - nose | ears, "eyes": eyes, "dark": nose}),
        Part("mane", "decor", (0, LH + 5, 4), {"mane": mane - head}, parent="head", leaderOnly=True),
        Part("tail", "tail", (0, LH + 4, -4), {"fur": tail - tuft, "mane": tuft}),
    ]
    parts += leg_set((-1, 0), (2, -4), LH, 1, 2, lambda c: {"fur": c}, TROT)
    return 0.7, parts, {"fur": "#c89c5a", "light": "#e6cfa2", "mane": "#6e4422", "eyes": "#2a1c0c", "dark": "#3a2418"}, "walk"


def scorpion():
    body = box(-2, 3, -2, 4, 3, 6) | box(-1, 6, -1, 2, 1, 4)
    eyes = {(-1, 6, 2), (0, 6, 2)}
    parts = [Part("body", "body", (0, 4, 0), {"shell": body - eyes, "eyes": eyes}, parent=None)]
    # Eight legs: out from the side, then down to the ground.
    for i, z in enumerate((2, 0, -1, -2)):
        for side in (-1, 1):
            if side == 1:
                cells = box(2, 4, z, 2, 1, 1) | box(4, 0, z, 1, 5, 1)
            else:
                cells = mirror(box(2, 4, z, 2, 1, 1) | box(4, 0, z, 1, 5, 1))
            parts.append(Part(f"leg_{'l' if side < 0 else 'r'}{i}", "leg", (2 * side, 4.5, z + 0.5), {"shell": cells},
                              phase=((i + (0 if side < 0 else 1)) % 2) * 0.5, side=side, front=i < 2, axis="y"))
    for side in (-1, 1):
        claw = box(1, 4, 4, 1, 2, 3) | box(1, 3, 7, 3, 3, 2) | {(3, 3, 9), (1, 3, 9), (1, 4, 9)}
        if side < 0:
            claw = mirror(claw)
        parts.append(Part(f"claw_{'l' if side < 0 else 'r'}", "claw", (1.5 * side, 5, 4), {"shell": claw}, side=side))
    tail = box(-1, 4, -4, 2, 3, 2) | box(-1, 6, -6, 2, 4, 2) | box(-1, 10, -6, 2, 4, 2) | box(-1, 13, -4, 2, 3, 2)
    stinger = box(-1, 12, -2, 2, 2, 1) | {(-1, 11, -1), (0, 11, -1)}
    parts.append(Part("stinger", "stinger", (0, 5, -3), {"shell": tail, "tip": stinger}))
    return 0.7, parts, {"shell": "#5c4030", "eyes": "#0c0a0a", "tip": "#d07a2a"}, "scuttle"


def spider():
    abdomen = box(-2, 4, -6, 4, 6, 5) | box(-1, 10, -5, 2, 1, 3)
    marking = {(-1, 10, -5), (0, 10, -5), (-1, 10, -3), (0, 10, -3), (-1, 10, -4), (0, 10, -4)}
    head = box(-1, 4, -1, 2, 4, 4)
    eyes = {(-1, 7, 3), (0, 7, 3), (-1, 6, 3), (0, 6, 3)}
    parts = [Part("body", "body", (0, 6, -1), {"black": abdomen - marking | head - eyes, "red": marking | eyes}, parent=None)]
    for i, z in enumerate((2, 1, 0, -1)):
        for side in (-1, 1):
            spread = 1 if i in (0, 3) else 0
            dz = (1 if i < 2 else -1) * spread
            cells = box(1, 7, z, 1, 1, 1) | box(2, 8, z + dz, 2, 1, 1) | box(4, 5, z + dz, 1, 3, 1) | box(5, 0, z + dz, 1, 5, 1)
            if side < 0:
                cells = mirror(cells)
            parts.append(Part(f"leg_{'l' if side < 0 else 'r'}{i}", "leg", (1 * side, 7.5, z + 0.5), {"black": cells},
                              phase=((i + (0 if side < 0 else 1)) % 2) * 0.5, side=side, front=i < 2, axis="y"))
    fangs = {(-1, 4, 3), (0, 4, 3)}
    parts.append(Part("head", "head", (0, 5, 2), {"red": fangs}))
    return 0.7, parts, {"black": "#262224", "red": "#b0202a"}, "scuttle"


# ---------------------------------------------------------------- birds (0.21)
# Two legs, a pair of wings built folded along the flanks (the game spreads and beats them), a tail that a tom or a
# peacock raises into a fan. Beaks, combs and wattles are coloured cells of the head.

def pigeon():
    body = box(-1, 4, -2, 2, 3, 4)
    neckband = {c for c in body if c[2] == 1 and c[1] == 6}
    head = box(-1, 7, 1, 2, 2, 2)
    eyes = {(-1, 8, 2), (0, 8, 2)}
    beak = {(-1, 7, 3), (0, 7, 3)}
    tail = box(-1, 5, -4, 2, 1, 2)
    parts = [
        Part("body", "body", (0, 5, 0), {"grey": body - neckband, "sheen": neckband}, parent=None),
        Part("head", "head", (0, 7, 1), {"grey": head - eyes, "eyes": eyes, "beak": beak}),
        Part("tail", "tail", (0, 5.5, -2), {"dark": tail}),
    ]
    parts += wings(-2, 1, 6, -2, 4, 1, "wing", lambda g, cells, side: paint(g, "dark", {c for c in cells if c[2] == -2}))
    parts += two_legs((-1, 0), -1, 4, 1, lambda c: {"legs": c})
    return 0.25, parts, {"grey": "#8a8c96", "sheen": "#5a7a6a", "dark": "#4c4e58", "eyes": "#1a1414", "beak": "#4a4040",
                         "legs": "#c86a5a", "wing": "#9a9ca6"}, "walk"


def seagull():
    body = box(-1, 5, -2, 2, 3, 5)
    mantle = {c for c in body if c[1] == 7}
    head = box(-1, 8, 1, 2, 2, 2)
    eyes = {(-1, 9, 2), (0, 9, 2)}
    beak = {(-1, 8, 3), (0, 8, 3)}
    tail = box(-1, 6, -3, 2, 1, 1)
    parts = [
        Part("body", "body", (0, 6, 0), {"white": body - mantle, "wing": mantle}, parent=None),
        Part("head", "head", (0, 8, 1), {"white": head - eyes, "eyes": eyes, "beak": beak}),
        Part("tail", "tail", (0, 6.5, -2), {"white": tail}),
    ]
    parts += wings(-2, 1, 7, -3, 5, 1, "wing", lambda g, cells, side: paint(g, "dark", {c for c in cells if c[2] == -3}))
    parts += two_legs((-1, 0), -1, 5, 1, lambda c: {"legs": c})
    return 0.3, parts, {"white": "#eceef0", "wing": "#a8acb4", "dark": "#2a2a30", "eyes": "#141414", "beak": "#e8c040",
                        "legs": "#d8b060"}, "walk"


def chicken():
    body = box(-1, 5, -2, 2, 4, 4)
    tail = box(-1, 8, -3, 2, 2, 1) | box(-1, 10, -4, 2, 2, 1)
    neck = box(-1, 9, 1, 2, 3, 1)
    head = box(-1, 12, 1, 2, 2, 2)
    comb = box(-1, 14, 1, 2, 1, 2)
    wattle = {(-1, 11, 2), (0, 11, 2)}
    beak = {(-1, 12, 3), (0, 12, 3)}
    eyes = {(-1, 13, 2), (0, 13, 2)}
    parts = [
        Part("body", "body", (0, 6, 0), {"body": body}, parent=None),
        Part("neck", "neck", (0, 9, 1.5), {"hackle": neck}),
        Part("head", "head", (0, 12, 1.5), {"hackle": head - eyes, "eyes": eyes, "beak": beak, "red": comb | wattle}, parent="neck"),
        Part("tail", "tail", (0, 8.5, -2), {"tail": tail}),
    ]
    parts += wings(-2, 1, 7, -2, 3, 2, "wing")
    parts += two_legs((-1, 0), -1, 5, 1, lambda c: {"legs": c})
    return 0.3, parts, {"body": "#b8602e", "tail": "#283c2c", "hackle": "#d8a040", "red": "#d02020", "beak": "#e0b040",
                        "legs": "#e0b040", "eyes": "#141414", "wing": "#a0502a"}, "walk"


def turkey():
    body = box(-2, 6, -3, 4, 5, 6)
    neck = box(-1, 11, 2, 2, 4, 1)
    head = box(-1, 15, 2, 2, 2, 2)
    snood = {(-1, 14, 3), (0, 14, 3)}
    beak = {(-1, 15, 4), (0, 15, 4)}
    eyes = {(-1, 16, 3), (0, 16, 3)}
    tail = box(-2, 8, -5, 4, 1, 2)
    tips = {c for c in tail if c[2] == -5}
    parts = [
        Part("body", "body", (0, 8, 0), {"body": body}, parent=None),
        Part("neck", "neck", (0, 11, 2.5), {"neck": neck}),
        Part("head", "head", (0, 15, 2.5), {"head": head - eyes, "eyes": eyes, "beak": beak, "red": snood}, parent="neck"),
        Part("tail", "tail", (0, 8.5, -3), {"tail": tail - tips, "light": tips}),
        Part("fan", "tail", (0, 8.5, -3), fan(8, -9, 4, 5.5, "tail", "light"), leaderOnly=True),
    ]
    parts += wings(-3, 2, 8, -3, 4, 2, "wing", lambda g, cells, side: paint(g, "light", {c for c in cells if c[2] == -3}))
    parts += two_legs((-2, 1), -1, 6, 1, lambda c: {"legs": c})
    return 0.45, parts, {"body": "#5c4034", "wing": "#6a4a38", "neck": "#4a3a34", "head": "#9ab0c8", "red": "#d03030",
                         "beak": "#d8c080", "tail": "#4a3a30", "light": "#d8c8a8", "legs": "#c88a80", "eyes": "#141414"}, "walk"


def peacock():
    body = box(-1, 6, -3, 2, 4, 5)
    neck = box(-1, 10, 1, 2, 5, 1)
    head = box(-1, 15, 1, 2, 2, 2)
    crest = {(-1, 17, 1), (0, 17, 1)}
    beak = {(-1, 15, 3), (0, 15, 3)}
    eyes = {(-1, 16, 2), (0, 16, 2)}
    tail = box(-1, 7, -4, 2, 1, 1)
    train = fan(7, -13, 4, 9.5, "train")
    spots = {(x, 8, z) for (x, y, z) in train["train"] if z <= -6 and (x + z) % 3 == 0}
    train["eye"] = spots
    parts = [
        Part("body", "body", (0, 8, 0), {"blue": body}, parent=None),
        Part("neck", "neck", (0, 10, 1.5), {"blue": neck}),
        Part("head", "head", (0, 15, 1.5), {"blue": head - eyes, "eyes": eyes, "beak": beak, "crest": crest}, parent="neck"),
        Part("tail", "tail", (0, 7.5, -3), {"train": tail}),
        Part("train", "tail", (0, 7.5, -3), train, leaderOnly=True),
    ]
    parts += wings(-2, 1, 8, -3, 4, 2, "brown")
    parts += two_legs((-1, 0), -1, 6, 1, lambda c: {"legs": c})
    return 0.45, parts, {"blue": "#2858b0", "brown": "#7a5a3a", "train": "#2a7a48", "eye": "#d8b030", "crest": "#2a9aa0",
                         "beak": "#c8c0a0", "legs": "#8a8078", "eyes": "#141414"}, "walk"


def swan():
    body = box(-2, 5, -4, 4, 4, 8)
    neck = box(-1, 9, 2, 2, 2, 1) | box(-1, 11, 3, 2, 5, 1) | box(-1, 16, 4, 2, 2, 1)
    head = box(-1, 18, 3, 2, 2, 3)
    beak = {(-1, 18, 6), (0, 18, 6)}
    mask = {(-1, 18, 5), (0, 18, 5)}
    eyes = {(-1, 19, 4), (0, 19, 4)}
    tail = box(-1, 8, -5, 2, 1, 1) | {(-1, 9, -5), (0, 9, -5)}
    parts = [
        Part("body", "body", (0, 7, 0), {"white": body}, parent=None),
        Part("neck", "neck", (0, 9, 2.5), {"white": neck}),
        Part("head", "head", (0, 18, 4), {"white": head - eyes - mask, "eyes": eyes, "beak": beak, "mask": mask}, parent="neck"),
        Part("tail", "tail", (0, 8.5, -4), {"white": tail}),
    ]
    parts += wings(-3, 2, 7, -4, 6, 2, "white")
    parts += two_legs((-2, 1), -1, 5, 1, lambda c: {"legs": c})
    return 0.5, parts, {"white": "#f2f2ee", "beak": "#e07a30", "mask": "#202020", "legs": "#303030", "eyes": "#141414"}, "waddle"


def goose():
    body = box(-2, 5, -3, 4, 4, 6)
    belly = {c for c in body if c[1] == 5}
    neck = box(-1, 9, 2, 2, 5, 1)
    head = box(-1, 14, 2, 2, 2, 3)
    beak = {(-1, 14, 5), (0, 14, 5)}
    eyes = {(-1, 15, 3), (0, 15, 3)}
    tail = box(-1, 7, -4, 2, 1, 1)
    parts = [
        Part("body", "body", (0, 7, 0), {"grey": body - belly, "white": belly}, parent=None),
        Part("neck", "neck", (0, 9, 2.5), {"grey": neck}),
        Part("head", "head", (0, 14, 3.5), {"grey": head - eyes, "eyes": eyes, "beak": beak}, parent="neck"),
        Part("tail", "tail", (0, 7.5, -3), {"white": tail}),
    ]
    parts += wings(-3, 2, 7, -3, 5, 2, "wing")
    parts += two_legs((-2, 1), -1, 5, 1, lambda c: {"legs": c})
    return 0.4, parts, {"grey": "#9a9080", "white": "#e8e4d8", "wing": "#7a7060", "beak": "#e0802a", "legs": "#e0802a",
                        "eyes": "#141414"}, "waddle"


def duck():
    body = box(-1, 4, -2, 2, 3, 5)
    breast = {c for c in body if c[2] >= 1 and c[1] == 4}
    neck = box(-1, 7, 2, 2, 2, 1)
    ring = {(-1, 7, 2), (0, 7, 2)}
    head = box(-1, 9, 2, 2, 2, 2)
    beak = {(-1, 9, 4), (0, 9, 4)}
    eyes = {(-1, 10, 3), (0, 10, 3)}
    tail = box(-1, 5, -3, 2, 1, 1) | {(-1, 6, -3), (0, 6, -3)}
    parts = [
        Part("body", "body", (0, 5, 0), {"brown": body - breast, "chestnut": breast}, parent=None),
        Part("neck", "neck", (0, 7, 2.5), {"green": neck - ring, "white": ring}),
        Part("head", "head", (0, 9, 3), {"green": head - eyes, "eyes": eyes, "beak": beak}, parent="neck"),
        Part("tail", "tail", (0, 5.5, -2), {"dark": tail}),
    ]
    parts += wings(-2, 1, 6, -2, 4, 1, "wing", lambda g, cells, side: paint(g, "blue", {c for c in cells if c[2] == -1}))
    parts += two_legs((-1, 0), -1, 3, 1, lambda c: {"legs": c})
    return 0.3, parts, {"brown": "#8a6e4c", "chestnut": "#6a3a2a", "green": "#2a6a3a", "white": "#f0ece4", "wing": "#7a6244",
                        "blue": "#3858b8", "beak": "#e8c040", "legs": "#e88a30", "dark": "#2a2a28", "eyes": "#141414"}, "waddle"


# ---- Livestock (0.22). Horns on the males (maleOnly) where the females go without, udders on the females
# (femaleOnly); a sheep's and a llama's "wool" group is left off once it's shorn, until it grows back.

def fleece(core, pad_x=1, pad_y=1, pad_z=1):
    """A layer of wool round a body: the box one cell bigger each way, less the body and the lower corners."""
    xs = [c[0] for c in core]; ys = [c[1] for c in core]; zs = [c[2] for c in core]
    outer = box(min(xs) - pad_x, min(ys) - pad_y, min(zs) - pad_z, max(xs) - min(xs) + 1 + 2 * pad_x,
                max(ys) - min(ys) + 1 + 2 * pad_y, max(zs) - min(zs) + 1 + 2 * pad_z)
    wool = outer - core
    # Rounded off: no cell that sticks out on two axes at the bottom or the ends.
    lo_y, hi_z, lo_z = min(ys) - pad_y, max(zs) + pad_z, min(zs) - pad_z
    lo_x, hi_x = min(xs) - pad_x, max(xs) + pad_x
    return {c for c in wool if not ((c[1] == lo_y and (c[0] in (lo_x, hi_x) or c[2] in (lo_z, hi_z)))
                                    or (c[2] in (lo_z, hi_z) and c[0] in (lo_x, hi_x)))}


def cow():
    LH, BH = 7, 7
    body = box(-1, LH, -4, 2, BH, 9) | box(-1, LH + BH, -4, 2, 1, 2) | box(-1, LH + BH, 2, 2, 1, 2)   # hips and withers
    rng = random.Random(5)
    patch = lambda cells: {c for c in cells if (c[0] * 5 + c[1] // 3 * 7 + c[2] * 3 + rng.randint(0, 1)) % 5 < 2}
    neck = box(-1, LH + 2, 5, 2, 4, 2)
    head = box(-1, LH + 2, 7, 2, 4, 2) | box(-1, LH + 2, 9, 2, 2, 1)
    muzzle = {c for c in head if c[2] == 9}
    eyes = {(-1, LH + 5, 8), (0, LH + 5, 8)}
    ears = {(-2, LH + 4, 7), (1, LH + 4, 7)}
    horns = {(-2, LH + 6, 7), (-2, LH + 7, 7), (-3, LH + 7, 7), (1, LH + 6, 7), (1, LH + 7, 7), (2, LH + 7, 7)}
    udder = box(-1, LH - 1, -3, 2, 1, 3)
    tail = box(0, LH + 3, -5, 1, 5, 1) | {(0, LH + 1, -5), (0, LH + 2, -5)}
    tuft = {c for c in tail if c[1] <= LH + 2}
    parts = [
        Part("body", "body", (0, LH + 3, 0), {"coat": body - patch(body), "patch": patch(body)}, parent=None),
        Part("neck", "neck", (0, LH + 4, 5), {"coat": neck - patch(neck), "patch": patch(neck)}),
        Part("head", "head", (0, LH + 4, 7), {"coat": head - muzzle - eyes | ears, "muzzle": muzzle, "eyes": eyes}, parent="neck"),
        Part("horns", "decor", (0, LH + 6, 7), {"horn": horns}, parent="head"),
        Part("udder", "decor", (0, LH, -2), {"muzzle": udder}, femaleOnly=True),
        Part("tail", "tail", (0, LH + 7, -4), {"coat": tail - tuft, "dark": tuft}),
    ]
    parts += leg_set((-1, 0), (3, -4), LH, 1, 3, lambda c: hooves(c, 1), TROT)
    return 0.85, parts, {"coat": "#f0ece2", "patch": "#2a2422", "muzzle": "#d8a090", "eyes": "#141010",
                         "horn": "#e0d4b4", "dark": "#2a2422", "fur": "#f0ece2"}, "walk"


def pig():
    LH, BH = 3, 6
    body = box(-1, LH, -3, 2, BH, 7) | box(-1, LH + BH, -2, 2, 1, 5)
    head = box(-1, LH + 1, 4, 2, 4, 2)
    snout = box(-1, LH + 1, 6, 2, 2, 1)
    eyes = {(-1, LH + 4, 5), (0, LH + 4, 5)}
    ears = {(-2, LH + 5, 4), (1, LH + 5, 4), (-2, LH + 4, 4), (1, LH + 4, 4)}
    tusks = {(-2, LH + 2, 6), (1, LH + 2, 6)}
    tail = {(0, LH + 5, -4), (0, LH + 6, -4), (0, LH + 6, -5)}
    parts = [
        Part("body", "body", (0, LH + 3, 0), {"skin": body}, parent=None),
        Part("head", "head", (0, LH + 3, 4), {"skin": head - eyes | ears, "snout": snout, "eyes": eyes}),
        Part("tusks", "decor", (0, LH + 2, 6), {"tusk": tusks}, parent="head", maleOnly=True),
        Part("tail", "tail", (0, LH + 5, -3), {"skin": tail}),
    ]
    parts += leg_set((-1, 0), (2, -3), LH, 1, 2, lambda c: hooves(c, 1), TROT)
    return 0.7, parts, {"skin": "#e6aa9c", "snout": "#c88078", "eyes": "#141010", "tusk": "#ece4d0", "dark": "#5a4038",
                        "fur": "#e6aa9c"}, "walk"


def sheep():
    LH = 6
    core = box(-1, LH, -3, 2, 4, 6)
    wool = fleece(core) - box(-2, LH - 1, 2, 4, 2, 2)          # the fleece stops short of the neck underneath
    head = box(-1, LH + 3, 3, 2, 3, 2)
    cap = {(-1, LH + 6, 3), (0, LH + 6, 3), (-1, LH + 6, 2), (0, LH + 6, 2)}
    eyes = {(-1, LH + 5, 4), (0, LH + 5, 4)}
    ears = {(-2, LH + 5, 3), (1, LH + 5, 3)}
    horns = {(-2, LH + 4, 2), (-2, LH + 5, 2), (-3, LH + 4, 2), (1, LH + 4, 2), (1, LH + 5, 2), (2, LH + 4, 2)}
    udder = box(-1, LH - 1, -2, 2, 1, 2)
    tail = {(-1, LH + 2, -5), (0, LH + 2, -5), (-1, LH + 1, -5), (0, LH + 1, -5)}
    parts = [
        Part("body", "body", (0, LH + 2, 0), {"skin": core, "wool": wool}, parent=None),
        Part("head", "head", (0, LH + 4, 3), {"face": head - eyes | ears, "eyes": eyes, "wool": cap}),
        Part("horns", "decor", (0, LH + 4, 2), {"horn": horns}, parent="head", maleOnly=True),
        Part("udder", "decor", (0, LH, -1), {"pink": udder}, femaleOnly=True),
        Part("tail", "tail", (0, LH + 3, -4), {"wool": tail}),
    ]
    parts += leg_set((-1, 0), (2, -3), LH, 1, 2, lambda c: {"skin": c}, TROT)
    return 0.6, parts, {"skin": "#5a5250", "wool": "#f2ecdc", "face": "#2e2826", "eyes": "#0c0a0a", "horn": "#c8b890",
                        "pink": "#d8a8a0"}, "walk"


def goat():
    LH, BH = 7, 5
    body = box(-1, LH, -3, 2, BH, 6)
    neck = box(-1, LH + 3, 3, 2, 3, 1) | box(-1, LH + 5, 3, 2, 2, 2)
    head = box(-1, LH + 6, 3, 2, 3, 2) | box(-1, LH + 6, 5, 2, 2, 1)
    eyes = {(-1, LH + 8, 4), (0, LH + 8, 4)}
    beard = {(-1, LH + 5, 5), (0, LH + 5, 5), (-1, LH + 4, 5), (0, LH + 4, 5)}
    ears = {(-2, LH + 8, 3), (1, LH + 8, 3)}
    horns = {(-1, LH + 9, 3), (0, LH + 9, 3), (-1, LH + 10, 2), (0, LH + 10, 2), (-1, LH + 11, 2), (0, LH + 11, 2)}
    big = horns | {(-1, LH + 12, 1), (0, LH + 12, 1), (-1, LH + 13, 1), (0, LH + 13, 1)}
    udder = box(-1, LH - 1, -2, 2, 1, 2)
    tail = {(-1, LH + 5, -4), (0, LH + 5, -4), (-1, LH + 6, -4), (0, LH + 6, -4)}
    parts = [
        Part("body", "body", (0, LH + 2, 0), {"coat": body}, parent=None),
        Part("neck", "neck", (0, LH + 4, 3.5), {"coat": neck}),
        Part("head", "head", (0, LH + 7, 3.5), {"coat": head - eyes | ears, "eyes": eyes, "beard": beard}, parent="neck"),
        Part("horns", "decor", (0, LH + 9, 3), {"horn": horns}, parent="head", femaleOnly=True),
        Part("horns_m", "decor", (0, LH + 9, 3), {"horn": big}, parent="head", maleOnly=True),
        Part("udder", "decor", (0, LH, -1), {"pink": udder}, femaleOnly=True),
        Part("tail", "tail", (0, LH + 5, -3), {"coat": tail}),
    ]
    parts += leg_set((-1, 0), (2, -3), LH, 1, 2, lambda c: hooves(c, 1), TROT)
    return 0.6, parts, {"coat": "#c8b088", "eyes": "#0c0a0a", "beard": "#e8e0cc", "horn": "#5a4a3a", "pink": "#d8a8a0",
                        "dark": "#3a2e26", "fur": "#c8b088"}, "walk"


def llama():
    LH, BH = 10, 6
    core = box(-1, LH, -3, 2, BH, 7)
    wool = fleece(core) - box(-2, LH - 1, 3, 4, 3, 2)
    neck = box(-1, LH + BH - 1, 3, 2, 9, 2)
    neck_wool = box(-2, LH + BH, 2, 4, 5, 4) - neck - core
    head = box(-1, LH + BH + 8, 3, 2, 3, 3) | box(-1, LH + BH + 8, 6, 2, 2, 1)
    eyes = {(-1, LH + BH + 10, 4), (0, LH + BH + 10, 4)}
    muzzle = {c for c in head if c[2] == 6}
    ears = {(-1, LH + BH + 11, 3), (0, LH + BH + 11, 3), (-1, LH + BH + 12, 3), (0, LH + BH + 12, 3)}
    tail = {(-1, LH + 4, -5), (0, LH + 4, -5), (-1, LH + 3, -5), (0, LH + 3, -5)}
    parts = [
        Part("body", "body", (0, LH + 3, 0), {"coat": core, "wool": wool}, parent=None),
        Part("neck", "neck", (0, LH + BH, 4), {"coat": neck, "wool": neck_wool}),
        Part("head", "head", (0, LH + BH + 9, 4), {"coat": head - eyes - muzzle | ears, "muzzle": muzzle, "eyes": eyes}, parent="neck"),
        Part("tail", "tail", (0, LH + 5, -4), {"wool": tail}),
    ]
    parts += leg_set((-1, 0), (2, -3), LH, 1, 2, lambda c: {"coat": c}, TROT)
    return 0.8, parts, {"coat": "#b08a62", "wool": "#ecdcc0", "muzzle": "#4a3a30", "eyes": "#0c0a0a"}, "walk"


ANIMALS = {"rabbit": rabbit, "fox": fox, "deer": deer, "boar": boar, "wolf": wolf, "bear": bear, "zebra": zebra,
           "horse": horse, "giraffe": giraffe, "elephant": elephant, "lion": lion, "scorpion": scorpion, "spider": spider,
           "pigeon": pigeon, "seagull": seagull, "chicken": chicken, "turkey": turkey, "peacock": peacock, "swan": swan,
           "goose": goose, "duck": duck, "cow": cow, "pig": pig, "sheep": sheep, "goat": goat, "llama": llama}


# ---------------------------------------------------------------- meshing

def mesh_cells(name, cells, occupied, studded, scale, offset, pivot):
    """Outside faces of `cells` (hidden where `occupied` has a cell), plus studs on tops `studded` leaves open.
    Vertices are relative to `pivot` (metres, Blender axes), so the object's origin sits on the joint."""
    bm = bmesh.new()
    ox, oz = offset
    cs, ps = CELL * scale, PLATE * scale
    verts = {}
    px, py, pz = pivot

    def v(x, y, z):
        key = (round(x - px, 5), round(y - py, 5), round(z - pz, 5))
        if key not in verts:
            verts[key] = bm.verts.new(key)
        return verts[key]

    # Blender is Z up while building; the export turns it to Y up. Cell (x, y, z) -> Blender (x, -z, y).
    def P(x, y, z):
        return v(x, -z, y)

    for (x, y, z) in cells:
        x0, x1 = x * cs + ox, (x + 1) * cs + ox
        z0, z1 = z * cs + oz, (z + 1) * cs + oz
        y0, y1 = y * ps, (y + 1) * ps
        quads = []
        if (x + 1, y, z) not in occupied: quads.append((P(x1, y0, z0), P(x1, y1, z0), P(x1, y1, z1), P(x1, y0, z1)))
        if (x - 1, y, z) not in occupied: quads.append((P(x0, y0, z1), P(x0, y1, z1), P(x0, y1, z0), P(x0, y0, z0)))
        if (x, y, z + 1) not in occupied: quads.append((P(x1, y0, z1), P(x1, y1, z1), P(x0, y1, z1), P(x0, y0, z1)))
        if (x, y, z - 1) not in occupied: quads.append((P(x0, y0, z0), P(x0, y1, z0), P(x1, y1, z0), P(x1, y0, z0)))
        if (x, y + 1, z) not in occupied: quads.append((P(x0, y1, z0), P(x0, y1, z1), P(x1, y1, z1), P(x1, y1, z0)))
        if (x, y - 1, z) not in occupied: quads.append((P(x0, y0, z0), P(x1, y0, z0), P(x1, y0, z1), P(x0, y0, z1)))
        for q in quads:
            try:
                bm.faces.new(q)
            except ValueError:
                pass

    if studded is not None:
        for (x, y, z) in cells:
            if (x, y + 1, z) in studded:
                continue
            cx, cz, top = (x + 0.5) * cs + ox, (z + 0.5) * cs + oz, (y + 1) * ps
            lo, hi = [], []
            for i in range(STUD_SIDES):
                a = 2 * math.pi * (i + 0.5) / STUD_SIDES
                sx, sz = cx + STUD_R * scale * math.cos(a), cz + STUD_R * scale * math.sin(a)
                lo.append(bm.verts.new((sx - px, -sz - py, top - pz)))
                hi.append(bm.verts.new((sx - px, -sz - py, top + STUD_H * scale - pz)))
            for i in range(STUD_SIDES):
                j = (i + 1) % STUD_SIDES
                bm.faces.new((lo[j], hi[j], hi[i], lo[i]))
            bm.faces.new(hi)

    bm.normal_update()
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
    me = bpy.data.meshes.new(name)
    bm.to_mesh(me)
    bm.free()
    obj = bpy.data.objects.new(name, me)
    bpy.context.collection.objects.link(obj)
    return obj


def lin(c):
    return c / 12.92 if c <= 0.04045 else ((c + 0.055) / 1.055) ** 2.4


def rgb(hexcol):
    h = hexcol.lstrip('#')
    return [int(h[i:i + 2], 16) for i in (0, 2, 4)]


MATS = {}
def mat(hexcol):
    if hexcol in MATS:
        return MATS[hexcol]
    m = bpy.data.materials.new(hexcol)
    c = [lin(v / 255) for v in rgb(hexcol)]
    m.use_nodes = True
    m.node_tree.nodes["Principled BSDF"].inputs["Base Color"].default_value = (*c, 1)
    m.node_tree.nodes["Principled BSDF"].inputs["Roughness"].default_value = 0.45
    m.diffuse_color = (*c, 1)
    MATS[hexcol] = m
    return m


def select_only(objs):
    bpy.ops.object.select_all(action='DESELECT')
    for o in objs:
        o.select_set(True)
    bpy.context.view_layer.objects.active = objs[0]


def export_obj(obj, path):
    select_only([obj])
    bpy.ops.wm.obj_export(filepath=path, export_selected_objects=True, apply_modifiers=True, global_scale=1.0,
                          forward_axis='NEGATIVE_Z', up_axis='Y', export_materials=False, export_uv=False,
                          export_normals=True)


# ---------------------------------------------------------------- build everything

roots = []
report = []
for name, fn in ANIMALS.items():
    scale, parts, colours, gait = fn()
    cs, ps = CELL * scale, PLATE * scale
    everything = set()
    for p in parts:
        everything |= p.cells()
    xs = [c[0] for c in everything]
    zs = [c[2] for c in everything]
    ys = [c[1] for c in everything]
    # Centre the animal on its footprint; feet at y = 0.
    offset = (-(min(xs) + max(xs) + 1) / 2 * cs, -(min(zs) + max(zs) + 1) / 2 * cs)
    size = [(max(xs) - min(xs) + 1) * cs, (max(ys) + 1) * ps, (max(zs) - min(zs) + 1) * cs]
    # The body box the game uses for hits: the body part's own cells.
    body = next(p for p in parts if p.role == "body").cells()
    bx = [c[0] for c in body]
    bz = [c[2] for c in body]

    def metres(pc):
        """A pivot in cell units -> metres in the game's axes (x, y up, z forward)."""
        return (pc[0] * cs + offset[0], pc[1] * ps, pc[2] * cs + offset[1])

    root = bpy.data.objects.new(name, None)
    bpy.context.collection.objects.link(root)
    rig = {"format": "polybrick.rig", "version": 1, "name": name, "scale": scale, "gait": gait,
           "size": [round(v, 3) for v in size],
           "body": [round((max(bx) - min(bx) + 1) * cs, 3), round((max(bz) - min(bz) + 1) * cs, 3)],
           "parts": [], "far": []}
    objs = {}
    for p in parts:
        gx, gy, gz = metres(p.pivot)
        pivot_b = (gx, -gz, gy)       # Blender axes
        occ = p.cells()
        entry = {"name": p.name, "role": p.role, "parent": p.parent,
                 "pivot": [round(gx, 4), round(gy, 4), round(gz, 4)], "meshes": []}
        for k in ("phase", "side", "front", "axis", "leaderOnly", "maleOnly", "femaleOnly"):
            if k in p.extra:
                entry[k] = p.extra[k]
        if "rear" in p.extra:
            rx, ry, rz = metres(p.extra["rear"])
            entry["rear"] = [round(rx, 4), round(ry, 4), round(rz, 4)]
        group_objs = []
        for g, cells in p.groups.items():
            if not cells:
                continue
            stem = f"{name}_{p.name}_{g}"
            obj = mesh_cells(stem, cells, occ, everything, scale, offset, pivot_b)
            obj.location = pivot_b
            obj.data.materials.append(mat(colours[g]))
            export_obj(obj, os.path.join(MODELS, stem + ".obj"))
            entry["meshes"].append({"mesh": f"art/creatures/models/{stem}.obj", "color": rgb(colours[g]), "group": g})
            group_objs.append(obj)
            report.append((stem, len(obj.data.polygons)))
        # One object per part in the .blend: join its colour groups (materials stay per face).
        if len(group_objs) > 1:
            select_only(group_objs)
            bpy.context.view_layer.objects.active = group_objs[0]
            bpy.ops.object.join()
        part_obj = group_objs[0]
        part_obj.name = f"{name}_{p.name}"
        objs[p.name] = (part_obj, pivot_b)
        rig["parts"].append(entry)
    # Parent the parts on their joints: body to the root, the rest to their parent part.
    for p in parts:
        obj, pv = objs[p.name]
        parent_name = p.parent
        if parent_name is None:
            obj.parent = root
            continue
        pobj, ppv = objs[parent_name]
        obj.parent = pobj
        obj.location = (pv[0] - ppv[0], pv[1] - ppv[1], pv[2] - ppv[2])
    # Far version: the whole animal per colour group, no studs.
    by_group = {}
    for p in parts:
        if p.extra.get("leaderOnly") or p.extra.get("maleOnly") or p.extra.get("femaleOnly"):
            continue
        for g, cells in p.groups.items():
            by_group.setdefault(g, set()).update(cells)
    far_occ = set()
    for c in by_group.values():
        far_occ |= c
    for g, cells in by_group.items():
        stem = f"{name}_{g}"
        far = mesh_cells(stem + "_far", cells, far_occ, None, scale, offset, (0, 0, 0))
        export_obj(far, os.path.join(MODELS_FAR, stem + ".obj"))
        rig["far"].append({"mesh": f"art/creatures/models_far/{stem}.obj", "color": rgb(colours[g]), "group": g})
        bpy.data.objects.remove(far, do_unlink=True)
    with open(os.path.join(MODELS, f"{name}.rig.json"), "w") as f:
        json.dump(rig, f, indent=1)
        f.write("\n")
    # The posable animal for viewers.
    tree = [root] + [o for o in bpy.data.objects if o.parent is not None and (o.parent == root or o.name.startswith(name + "_"))]
    select_only(tree)
    bpy.ops.export_scene.gltf(filepath=os.path.join(GLB, f"{name}.glb"), export_format='GLB', use_selection=True,
                              export_apply=True, export_yup=True)
    roots.append((name, root, size))
    print(f"{name:10s} scale {scale:.2f}  size {size[0]:.2f} x {size[1]:.2f} x {size[2]:.2f} m  body {rig['body']}")

# ---------------------------------------------------------------- hit effects
# Small pieces the game throws when something is hit (docs/ARCHITECTURE.md, hit effects): a 1x1 round plate (blood
# droplets in the stylized setting), a 1x1 square plate (dust and chips), and a 2x2 round tile laid flat (splats).
# Centred on the origin, in metres; the game scales and colours them.

def fx_round(name, radius, height, sides=12, stud=True):
    bm = bmesh.new()
    bmesh.ops.create_cone(bm, cap_ends=True, segments=sides, radius1=radius, radius2=radius, depth=height)
    if stud:
        top = bmesh.ops.create_cone(bm, cap_ends=True, segments=8, radius1=STUD_R, radius2=STUD_R, depth=STUD_H)
        bmesh.ops.translate(bm, vec=(0, 0, height / 2 + STUD_H / 2), verts=top["verts"])
    me = bpy.data.meshes.new(name)
    bm.to_mesh(me)
    bm.free()
    obj = bpy.data.objects.new(name, me)
    bpy.context.collection.objects.link(obj)
    export_obj(obj, os.path.join(MODELS, name + ".obj"))
    bpy.data.objects.remove(obj, do_unlink=True)


fx_round("fx_round_plate", CELL / 2 - 0.004, PLATE)
fx_round("fx_splat", CELL - 0.004, 0.02, sides=16, stud=False)
chip = mesh_cells("fx_chip", {(0, 0, 0)}, {(0, 0, 0)}, set(), 1.0, (-CELL / 2, -CELL / 2), (0, 0, PLATE / 2))
export_obj(chip, os.path.join(MODELS, "fx_chip.obj"))
bpy.data.objects.remove(chip, do_unlink=True)

# Lay them out in a row, smallest first is how they were listed; face the camera at three quarters.
x_at = 0.0
for name, root, size in roots:
    w = max(size[0], size[2])
    root.location = (x_at + w / 2, 0, 0)
    root.rotation_euler = (0, 0, math.radians(-60))
    x_at += w + 0.5

ground = bpy.data.meshes.new("ground")
gobj = bpy.data.objects.new("ground", ground)
bm = bmesh.new()
for x, y in ((-2, -8), (x_at + 2, -8), (x_at + 2, 8), (-2, 8)):
    bm.verts.new((x, y, 0))
bm.faces.new(bm.verts)
bm.to_mesh(ground)
bm.free()
bpy.context.collection.objects.link(gobj)
ground.materials.append(mat("#cfd6c4"))

bpy.ops.wm.save_as_mainfile(filepath=os.path.join(HERE, "creatures.blend"))

cam_data = bpy.data.cameras.new("cam")
cam_data.type = 'ORTHO'
cam_data.ortho_scale = x_at + 1.5
cam = bpy.data.objects.new("cam", cam_data)
bpy.context.collection.objects.link(cam)
cam.location = (x_at / 2, -30, 10)
cam.rotation_euler = (math.radians(76), 0, 0)
scene.camera = cam
sun = bpy.data.objects.new("sun", bpy.data.lights.new("sun", 'SUN'))
sun.rotation_euler = (math.radians(50), math.radians(10), math.radians(30))
bpy.context.collection.objects.link(sun)
sun.data.energy = 3.5
scene.render.engine = 'CYCLES'
scene.cycles.device = 'CPU'
scene.cycles.samples = int(os.environ.get("CREATURE_SAMPLES", "24"))
scene.render.resolution_x = 2800
scene.render.resolution_y = 700
scene.world = bpy.data.worlds.new("w")
scene.world.use_nodes = True
scene.world.node_tree.nodes["Background"].inputs["Color"].default_value = (0.5, 0.65, 0.8, 1)
scene.world.node_tree.nodes["Background"].inputs["Strength"].default_value = 0.9
scene.render.filepath = os.path.join(RENDERS, "creatures.png")
bpy.ops.render.render(write_still=True)

print("\nfaces per mesh:")
for stem, n in report:
    print(f"  {stem:32s} {n:6d}")
