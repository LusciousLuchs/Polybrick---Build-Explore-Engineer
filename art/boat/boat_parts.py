"""The boat parts: what a player adds to a hull they built from bricks to make it go. One list, used by the Blender
build (build_boat.py) and by the game's part data, so the meshes and the data never disagree.

    python3 art/boat/boat_parts.py      writes data/parts/pb_boat.json (no Blender needed)

A boat is whatever the player builds out of bricks. These parts only do the jobs bricks can't:

  rudder       steers; using it launches the hull it's fixed to, and it's where you take the helm. Its function
               gives the blade's top (a) and bottom (b) and its area: what's under water steers
  oar          an oar in its oarlock, sitting on a gunwale; rowing pulls on every oar that reaches the water
  mast         a tall pole to carry a sail (stackable)
  sail         a square sail on a yard, plugged onto the top of a mast
  sail_large   the same, bigger
  anchor       a stone anchor on a bollard: dropped, it holds the boat where it is

Lattice units (src/core/Lattice.hpp): a tick is 0.8 mm at toy scale, 3 cm in the game; a stud is 10 ticks and a plate
4. Every shape below is in ticks, in the part's own frame: x across, y up, z forward (a rudder's tiller points to +z,
which is the boat's bow). Meshes are exported at toy scale, centred on the part's footprint in x and z and sitting on
y = 0, like the brick kit's.

Shapes are tuples:
  ("box", x0, x1, y0, y1, z0, z1, layer)
  ("cyl", (x, y, z), (x, y, z), radius, sides, layer)          a round bar between two points
  ("slab", (x, y, z), along, across, length, width, thick, layer)  a flat board: centre, two directions (unit vectors
                                                                    in the x-y plane or anywhere), sizes in ticks
  ("cloth", x0, x1, y0, y1, z, billow, layer)                   a sail's cloth, bellied forward by `billow` ticks
  ("stud", x, y, z)                                             a stud standing on y, in the body layer

Layers: "body" takes the part's material colour (wood); the others have a fixed colour (LAYER_COLORS) and may show only
in one of the part's states ("when").
"""
import json
import math
import os

TICKS_PER_STUD, TICKS_PER_PLATE = 10, 4

# Fixed colours of the layers that aren't the part's own material.
LAYER_COLORS = {
    "iron": [70, 70, 76],        # straps, pins and fittings
    "canvas": [236, 228, 206],   # a set sail
    "furled": [214, 204, 180],   # the same cloth rolled up under its yard
    "rope": [196, 170, 120],
    "stone": [128, 126, 122],    # the anchor stone
    "anchor_wood": [150, 112, 70],  # the anchor's shank and fluke (they go over the side with it)
    "hang": [196, 170, 120],     # the short line a raised anchor hangs on
    "line": [196, 170, 120],     # the line of a dropped anchor, running down into the water
    "ties": [196, 170, 120],     # the ties round a furled sail
}

# Toy-scale grams, as for bricks (src/survival/Vessel.cpp turns them into kilograms by the material's density). Wood
# parts: the game mass is about 30 times this in kilograms.
PARTS = []


def part(**kw):
    PARTS.append(kw)
    return kw


def B(x0, x1, y0, y1, z0, z1, layer="body"):
    return ("box", min(x0, x1), max(x0, x1), min(y0, y1), max(y0, y1), min(z0, z1), max(z0, z1), layer)


def C(p0, p1, r, sides=10, layer="body"):
    return ("cyl", tuple(p0), tuple(p1), r, sides, layer)


def S(centre, along, across, length, width, thick, layer="body"):
    return ("slab", tuple(centre), tuple(along), tuple(across), length, width, thick, layer)


