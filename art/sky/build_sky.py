"""Builds PolyBrick's night sky, moon and sun.

    blender -b -P art/sky/build_sky.py

Writes art/sky/sky.blend, and for the game and viewers:
  models/stars_bright.obj, stars_mid.obj, stars_faint.obj   the stars, as small bricks on a sphere of radius 1
  models/constellation_lines.obj                            faint bars joining each constellation's stars
  models/moon.obj, models/sun.obj                           a brick-built moon (radius 1) and sun (radius 1)
  models/horizon.obj                                        a bowl under the horizon (radius 1), seen from inside
  constellations.json                                       each constellation's name and middle, for labels
  glb/sky.glb, renders/sky.png                              for viewers

The stars sit where they really are in the sky, in equatorial axes: +Y is the north celestial pole, and a star at
right ascension RA and declination DEC is at (cos DEC cos RA, sin DEC, -cos DEC sin RA), so that seen from inside,
east (rising RA) is to the left of south, as in the real sky. The game turns the sphere
for its latitude and the time of night. The fainter background stars are scattered at random (seeded), fewer of
them the brighter they are, as in the real sky.

The moon is lit by the game with the sun's direction, so its phase comes from the light.
"""
import bpy, bmesh, math, os, json, random

HERE = os.path.dirname(os.path.abspath(__file__))
MODELS = os.path.join(HERE, "models")
GLB = os.path.join(HERE, "glb")
RENDERS = os.path.join(HERE, "renders")
for d in (MODELS, GLB, RENDERS):
    os.makedirs(d, exist_ok=True)

bpy.ops.wm.read_factory_settings(use_empty=True)
scene = bpy.context.scene

