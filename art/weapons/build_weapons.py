"""Builds PolyBrick's held tools and weapons, and what bows and slings shoot: brick-built, chunky, studded.

    blender -b -P art/weapons/build_weapons.py

Writes art/weapons/weapons.blend (every model laid out in a row), and for the game and viewers:
  models/<model>_<group>.obj   one mesh per colour group, in metres, Y up
  glb/weapons.glb              the lineup, with colours, for viewers
  renders/weapons.png          a preview

Each model is a list of boxes in millimetres, built in game axes: x the edge side (an axe's blade, a pick's point),
y along the handle (up, towards the head), z across. A bow shoots along +z. The origin is where the hand grips, so the game can put it in a hand.
Arrows, darts, javelins and stones point along +Y; the game turns them to their flight. Boxes marked studded carry small studs on
their tops, the brick look at hand size.

Colour groups: "grip" (dark wood and leather), "head" (the game tints it with the item's colour: copper, bronze,
stone, wood), and a few fixed ones ("string", "shaft", "fletch", "rim"). The OBJ files carry no materials.
"""
import bpy, bmesh, math, os

HERE = os.path.dirname(os.path.abspath(__file__))
MODELS = os.path.join(HERE, "models")
GLB = os.path.join(HERE, "glb")
RENDERS = os.path.join(HERE, "renders")
for d in (MODELS, GLB, RENDERS):
    os.makedirs(d, exist_ok=True)

STUD_PITCH, STUD_R, STUD_H, STUD_SIDES = 16.0, 4.8, 3.0, 10   # mm

bpy.ops.wm.read_factory_settings(use_empty=True)
scene = bpy.context.scene
scene.unit_settings.system = 'METRIC'

# Preview colours (the game uses the item's own colour for "head").
PREVIEW = {"grip": "#5e4230", "head": "#b8924c", "string": "#ebe6d7", "shaft": "#aa8250", "fletch": "#5a9646",
           "rim": "#4e4e54"}


def B(x0, x1, y0, y1, z0, z1, group="head", studs=False):
    return (min(x0, x1), max(x0, x1), min(y0, y1), max(y0, y1), min(z0, z1), max(z0, z1), group, studs)


def mirror_y(boxes):
    """The same boxes again, mirrored through y = 0 (a bow's lower limb)."""
    return [(x0, x1, -y1, -y0, z0, z1, g, s) for (x0, x1, y0, y1, z0, z1, g, s) in boxes]


def grip(y0, y1, w=24):
    return [B(-w / 2, w / 2, y0, y1, -w / 2, w / 2, "grip")]


# ---------------------------------------------------------------- the models

def knife():
    return grip(-45, 45) + [B(-24, 24, 45, 57, -11, 11, studs=True), B(-12, 12, 57, 200, -4, 4),
                            B(-7, 7, 200, 222, -3, 3), B(-14, 14, -58, -45, -14, 14)]


def sword():
    return grip(-60, 60) + [
        B(-18, 18, -82, -60, -18, 18, studs=False),          # pommel
        B(-72, 72, 60, 82, -16, 16, studs=True),             # guard
        B(-24, 24, 82, 760, -6, 6),                          # blade
        B(-8, 8, 100, 700, -7, 7, "grip"),                   # fuller, a darker groove down the middle
        B(-16, 16, 760, 800, -5, 5), B(-8, 8, 800, 832, -4, 4)]


def axe():
    # The blade flares towards its edge, in steps.
    return grip(-150, 420) + [B(12, 58, 325, 400, -9, 9), B(58, 92, 308, 415, -8, 8), B(92, 122, 290, 430, -6, 6),
                              B(122, 132, 296, 424, -4, 4), B(-40, 12, 330, 395, -15, 15, studs=True)]