# ---------------------------------------------------------------- rudder
# The mount is a 1 x 1 block that sits on the stern's top edge, its back face flush with the stern. The blade hangs
# behind it, down past the bottom of a hull two bricks deep; the tiller runs forward over the boat.
def rudder_shapes():
    s = []
    s.append(B(0.1, 9.9, 30, 42, 20.1, 29.9))                      # the mount, like a 1 x 1 brick
    s.append(C((5, 2, 19), (5, 46, 19), 1.7, 10))                  # the stock the blade turns on
    s.append(B(3.9, 6.1, 4, 36, 2, 18))                            # the blade
    s.append(B(3.9, 6.1, 0, 4, 6, 18))                             # its raked foot
    s.append(B(3.6, 6.4, 36, 40, 12, 19))                          # its shoulder
    s.append(B(3.4, 6.6, 42, 46, 15, 23))                          # the rudder head
    s.append(B(3.6, 6.4, 42.5, 45.5, 23, 48))                      # the tiller
    s.append(C((5, 44, 48), (5, 44, 52), 2.2, 10))                 # its knob
    for y in (10, 24):                                             # iron straps round the blade
        s.append(B(3.4, 6.6, y, y + 2, 2.5, 20.5, "iron"))
    for y in (32, 38):                                             # pintles and gudgeons on the stock
        s.append(B(2.8, 7.2, y, y + 2, 16.5, 21.5, "iron"))
    return s


part(name="rudder", title="Rudder", size=[10, 46, 52], shapes=rudder_shapes(),
     solids=[[0, 30, 20, 10, 42, 30]],
     connectors=[{"type": "pb:anti_stud", "pos": [5, 30, 25], "dir": "-y"}],
     mass_g=0.83, tags=["boat", "steer", "helm", "tiller"],
     function={"kind": "rudder", "a": [5, 36, 10], "b": [5, 0, 10], "area": 0.55},
     description="Steers a boat. Fix it to the top of the stern, the blade hanging behind; the tiller points to the "
                 "bow. Use it to launch the hull it's fixed to and take the helm.")

# ---------------------------------------------------------------- oar
# An oarlock (a plate with two thole pins) on the gunwale, and an oar resting in it: the handle over the boat, the
# blade out over the water. The oar sweeps about the pivot when you row.
OAR_PIVOT = (25, 34, 5)
OAR_DIR = (math.cos(math.radians(30)), -math.sin(math.radians(30)), 0)    # outboard and down
OAR_UP = (math.sin(math.radians(30)), math.cos(math.radians(30)), 0)      # across the shaft, in the x-y plane


def along(p, d, t):
    return (p[0] + d[0] * t, p[1] + d[1] * t, p[2] + d[2] * t)


def oar_shapes():
    s = []
    s.append(B(20.1, 29.9, 27, 31, 0.1, 9.9))                      # the oarlock: a 1 x 1 plate
    for z in (1.6, 8.4):                                           # thole pins either side of the shaft
        s.append(C((25, 31, z), (25, 38, z), 1.0, 8, "iron"))
    hand, tip = along(OAR_PIVOT, OAR_DIR, -20), along(OAR_PIVOT, OAR_DIR, 60)
    s.append(C(hand, along(OAR_PIVOT, OAR_DIR, 42), 1.25, 10))     # the loom
    s.append(C(along(hand, OAR_DIR, -0.5), along(hand, OAR_DIR, 7), 1.6, 10))  # the handle
    s.append(C(along(OAR_PIVOT, OAR_DIR, -2.5), along(OAR_PIVOT, OAR_DIR, 2.5), 1.6, 10, "rope"))  # leather at the lock
    s.append(S(along(OAR_PIVOT, OAR_DIR, 51), OAR_DIR, OAR_UP, 18, 6.5, 1.1))   # the blade
    return s


oar_blade = along(OAR_PIVOT, OAR_DIR, 51)
part(name="oar", title="Oar", size=[82, 46, 10], shapes=oar_shapes(),
     solids=[[20, 27, 0, 30, 31, 10]],
     connectors=[{"type": "pb:anti_stud", "pos": [25, 27, 5], "dir": "-y"}],
     mass_g=0.17, tags=["boat", "row", "oarlock", "paddle"],
     function={"kind": "oar", "a": list(OAR_PIVOT), "b": [round(v, 2) for v in oar_blade]},
     description="An oar in its oarlock. Set it on a gunwale, the blade out over the water. Rowing pulls on every oar "
                 "that reaches the water.")