# (name, [(star, RA hours, DEC degrees, magnitude)], [(a, b) lines by star name])
CONSTELLATIONS = [
    ("Orion", [("Betelgeuse", 5.92, 7.41, 0.5), ("Rigel", 5.24, -8.20, 0.1), ("Bellatrix", 5.42, 6.35, 1.6),
               ("Mintaka", 5.53, -0.30, 2.2), ("Alnilam", 5.60, -1.20, 1.7), ("Alnitak", 5.68, -1.94, 1.8),
               ("Saiph", 5.80, -9.67, 2.1), ("Meissa", 5.59, 9.93, 3.4)],
     [("Meissa", "Betelgeuse"), ("Meissa", "Bellatrix"), ("Betelgeuse", "Alnitak"), ("Bellatrix", "Mintaka"),
      ("Mintaka", "Alnilam"), ("Alnilam", "Alnitak"), ("Alnitak", "Saiph"), ("Mintaka", "Rigel")]),
    ("The Plough", [("Dubhe", 11.06, 61.75, 1.8), ("Merak", 11.03, 56.38, 2.4), ("Phecda", 11.90, 53.69, 2.4),
                    ("Megrez", 12.26, 57.03, 3.3), ("Alioth", 12.90, 55.96, 1.8), ("Mizar", 13.40, 54.93, 2.2),
                    ("Alkaid", 13.79, 49.31, 1.9)],
     [("Dubhe", "Merak"), ("Merak", "Phecda"), ("Phecda", "Megrez"), ("Megrez", "Dubhe"), ("Megrez", "Alioth"),
      ("Alioth", "Mizar"), ("Mizar", "Alkaid")]),
    ("The Little Bear", [("Polaris", 2.53, 89.26, 2.0), ("Yildun", 17.54, 86.59, 4.4), ("Epsilon", 16.77, 82.04, 4.2),
                         ("Zeta", 15.73, 77.79, 4.3), ("Kochab", 14.85, 74.16, 2.1), ("Pherkad", 15.35, 71.83, 3.0),
                         ("Eta", 16.29, 75.76, 5.0)],
     [("Polaris", "Yildun"), ("Yildun", "Epsilon"), ("Epsilon", "Zeta"), ("Zeta", "Kochab"), ("Kochab", "Pherkad"),
      ("Pherkad", "Eta"), ("Eta", "Zeta")]),
    ("Cassiopeia", [("Caph", 0.15, 59.15, 2.3), ("Schedar", 0.68, 56.54, 2.2), ("Navi", 0.95, 60.72, 2.5),
                    ("Ruchbah", 1.43, 60.24, 2.7), ("Segin", 1.91, 63.67, 3.4)],
     [("Caph", "Schedar"), ("Schedar", "Navi"), ("Navi", "Ruchbah"), ("Ruchbah", "Segin")]),
    ("The Swan", [("Deneb", 20.69, 45.28, 1.25), ("Sadr", 20.37, 40.26, 2.2), ("Gienah", 20.77, 33.97, 2.5),
                  ("Fawaris", 19.75, 45.13, 2.9), ("Albireo", 19.51, 27.96, 3.1)],
     [("Deneb", "Sadr"), ("Sadr", "Albireo"), ("Fawaris", "Sadr"), ("Sadr", "Gienah")]),
    ("The Lyre", [("Vega", 18.62, 38.78, 0.0), ("Sheliak", 18.83, 33.36, 3.5), ("Sulafat", 18.98, 32.69, 3.3),
                  ("Delta", 18.91, 36.90, 4.3), ("Zeta", 18.75, 37.61, 4.3)],
     [("Vega", "Zeta"), ("Zeta", "Sheliak"), ("Sheliak", "Sulafat"), ("Sulafat", "Delta"), ("Delta", "Zeta")]),
    ("The Eagle", [("Altair", 19.85, 8.87, 0.8), ("Tarazed", 19.77, 10.61, 2.7), ("Alshain", 19.92, 6.41, 3.7),
                   ("Okab", 19.09, 13.86, 3.0), ("Theta", 20.19, -0.82, 3.2)],
     [("Tarazed", "Altair"), ("Altair", "Alshain"), ("Tarazed", "Okab"), ("Alshain", "Theta")]),
    ("The Lion", [("Regulus", 10.14, 11.97, 1.4), ("Denebola", 11.82, 14.57, 2.1), ("Algieba", 10.33, 19.84, 2.0),
                  ("Zosma", 11.24, 20.52, 2.6), ("Chertan", 11.24, 15.43, 3.3), ("Adhafera", 10.28, 23.42, 3.4),
                  ("Rasalas", 9.76, 23.77, 3.0), ("Eta", 10.12, 16.76, 3.5)],
     [("Regulus", "Eta"), ("Eta", "Algieba"), ("Algieba", "Adhafera"), ("Adhafera", "Rasalas"), ("Algieba", "Zosma"),
      ("Zosma", "Denebola"), ("Denebola", "Chertan"), ("Chertan", "Regulus"), ("Zosma", "Chertan")]),
    ("The Scorpion", [("Antares", 16.49, -26.43, 1.0), ("Dschubba", 16.01, -22.62, 2.3), ("Acrab", 16.09, -19.81, 2.6),
                      ("Pi", 15.98, -26.11, 2.9), ("Sigma", 16.35, -25.59, 2.9), ("Tau", 16.60, -28.22, 2.8),
                      ("Larawag", 16.84, -34.29, 2.3), ("Mu", 16.86, -38.05, 3.0), ("Zeta", 16.90, -42.36, 3.6),
                      ("Eta", 17.20, -43.24, 3.3), ("Sargas", 17.62, -43.00, 1.9), ("Iota", 17.79, -40.13, 3.0),
                      ("Girtab", 17.71, -39.03, 2.4), ("Shaula", 17.56, -37.10, 1.6), ("Lesath", 17.51, -37.30, 2.7)],
     [("Acrab", "Dschubba"), ("Dschubba", "Pi"), ("Dschubba", "Sigma"), ("Sigma", "Antares"), ("Antares", "Tau"),
      ("Tau", "Larawag"), ("Larawag", "Mu"), ("Mu", "Zeta"), ("Zeta", "Eta"), ("Eta", "Sargas"), ("Sargas", "Iota"),
      ("Iota", "Girtab"), ("Girtab", "Shaula"), ("Shaula", "Lesath")]),
    ("The Bull", [("Aldebaran", 4.60, 16.51, 0.85), ("Elnath", 5.44, 28.61, 1.65), ("Tianguan", 5.63, 21.14, 3.0),
                  ("Ain", 4.48, 19.18, 3.5), ("Prima Hyadum", 4.33, 15.63, 3.6), ("Secunda Hyadum", 4.38, 17.54, 3.8),
                  ("Lambda", 4.01, 12.49, 3.4)],
     [("Lambda", "Prima Hyadum"), ("Prima Hyadum", "Secunda Hyadum"), ("Secunda Hyadum", "Ain"), ("Ain", "Elnath"),
      ("Prima Hyadum", "Aldebaran"), ("Aldebaran", "Tianguan")]),
    ("The Seven Sisters", [("Alcyone", 3.79, 24.11, 2.9), ("Atlas", 3.82, 24.05, 3.6), ("Electra", 3.75, 24.11, 3.7),
                           ("Maia", 3.76, 24.37, 3.9), ("Merope", 3.77, 23.95, 4.1), ("Taygeta", 3.75, 24.47, 4.3),
                           ("Pleione", 3.82, 24.14, 5.0)], []),
    ("The Twins", [("Castor", 7.58, 31.89, 1.6), ("Pollux", 7.76, 28.03, 1.1), ("Alhena", 6.63, 16.40, 1.9),
                   ("Mebsuta", 6.73, 25.13, 3.0), ("Tejat", 6.38, 22.51, 2.9), ("Wasat", 7.34, 21.98, 3.5)],
     [("Castor", "Mebsuta"), ("Mebsuta", "Tejat"), ("Pollux", "Wasat"), ("Wasat", "Alhena"), ("Castor", "Pollux")]),
    ("The Great Dog", [("Sirius", 6.75, -16.72, -1.46), ("Mirzam", 6.38, -17.96, 2.0), ("Wezen", 7.14, -26.39, 1.8),
                       ("Adhara", 6.98, -28.97, 1.5), ("Aludra", 7.40, -29.30, 2.45)],
     [("Mirzam", "Sirius"), ("Sirius", "Wezen"), ("Wezen", "Adhara"), ("Wezen", "Aludra")]),
    ("The Little Dog", [("Procyon", 7.66, 5.22, 0.34), ("Gomeisa", 7.45, 8.29, 2.9)], [("Procyon", "Gomeisa")]),
    ("The Herdsman", [("Arcturus", 14.26, 19.18, -0.05), ("Izar", 14.75, 27.07, 2.4), ("Muphrid", 13.91, 18.40, 2.7),
                      ("Seginus", 14.53, 38.31, 3.0), ("Nekkar", 15.03, 40.39, 3.5), ("Delta", 15.26, 33.31, 3.5)],
     [("Arcturus", "Izar"), ("Izar", "Delta"), ("Delta", "Nekkar"), ("Nekkar", "Seginus"), ("Seginus", "Arcturus"),
      ("Arcturus", "Muphrid")]),
    ("The Southern Cross", [("Acrux", 12.44, -63.10, 0.8), ("Mimosa", 12.80, -59.69, 1.25),
                            ("Gacrux", 12.52, -57.11, 1.6), ("Imai", 12.25, -58.75, 2.8)],
     [("Acrux", "Gacrux"), ("Mimosa", "Imai")]),
    ("Pegasus", [("Markab", 23.08, 15.21, 2.5), ("Scheat", 23.06, 28.08, 2.4), ("Algenib", 0.22, 15.18, 2.8),
                 ("Alpheratz", 0.14, 29.09, 2.1), ("Enif", 21.74, 9.88, 2.4), ("Homam", 22.69, 10.83, 3.4)],
     [("Markab", "Scheat"), ("Scheat", "Alpheratz"), ("Alpheratz", "Algenib"), ("Algenib", "Markab"),
      ("Markab", "Homam"), ("Homam", "Enif")]),
]
# Bright stars that stand alone.
SINGLES = [("Capella", 5.28, 46.00, 0.1), ("Spica", 13.42, -11.16, 1.0), ("Fomalhaut", 22.96, -29.62, 1.2),
           ("Achernar", 1.63, -57.24, 0.46), ("Canopus", 6.40, -52.70, -0.7), ("Rigil Kentaurus", 14.66, -60.83, -0.27),
           ("Hadar", 14.06, -60.37, 0.6), ("Antares", 16.49, -26.43, 1.0)]


