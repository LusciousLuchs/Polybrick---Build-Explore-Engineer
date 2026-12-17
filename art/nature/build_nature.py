"""Builds PolyBrick's nature and workstation models: brick-built trees, bushes, rocks, ores, workstations and
(from crops.py beside it) the growth stages of farmed crops.

    blender -b -P art/nature/build_nature.py

Writes art/nature/nature.blend, one OBJ per colour group in three levels of detail, and a preview render in
art/nature/renders/nature.png:
    models/        studs on every open top (near the player)
    models_far/    no studs, flat faces merged into rectangles (middle distance)
    models_lod2/   coarsened to blocks of 2 x 2 studs by 2 bricks, merged the same way (far away)

Most models are made of lattice cells, the same grid the player builds on: a cell is one stud across (0.30 m) and one
plate tall (0.12 m). A model lists its cells per colour group; the script meshes the outside faces and puts a stud on
every cell whose top is open. Units are world metres, Y up, origin at the centre of the model's base. The game
colours each group (data/world/features.json, data/survival/stations.json), so the OBJ files carry no materials.

Foliage is different: leaves, grass blades, fronds and berries are free-form plant pieces (thin, curved, double-sided)
around a dark core, built by the helpers under "free-form pieces". Their OBJ files carry a vertex colour, a grey shade
that the game multiplies by the group's colour: dark inside a canopy and at the foot of a blade, light at the tips.
A free group still lists cells, which stand in for it in the far version and when centring the model.

    NATURE_SAMPLES=n      render samples for the preview (default 24)
    NATURE_FOCUS=a,b      also render a close-up of these models to NATURE_FOCUS_OUT (default renders/focus.png)
    NATURE_NO_PREVIEW=1   skip the big preview render
"""
import bpy, bmesh, math, os, random
from mathutils import Matrix, Vector

HERE = os.path.dirname(os.path.abspath(__file__))
MODELS = os.path.join(HERE, "models")
MODELS_FAR = os.path.join(HERE, "models_far")
MODELS_LOD2 = os.path.join(HERE, "models_lod2")
RENDERS = os.path.join(HERE, "renders")
for d in (MODELS, MODELS_FAR, MODELS_LOD2, RENDERS):
    os.makedirs(d, exist_ok=True)

CELL, PLATE = 0.30, 0.12           # metres
STUD_R, STUD_H, STUD_SIDES = 0.09, 0.064, 8

bpy.ops.wm.read_factory_settings(use_empty=True)
scene = bpy.context.scene
scene.unit_settings.system = 'METRIC'


# ---------------------------------------------------------------- cell shapes
# A shape is a set of (x, y, z) cells: x and z in studs, y in plates.

def box(x0, y0, z0, nx, ny, nz):
    return {(x, y, z) for x in range(x0, x0 + nx) for y in range(y0, y0 + ny) for z in range(z0, z0 + nz)}


def column(x, z, y0, h, w=1):
    return box(x, y0, z, w, h, w)


def disc(cx, cz, r, y0, h=1):
    """A round layer of radius r studs centred on cell (cx, cz)."""
    out = set()
    ri = int(math.ceil(r))
    for x in range(-ri, ri + 1):
        for z in range(-ri, ri + 1):
            if x * x + z * z <= r * r + 0.3:
                out |= box(cx + x, y0, cz + z, 1, h, 1)
    return out


def blob(cx, cy, cz, rx, ry, rz, rng=None, rough=0.0):
    """An ellipsoid (radii in studs, studs, plates), optionally ragged."""
    out = set()
    for x in range(-int(rx) - 1, int(rx) + 2):
        for z in range(-int(rz) - 1, int(rz) + 2):
            for y in range(-int(ry) - 1, int(ry) + 2):
                d = (x / rx) ** 2 + (y / ry) ** 2 + (z / rz) ** 2
                if rng is not None:
                    d += (rng.random() - 0.5) * rough
                if d <= 1.0:
                    out.add((cx + x, cy + y, cz + z))
    return {c for c in out if c[1] >= 0}


def line(x0, y0, z0, dx, dy, dz, n, w=1):
    out = set()
    for i in range(n):
        out |= box(x0 + dx * i, y0 + dy * i, z0 + dz * i, w, 1, w)
    return out


# ---------------------------------------------------------------- free-form pieces
# A Geo holds triangles and quads in metres (cell lattice origin at 0, Y up) with a shade per vertex. Thin pieces are
# double-sided (a front and a back with their own vertices), because the game culls back faces.

def C(x, y, z):
    """A point given in cells (x and z in studs, y in plates), in metres."""
    return Vector((x * CELL, y * PLATE, z * CELL))


class Geo:
    def __init__(self):
        self.v = []      # (position, shade)
        self.f = []      # (vertex indices, smooth)

    def vert(self, p, s):
        self.v.append((Vector(p), max(0.0, min(1.0, s))))
        return len(self.v) - 1

    def sheet(self, rows, shades, smooth=True):
        """A thin surface through rows of points, each row left to right as seen from the front; a row may be a
        single point. Front faces, then the back with its own vertices."""
        for back in (False, True):
            idx = [[self.vert(p, s) for p, s in zip(r, sh)] for r, sh in zip(rows, shades)]
            for a, b in zip(idx, idx[1:]):
                if len(a) == len(b):
                    faces = [(a[i], a[i + 1], b[i + 1], b[i]) for i in range(len(a) - 1)]
                elif len(b) == 1:
                    faces = [(a[i], a[i + 1], b[0]) for i in range(len(a) - 1)]
                else:
                    faces = [(a[0], b[i + 1], b[i]) for i in range(len(b) - 1)]
                for f in faces:
                    self.f.append((tuple(reversed(f)) if back else f, smooth))

    def lathe(self, base, prof, segs, rx=1.0, rz=1.0, rng=None, rough=0.0, smooth=True):
        """A closed or open surface of revolution about the vertical through `base`, facing out. prof lists
        (height, radius, shade) from the top down; a radius of 0 closes that end. rx, rz stretch it."""
        rows = []
        for (h, r, s) in prof:
            if r <= 1e-6:
                rows.append([self.vert(base + Vector((0, h, 0)), s)])
                continue
            row = []
            for j in range(segs):
                th = 2 * math.pi * j / segs
                k = 1 + (rng.uniform(-rough, rough) if rng else 0.0)
                row.append(self.vert(base + Vector((r * rx * math.cos(th) * k, h, r * rz * math.sin(th) * k)), s))
            rows.append(row)
        for a, b in zip(rows, rows[1:]):
            n = len(b) if len(a) == 1 else len(a)
            for j in range(n):
                k = (j + 1) % n
                if len(a) == 1:
                    self.f.append(((a[0], b[k], b[j]), smooth))
                elif len(b) == 1:
                    self.f.append(((b[0], a[j], a[k]), smooth))
                else:
                    self.f.append(((a[j], a[k], b[k], b[j]), smooth))

    def ellipsoid(self, c, r, rings, segs, shade, rng=None, rough=0.0, smooth=True):
        """shade(y) for y from -1 (bottom) to 1 (top)."""
        prof = []
        for i in range(rings + 1):
            y = math.cos(math.pi * i / rings)
            prof.append((r.y * y, math.sin(math.pi * i / rings), shade(y)))
        self.lathe(c, prof, segs, r.x, r.z, rng, rough, smooth)


def leaf(g, base, d, up, length, width, profile, bend=0.0, fold=0.25, shade=(0.6, 1.0), crease=True):
    """One leaf or blade from `base` along `d`, its face toward `up`. profile: half-widths (as a fraction of
    width / 2) at evenly spaced rows from the base to the tip, 0 for a point. bend: radians it curls over its length,
    the tip toward its back (a leaf facing up droops). fold: how far the edges rise off the midrib, as a fraction of
    the half-width (below 0 they hang). crease: a midrib vertex, so the two halves catch the light differently."""
    d = Vector(d).normalized()
    up = Vector(up)
    up = (up - d * up.dot(d)).normalized()
    side = up.cross(d)
    n = len(profile) - 1
    step = length / n
    rot = Matrix.Rotation(bend / n, 3, side)
    p = Vector(base)
    rows, shades = [], []
    for i, w in enumerate(profile):
        s = shade[0] + (shade[1] - shade[0]) * i / n
        hw = w * width / 2
        lift = up * (fold * hw)
        if hw < 1e-6:
            rows.append([p.copy()])
            shades.append([s])
        elif crease:
            rows.append([p + side * hw + lift, p.copy(), p - side * hw + lift])
            shades.append([s, s * 0.88, s])
        else:
            rows.append([p + side * hw + lift, p - side * hw + lift])
            shades.append([s, s])
        if i < n:
            d = rot @ d
            up = rot @ up
            p = p + d * step
    g.sheet(rows, shades)


