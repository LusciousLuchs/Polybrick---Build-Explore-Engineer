"""Builds PolyBrick's nature and workstation models: brick-built trees, bushes, rocks, ores and workstations.

    blender -b -P art/nature/build_nature.py

Writes art/nature/nature.blend, one OBJ per colour group in three levels of detail, and a preview render in
art/nature/renders/nature.png:
    models/        studs on every open top (near the player)
    models_far/    no studs, flat faces merged into rectangles (middle distance)
    models_lod2/   coarsened to blocks of 2 x 2 studs by 2 bricks, merged the same way (far away)

Every model is made of lattice cells, the same grid the player builds on: a cell is one stud across (0.30 m) and one
plate tall (0.12 m). A model lists its cells per colour group; the script meshes the outside faces and puts a stud on
every cell whose top is open. Units are world metres, Y up, origin at the centre of the model's base. The game
colours each group (data/world/features.json, data/survival/stations.json), so the OBJ files carry no materials.
"""
import bpy, bmesh, math, os, random
from mathutils import Vector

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


# ---------------------------------------------------------------- models
# name -> [(group, cells, studs)]; the group name becomes <name>_<group>.obj. Groups that share a model hide the faces
# between them.

def tree_broadleaf():
    trunk = column(-1, -1, 0, 30, 2) | line(1, 22, 0, 1, 1, 0, 3) | line(-2, 24, -1, -1, 1, 0, 2)
    rng = random.Random(11)
    leaves = blob(0, 34, 0, 4.6, 12, 4.6, rng, 0.35) | blob(3, 30, -1, 2.4, 6, 2.4) | blob(-3, 32, 1, 2.4, 6, 2.6)
    leaves -= trunk
    return [("trunk", trunk, True), ("leaves", leaves, True)]


def tree_conifer():
    trunk = column(0, 0, 0, 52)
    leaves = set()
    tiers = [(10, 4.2), (18, 3.6), (26, 3.0), (34, 2.3), (42, 1.6), (49, 1.0)]
    for y, r in tiers:
        leaves |= disc(0, 0, r, y, 3)
        leaves |= disc(0, 0, max(0.6, r - 1.1), y + 3, 3)
    leaves |= column(0, 0, 52, 4)
    leaves -= trunk
    return [("trunk", trunk, True), ("leaves", leaves, True)]


def tree_jungle():
    trunk = column(-1, -1, 0, 60, 2) | box(-2, 0, -2, 4, 3, 4) - box(-1, 0, -1, 2, 3, 2) | column(-1, -1, 0, 3, 2)
    trunk |= line(1, 40, 0, 1, 1, 0, 4) | line(-2, 46, 0, -1, 1, 0, 3)
    rng = random.Random(23)
    leaves = blob(0, 62, 0, 6.0, 5, 6.0, rng, 0.4) | blob(5, 46, 0, 2.2, 3, 2.2) | blob(-5, 51, 0, 2.0, 3, 2.0)
    leaves -= trunk
    return [("trunk", trunk, True), ("leaves", leaves, True)]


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
    return [("trunk", trunk, True), ("leaves", leaves, True)]


def tree_acacia():
    trunk = column(0, 0, 0, 20) | line(1, 20, 0, 1, 2, 0, 5) | line(-1, 20, 0, -1, 2, 0, 4) | line(0, 20, 1, 0, 2, 1, 3)
    leaves = disc(4, 0, 3.4, 30, 2) | disc(-3, 1, 2.8, 28, 2) | disc(0, 3, 2.4, 26, 2) | disc(1, 0, 2.0, 32, 1)
    leaves -= trunk
    return [("trunk", trunk, True), ("leaves", leaves, True)]


def deadwood():
    trunk = column(0, 0, 0, 24) | line(1, 12, 0, 1, 1, 0, 3) | line(-1, 17, 0, -1, 1, 0, 2) | line(0, 20, 1, 0, 2, 1, 2)
    return [("trunk", trunk, True)]


def bush():
    rng = random.Random(5)
    leaves = blob(0, 3, 0, 1.9, 4, 1.9, rng, 0.3)
    top = {}
    for (x, y, z) in leaves:
        top[(x, z)] = max(top.get((x, z), -1), y)
    spots = [(0, 0), (1, 1), (-1, 0), (0, -1), (1, -1)]
    berries = {(x, top[(x, z)] + 1, z) for (x, z) in spots if (x, z) in top}
    berries |= {(2, 3, 0), (-2, 4, 1), (0, 2, -2)} - leaves
    return [("leaves", leaves, True), ("berries", berries, False)]


def grass_tuft():
    blades = column(0, 0, 0, 4) | column(2, 1, 0, 3) | column(-2, 0, 0, 2) | column(1, -2, 0, 3) | column(-1, 2, 0, 2)
    return [("", blades, False)]


def reeds():
    stalks = column(0, 0, 0, 11) | column(2, 1, 0, 9) | column(-2, 0, 0, 12) | column(1, -2, 0, 8) | column(-1, 2, 0, 10)
    stalks |= column(3, -1, 0, 7)
    return [("", stalks, False)]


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
           "brine": "#e2e6e8"}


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


