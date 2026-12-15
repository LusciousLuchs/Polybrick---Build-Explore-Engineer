"""Builds PolyBrick's boat parts in Blender: rudder, oar, mast, sails and anchor.

    blender -b -P art/boat/build_boat.py

The parts, their sizes, studs and shapes are listed once in boat_parts.py (which also writes the game's
data/parts/pb_boat.json), so the meshes and the data can't disagree. This writes:

  models/<part>_<layer>.obj   one mesh per layer, at toy scale like the brick kit (metres, Y up, centred on the
                              part's footprint, sitting on y = 0); "body" takes the part's material colour in the
                              game, the other layers a fixed colour from boat_parts.LAYER_COLORS
  glb/boat.glb                every part in a row, with colours, for viewers
  renders/boat_parts.png      a preview: each part as it is in use (sails set, anchor up), then the sails furled
                              and the anchor dropped
  boat.blend                  the same row
"""
import bpy, bmesh, math, os, sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import boat_parts  # noqa: E402

MODELS = os.path.join(HERE, "models")
GLB = os.path.join(HERE, "glb")
RENDERS = os.path.join(HERE, "renders")
for d in (MODELS, GLB, RENDERS):
    os.makedirs(d, exist_ok=True)

TOY_TICK_M = 0.0008          # a tick at toy scale, in metres
STUD_R, STUD_H = 3.0, 2.1    # ticks: 4.8 mm across, 1.7 mm high at toy scale

bpy.ops.wm.read_factory_settings(use_empty=True)
scene = bpy.context.scene
scene.unit_settings.system = 'METRIC'

WOOD = [176, 130, 84]   # pb:wood's colour (data/materials.json): the body layer in previews


# ---------------------------------------------------------------- shapes to mesh

def sub(a, b):
    return (a[0] - b[0], a[1] - b[1], a[2] - b[2])


def add(a, b):
    return (a[0] + b[0], a[1] + b[1], a[2] + b[2])


def mul(a, k):
    return (a[0] * k, a[1] * k, a[2] * k)


def cross(a, b):
    return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])


def norm(a):
    l = math.sqrt(a[0] ** 2 + a[1] ** 2 + a[2] ** 2)
    return (a[0] / l, a[1] / l, a[2] / l)