# Leaf outlines: half-widths from the base to the tip.
BROAD = (0.25, 1.0, 0.65, 0.0)
SIMPLE = (0.25, 1.0, 0.0)
BIG = (0.15, 0.7, 0.95, 1.0, 0.8, 0.45, 0.0)
FROND = (0.35, 0.85, 0.55, 1.0, 0.6, 0.9, 0.5, 0.65, 0.0)          # a fir bough: a saw-toothed edge
PALM = (0.12, 0.7, 0.35, 0.95, 0.45, 1.0, 0.45, 0.9, 0.4, 0.7, 0.3, 0.45, 0.0)
SMALL = (0.3, 1.0, 0.6, 0.0)
BLADE = (1.0, 0.85, 0.55, 0.0)
BLADE_FAR = (1.0, 0.6, 0.0)


def spray(g, hub, normal, heading, rng, n=3, length=0.55, width=0.26, spread=0.9, bend=0.5, lift=0.25,
          shade=(0.6, 1.0), profile=BROAD, crease=True, fold=0.25):
    """A fan of n leaves from one point, lying across `normal` and spreading about `heading`."""
    normal = Vector(normal).normalized()
    heading = Vector(heading)
    heading = (heading - normal * heading.dot(normal)).normalized()
    side = normal.cross(heading)
    for k in range(n):
        a = spread * ((k / (n - 1)) * 2 - 1) if n > 1 else 0.0
        a += rng.uniform(-0.12, 0.12)
        d = heading * math.cos(a) + side * math.sin(a) + normal * lift
        ln = length * (1 - 0.22 * abs(a) / max(spread, 1e-6)) * rng.uniform(0.9, 1.1)
        leaf(g, hub + normal * (0.004 * k), d, normal, ln, width, profile, bend * rng.uniform(0.8, 1.2), fold,
             shade, crease)


def fib_sphere(n, rng):
    """n points spread evenly over the unit sphere."""
    ga = math.pi * (3 - math.sqrt(5))
    off = rng.random() * 2 * math.pi
    out = []
    for i in range(n):
        y = 1 - 2 * (i + 0.5) / n
        r = math.sqrt(max(0.0, 1 - y * y))
        out.append(Vector((r * math.cos(ga * i + off), y, r * math.sin(ga * i + off))))
    return out


def tangent_down(nrm, rng):
    """A direction along a surface with normal nrm: downhill where there is one, else anywhere."""
    down = Vector((0, -1, 0))
    t = down - nrm * down.dot(nrm)
    if t.length < 0.3:
        t = Matrix.Rotation(rng.uniform(0, 2 * math.pi), 3, nrm) @ nrm.orthogonal()
    return t.normalized()


def clumps_m(clumps):
    """(x, y, z, rx, ry, rz) in cells -> (centre, radii) in metres."""
    return [(C(x + 0.5, y + 0.5, z + 0.5), Vector((rx * CELL, ry * PLATE, rz * CELL))) for (x, y, z, rx, ry, rz) in clumps]


def clump_cells(clumps, rng):
    out = set()
    for (x, y, z, rx, ry, rz) in clumps:
        out |= blob(round(x), round(y), round(z), rx, ry, rz, rng, 0.3)
    return out


def inside(p, c, r):
    q = p - c
    return (q.x / r.x) ** 2 + (q.y / r.y) ** 2 + (q.z / r.z) ** 2 < 1.0


def canopy(clumps, seed, detail, density, core=(0.36, 0.52), core_scale=0.78, skip_below=-0.85, **kw):
    """Leaf sprays over the outside of a few overlapping ellipsoids, with a dark, lumpy core in each to fill the
    gaps (inner leaves in shadow)."""
    rng = random.Random(seed * 7 + detail)
    g = Geo()
    cl = clumps_m(clumps)
    if detail == 2:   # far away: each clump a low lumpy ball the size of its leaves
        for c, r in cl:
            g.ellipsoid(c, r * 1.02, 3, 6, lambda y: 0.5 + 0.3 * (y * 0.5 + 0.5), rng, 0.12, smooth=False)
        return g
    rings, segs = (6, 10) if detail == 0 else (4, 7)
    for c, r in cl:
        g.ellipsoid(c, r * core_scale, rings, segs, lambda y: core[0] + (core[1] - core[0]) * (y * 0.5 + 0.5), rng,
                    0.2, smooth=False)
    far = detail > 0
    for i, (c, r) in enumerate(cl):
        p = 1.6
        area = 4 * math.pi * (((r.x * r.y) ** p + (r.x * r.z) ** p + (r.y * r.z) ** p) / 3) ** (1 / p)
        n = max(4, round(area * density * (0.5 if far else 1.0)))
        for u in fib_sphere(n, rng):
            u = (u + Vector((rng.uniform(-0.12, 0.12), rng.uniform(-0.12, 0.12), rng.uniform(-0.12, 0.12)))).normalized()
            at = c + Vector((u.x * r.x, u.y * r.y, u.z * r.z))
            if any(j != i and inside(at, c2, r2 * 0.92) for j, (c2, r2) in enumerate(cl)):
                continue
            nrm = Vector((u.x / r.x, u.y / r.y, u.z / r.z)).normalized()
            if nrm.y < skip_below:
                continue
            heading = Matrix.Rotation(rng.uniform(-0.9, 0.9), 3, nrm) @ tangent_down(nrm, rng)
            s0 = 0.5 + 0.18 * (nrm.y * 0.5 + 0.5) + rng.uniform(-0.06, 0.06)
            args = dict(kw)
            if far:
                args.update(profile=SIMPLE, crease=False, length=args.get("length", 0.55) * 1.15,
                            width=args.get("width", 0.26) * 1.25)
            spray(g, at - nrm * 0.05, nrm, heading, rng, shade=(s0, min(1.0, s0 + 0.38)), **args)
    return g


class Free:
    """A group of free-form pieces: build(detail) gives the Geo for the near (0), middle (1) and far (2) versions.
    far_shade: for a model that's never drawn far away (small ones) the far version is just its stand-in cells,
    coarsened, in this shade."""
    def __init__(self, build, far_shade=0.7, far=True):
        self.build = build
        self.far_shade = far_shade
        self.far = far


# ---------------------------------------------------------------- models
# name -> [(group, cells, studs)]; the group name becomes <name>_<group>.obj. Groups that share a model hide the faces
# between them.

def tree_broadleaf():
    trunk = column(-1, -1, 0, 30, 2) | line(1, 22, 0, 1, 1, 0, 3) | line(-2, 24, -1, -1, 1, 0, 2)
    trunk |= line(0, 26, 1, 0, 1, 1, 3) | line(-1, 28, -2, 0, 1, -1, 3) | column(0, -1, 30, 7)  # limbs, seen in winter
    clumps = [(0, 36, 0, 3.6, 10, 3.6), (2.6, 30, -1.4, 2.6, 7, 2.6), (-2.6, 31, 1.2, 2.7, 7, 2.6),
              (0.8, 29, 2.6, 2.4, 6.5, 2.4), (-1.2, 30, -2.6, 2.4, 6.5, 2.4), (0.3, 42, -0.6, 2.6, 6.5, 2.6)]
    leaves = clump_cells(clumps, random.Random(11)) - trunk
    build = lambda detail: canopy(clumps, 11, detail, density=3.3, length=0.62, width=0.3, spread=0.85, bend=0.55)
    return [("trunk", trunk, True), ("leaves", leaves, Free(build))]