# ---------------------------------------------------------------- mast
def mast_shapes():
    s = [B(0.1, 9.9, 0, 4, 0.1, 9.9),                              # the foot, a 1 x 1 plate
         C((5, 4, 5), (5, 116, 5), 2.6, 12),                       # the pole
         B(1.6, 8.4, 112, 116, 1.6, 8.4),                          # the cap
         ("stud", 5, 116, 5)]
    for y in (40, 80):                                             # iron bands
        s.append(C((5, y, 5), (5, y + 2, 5), 3.0, 12, "iron"))
    return s


part(name="mast", title="Mast", size=[10, 116, 10], shapes=mast_shapes(),
     solids=[[0, 0, 0, 10, 4, 10], [2, 4, 2, 8, 116, 8]],
     connectors=[{"type": "pb:stud", "pos": [5, 116, 5], "dir": "+y"},
                 {"type": "pb:anti_stud", "pos": [5, 0, 5], "dir": "-y"}],
     mass_g=1.0, tags=["boat", "pole", "spar"],
     function=None,
     description="A tall pole to carry a sail. Stand it on the deck; masts stack.")


# ---------------------------------------------------------------- sails
# A cap that plugs onto the top of a mast, a yard across it, and the cloth hanging from the yard in front of the
# mast. Set, the cloth bellies forward; furled, it's rolled up under the yard.
def sail_shapes(width, drop):
    cx, top = width / 2, drop + 12
    s = [B(cx - 4.9, cx + 4.9, top - 8, top, 0.1, 9.9),           # the cap on the mast's stud
         ("stud", cx, top, 5),
         C((0.5, top - 4, 12), (width - 0.5, top - 4, 12), 1.7, 10),   # the yard
         C((cx - 6, top - 4, 12), (cx + 6, top - 4, 12), 2.4, 10, "rope"),  # its lashing to the mast
         ("cloth", 2, width - 2, top - 4 - drop, top - 5, 14, max(4, width / 12), "canvas"),
         C((3, top - 9, 14.5), (width - 3, top - 9, 14.5), 3.2, 12, "furled")]
    for x in (width * 0.2, width * 0.5, width * 0.8):            # ties round the furled sail
        s.append(C((x - 1, top - 9, 14.5), (x + 1, top - 9, 14.5), 3.7, 12, "ties"))
    return s