class Builder:
    """Collects one layer of one part, in part ticks, and turns it into toy-scale Blender coordinates."""

    def __init__(self, size):
        self.cx, self.cz = size[0] / 2, size[2] / 2
        self.bm = bmesh.new()

    def v(self, p):
        x, y, z = (p[0] - self.cx) * TOY_TICK_M, p[1] * TOY_TICK_M, (p[2] - self.cz) * TOY_TICK_M
        return self.bm.verts.new((x, -z, y))   # game axes (y up) to Blender's (z up); the OBJ export turns them back

    def hexa(self, c):
        """Eight corners, indexed i + 2 j + 4 k for the three axes' low (0) or high (1) side."""
        vs = [self.v(p) for p in c]
        f = lambda i, j, k: vs[i + 2 * j + 4 * k]
        for quad in ((f(0, 0, 0), f(0, 1, 0), f(1, 1, 0), f(1, 0, 0)), (f(0, 0, 1), f(1, 0, 1), f(1, 1, 1), f(0, 1, 1)),
                     (f(0, 0, 0), f(1, 0, 0), f(1, 0, 1), f(0, 0, 1)), (f(0, 1, 0), f(0, 1, 1), f(1, 1, 1), f(1, 1, 0)),
                     (f(0, 0, 0), f(0, 0, 1), f(0, 1, 1), f(0, 1, 0)), (f(1, 0, 0), f(1, 1, 0), f(1, 1, 1), f(1, 0, 1))):
            self.bm.faces.new(quad)

    def box(self, x0, x1, y0, y1, z0, z1):
        self.hexa([(x, y, z) for z in (z0, z1) for y in (y0, y1) for x in (x0, x1)])

    def slab(self, c, a, b, length, width, thick):
        a, b = norm(a), norm(b)
        w = norm(cross(a, b))
        pts = []
        for k in (-1, 1):
            for j in (-1, 1):
                for i in (-1, 1):
                    pts.append(add(add(add(c, mul(a, i * length / 2)), mul(b, j * width / 2)), mul(w, k * thick / 2)))
        self.hexa(pts)

    def cyl(self, p0, p1, r, sides):
        d = norm(sub(p1, p0))
        u = norm(cross(d, (0, 1, 0) if abs(d[1]) < 0.9 else (1, 0, 0)))
        w = cross(d, u)
        ring0, ring1 = [], []
        for s in range(sides):
            a = 2 * math.pi * (s + 0.5) / sides
            o = add(mul(u, r * math.cos(a)), mul(w, r * math.sin(a)))
            ring0.append(self.v(add(p0, o)))
            ring1.append(self.v(add(p1, o)))
        for s in range(sides):
            t = (s + 1) % sides
            f = self.bm.faces.new((ring0[s], ring0[t], ring1[t], ring1[s]))
            f.smooth = True
        self.bm.faces.new(list(reversed(ring0)))
        self.bm.faces.new(ring1)

    def cloth(self, x0, x1, y0, y1, z, billow, nu=10, nv=10, thick=0.6):
        """A sheet hanging from y1 down to y0, bellied forward (+z) most a little below the middle."""
        def zf(u, v):
            return z + billow * math.sin(math.pi * u) * math.sin(math.pi * (0.15 + 0.85 * (1 - v)))
        front, back = [], []
        for j in range(nv + 1):
            v = j / nv
            y = y1 - (y1 - y0) * v
            for i in range(nu + 1):
                u = i / nu
                x = x0 + (x1 - x0) * u
                zz = zf(u, v)
                front.append(self.v((x, y, zz + thick / 2)))
                back.append(self.v((x, y, zz - thick / 2)))
        idx = lambda i, j: j * (nu + 1) + i
        for j in range(nv):
            for i in range(nu):
                a, b, c, d = idx(i, j), idx(i + 1, j), idx(i + 1, j + 1), idx(i, j + 1)
                self.bm.faces.new((front[a], front[d], front[c], front[b])).smooth = True
                self.bm.faces.new((back[a], back[b], back[c], back[d])).smooth = True
        edge = [idx(i, 0) for i in range(nu + 1)] + [idx(nu, j) for j in range(1, nv + 1)] + \
               [idx(i, nv) for i in range(nu - 1, -1, -1)] + [idx(0, j) for j in range(nv - 1, 0, -1)]
        for k in range(len(edge)):
            a, b = edge[k], edge[(k + 1) % len(edge)]
            self.bm.faces.new((front[a], front[b], back[b], back[a]))

    def stud(self, x, y, z):
        self.cyl((x, y, z), (x, y + STUD_H, z), STUD_R, 12)

    def add_shape(self, s):
        kind = s[0]
        if kind == "box":
            self.box(*s[1:7])
        elif kind == "cyl":
            self.cyl(s[1], s[2], s[3], s[4])
        elif kind == "slab":
            self.slab(*s[1:7])
        elif kind == "cloth":
            self.cloth(*s[1:7])
        elif kind == "stud":
            self.stud(*s[1:4])
        else:
            raise ValueError(kind)

    def finish(self, name):
        bmesh.ops.recalc_face_normals(self.bm, faces=self.bm.faces)
        me = bpy.data.meshes.new(name)
        self.bm.to_mesh(me)
        self.bm.free()
        obj = bpy.data.objects.new(name, me)
        bpy.context.collection.objects.link(obj)
        return obj


def layer_of(s):
    return "body" if s[0] == "stud" else s[-1]


# ---------------------------------------------------------------- materials for previews

def lin(c):
    c /= 255.0
    return c / 12.92 if c <= 0.04045 else ((c + 0.055) / 1.055) ** 2.4


MATS = {}


def mat(layer):
    if layer in MATS:
        return MATS[layer]
    rgb = WOOD if layer == "body" else boat_parts.LAYER_COLORS[layer]
    m = bpy.data.materials.new(layer)
    m.use_nodes = True
    bsdf = m.node_tree.nodes["Principled BSDF"]
    bsdf.inputs["Base Color"].default_value = (*[lin(c) for c in rgb], 1)
    bsdf.inputs["Roughness"].default_value = 0.45 if layer == "iron" else 0.8
    if layer == "iron":
        bsdf.inputs["Metallic"].default_value = 0.7
    m.diffuse_color = (*[lin(c) for c in rgb], 1)
    MATS[layer] = m
    return m