def conifer_boughs(detail):
    rng = random.Random(31 + detail)
    g = Geo()
    ax = Vector((0.5 * CELL, 0, 0.5 * CELL))     # the trunk's axis
    tiers = [(10, 4.2), (18, 3.6), (26, 3.0), (34, 2.3), (42, 1.6), (49, 1.0)]
    if detail == 2:   # far away: a stack of cones
        for ti, (y, r) in enumerate(tiers):
            reach = r * CELL + 0.25
            g.lathe(ax, [((y + 7) * PLATE, 0.0, 0.75), ((y + 1) * PLATE, reach, 0.55 + 0.02 * ti),
                         ((y + 1) * PLATE, 0.0, 0.4)], 6, smooth=False)
        g.lathe(ax, [(57 * PLATE, 0.0, 0.8), (51 * PLATE, 0.12, 0.6), (51 * PLATE, 0.0, 0.5)], 4, smooth=False)
        return g
    for ti, (y, r) in enumerate(tiers):
        reach = r * CELL + 0.15
        top = (y + 6) * PLATE
        dark = 0.36 + 0.03 * ti
        g.lathe(ax, [(top - 0.02, 0.1, dark + 0.08), (y * PLATE + 0.15, reach * 0.62, dark)], 10 if detail == 0 else 6,
                smooth=False)
        n = round(5 + 1.7 * r) if detail == 0 else round(3 + r)
        a0 = rng.uniform(0, 2 * math.pi)
        for k in range(n):
            a = a0 + 2 * math.pi * k / n + rng.uniform(-0.15, 0.15)
            out = Vector((math.cos(a), 0, math.sin(a)))
            d = out + Vector((0, 0.2, 0))
            width = min(0.55, 0.2 + 0.075 * r) * (1.0 if detail == 0 else 1.3)
            prof, crease = (FROND, True) if detail == 0 else ((0.4, 1.0, 0.0), False)
            leaf(g, ax + Vector((0, top, 0)) + out * 0.06, d, Vector((0, 1, 0)), reach * rng.uniform(1.0, 1.15), width,
                 prof, bend=rng.uniform(0.8, 1.0), fold=0.3, shade=(dark + 0.15, 0.95), crease=crease)
    # The top: a short spike and a few boughs pointing up.
    tip = ax + Vector((0, 51 * PLATE, 0))
    g.lathe(tip, [(0.75, 0.0, 0.9), (0.0, 0.1, 0.5)], 6)
    for k in range(4 if detail == 0 else 3):
        a = 2 * math.pi * k / 4 + 0.4
        out = Vector((math.cos(a), 0, math.sin(a)))
        leaf(g, tip + Vector((0, 0.1, 0)), out * 0.5 + Vector((0, 1, 0)), out, 0.55, 0.2,
             FROND if detail == 0 else (0.4, 1.0, 0.0), bend=-0.3, fold=0.3, shade=(0.55, 0.95), crease=detail == 0)
    return g


def tree_conifer():
    trunk = column(0, 0, 0, 52)
    leaves = set()
    tiers = [(10, 4.2), (18, 3.6), (26, 3.0), (34, 2.3), (42, 1.6), (49, 1.0)]
    for y, r in tiers:
        leaves |= disc(0, 0, r, y, 3)
        leaves |= disc(0, 0, max(0.6, r - 1.1), y + 3, 3)
    leaves |= column(0, 0, 52, 4)
    leaves -= trunk
    return [("trunk", trunk, True), ("leaves", leaves, Free(conifer_boughs, 0.62))]


def big_leaves(clumps, seed, detail):
    """Jungle canopy: big drooping leaves fanning out of each clump's crown, in rings."""
    rng = random.Random(seed + detail)
    g = Geo()
    if detail == 2:
        for c, r in clumps_m(clumps):
            g.ellipsoid(c, Vector((r.x * 1.05, r.y * 1.0, r.z * 1.05)), 3, 7, lambda y: 0.45 + 0.3 * (y * 0.5 + 0.5),
                        rng, 0.12, smooth=False)
        return g
    for ci, (c, r) in enumerate(clumps_m(clumps)):
        g.ellipsoid(c, Vector((r.x * 0.72, r.y * 0.6, r.z * 0.72)), 5 if detail == 0 else 3, 10 if detail == 0 else 6,
                    lambda y: 0.3 + 0.12 * (y * 0.5 + 0.5), rng, 0.18, smooth=False)
        rad = (r.x + r.z) / 2
        # rise, start, bend, size: a crown pointing up, two rings spreading and drooping, and leaves hanging below
        rings = [(0.55, 0.35, 1.3, 1.0), (0.2, 0.75, 1.0, 1.0), (-0.35, 0.85, 0.6, 0.85), (-1.6, 0.8, 0.25, 0.7)]
        for ri, (rise, start, bend, size) in enumerate(rings):
            n = max(5, round(rad * 7 * (1.0 if detail == 0 else 0.55)))
            a0 = rng.uniform(0, 2 * math.pi)
            for k in range(n):
                a = a0 + 2 * math.pi * k / n + rng.uniform(-0.2, 0.2)
                out = Vector((math.cos(a), 0, math.sin(a)))
                hub = c + Vector((out.x * r.x * start * 0.6, r.y * (0.5 - 0.35 * ri), out.z * r.z * start * 0.6))
                d = out + Vector((0, rise, 0))
                ln = min(1.2, rad * 0.85) * size * rng.uniform(0.9, 1.1)
                s0 = 0.42 + 0.06 * (2 - ri) + rng.uniform(-0.05, 0.05)
                prof, crease = (BIG, True) if detail == 0 else ((0.2, 1.0, 0.7, 0.0), False)
                leaf(g, hub, d, Vector((0, 1, 0)), ln, ln * 0.42, prof, bend * rng.uniform(0.85, 1.15), 0.3,
                     (s0, min(1.0, s0 + 0.4)), crease)
    return g


def tree_jungle():
    trunk = column(-1, -1, 0, 60, 2) | box(-2, 0, -2, 4, 3, 4) - box(-1, 0, -1, 2, 3, 2) | column(-1, -1, 0, 3, 2)
    trunk |= line(1, 40, 0, 1, 1, 0, 4) | line(-2, 46, 0, -1, 1, 0, 3)
    clumps = [(0, 62, 0, 6.0, 5, 6.0), (5, 46, 0, 2.2, 3, 2.2), (-5, 51, 0, 2.0, 3, 2.0)]
    leaves = clump_cells(clumps, random.Random(23)) - trunk
    return [("trunk", trunk, True), ("leaves", leaves, Free(lambda detail: big_leaves(clumps, 23, detail), 0.6))]


def palm_fronds(crown, detail):
    rng = random.Random(53 + detail)
    g = Geo()
    g.ellipsoid(crown, Vector((0.22, 0.2, 0.22)), 4, 8 if detail == 0 else 5, lambda y: 0.35 + 0.15 * (y * 0.5 + 0.5))
    fronds = [(2 * math.pi * k / 9, 0.55, 1.9, 1.0) for k in range(9)]           # azimuth, rise, bend, size
    fronds += [(2 * math.pi * (k + 0.5) / 4, 1.6, 1.2, 0.6) for k in range(4)]  # young fronds, nearly upright
    if detail == 2:
        fronds = fronds[0:9:2] + fronds[9:10]
    for (a, rise, bend, size) in fronds:
        a += rng.uniform(-0.15, 0.15)
        out = Vector((math.cos(a), 0, math.sin(a)))
        d = out + Vector((0, rise, 0))
        ln = 1.75 * size * rng.uniform(0.92, 1.08)
        prof, crease = (PALM, True) if detail == 0 else ((0.2, 1.0, 0.8, 0.0), False) if detail == 1 else ((0.3, 1.0, 0.0), False)
        leaf(g, crown + out * 0.1, d, Vector((0, 1, 0)), ln, 0.7 * size, prof, bend * rng.uniform(0.9, 1.1), -0.55,
             (0.5, 1.0), crease)
    return g


def tree_palm():
    trunk = set()
    x = 0
    for y in range(0, 42, 6):
        trunk |= column(x, 0, y, 6)
        if y in (12, 24, 30):
            x += 1
            trunk |= column(x, 0, y + 4, 2)  # the next segment overlaps this one, like a staggered brick
    top = 42
    leaves = set()
    for dx, dz in ((1, 0), (-1, 0), (0, 1), (0, -1), (1, 1), (-1, -1), (1, -1), (-1, 1)):
        for i in range(1, 6):
            drop = 0 if i < 3 else (i - 2) * 2
            leaves.add((x + dx * i, top - drop, dz * i))
            leaves.add((x + dx * i, top - drop - 1, dz * i))
    leaves |= box(x, top, 0, 1, 2, 1)
    leaves -= trunk
    crown = C(x + 0.5, top + 1, 0.5)
    return [("trunk", trunk, True), ("leaves", leaves, Free(lambda detail: palm_fronds(crown, detail), 0.72))]