def war_axe():
    head = [B(-32, 32, 380, 600, -20, 20, studs=True)]
    for s in (1, -1):  # two crescent blades, flaring out in steps
        head += [B(32 * s, 72 * s, 440, 540, -10, 10), B(72 * s, 108 * s, 415, 565, -9, 9),
                 B(108 * s, 140 * s, 385, 595, -8, 8), B(140 * s, 165 * s, 360, 620, -6, 6),
                 B(165 * s, 176 * s, 372, 608, -4, 4)]
    return grip(-260, 560) + head + [B(-14, 14, -282, -260, -14, 14)]


def pick():
    return grip(-150, 400) + [B(-210, 210, 378, 420, -14, 14, studs=True), B(200, 240, 345, 395, -10, 10),
                              B(-240, -200, 345, 395, -10, 10)]


def hammer():
    return grip(-100, 250) + [B(-72, 72, 240, 320, -36, 36, studs=True), B(-80, -72, 248, 312, -28, 28)]


def shovel():
    return grip(-700, 280) + [B(-62, 62, 280, 300, -14, 14, "grip"), B(-90, 90, -905, -700, -6, 6),
                              B(-34, 34, -720, -690, -14, 14, studs=True)]


def hoe():
    # A draw hoe: the blade hangs forward off the end of the handle, square to it, with a turned-down lip.
    return grip(-700, 280) + [B(-62, 62, 280, 300, -14, 14, "grip"), B(-14, 14, -760, -700, -14, 14),
                              B(-80, 80, -775, -745, -10, 150), B(-80, 80, -815, -775, 125, 150),
                              B(-34, 34, -745, -715, 40, 100, studs=True)]


def sickle():
    # A sickle: a short handle with a ferrule, a neck rising from it, and a blade that hooks out over the side (+x) in a
    # half circle and comes back down to a point, from overlapping blocks along the arc.
    blade = []
    cx, cy, r, n = 58, 150, 58, 11
    for i in range(n):
        a = math.pi - math.pi * 1.1 * i / (n - 1)            # from the top of the neck, over the top, down past level
        x, y = cx + r * math.cos(a), cy + r * math.sin(a)
        w = 12 if i < n - 3 else 12 - 3 * (i - (n - 4))       # tapering to the point
        blade.append(B(x - w, x + w, y - w, y + w, -4, 4))
    return grip(-50, 60) + [B(-18, 18, 60, 74, -9, 9, studs=True), B(-8, 8, 74, 152, -4, 4)] + blade


def flail():
    # A threshing flail: a long handstaff, a short cord, and a heavy swingle hanging off it.
    return grip(-520, 300) + [B(-14, 14, -536, -520, -14, 14), B(-5, 15, 300, 365, -5, 5, "string"),
                              B(0, 40, 360, 720, -20, 20, studs=True)]


def spear():
    return grip(-900, 1000, 26) + [B(-18, 18, 975, 1010, -18, 18, "grip", True), B(-22, 22, 1010, 1120, -6, 6),
                                   B(-12, 12, 1120, 1160, -5, 5), B(-5, 5, 1160, 1180, -4, 4)]


def club():
    return grip(-80, 80) + [B(-22, 22, 80, 300, -22, 22), B(-32, 32, 300, 470, -32, 32, studs=True),
                            B(-14, 14, -96, -80, -14, 14)]


def mace():
    head = [B(-44, 44, 300, 400, -44, 44, studs=True), B(-62, 62, 312, 388, -14, 14), B(-14, 14, 312, 388, -62, 62),
            B(-14, 14, 400, 422, -14, 14, studs=False)]
    return grip(-100, 300, 22) + head + [B(-16, 16, -118, -100, -16, 16)]


def bow():
    limb = [B(-10, 10, 50, 250, -10, 10), B(-9, 9, 250, 400, -26, -6), B(-8, 8, 400, 515, -44, -24),
            B(-12, 12, 515, 545, -56, -38, studs=True)]
    return grip(-50, 50, 30) + limb + mirror_y(limb) + [B(-2, 2, -530, 530, -50, -46, "string")]