def unit(ra_h, dec_d):
    ra, dec = math.radians(ra_h * 15.0), math.radians(dec_d)
    return (math.cos(dec) * math.cos(ra), math.sin(dec), -math.cos(dec) * math.sin(ra))


def to_blender(v):
    x, y, z = v
    return (x, -z, y)


def size_for(mag):
    """Half-size of a star's brick, as a fraction of the sky's radius: brighter is bigger."""
    return 0.0016 + 0.0011 * max(0.0, 4.5 - mag)


def basis(n):
    """Two directions square to n."""
    up = (0.0, 1.0, 0.0) if abs(n[1]) < 0.9 else (1.0, 0.0, 0.0)
    a = (up[1] * n[2] - up[2] * n[1], up[2] * n[0] - up[0] * n[2], up[0] * n[1] - up[1] * n[0])
    la = math.sqrt(sum(c * c for c in a))
    a = tuple(c / la for c in a)
    b = (n[1] * a[2] - n[2] * a[1], n[2] * a[0] - n[0] * a[2], n[0] * a[1] - n[1] * a[0])
    return a, b


def add_brick(bm, c, n, a, b, ha, hb, hn):
    """A box at c with half-extents ha (along a), hb (along b), hn (along n)."""
    vs = []
    for sn in (-1, 1):
        for sa in (-1, 1):
            for sb in (-1, 1):
                p = tuple(c[i] + n[i] * hn * sn + a[i] * ha * sa + b[i] * hb * sb for i in range(3))
                vs.append(bm.verts.new(to_blender(p)))
    faces = [(0, 1, 3, 2), (4, 6, 7, 5), (0, 4, 5, 1), (2, 3, 7, 6), (0, 2, 6, 4), (1, 5, 7, 3)]
    for f in faces:
        try:
            bm.faces.new([vs[i] for i in f])
        except ValueError:
            pass