def acacia_pads(pads, detail):
    rng = random.Random(61 + detail)
    g = Geo()
    for (cx, cz, r, y, h) in pads:
        c = C(cx + 0.5, y + h * 0.5, cz + 0.5)
        rad = r * CELL
        if detail == 2:
            g.ellipsoid(c, Vector((rad * 1.05, h * PLATE * 0.6 + 0.12, rad * 1.05)), 3, 7,
                        lambda y: 0.45 + 0.35 * (y * 0.5 + 0.5), rng, 0.1, smooth=False)
            continue
        g.ellipsoid(c, Vector((rad * 0.85, h * PLATE * 0.6 + 0.04, rad * 0.85)), 4, 10 if detail == 0 else 6,
                    lambda y: 0.3 + 0.15 * (y * 0.5 + 0.5), rng, 0.1)
        top_n = max(4, round(math.pi * rad * rad * (3.2 if detail == 0 else 1.6)))
        rim_n = max(4, round(2 * math.pi * rad * (1.6 if detail == 0 else 0.9)))
        ga = math.pi * (3 - math.sqrt(5))
        spots = []
        for i in range(top_n):                                   # sunflower spiral over the top
            q = math.sqrt((i + 0.5) / top_n) * 0.9
            spots.append((q, ga * i + rng.uniform(-0.2, 0.2), 0.0))
        for i in range(rim_n):                                   # and a ring round the edge, tipped out and down
            spots.append((1.0, 2 * math.pi * i / rim_n + rng.uniform(-0.15, 0.15), 1.0))
        for (q, a, rim) in spots:
            out = Vector((math.cos(a), 0, math.sin(a)))
            at = c + out * (q * rad * 0.85) + Vector((0, h * PLATE * 0.6 * (1 - rim * 0.6) + 0.02, 0))
            nrm = (Vector((0, 1, 0)) + out * (q * 0.6 + rim * 0.9)).normalized()
            heading = Matrix.Rotation(rng.uniform(-1.2, 1.2), 3, nrm) @ (out - nrm * out.dot(nrm))
            s0 = 0.55 + 0.1 * (1 - rim) + rng.uniform(-0.06, 0.06)
            if detail == 0:
                spray(g, at, nrm, heading, rng, n=4, length=0.34, width=0.13, spread=1.1, bend=0.35, lift=0.15,
                      shade=(s0, min(1.0, s0 + 0.35)), profile=SMALL, crease=False, fold=0.2)
            else:
                spray(g, at, nrm, heading, rng, n=3, length=0.4, width=0.18, spread=1.0, bend=0.3, lift=0.15,
                      shade=(s0, min(1.0, s0 + 0.35)), profile=SIMPLE, crease=False, fold=0.2)
    return g


def tree_acacia():
    trunk = column(0, 0, 0, 20) | line(1, 20, 0, 1, 2, 0, 5) | line(-1, 20, 0, -1, 2, 0, 4) | line(0, 20, 1, 0, 2, 1, 3)
    pads = [(4, 0, 3.4, 30, 2), (-3, 1, 2.8, 28, 2), (0, 3, 2.4, 26, 2), (1, 0, 2.0, 32, 1)]
    leaves = set()
    for (cx, cz, r, y, h) in pads:
        leaves |= disc(cx, cz, r, y, h)
    leaves -= trunk
    return [("trunk", trunk, True), ("leaves", leaves, Free(lambda detail: acacia_pads(pads, detail), 0.62))]


def deadwood():
    trunk = column(0, 0, 0, 24) | line(1, 12, 0, 1, 1, 0, 3) | line(-1, 17, 0, -1, 1, 0, 2) | line(0, 20, 1, 0, 2, 1, 2)
    return [("trunk", trunk, True)]


BUSH = [(0, 3, 0, 1.9, 4, 1.9)]


def bush_berries(detail):
    rng = random.Random(7)
    g = Geo()
    if detail == 2:
        return g      # too small to see that far
    (c, r), = clumps_m(BUSH)
    for u in fib_sphere(9, rng)[:7]:                 # the upper part of the bush
        u = (u + Vector((0, 0.25, 0))).normalized()
        nrm = Vector((u.x / r.x, u.y / r.y, u.z / r.z)).normalized()
        at = c + Vector((u.x * r.x, u.y * r.y, u.z * r.z)) + nrm * 0.02
        t = nrm.orthogonal().normalized()
        for k in range(3 if detail == 0 else 1):
            p = at + (Matrix.Rotation(2 * math.pi * k / 3 + rng.uniform(-0.3, 0.3), 3, nrm) @ t) * (0.045 if detail == 0 else 0)
            rb = 0.042 * rng.uniform(0.9, 1.1) * (1.0 if detail == 0 else 1.5)
            prof = [(rb, 0.0, 1.0), (rb * 0.5, rb * 0.87, 0.85), (-rb * 0.5, rb * 0.87, 0.6), (-rb, 0.0, 0.5)]
            g.lathe(p, prof, 6 if detail == 0 else 4)
    return g


def bush():
    leaves = clump_cells(BUSH, random.Random(5))
    top = {}
    for (x, y, z) in leaves:
        top[(x, z)] = max(top.get((x, z), -1), y)
    spots = [(0, 0), (1, 1), (-1, 0), (0, -1), (1, -1)]
    berries = {(x, top[(x, z)] + 1, z) for (x, z) in spots if (x, z) in top}
    berries |= {(2, 3, 0), (-2, 4, 1), (0, 2, -2)} - leaves
    build = lambda detail: canopy(BUSH, 5, detail, density=8, core=(0.3, 0.45), core_scale=0.8, skip_below=-0.45,
                                  length=0.32, width=0.19, spread=0.9, bend=0.5, lift=0.3)
    return [("leaves", leaves, Free(build)), ("berries", berries, Free(bush_berries))]


def blades(g, rng, root, n, height, width, detail, lean=(0.06, 0.4), bend=(0.3, 0.9), shade=(0.4, 1.0)):
    """n grass blades from around `root`, leaning out and arching over."""
    a0 = rng.uniform(0, 2 * math.pi)
    for k in range(n):
        a = a0 + 2 * math.pi * k / n + rng.uniform(-0.4, 0.4)
        out = Vector((math.cos(a), 0, math.sin(a)))
        tilt = rng.uniform(*lean)
        d = Vector((0, math.cos(tilt), 0)) + out * math.sin(tilt)
        face = -out                                  # the blade faces in, so it arches outward
        h = height * rng.uniform(0.75, 1.15)
        s = (shade[0] + rng.uniform(-0.05, 0.05), shade[1] - rng.uniform(0, 0.1))
        if detail == 0:
            leaf(g, root + out * 0.025, d, face, h, width, BLADE, rng.uniform(*bend), 0.0, s, False)
        else:
            leaf(g, root + out * 0.025, d, face, h, width * 1.4, BLADE_FAR, rng.uniform(*bend) * 0.8, 0.0, s, False)


GRASS = [(0, 0, 4), (2, 1, 3), (-2, 0, 2), (1, -2, 3), (-1, 2, 2)]      # (x, z, height in plates) of each clump


def grass_blades(detail):
    rng = random.Random(41)
    g = Geo()
    for (x, z, h) in GRASS:
        n = 2 * h + 1 if detail == 0 else h
        blades(g, rng, C(x + 0.5, 0, z + 0.5), n, h * PLATE + 0.2, 0.07, detail)
    return g


def grass_tuft():
    cells = set()
    for (x, z, h) in GRASS:
        cells |= column(x, z, 0, h)
    return [("", cells, Free(grass_blades, 0.75, far=False))]


REEDS = [(0, 0, 11, True), (2, 1, 9, False), (-2, 0, 12, True), (1, -2, 8, False), (-1, 2, 10, True), (3, -1, 7, False)]


def reed_leaves(detail):
    rng = random.Random(43)
    g = Geo()
    for (x, z, h, head) in REEDS:
        root = C(x + 0.5, 0, z + 0.5)
        blades(g, rng, root, (3, 2, 1)[detail], h * PLATE, 0.06 if detail < 2 else 0.1, min(detail, 1),
               lean=(0.05, 0.22), bend=(0.2, 0.6), shade=(0.45, 1.0))
        if detail == 2:
            continue
        if head:  # a straight stalk up to the head
            leaf(g, root, Vector((0, 1, 0)), Vector((1, 0, 0)), h * PLATE + 0.06, 0.022, (1.0, 1.0), 0.0, 0.0,
                 (0.5, 0.9), False)
    return g