def sling():
    return [B(-10, 32, -12, 12, -10, 10, "grip"), B(-3, 3, -420, -12, -3, 3, "grip"), B(19, 25, -420, -12, -3, 3, "grip"),
            B(-22, 44, -470, -420, -18, 18, studs=True)]


def arrow():
    return [B(-4, 4, -350, 350, -4, 4, "shaft"), B(-12, 12, 350, 395, -3, 3), B(-6, 6, 395, 418, -3, 3),
            B(-15, 15, -345, -255, -1, 1, "fletch"), B(-1, 1, -345, -255, -15, 15, "fletch")]


def javelin():
    """A light throwing spear, gripped near its balance point."""
    return [B(-8, 8, -620, 640, -8, 8, "shaft"), B(-13, 13, -70, 70, -13, 13, "grip", True),
            B(-16, 16, 640, 700, -4, 4), B(-9, 9, 700, 745, -4, 4), B(-4, 4, 745, 765, -3, 3),
            B(-12, 12, -620, -560, -1, 1, "fletch")]


def atlatl():
    """A spear-thrower: a flat board with a hook at the far end for the dart's butt."""
    return grip(-60, 60, 26) + [B(-10, 10, 60, 480, -16, 16, "shaft"), B(-12, 12, 480, 500, -16, 30, studs=True),
                                 B(-6, 6, 470, 490, 30, 44), B(-14, 14, -76, -60, -14, 14)]


def dart():
    """An atlatl dart: a long, thin arrow."""
    return [B(-5, 5, -620, 620, -5, 5, "shaft"), B(-13, 13, 620, 668, -3, 3), B(-6, 6, 668, 692, -3, 3),
            B(-18, 18, -615, -490, -1, 1, "fletch"), B(-1, 1, -615, -490, -18, 18, "fletch")]


def slingshot():
    """A forked stick and a hide band between the prongs."""
    fork = [B(-50, -30, 70, 100, -10, 10, "shaft"), B(-62, -42, 100, 190, -10, 10, "shaft", True)]
    return grip(-80, 70, 24) + fork + [(-x1, -x0, y0, y1, z0, z1, g, s) for (x0, x1, y0, y1, z0, z1, g, s) in fork] + [
        B(-30, 30, 70, 100, -10, 10, "shaft"), B(-56, -48, 170, 182, -48, -10, "string"),
        B(48, 56, 170, 182, -48, -10, "string"), B(-56, 56, 168, 184, -60, -48, "head")]


def shield():
    """A round shield, face towards +z: a face in the item's colour, a dark rim and boss, a grip behind. Origin at the
    grip."""
    R, step, band = 300, 30, 28
    face, rim = [], []
    for y0 in range(-R, R, step):
        yc = y0 + step / 2
        w = math.sqrt(max(0.0, R * R - yc * yc))
        if w < 20:
            continue
        wi = math.sqrt(max(0.0, (R - band) ** 2 - yc * yc)) if abs(yc) < R - band else 0
        if wi > 10:  # the face, both sides in the item's colour, inside a dark rim standing proud of it
            face.append(B(-wi, wi, y0, y0 + step, -10, 10))
            rim += [B(-w, -wi, y0, y0 + step, -13, 13, "rim"), B(wi, w, y0, y0 + step, -13, 13, "rim")]
        else:
            rim.append(B(-w, w, y0, y0 + step, -13, 13, "rim"))
    boss = [B(-60, 60, -60, 60, 10, 36, "rim"), B(-36, 36, -36, 36, 36, 52, "rim", True)]
    grip = [B(-70, 70, -14, 14, -40, -10, "grip")]
    return face + rim + boss + grip


def stone():
    return [B(-20, 20, -16, 16, -20, 20, studs=True), B(-14, 14, -22, 22, -14, 14), B(-24, 24, -10, 10, -14, 14),
            B(-14, 14, -10, 10, -24, 24)]


def item():
    """Anything else in hand: a 2 x 2 brick in the item's colour."""
    return [B(-16, 16, -12, 12, -16, 16, studs=True)]