def new_obj(name, bm):
    me = bpy.data.meshes.new(name)
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces[:])
    bm.to_mesh(me)
    bm.free()
    obj = bpy.data.objects.new(name, me)
    bpy.context.collection.objects.link(obj)
    return obj


def export_obj(obj, path):
    bpy.ops.object.select_all(action='DESELECT')
    obj.select_set(True)
    bpy.context.view_layer.objects.active = obj
    bpy.ops.wm.obj_export(filepath=path, export_selected_objects=True, apply_modifiers=True, global_scale=1.0,
                          forward_axis='NEGATIVE_Z', up_axis='Y', export_materials=False, export_uv=False,
                          export_normals=True)


def mat(name, rgb, emit=1.0):
    m = bpy.data.materials.new(name)
    m.use_nodes = True
    bsdf = m.node_tree.nodes["Principled BSDF"]
    bsdf.inputs["Base Color"].default_value = (*rgb, 1)
    bsdf.inputs["Emission Color"].default_value = (*rgb, 1)
    bsdf.inputs["Emission Strength"].default_value = emit
    return m


# ---------------------------------------------------------------- stars
groups = {"bright": bmesh.new(), "mid": bmesh.new(), "faint": bmesh.new()}
named = {}
labels = []
for cname, stars, lines in CONSTELLATIONS:
    pos = {}
    for s, ra, dec, mag in stars:
        pos[s] = (unit(ra, dec), mag)
    named[cname] = (pos, lines)
    cx = [sum(p[0][i] for p in pos.values()) / len(pos) for i in range(3)]
    l = math.sqrt(sum(c * c for c in cx))
    labels.append({"name": cname, "dir": [round(c / l, 4) for c in cx],
                   "stars": [s for s, *_ in stars], "brightest": min(stars, key=lambda t: t[3])[0]})