def reed_heads(detail):
    g = Geo()
    if detail == 2:
        return g
    for (x, z, h, head) in REEDS:
        if head:
            p = C(x + 0.5, 0, z + 0.5) + Vector((0, h * PLATE + 0.04, 0))
            prof = [(0.28, 0.0, 0.9), (0.25, 0.03, 0.9), (0.24, 0.038, 0.85), (0.02, 0.038, 0.7), (0.0, 0.0, 0.6)]
            g.lathe(p, prof, 6 if detail == 0 else 4)
    return g


def reeds():
    stalks = set()
    for (x, z, h, _) in REEDS:
        stalks |= column(x, z, 0, h)
    heads = {(x, h, z) for (x, z, h, head) in REEDS if head} | {(x, h + 1, z) for (x, z, h, head) in REEDS if head}
    return [("", stalks, Free(reed_leaves)), ("heads", heads, Free(reed_heads))]


def cactus():
    body = column(0, 0, 0, 18, 2)
    body |= line(2, 6, 0, 1, 0, 0, 1) | column(3, 0, 6, 7) | line(-1, 9, 1, -1, 0, 0, 1) | column(-2, 1, 9, 6)
    return [("", body, True)]


def branches():
    sticks = line(-2, 0, 0, 1, 0, 0, 5) | line(0, 1, -2, 0, 0, 1, 4) | line(1, 0, 1, 1, 0, 1, 2)
    return [("", sticks, False)]


def pebbles():
    return [("", {(0, 0, 0), (1, 0, 1), (-1, 0, 1), (1, 0, -1), (0, 1, 0)}, True)]


def boulder():
    rng = random.Random(9)
    return [("", blob(0, 0, 0, 2.6, 10, 2.4, rng, 0.45) | box(-1, 0, -1, 3, 3, 3), True)]


def ore():
    rng = random.Random(17)
    rock = blob(0, 0, 0, 2.2, 8, 2.0, rng, 0.4) | box(-1, 0, -1, 3, 2, 3)
    top = {}
    for (x, y, z) in rock:
        top[(x, z)] = max(top.get((x, z), -1), y)
    crystals = set()
    for (x, z), h in ((( 0, 0), 3), ((1, -1), 2), ((-1, 1), 2), ((2, 0), 1)):
        if (x, z) in top:
            crystals |= column(x, z, top[(x, z)] + 1, h)
    crystals |= {(3, 2, 0), (3, 3, 0), (-3, 1, 0), (0, 2, 3), (0, 3, 3)}
    crystals -= rock
    return [("rock", rock, True), ("crystals", crystals, False)]


def driftwood():
    log = line(-3, 0, 0, 1, 0, 0, 7) | {(2, 1, 1), (-2, 0, 1), (3, 0, -1)}
    return [("", log, True)]


# Workstations: footprint cells x, z and height in plates, as in data/survival/stations.json.
def station_workbench():                    # 5 x 3, 7 plates
    wood = box(-2, 6, -1, 5, 1, 3) | column(-2, -1, 0, 6) | column(2, -1, 0, 6) | column(-2, 1, 0, 6) | column(2, 1, 0, 6)
    wood |= box(-2, 2, -1, 5, 1, 1)             # a stretcher
    tools = {(-1, 7, 0), (0, 7, 0), (2, 7, 1), (2, 8, 1)}
    return [("", wood, True), ("tools", tools, True)]


def station_stonebench():                   # 4 x 4, 7 plates
    stone = box(-2, 0, -2, 4, 4, 4) | box(-1, 4, -1, 2, 3, 2)
    wood = box(-2, 4, -2, 1, 1, 4) | box(1, 4, -2, 1, 1, 4)
    return [("", stone, True), ("wood", wood, True)]


def station_campfire():                     # 3 x 3, 3 plates
    stones = {(x, 0, z) for x in (-1, 0, 1) for z in (-1, 0, 1)} - {(0, 0, 0)}
    stones = {c for c in stones if abs(c[0]) + abs(c[2]) > 0}
    logs = {(0, 1, -1), (0, 1, 1), (-1, 1, 0), (1, 1, 0), (0, 1, 0)}
    flame = {(0, 2, 0), (0, 3, 0), (0, 4, 0), (0, 2, 1), (1, 2, 0)}
    stones_obj = [("stones", stones, True), ("logs", logs, True)]
    return stones_obj + [("flame", flame, False)]


def station_furnace():                      # 3 x 3, 12 plates
    clay = box(-1, 0, -1, 3, 12, 3) - box(0, 1, -1, 1, 3, 1) - box(0, 12 - 1, 0, 1, 1, 1)
    glow = {(0, 1, 0), (0, 2, 0)}
    return [("", clay, True), ("glow", glow, False)]


def station_casting():                      # 4 x 3, 6 plates
    stone = box(-2, 0, -1, 4, 4, 3) | box(-2, 4, 1, 4, 2, 1)
    molds = {(-1, 4, -1), (0, 4, -1), (1, 4, 0)}
    return [("", stone, True), ("molds", molds, True)]


def station_anvil():                        # 3 x 2, 7 plates
    stump = box(-1, 0, -1, 3, 3, 2)
    iron = box(0, 3, -1, 1, 1, 2) | box(-1, 4, -1, 3, 2, 2)
    hammer = {(1, 6, 0)}
    return [("", stump, True), ("iron", iron, True), ("hammer", hammer, True)]


# Containers: food keeps in them at the storage temperature (cooler in a cellar).
def station_crate():                        # 4 x 3, 6 plates
    whole = box(-2, 0, -1, 4, 6, 3)
    frame = set()
    for x in (-2, 1):
        for z in (-1, 1):
            frame |= column(x, z, 0, 6)       # corner posts
    for y in (0, 5):                          # rims round the bottom and the top
        frame |= {c for c in whole if c[1] == y and (c[0] in (-2, 1) or c[2] in (-1, 1))}
    return [("", whole - frame, True), ("frame", frame, True)]


def station_chest():                        # 5 x 3, 6 plates
    body = box(-2, 0, -1, 5, 4, 3)
    lid = box(-2, 4, -1, 5, 2, 3)
    bands = set()
    for x in (-1, 1):                         # two copper straps over the front, the lid and the back
        bands |= {(x, y, -1) for y in range(6)} | {(x, 5, z) for z in range(-1, 2)} | {(x, y, 1) for y in range(6)}
    bands.add((0, 3, -1))                     # the lock
    return [("", body - bands, True), ("lid", lid - bands, True), ("bands", bands, True)]


def station_jar():                          # 3 x 3, 8 plates
    cross = {(x, z) for x in (-1, 0, 1) for z in (-1, 0, 1) if abs(x) + abs(z) < 2}
    clay = {(x, 0, z) for x, z in cross} | box(-1, 1, -1, 3, 4, 3) | {(x, 5, z) for x, z in cross} | {(0, 6, 0)}
    seal = {(0, 7, 0)}                        # a resin-sealed stopper
    return [("", clay, True), ("seal", seal, True)]


# Preserving (0.14): an icebox keeps food cold on ice; an ice house stores winter's ice; a drying rack and a salt pan
# work in the sun.
def station_icebox():                       # 5 x 4, 7 plates
    whole = box(-2, 0, -2, 5, 7, 4)
    frost = {c for c in whole if c[1] == 5 and (c[0] in (-2, 2) or c[2] in (-2, 1))}   # the cold seam under the lid
    frost |= {(-1, 6, -2), (1, 6, -2)}        # rime on the lid's front corners
    return [("", whole - frost, True), ("frost", frost, True)]


def station_icehouse():                     # 8 x 8, 20 plates
    opening = {(x, y, -4) for x in (-1, 0) for y in range(0, 11)}
    door = {(x, y, -3) for x in (-1, 0) for y in range(0, 11)}
    stone = box(-4, 0, -4, 8, 4, 8) - opening - door
    wood = (box(-4, 4, -4, 8, 9, 8) - opening - door) | door
    thatch = box(-4, 13, -4, 8, 1, 8) | box(-3, 14, -3, 6, 2, 6) | box(-2, 16, -2, 4, 2, 4) | box(-1, 18, -1, 2, 2, 2)
    return [("", wood, True), ("stone", stone, True), ("thatch", thatch, True)]