MODELS_DEF = {"knife": knife, "sword": sword, "axe": axe, "war_axe": war_axe, "pick": pick, "hammer": hammer,
              "shovel": shovel, "hoe": hoe, "sickle": sickle, "flail": flail, "spear": spear, "club": club, "mace": mace, "bow": bow, "sling": sling,
              "javelin": javelin, "atlatl": atlatl, "slingshot": slingshot, "shield": shield,
              "arrow": arrow, "dart": dart, "stone": stone, "item": item}


# ---------------------------------------------------------------- meshing

def to_blender(x, y, z):
    """Game axes (y up, z forward) in mm to Blender axes (z up) in metres; the OBJ export turns them back."""
    return (x / 1000.0, -z / 1000.0, y / 1000.0)


def add_box(bm, b):
    x0, x1, y0, y1, z0, z1 = b[:6]
    vs = [bm.verts.new(to_blender(x, y, z)) for y in (y0, y1) for z in (z0, z1) for x in (x0, x1)]
    # index = yi*4 + zi*2 + xi
    v = lambda xi, yi, zi: vs[yi * 4 + zi * 2 + xi]
    faces = [
        (v(0, 0, 0), v(1, 0, 0), v(1, 0, 1), v(0, 0, 1)),  # bottom (y0)
        (v(0, 1, 0), v(0, 1, 1), v(1, 1, 1), v(1, 1, 0)),  # top (y1)
        (v(0, 0, 0), v(0, 0, 1), v(0, 1, 1), v(0, 1, 0)),  # -x
        (v(1, 0, 0), v(1, 1, 0), v(1, 1, 1), v(1, 0, 1)),  # +x
        (v(0, 0, 0), v(0, 1, 0), v(1, 1, 0), v(1, 0, 0)),  # -z
        (v(0, 0, 1), v(1, 0, 1), v(1, 1, 1), v(0, 1, 1)),  # +z
    ]
    for f in faces:
        bm.faces.new(f)