everything = []
for cname, (pos, lines) in named.items():
    everything += [(v, mag) for v, mag in pos.values()]
everything += [(unit(ra, dec), mag) for _, ra, dec, mag in SINGLES]
# The faint background: as many as the real sky has down to about magnitude 5.5, at random.
rng = random.Random(1609)
for i in range(1800):
    mag = 3.2 + 2.4 * (rng.random() ** 0.45)
    z = rng.uniform(-1, 1)
    t = rng.uniform(0, 2 * math.pi)
    r = math.sqrt(1 - z * z)
    everything.append(((r * math.cos(t), z, r * math.sin(t)), mag))
for v, mag in everything:
    g = "bright" if mag < 1.5 else "mid" if mag < 3.3 else "faint"
    a, b = basis(v)
    h = size_for(mag)
    add_brick(groups[g], v, v, a, b, h, h, h * 0.5)

# Constellation lines: thin bars, stopping short of each star.
lines_bm = bmesh.new()
for cname, (pos, lines) in named.items():
    for s1, s2 in lines:
        p1, p2 = pos[s1][0], pos[s2][0]
        d = tuple(p2[i] - p1[i] for i in range(3))
        L = math.sqrt(sum(c * c for c in d))
        u = tuple(c / L for c in d)
        mid = tuple((p1[i] + p2[i]) / 2 for i in range(3))
        lm = math.sqrt(sum(c * c for c in mid))
        n = tuple(c / lm for c in mid)
        b = (n[1] * u[2] - n[2] * u[1], n[2] * u[0] - n[0] * u[2], n[0] * u[1] - n[1] * u[0])
        gap = 0.008
        add_brick(lines_bm, n, n, u, b, max(0.001, L / 2 - gap), 0.0006, 0.0003)

objs = []
colours = {"bright": (1.0, 0.97, 0.9), "mid": (0.9, 0.92, 1.0), "faint": (0.7, 0.75, 0.9)}
for g, bm in groups.items():
    o = new_obj(f"stars_{g}", bm)
    export_obj(o, os.path.join(MODELS, f"stars_{g}.obj"))
    o.data.materials.append(mat(f"star_{g}", colours[g], 4.0))
    objs.append(o)
lo = new_obj("constellation_lines", lines_bm)
export_obj(lo, os.path.join(MODELS, "constellation_lines.obj"))
lo.data.materials.append(mat("lines", (0.35, 0.45, 0.7), 1.0))
objs.append(lo)

# ---------------------------------------------------------------- moon and sun
def voxel_ball(name, n, crater_seed=None):
    """A ball of bricks, radius 1: cells within n of the centre, only the outer shell."""
    bm = bmesh.new()
    cells = set()
    for x in range(-n, n):
        for y in range(-n, n):
            for z in range(-n, n):
                cx, cy, cz = x + 0.5, y + 0.5, z + 0.5
                if cx * cx + cy * cy + cz * cz <= n * n:
                    cells.add((x, y, z))
    if crater_seed is not None:  # a few dents, so the moon has a face
        r = random.Random(crater_seed)
        for _ in range(7):
            c = (r.uniform(-1, 1), r.uniform(-1, 1), r.uniform(-1, 1))
            l = math.sqrt(sum(v * v for v in c))
            c = tuple(v / l * n for v in c)
            rad = r.uniform(1.2, 2.4)
            cells = {p for p in cells if sum((p[i] + 0.5 - c[i]) ** 2 for i in range(3)) > rad * rad}
    s = 1.0 / n
    for (x, y, z) in cells:
        for d in ((1, 0, 0), (-1, 0, 0), (0, 1, 0), (0, -1, 0), (0, 0, 1), (0, 0, -1)):
            if (x + d[0], y + d[1], z + d[2]) in cells:
                continue
            # One face of the cell, facing d.
            c = ((x + 0.5 + d[0] * 0.5) * s, (y + 0.5 + d[1] * 0.5) * s, (z + 0.5 + d[2] * 0.5) * s)
            ax = [i for i in range(3) if d[i] == 0]
            quad = []
            for sa, sb in ((-1, -1), (1, -1), (1, 1), (-1, 1)):
                p = list(c)
                p[ax[0]] += sa * 0.5 * s
                p[ax[1]] += sb * 0.5 * s
                quad.append(bm.verts.new(to_blender(tuple(p))))
            if sum(d) < 0:
                quad.reverse()
            bm.faces.new(quad)
    bmesh.ops.remove_doubles(bm, verts=bm.verts, dist=1e-6)
    return new_obj(name, bm)