def station_drying_rack():                  # 6 x 2, 12 plates
    wood = box(-3, 0, -1, 1, 12, 2) | box(2, 0, -1, 1, 12, 2)            # two end posts
    wood |= box(-2, 11, 0, 4, 1, 1) | box(-2, 7, 0, 4, 1, 1)             # two rails
    # Strips of meat hanging from the rails, a gap between each.
    strips = {(x, y, 0) for x in (-2, 0) for y in (8, 9, 10)} | {(1, y, 0) for y in (9, 10)}
    strips |= {(x, y, 0) for x in (-1, 1) for y in (4, 5, 6)}
    return [("", wood, True), ("strips", strips, True)]


def station_salt_pan():                     # 5 x 5, 3 plates
    inner = box(-1, 1, -1, 3, 2, 3)
    clay = box(-2, 0, -2, 5, 3, 5) - inner
    brine = box(-1, 1, -1, 3, 1, 3)           # a crust of salt drying in the pan
    return [("", clay, True), ("brine", brine, True)]


# From field to table (0.19.1): a compost heap, a threshing floor, a quern, a bread oven and a crock.
def station_compost_heap():                 # 4 x 4, 5 plates
    frame = set()
    for x in (-2, 1):
        for z in (-2, 1):
            frame |= column(x, z, 0, 5)       # corner stakes
    for y in (1, 3):                          # two rails round the sides
        frame |= {c for c in box(-2, y, -2, 4, 1, 4) if c[0] in (-2, 1) or c[2] in (-2, 1)}
    heap = (box(-2, 0, -2, 4, 3, 4) | box(-1, 3, -1, 2, 1, 2)) - frame
    straw = {(-1, 4, -1), (0, 4, 0), (0, 3, -1)}   # straw not yet rotted down, on top
    return [("", heap - straw, True), ("frame", frame, True), ("straw", straw, True)]


def station_threshing_floor():              # 5 x 5, 2 plates
    floor = box(-2, 0, -2, 5, 1, 5)
    grain = {(-1, 1, 0), (0, 1, 0), (0, 1, 1), (1, 1, -1), (-1, 1, 1)}   # grain beaten out, lying on the floor
    return [("", floor, True), ("grain", grain, True)]


def station_quern():                        # 2 x 2, 4 plates
    stone = box(-1, 0, -1, 2, 3, 2)
    handle = {(0, 3, 0)}
    return [("", stone, True), ("handle", handle, True)]


def station_bread_oven():                   # 4 x 4, 9 plates
    stone = box(-2, 0, -2, 4, 3, 4)                                  # the base
    mouth = box(-1, 3, -2, 2, 3, 2)                                  # the opening at the front
    dome = (box(-2, 3, -2, 4, 4, 4) | box(-1, 7, -1, 2, 2, 2)) - mouth
    glow = {(-1, 3, -1), (0, 3, -1)}                                 # embers on the oven floor, seen through the mouth
    return [("", dome, True), ("stone", stone, True), ("glow", glow, False)]


def station_crock():                        # 2 x 2, 5 plates
    clay = box(-1, 0, -1, 2, 4, 2)
    lid = box(-1, 4, -1, 2, 1, 2)
    return [("", clay, True), ("lid", lid, True)]


def station_barrel():                       # 3 x 3, 9 plates
    hoops = box(-1, 1, -1, 3, 1, 3) | box(-1, 6, -1, 3, 1, 3)
    staves = (box(-1, 0, -1, 3, 8, 3) - hoops) | {(0, 8, 0)}   # a bung on the head
    return [("", staves, True), ("hoops", hoops, True)]


# Birds' nests (0.21): a cup of twigs with a clutch of eggs in it (the eggs are their own group, shown in the laying
# seasons), and a bigger reed nest for waterfowl.
def nest():                                 # 3 x 3, 2 plates
    cup = disc(0, 0, 1.5, 0, 1) | (disc(0, 0, 1.6, 1, 1) - {(0, 1, 0), (-1, 1, 0), (0, 1, -1), (-1, 1, -1)})
    eggs = {(0, 1, 0), (-1, 1, 0), (0, 1, -1)}
    return [("", cup, True), ("eggs", eggs, False)]


def nest_reeds():                           # 5 x 5, 3 plates
    cup = disc(0, 0, 2.5, 0, 1) | (disc(0, 0, 2.6, 1, 2) - disc(0, 0, 1.4, 1, 2))
    eggs = {(0, 1, 0), (-1, 1, 0), (0, 1, -1), (-1, 1, -1), (1, 1, 0)}
    return [("", cup, True), ("eggs", eggs, False)]


# A salt flat: a crust of salt on dry ground, scattered in deserts and badlands.
def salt_flat():
    crust = disc(0, 0, 3, 0, 1) | {(1, 1, 0), (-1, 1, -1), (0, 1, 2), (-2, 1, 1)}
    return [("", crust, True)]


MODELS_DEF = {
    "tree_broadleaf": tree_broadleaf, "tree_conifer": tree_conifer, "tree_jungle": tree_jungle,
    "tree_palm": tree_palm, "tree_acacia": tree_acacia, "deadwood": deadwood,
    "bush": bush, "grass_tuft": grass_tuft, "reeds": reeds, "cactus": cactus, "branches": branches,
    "pebbles": pebbles, "boulder": boulder, "ore": ore, "driftwood": driftwood,
    "station_workbench": station_workbench, "station_stonebench": station_stonebench,
    "station_campfire": station_campfire, "station_furnace": station_furnace, "station_casting": station_casting,
    "station_anvil": station_anvil, "station_crate": station_crate, "station_chest": station_chest,
    "station_jar": station_jar, "station_icebox": station_icebox, "station_icehouse": station_icehouse,
    "station_drying_rack": station_drying_rack, "station_salt_pan": station_salt_pan,
    "station_compost_heap": station_compost_heap, "station_threshing_floor": station_threshing_floor,
    "station_quern": station_quern, "station_bread_oven": station_bread_oven, "station_crock": station_crock,
    "station_barrel": station_barrel, "salt_flat": salt_flat, "nest": nest, "nest_reeds": nest_reeds,
}

# Output names the game data refers to: (model, group) -> file stem.
def stem(model, group):
    special = {("deadwood", "trunk"): "deadwood_trunk", ("bush", "leaves"): "bush_leaves",
               ("bush", "berries"): "bush_berries", ("ore", "rock"): "ore_rock", ("ore", "crystals"): "ore_crystals",
               ("station_campfire", "stones"): "station_campfire_stones",
               ("station_campfire", "logs"): "station_campfire_logs",
               ("station_campfire", "flame"): "station_campfire_flame"}
    if (model, group) in special:
        return special[(model, group)]
    return model if not group else f"{model}_{group}"


# Preview colours (the game sets its own from the data files).
PREVIEW = {"trunk": "#704e34", "leaves": "#4a843a", "berries": "#b0283e", "rock": "#76746f", "crystals": "#409c78",
           "tools": "#8a8a8e", "wood": "#966e46", "stones": "#7e7e82", "logs": "#704e34", "flame": "#ff9632",
           "glow": "#ff8228", "molds": "#b2704f",
           "grass_tuft": "#74a448", "reeds": "#8a9652", "cactus": "#4a8650", "branches": "#74563a",
           "pebbles": "#8c8a86", "boulder": "#7e7e82", "driftwood": "#aa9c88",
           "station_workbench": "#b08254", "station_stonebench": "#92908c", "station_furnace": "#aa6446",
           "station_casting": "#786e64", "station_anvil": "#6e5038", "iron": "#5a5a60", "hammer": "#8a8a8e",
           "station_crate": "#b89260", "frame": "#805c3a", "station_chest": "#966840", "lid": "#7c5434",
           "bands": "#be7846", "station_jar": "#b8603e", "seal": "#b07a2e",
           "station_icebox": "#c4aa80", "frost": "#d6e8f4", "station_icehouse": "#806246", "stone": "#8c8a86",
           "thatch": "#c4aa68", "station_drying_rack": "#96704a", "strips": "#964034", "station_salt_pan": "#b2704f",
           "brine": "#e2e6e8", "heads": "#6e4a2e",
           "station_compost_heap": "#54402a", "straw": "#ceb66e", "station_threshing_floor": "#a09e96",
           "grain": "#d6ba70", "station_quern": "#8a8884", "handle": "#966e46", "station_bread_oven": "#b07654",
           "station_crock": "#965c42", "salt_flat": "#ece9e0", "station_barrel": "#966e46", "hoops": "#4a4642",
           "nest": "#8a6a44", "eggs": "#efe7d2", "nest_reeds": "#b8a670"}