def export_obj(obj, path):
    bpy.ops.object.select_all(action='DESELECT')
    obj.select_set(True)
    bpy.context.view_layer.objects.active = obj
    bpy.ops.wm.obj_export(filepath=path, export_selected_objects=True, apply_modifiers=True, global_scale=1.0,
                          forward_axis='NEGATIVE_Z', up_axis='Y', export_materials=False, export_uv=False,
                          export_normals=True)


# ---------------------------------------------------------------- build every part

report = []
built = {}   # part name -> {layer: object}
for p in boat_parts.PARTS:
    layers = {}
    for layer in boat_parts.layers_of(p):
        b = Builder(p["size"])
        for s in p["shapes"]:
            if layer_of(s) == layer:
                b.add_shape(s)
        obj = b.finish(f"{p['name']}_{layer}")
        export_obj(obj, os.path.join(MODELS, f"{p['name']}_{layer}.obj"))
        obj.data.materials.append(mat(layer))
        layers[layer] = obj
        report.append(f"{p['name']}_{layer}: {len(obj.data.polygons)} faces")
    built[p["name"]] = layers
for line in report:
    print(line)


# ---------------------------------------------------------------- lay out a row for the preview and the GLB
# First every part as it is in use (sails set, anchor up), then the sails furled and the anchor dropped. Layers that
# only show in the other state are left out of each copy.

def shown(p, layer, state):
    when = p.get("whens", {}).get(layer)
    return when is None or when == state


row = []
for p in boat_parts.PARTS:
    states = p.get("states") or [None]
    in_use = states[-1] if p["name"].startswith("sail") else states[0]
    row.append((p, in_use))
for p in boat_parts.PARTS:
    states = p.get("states") or []
    for st in states:
        if (p["name"].startswith("sail") and st == "furled") or (p["name"] == "anchor" and st == "down"):
            row.append((p, st))

laid = []
x = 0.0
gap = 0.012
for i, (p, state) in enumerate(row):
    width = p["size"][0] * TOY_TICK_M
    x += width / 2
    for layer, obj in built[p["name"]].items():
        if state is not None and not shown(p, layer, state):
            continue
        o = obj if i < len(boat_parts.PARTS) else obj.copy()
        if o is not obj:
            bpy.context.collection.objects.link(o)
        o.location.x = x
        laid.append(o)
    x += width / 2 + gap
# The layers that no copy shows (the other state of the first row) stay out of the GLB and the render.
for p in boat_parts.PARTS:
    for layer, obj in built[p["name"]].items():
        if obj not in laid:
            obj.hide_render = True
            obj.hide_set(True)

bpy.ops.object.select_all(action='DESELECT')
for o in laid:
    o.select_set(True)
bpy.ops.export_scene.gltf(filepath=os.path.join(GLB, "boat.glb"), export_format='GLB', use_selection=True,
                          export_apply=True)

# ---------------------------------------------------------------- preview render
hi = max(p["size"][1] for p in boat_parts.PARTS) * TOY_TICK_M
cam_data = bpy.data.cameras.new("cam")
cam_data.type = 'ORTHO'
aspect = 2400 / 900
cam_data.ortho_scale = max(x * 1.04, hi * 1.15 * aspect)
cam = bpy.data.objects.new("cam", cam_data)
bpy.context.collection.objects.link(cam)
yaw, tilt = math.radians(28), math.radians(12)
dist = 1.0
cam.location = (x / 2 - dist * math.sin(yaw), -dist * math.cos(yaw), hi / 2 + dist * math.sin(tilt))
cam.rotation_euler = (math.radians(90) - tilt, 0, -yaw)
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
scene.render.resolution_y = 900
scene.render.filepath = os.path.join(RENDERS, "boat_parts.png")
bpy.ops.render.render(write_still=True)
bpy.ops.wm.save_as_mainfile(filepath=os.path.join(HERE, "boat.blend"))