def add_studs(bm, b):
    x0, x1, y0, y1, z0, z1 = b[:6]
    nx, nz = int((x1 - x0) // STUD_PITCH), int((z1 - z0) // STUD_PITCH)
    if nx < 1 or nz < 1:
        return
    cx0 = (x0 + x1) / 2 - (nx - 1) * STUD_PITCH / 2
    cz0 = (z0 + z1) / 2 - (nz - 1) * STUD_PITCH / 2
    for i in range(nx):
        for k in range(nz):
            cx, cz = cx0 + i * STUD_PITCH, cz0 + k * STUD_PITCH
            ring_lo, ring_hi = [], []
            for s in range(STUD_SIDES):
                a = 2 * math.pi * s / STUD_SIDES
                px, pz = cx + STUD_R * math.cos(a), cz + STUD_R * math.sin(a)
                ring_lo.append(bm.verts.new(to_blender(px, y1, pz)))
                ring_hi.append(bm.verts.new(to_blender(px, y1 + STUD_H, pz)))
            for s in range(STUD_SIDES):
                t = (s + 1) % STUD_SIDES
                bm.faces.new((ring_lo[s], ring_lo[t], ring_hi[t], ring_hi[s]))
            bm.faces.new(list(reversed(ring_hi)))


def build_group(name, boxes):
    me = bpy.data.meshes.new(name)
    bm = bmesh.new()
    for b in boxes:
        add_box(bm, b)
        if b[7]:
            add_studs(bm, b)
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
    bm.to_mesh(me)
    bm.free()
    for p in me.polygons:
        p.use_smooth = False
    obj = bpy.data.objects.new(name, me)
    bpy.context.collection.objects.link(obj)
    return obj


def lin(c):
    return c / 12.92 if c <= 0.04045 else ((c + 0.055) / 1.055) ** 2.4


MATS = {}


def mat(group):
    if group in MATS:
        return MATS[group]
    h = PREVIEW[group]
    rgb = tuple(lin(int(h[i:i + 2], 16) / 255) for i in (1, 3, 5))
    m = bpy.data.materials.new(group)
    m.use_nodes = True
    bsdf = m.node_tree.nodes["Principled BSDF"]
    bsdf.inputs["Base Color"].default_value = (*rgb, 1)
    bsdf.inputs["Roughness"].default_value = 0.45 if group == "head" else 0.7
    if group == "head":
        bsdf.inputs["Metallic"].default_value = 0.6
    m.diffuse_color = (*rgb, 1)
    MATS[group] = m
    return m


def export_obj(obj, path):
    bpy.ops.object.select_all(action='DESELECT')
    obj.select_set(True)
    bpy.context.view_layer.objects.active = obj
    bpy.ops.wm.obj_export(filepath=path, export_selected_objects=True, apply_modifiers=True, global_scale=1.0,
                          forward_axis='NEGATIVE_Z', up_axis='Y', export_materials=False, export_uv=False,
                          export_normals=True)


# ---------------------------------------------------------------- build everything

laid = []
x = 0.0
lo_y = hi_y = 0.0
report = []
for name, fn in MODELS_DEF.items():
    boxes = fn()
    groups = {}
    for b in boxes:
        groups.setdefault(b[6], []).append(b)
    parts = []
    for g, bs in groups.items():
        obj = build_group(f"{name}_{g}", bs)
        export_obj(obj, os.path.join(MODELS, f"{name}_{g}.obj"))
        obj.data.materials.append(mat(g))
        parts.append(obj)
        report.append(f"{name}_{g}: {len(obj.data.polygons)} faces")
    # Lay out for the preview and the GLB: side by side, standing up.
    width = max(b[1] for b in boxes) - min(b[0] for b in boxes)
    lo_y = min(lo_y, min(b[2] for b in boxes)) if laid else min(b[2] for b in boxes)
    hi_y = max(hi_y, max(b[3] for b in boxes)) if laid else max(b[3] for b in boxes)
    x += width / 2000 + 0.08
    for o in parts:
        o.location.x = x
    x += width / 2000 + 0.08
    laid += parts

for line in report:
    print(line)

bpy.ops.object.select_all(action='DESELECT')
for o in laid:
    o.select_set(True)
bpy.ops.export_scene.gltf(filepath=os.path.join(GLB, "weapons.glb"), export_format='GLB', use_selection=True,
                          export_apply=True)

# ---------------------------------------------------------------- preview render
cam_data = bpy.data.cameras.new("cam")
cam_data.type = 'ORTHO'
aspect = 2400 / 1000
cam_data.ortho_scale = max(x * 1.08, (hi_y - lo_y) / 1000 * 1.08 * aspect)
cam = bpy.data.objects.new("cam", cam_data)
bpy.context.collection.objects.link(cam)
# A little from the side, so bow curves and blade thickness show.
yaw = math.radians(18)
cam.location = (x / 2 - 4.0 * math.sin(yaw), -4.0 * math.cos(yaw), (lo_y + hi_y) / 2000)
cam.rotation_euler = (math.radians(90), 0, -yaw)
scene.camera = cam
sun = bpy.data.objects.new("sun", bpy.data.lights.new("sun", 'SUN'))
sun.data.energy = 3.5
sun.rotation_euler = (math.radians(50), math.radians(-20), math.radians(-30))
bpy.context.collection.objects.link(sun)
world = bpy.data.worlds.new("w")
world.use_nodes = True
world.node_tree.nodes["Background"].inputs[0].default_value = (0.82, 0.86, 0.9, 1)
world.node_tree.nodes["Background"].inputs[1].default_value = 0.8
scene.world = world
scene.render.engine = 'CYCLES'
scene.cycles.samples = 32
scene.render.resolution_x = 2400
scene.render.resolution_y = 1000
scene.render.filepath = os.path.join(RENDERS, "weapons.png")
bpy.ops.render.render(write_still=True)
bpy.ops.wm.save_as_mainfile(filepath=os.path.join(HERE, "weapons.blend"))