# Crops (farming): their stages and produce, from crops.py beside this script.
import sys
sys.path.insert(0, HERE)
import crops
MODELS_DEF.update(crops.models(globals()))
PREVIEW.update(crops.PREVIEW)


# ---------------------------------------------------------------- meshing

def mesh_cells(name, cells, occupied, studs, offset):
    """Outside faces of `cells` (hidden where any group of the model has a cell), plus studs on open tops."""
    bm = bmesh.new()
    ox, oz = offset
    verts = {}

    def v(x, y, z):
        key = (round(x, 5), round(y, 5), round(z, 5))
        if key not in verts:
            verts[key] = bm.verts.new(key)
        return verts[key]

    # Blender is Z up while building; the export turns it to Y up. Cell (x, y, z) -> Blender (x, -z, y).
    def P(x, y, z):  # x, z in metres on the ground, y in metres up
        return v(x, -z, y)

    faces = []
    for (x, y, z) in cells:
        x0, x1 = x * CELL + ox, (x + 1) * CELL + ox
        z0, z1 = z * CELL + oz, (z + 1) * CELL + oz
        y0, y1 = y * PLATE, (y + 1) * PLATE
        if (x + 1, y, z) not in occupied: faces.append((P(x1, y0, z0), P(x1, y1, z0), P(x1, y1, z1), P(x1, y0, z1)))
        if (x - 1, y, z) not in occupied: faces.append((P(x0, y0, z1), P(x0, y1, z1), P(x0, y1, z0), P(x0, y0, z0)))
        if (x, y, z + 1) not in occupied: faces.append((P(x1, y0, z1), P(x1, y1, z1), P(x0, y1, z1), P(x0, y0, z1)))
        if (x, y, z - 1) not in occupied: faces.append((P(x0, y0, z0), P(x0, y1, z0), P(x1, y1, z0), P(x1, y0, z0)))
        if (x, y + 1, z) not in occupied: faces.append((P(x0, y1, z0), P(x0, y1, z1), P(x1, y1, z1), P(x1, y1, z0)))
        if (x, y - 1, z) not in occupied and y > 0:
            faces.append((P(x0, y0, z0), P(x1, y0, z0), P(x1, y0, z1), P(x0, y0, z1)))
    for f in faces:
        try:
            bm.faces.new(f)
        except ValueError:
            pass

    if studs:
        for (x, y, z) in cells:
            if (x, y + 1, z) in occupied:
                continue
            cx, cz, top = (x + 0.5) * CELL + ox, (z + 0.5) * CELL + oz, (y + 1) * PLATE
            ring_lo, ring_hi = [], []
            for i in range(STUD_SIDES):
                a = 2 * math.pi * (i + 0.5) / STUD_SIDES
                px, pz = cx + STUD_R * math.cos(a), cz + STUD_R * math.sin(a)
                ring_lo.append(bm.verts.new((px, -pz, top)))
                ring_hi.append(bm.verts.new((px, -pz, top + STUD_H)))
            for i in range(STUD_SIDES):
                j = (i + 1) % STUD_SIDES
                bm.faces.new((ring_lo[j], ring_hi[j], ring_hi[i], ring_lo[i]))
            bm.faces.new(ring_hi)

    bm.normal_update()
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
    me = bpy.data.meshes.new(name)
    bm.to_mesh(me)
    bm.free()
    for p in me.polygons:
        p.use_smooth = False
    obj = bpy.data.objects.new(name, me)
    bpy.context.collection.objects.link(obj)
    return obj


def mesh_greedy(name, cells, occupied, offset, sx=1, sy=1, sz=1, shade=None):
    """Outside faces of `cells` with every flat stretch merged into rectangles; no studs. A cell is sx studs by sy
    plates by sz studs (sx = sy = sz = 1: the model's own cells; larger for coarsened models). shade: give every
    vertex that shade (the far version of a free group)."""
    bm = bmesh.new()
    ox, oz = offset
    verts = {}
    W, H, D = CELL * sx, PLATE * sy, CELL * sz

    def P(x, y, z):  # metres; Blender is Z up while building
        key = (round(x, 5), round(-z, 5), round(y, 5))
        if key not in verts:
            verts[key] = bm.verts.new(key)
        return verts[key]

    # axis: 0 x, 1 y, 2 z; sign: +1 / -1. The face of cell c on that side is exposed if the neighbour is empty.
    for axis in range(3):
        for sign in (1, -1):
            planes = {}
            for c in cells:
                n = list(c)
                n[axis] += sign
                if tuple(n) in occupied:
                    continue
                if axis == 1 and sign == -1 and c[1] == 0:
                    continue  # the underside of the bottom layer sits on the ground
                u, w = [c[k] for k in range(3) if k != axis]
                planes.setdefault(c[axis], set()).add((u, w))
            for layer, cellset in planes.items():
                left = set(cellset)
                for (u, w) in sorted(cellset):
                    if (u, w) not in left:
                        continue
                    du = 1
                    while (u + du, w) in left:
                        du += 1
                    dw = 1
                    while all((u + k, w + dw) in left for k in range(du)):
                        dw += 1
                    for a in range(du):
                        for b in range(dw):
                            left.discard((u + a, w + b))
                    # Corners in cell units, then metres.
                    lay = layer + (1 if sign > 0 else 0)
                    quad = []
                    for (a, b) in ((0, 0), (du, 0), (du, dw), (0, dw)):
                        q = [0, 0, 0]
                        q[axis] = lay
                        others = [k for k in range(3) if k != axis]
                        q[others[0]] = u + a
                        q[others[1]] = w + b
                        quad.append(P(q[0] * W + ox, q[1] * H, q[2] * D + oz))
                    try:
                        bm.faces.new(quad)
                    except ValueError:
                        pass
    bm.normal_update()
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
    me = bpy.data.meshes.new(name)
    bm.to_mesh(me)
    bm.free()
    for p in me.polygons:
        p.use_smooth = False
    if shade is not None:
        set_shades(me, [shade] * len(me.vertices))
    obj = bpy.data.objects.new(name, me)
    bpy.context.collection.objects.link(obj)
    return obj


def set_shades(me, shades):
    """The shade of each vertex as a colour attribute; Blender writes it to the OBJ in sRGB, so it's stored linear."""
    a = me.color_attributes.new("shade", 'FLOAT_COLOR', 'POINT')
    for i, s in enumerate(shades):
        v = lin(s)
        a.data[i].color = (v, v, v, 1.0)
    me.color_attributes.active_color = a


def mesh_geo(name, geo, offset):
    """A free-form Geo as a mesh, shades and all."""
    bm = bmesh.new()
    ox, oz = offset
    vs = [bm.verts.new((p.x + ox, -(p.z + oz), p.y)) for p, _ in geo.v]   # Blender is Z up while building
    bm.verts.index_update()
    for idx, smooth in geo.f:
        f = bm.faces.new([vs[i] for i in idx])
        f.smooth = smooth
    bm.normal_update()
    me = bpy.data.meshes.new(name)
    bm.to_mesh(me)
    bm.free()
    set_shades(me, [sh for _, sh in geo.v])
    obj = bpy.data.objects.new(name, me)
    bpy.context.collection.objects.link(obj)
    return obj