def mesh_greedy(name, cells, occupied, offset, sx=1, sy=1, sz=1):
    """Outside faces of `cells` with every flat stretch merged into rectangles; no studs. A cell is sx studs by sy
    plates by sz studs (sx = sy = sz = 1: the model's own cells; larger for coarsened models)."""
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
    obj = bpy.data.objects.new(name, me)
    bpy.context.collection.objects.link(obj)
    return obj


def coarsen(cells, bx=2, by=6, bz=2, keep=3):
    """Cells grouped into blocks of bx x by x bz; a block is solid if at least `keep` of its cells are."""
    count = {}
    for (x, y, z) in cells:
        k = (x // bx, y // by, z // bz)
        count[k] = count.get(k, 0) + 1
    return {k for k, n in count.items() if n >= keep}


def lin(c):
    return c / 12.92 if c <= 0.04045 else ((c + 0.055) / 1.055) ** 2.4


MATS = {}
def mat(hexcol):
    if hexcol in MATS:
        return MATS[hexcol]
    m = bpy.data.materials.new(hexcol)
    h = hexcol.lstrip('#')
    rgb = [lin(int(h[i:i + 2], 16) / 255) for i in (0, 2, 4)]
    m.use_nodes = True
    m.node_tree.nodes["Principled BSDF"].inputs["Base Color"].default_value = (*rgb, 1)
    m.diffuse_color = (*rgb, 1)
    MATS[hexcol] = m
    return m


def export_obj(obj, path):
    bpy.ops.object.select_all(action='DESELECT')
    obj.select_set(True)
    bpy.context.view_layer.objects.active = obj
    bpy.ops.wm.obj_export(filepath=path, export_selected_objects=True, apply_modifiers=True, global_scale=1.0,
                          forward_axis='NEGATIVE_Z', up_axis='Y', export_materials=False, export_uv=False,
                          export_normals=True)


# ---------------------------------------------------------------- build everything

objects = []          # (model, obj) for the preview layout
report = []
for model, fn in MODELS_DEF.items():
    groups = fn()
    occupied = set()
    for _, cells, _ in groups:
        occupied |= cells
    xs = [c[0] for c in occupied]
    zs = [c[2] for c in occupied]
    # Centre the footprint on the origin.
    offset = (-(min(xs) + max(xs) + 1) / 2 * CELL, -(min(zs) + max(zs) + 1) / 2 * CELL)
    # The coarse blocks are claimed group by group in order, so groups don't overlap there either.
    coarse_all = set()
    coarse = []
    for group, cells, studs in groups:
        c = coarsen(cells) - coarse_all
        coarse_all |= c
        coarse.append(c)
    for (group, cells, studs), ccells in zip(groups, coarse):
        name = stem(model, group)
        near = mesh_cells(name, cells, occupied, studs, offset)
        far = mesh_greedy(name + "_far", cells, occupied, offset)
        lod2 = mesh_greedy(name + "_lod2", ccells, coarse_all, offset, 2, 6, 2)
        near.data.materials.append(mat(PREVIEW.get(group or model, PREVIEW.get(model, "#999999"))))
        export_obj(near, os.path.join(MODELS, name + ".obj"))
        export_obj(far, os.path.join(MODELS_FAR, name + ".obj"))
        export_obj(lod2, os.path.join(MODELS_LOD2, name + ".obj"))
        report.append((name, len(near.data.polygons), len(far.data.polygons), len(lod2.data.polygons)))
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

cam_data = bpy.data.cameras.new("cam")
cam_data.type = 'ORTHO'
cam_data.ortho_scale = x_at + 4
cam = bpy.data.objects.new("cam", cam_data)
bpy.context.collection.objects.link(cam)
cam.location = (x_at / 2, -30, 12)
cam.rotation_euler = (math.radians(72), 0, 0)
scene.camera = cam
sun = bpy.data.objects.new("sun", bpy.data.lights.new("sun", 'SUN'))
sun.rotation_euler = (math.radians(50), math.radians(10), math.radians(30))
bpy.context.collection.objects.link(sun)
sun.data.energy = 3.5
scene.render.engine = 'CYCLES'          # CPU, so it renders on machines without a GPU
scene.cycles.device = 'CPU'
scene.cycles.samples = int(os.environ.get("NATURE_SAMPLES", "24"))
scene.render.resolution_x = 2400
scene.render.resolution_y = 560
scene.render.film_transparent = False
scene.world = bpy.data.worlds.new("w")
scene.world.use_nodes = True
scene.world.node_tree.nodes["Background"].inputs["Color"].default_value = (0.5, 0.65, 0.8, 1)
scene.world.node_tree.nodes["Background"].inputs["Strength"].default_value = 0.9
scene.render.filepath = os.path.join(RENDERS, "nature.png")
bpy.ops.render.render(write_still=True)

print("\nmodel faces (near / far / lod2):")
for name, near, far, lod2 in report:
    print(f"  {name:32s} {near:6d} {far:6d} {lod2:6d}")