moon = voxel_ball("moon", 7, crater_seed=42)
export_obj(moon, os.path.join(MODELS, "moon.obj"))
moon.data.materials.append(mat("moon", (0.85, 0.86, 0.9), 0.0))
moon.location = (0, 0, 0)
sun = voxel_ball("sun", 5)
export_obj(sun, os.path.join(MODELS, "sun.obj"))
sun.data.materials.append(mat("sun", (1.0, 0.85, 0.4), 6.0))

# Below the horizon: a bowl the game paints in the sky's colour, so stars never show beneath the far edge of the land.
bm = bmesh.new()
alts = [-0.4, -3, -8, -18, -35, -60, -89]
rings = []
for a in alts:
    ar = math.radians(a)
    ring = []
    for k in range(48):
        t = 2 * math.pi * k / 48
        ring.append(bm.verts.new((math.cos(ar) * math.cos(t), math.cos(ar) * math.sin(t), math.sin(ar))))
    rings.append(ring)
for r0, r1 in zip(rings, rings[1:]):
    for k in range(48):
        k2 = (k + 1) % 48
        bm.faces.new([r0[k], r1[k], r1[k2], r0[k2]])  # facing in, towards the middle
bm.faces.new(list(reversed(rings[-1])))
below = new_obj("horizon", bm)
export_obj(below, os.path.join(MODELS, "horizon.obj"))
below.data.materials.append(mat("horizon", (0.02, 0.03, 0.06), 0.0))
below.hide_render = True

with open(os.path.join(HERE, "constellations.json"), "w") as f:
    json.dump({"format": "polybrick.constellations", "version": 1,
               "comment": "Written by build_sky.py. dir: the middle of each constellation, in the sky's equatorial axes.",
               "constellations": labels}, f, indent=1)
    f.write("\n")

# ---------------------------------------------------------------- GLB and preview
bpy.ops.object.select_all(action='DESELECT')
for o in objs + [moon, sun]:
    o.select_set(True)
moon.location = (0.0, 0.0, 0.0)
moon.scale = (0.08, 0.08, 0.08)
sun.scale = (0.06, 0.06, 0.06)
sun.location = (0.3, 0.0, 0.0)
bpy.ops.export_scene.gltf(filepath=os.path.join(GLB, "sky.glb"), export_format='GLB', use_selection=True,
                          export_apply=True)
# Preview: looking out from the middle of the star sphere towards Orion.
for o in (moon, sun):
    o.hide_render = True
cam_data = bpy.data.cameras.new("cam")
cam_data.lens = 18
cam = bpy.data.objects.new("cam", cam_data)
bpy.context.collection.objects.link(cam)
cam.location = (0, 0, 0)
d = unit(5.6, 0.0)
db = to_blender(d)
cam.rotation_euler = (math.radians(90), 0, math.atan2(db[1], db[0]) - math.radians(90))
scene.camera = cam
world = bpy.data.worlds.new("w")
world.use_nodes = True
world.node_tree.nodes["Background"].inputs[0].default_value = (0.01, 0.015, 0.04, 1)
scene.world = world
scene.render.engine = 'CYCLES'
scene.cycles.samples = 16
scene.render.resolution_x = 1600
scene.render.resolution_y = 900
scene.render.filepath = os.path.join(RENDERS, "sky.png")
bpy.ops.render.render(write_still=True)
bpy.ops.wm.save_as_mainfile(filepath=os.path.join(HERE, "sky.blend"))
print("stars:", len(everything), "constellations:", len(CONSTELLATIONS))