def coarsen(cells, bx=2, by=6, bz=2, keep=3, phase=(0, 0)):
    """Cells grouped into blocks of bx x by x bz; a block is solid if at least `keep` of its cells are. phase shifts
    the blocks' grid by that many cells in x and z."""
    count = {}
    for (x, y, z) in cells:
        k = ((x + phase[0]) // bx, y // by, (z + phase[1]) // bz)
        count[k] = count.get(k, 0) + 1
    return {k for k, n in count.items() if n >= keep}


def lin(c):
    return c / 12.92 if c <= 0.04045 else ((c + 0.055) / 1.055) ** 2.4


MATS = {}
def mat(hexcol, shaded=False):
    """A preview material; shaded: multiplied by the mesh's shade attribute, as the game does."""
    if (hexcol, shaded) in MATS:
        return MATS[(hexcol, shaded)]
    m = bpy.data.materials.new(hexcol)
    h = hexcol.lstrip('#')
    rgb = [lin(int(h[i:i + 2], 16) / 255) for i in (0, 2, 4)]
    m.use_nodes = True
    nodes, links = m.node_tree.nodes, m.node_tree.links
    bsdf = nodes["Principled BSDF"]
    bsdf.inputs["Base Color"].default_value = (*rgb, 1)
    if shaded:
        attr = nodes.new("ShaderNodeAttribute")
        attr.attribute_name = "shade"
        mul = nodes.new("ShaderNodeMix")
        mul.data_type = 'RGBA'
        mul.blend_type = 'MULTIPLY'
        mul.inputs["Factor"].default_value = 1.0
        mul.inputs[6].default_value = (*rgb, 1)
        links.new(attr.outputs["Color"], mul.inputs[7])
        links.new(mul.outputs[2], bsdf.inputs["Base Color"])
    m.diffuse_color = (*rgb, 1)
    MATS[(hexcol, shaded)] = m
    return m


def export_obj(obj, path):
    bpy.ops.object.select_all(action='DESELECT')
    obj.select_set(True)
    bpy.context.view_layer.objects.active = obj
    bpy.ops.wm.obj_export(filepath=path, export_selected_objects=True, apply_modifiers=True, global_scale=1.0,
                          forward_axis='NEGATIVE_Z', up_axis='Y', export_materials=False, export_uv=False,
                          export_normals=True, export_colors=len(obj.data.color_attributes) > 0)


def triangles(obj):
    return sum(len(p.vertices) - 2 for p in obj.data.polygons)


# ---------------------------------------------------------------- build everything

objects = []          # (model, obj) for the preview layout
report = []
for model, fn in MODELS_DEF.items():
    groups = fn()
    occupied = set()      # every group's cells: centring, and the far version
    solid = set()         # the brick groups' cells, which hide each other's faces up close
    for _, cells, kind in groups:
        occupied |= cells
        if not isinstance(kind, Free):
            solid |= cells
    xs = [c[0] for c in occupied]
    zs = [c[2] for c in occupied]
    # Centre the footprint on the origin.
    offset = (-(min(xs) + max(xs) + 1) / 2 * CELL, -(min(zs) + max(zs) + 1) / 2 * CELL)
    # The coarse blocks are claimed group by group in order, so groups don't overlap there either. Only groups meshed
    # as blocks far away hide each other's faces (a free group's far version is its own shape).
    # The blocks' grid is shifted to whichever phase needs the fewest blocks, so a trunk two studs wide stays one block
    # wide rather than straddling two.
    phase = min(((px, pz) for px in (0, 1) for pz in (0, 1)),
                key=lambda ph: sum(len(coarsen(cells, phase=ph)) for _, cells, _ in groups))
    far_offset = (offset[0] - phase[0] * CELL, offset[1] - phase[1] * CELL)
    coarse_all = set()
    coarse_solid = set()
    coarse = []
    for group, cells, kind in groups:
        c = coarsen(cells, phase=phase) - coarse_all
        coarse_all |= c
        if not (isinstance(kind, Free) and kind.far):
            coarse_solid |= c
        coarse.append(c)
    for (group, cells, kind), ccells in zip(groups, coarse):
        name = stem(model, group)
        colour = PREVIEW.get(group or model, PREVIEW.get(model, "#999999"))
        if isinstance(kind, Free):
            near = mesh_geo(name, kind.build(0), offset)
            far = mesh_geo(name + "_far", kind.build(1), offset)
            if kind.far:
                lod2 = mesh_geo(name + "_lod2", kind.build(2), offset)
            else:
                lod2 = mesh_greedy(name + "_lod2", ccells, coarse_solid, far_offset, 2, 6, 2, kind.far_shade)
        else:
            near = mesh_cells(name, cells, solid, kind, offset)
            far = mesh_greedy(name + "_far", cells, solid, offset)
            lod2 = mesh_greedy(name + "_lod2", ccells, coarse_solid, far_offset, 2, 6, 2)
        near.data.materials.append(mat(colour, isinstance(kind, Free)))
        export_obj(near, os.path.join(MODELS, name + ".obj"))
        export_obj(far, os.path.join(MODELS_FAR, name + ".obj"))
        export_obj(lod2, os.path.join(MODELS_LOD2, name + ".obj"))
        report.append((name, triangles(near), triangles(far), triangles(lod2)))
        bpy.data.objects.remove(far, do_unlink=True)
        bpy.data.objects.remove(lod2, do_unlink=True)
        objects.append((model, near))

# Lay the models out in a row for the .blend and the preview.
x_at = 0.0
last = None
for model, obj in objects:
    if model != last:
        if last is not None:
            x_at += 1.2
        width = obj.dimensions.x
        last = model
        base_x = x_at + 1.8
        x_at = base_x + 1.8
    obj.location = (base_x, 0, 0)

ground = bpy.data.meshes.new("ground")
gobj = bpy.data.objects.new("ground", ground)
bm = bmesh.new()
for x, y in ((-2, -6), (x_at + 2, -6), (x_at + 2, 6), (-2, 6)):
    bm.verts.new((x, y, 0))
bm.faces.new(bm.verts)
bm.to_mesh(ground)
bm.free()
bpy.context.collection.objects.link(gobj)
ground.materials.append(mat("#cfd6c4"))

bpy.ops.wm.save_as_mainfile(filepath=os.path.join(HERE, "nature.blend"))

# ---------------------------------------------------------------- preview

sun = bpy.data.objects.new("sun", bpy.data.lights.new("sun", 'SUN'))
sun.rotation_euler = (math.radians(50), math.radians(10), math.radians(30))
bpy.context.collection.objects.link(sun)
sun.data.energy = 3.5
scene.render.engine = 'CYCLES'          # CPU, so it renders on machines without a GPU
scene.cycles.device = 'CPU'
scene.cycles.samples = int(os.environ.get("NATURE_SAMPLES", "24"))
scene.render.film_transparent = False
scene.world = bpy.data.worlds.new("w")
scene.world.use_nodes = True
scene.world.node_tree.nodes["Background"].inputs["Color"].default_value = (0.5, 0.65, 0.8, 1)
scene.world.node_tree.nodes["Background"].inputs["Strength"].default_value = 0.9

if not os.environ.get("NATURE_NO_PREVIEW"):
    cam_data = bpy.data.cameras.new("cam")
    cam_data.type = 'ORTHO'
    cam_data.ortho_scale = x_at + 4
    cam = bpy.data.objects.new("cam", cam_data)
    bpy.context.collection.objects.link(cam)
    cam.location = (x_at / 2, -30, 12)
    cam.rotation_euler = (math.radians(72), 0, 0)
    scene.camera = cam
    scene.render.resolution_x = 2400
    scene.render.resolution_y = 560
    scene.render.filepath = os.path.join(RENDERS, "nature.png")
    bpy.ops.render.render(write_still=True)

# A close-up of a few models side by side, for working on them.
focus = [m for m in os.environ.get("NATURE_FOCUS", "").split(",") if m]
if focus:
    at = {m: i for i, m in enumerate(focus)}
    gap = float(os.environ.get("NATURE_FOCUS_GAP", "4.2"))
    for model, obj in objects:
        obj.hide_render = model not in at
        if model in at:
            obj.location = (at[model] * gap, 0, 0)
    gobj.location = (-x_at / 2, 0, 0)
    gobj.scale = (3, 3, 1)
    mid = (len(focus) - 1) * gap / 2
    cam = bpy.data.objects.new("focus", bpy.data.cameras.new("focus"))
    bpy.context.collection.objects.link(cam)
    dist = float(os.environ.get("NATURE_FOCUS_DIST", "9"))
    hgt = float(os.environ.get("NATURE_FOCUS_HEIGHT", "2.4"))
    cam.location = (mid, -dist, hgt + dist * 0.25)
    look = Vector((mid, 0, hgt)) - cam.location
    cam.rotation_euler = look.to_track_quat('-Z', 'Y').to_euler()
    cam.data.lens = 35
    scene.camera = cam
    scene.render.resolution_x = int(os.environ.get("NATURE_FOCUS_W", "1600"))
    scene.render.resolution_y = int(os.environ.get("NATURE_FOCUS_H", "800"))
    scene.render.filepath = os.environ.get("NATURE_FOCUS_OUT", os.path.join(RENDERS, "focus.png"))
    bpy.ops.render.render(write_still=True)

print("\nmodel triangles (near / far / lod2):")
for name, near, far, lod2 in report:
    print(f"  {name:32s} {near:6d} {far:6d} {lod2:6d}")