for name, title, width, drop, mass in (("sail", "Sail", 64, 70, 0.4), ("sail_large", "Large sail", 104, 112, 1.0)):
    top = drop + 12
    cloth_w, cloth_h = (width - 4) * 0.03, (drop - 1) * 0.03
    part(name=name, title=title, size=[width, top, 24], shapes=sail_shapes(width, drop),
         solids=[[width // 2 - 5, top - 8, 0, width // 2 + 5, top, 10]],
         connectors=[{"type": "pb:anti_stud", "pos": [width // 2, top - 8, 5], "dir": "-y"},
                     {"type": "pb:stud", "pos": [width // 2, top, 5], "dir": "+y"}],
         mass_g=mass, tags=["boat", "wind", "canvas", "square sail"],
         states=["furled", "set"], whens={"canvas": "set", "furled": "furled", "ties": "furled"},
         function={"kind": "sail", "a": [width / 2, top - 4 - drop / 2, 16], "area": round(cloth_w * cloth_h, 2)},
         description=f"A square sail, {cloth_w:.1f} m by {cloth_h:.1f} m, on a yard. Plug it onto the top of a mast. "
                     "Set it from the helm; it turns itself to make the most of the wind.")


# ---------------------------------------------------------------- anchor
def anchor_shapes():
    s = [B(0.1, 9.9, 20, 32, 0.1, 9.9),                            # the bollard, like a 1 x 1 brick
         C((5, 32, 5), (5, 38, 5), 2.4, 10)]                       # its post
    for i in range(8):                                             # a coil of rope round the post
        a0, a1 = 2 * math.pi * i / 8, 2 * math.pi * (i + 1) / 8
        p0 = (5 + 3.6 * math.cos(a0), 33.5, 5 + 3.6 * math.sin(a0))
        p1 = (5 + 3.6 * math.cos(a1), 33.5, 5 + 3.6 * math.sin(a1))
        s.append(C(p0, p1, 0.9, 6, "rope"))
    # Raised, the anchor hangs over the side on a short line.
    s.append(C((8, 36, 5), (17, 36, 5), 0.7, 6, "hang"))
    s.append(C((17, 36, 5), (17, 15, 5), 0.7, 6, "hang"))
    s.append(B(13, 21, 3, 15, 2, 8, "stone"))                      # the stone
    s.append(B(16.2, 17.8, 0, 18, 4.2, 5.8, "anchor_wood"))        # the shank through it
    s.append(B(10, 24, 0.5, 2.5, 4.2, 5.8, "anchor_wood"))         # a wooden fluke across the bottom
    # Dropped, the line runs straight down over the side.
    s.append(C((8, 36, 5), (17, 36, 5), 0.7, 6, "line"))
    s.append(C((17, 36, 5), (17, 0, 5), 0.7, 6, "line"))
    return s


part(name="anchor", title="Anchor", size=[24, 38, 10], shapes=anchor_shapes(),
     solids=[[0, 20, 0, 10, 32, 10]],
     connectors=[{"type": "pb:anti_stud", "pos": [5, 20, 5], "dir": "-y"}],
     mass_g=1.16, tags=["boat", "moor", "stone"],
     states=["up", "down"], whens={"stone": "up", "anchor_wood": "up", "hang": "up", "line": "down"},
     function={"kind": "anchor", "a": [17, 15, 5], "length": 40},
     description="A stone anchor on a bollard, for the edge of the deck. Dropped where the bottom is within 40 m, it "
                 "holds the boat where it is.")

def layers_of(p):
    seen = []
    for s in p["shapes"]:
        layer = "body" if s[0] == "stud" else s[-1]
        if layer not in seen:
            seen.append(layer)
    return seen


def part_data(p):
    name = p["name"]
    layers = []
    for layer in layers_of(p):
        if layer == "body":
            continue
        entry = {"mesh": f"art/boat/models/{name}_{layer}.obj", "color": LAYER_COLORS[layer]}
        when = p.get("whens", {}).get(layer)
        if when:
            entry["when"] = when
        layers.append(entry)
    d = {
        "id": f"pb:{name}",
        "name": p["title"],
        "category": "Boat",
        "tags": p["tags"],
        "description": p["description"],
        "size": p["size"],
        "solids": p["solids"],
        "connectors": p["connectors"],
        "mesh": f"art/boat/models/{name}_body.obj",
        "layers": layers,
        "mass_g": p["mass_g"],
        "materials": ["pb:wood"],
        "colors": "pb:standard",
        "strength": 1,
        "mirror": f"pb:{name}",
    }
    if p.get("states"):
        d["states"] = p["states"]
    if p.get("function"):
        d["function"] = p["function"]
    return d


def write_data(path):
    data = {"format": "polybrick.parts", "version": 1,
            "generated_by": "art/boat/boat_parts.py (do not edit by hand)",
            "parts": [part_data(p) for p in PARTS]}
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w", newline="\n") as f:
        json.dump(data, f, indent=1, ensure_ascii=False)
        f.write("\n")
    return len(data["parts"])


if __name__ == "__main__":
    root = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    out = os.path.join(root, "data", "parts", "pb_boat.json")
    n = write_data(out)
    print(f"wrote {n} parts to {os.path.relpath(out, root)}")
