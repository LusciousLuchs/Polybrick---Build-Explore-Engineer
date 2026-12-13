"""The brick catalog: one list of parts, used by the Blender build and by the game's part data.

    python3 art/bricks/catalog.py      writes data/parts/pb_bricks.json (no Blender needed)

build_bricks.py imports CATALOG from here to build the meshes, so the meshes and the game data can never disagree
about a part's size, studs or slope.

Lattice units (see src/core/Lattice.hpp): 1 tick = 0.8 mm at toy scale; a stud is 10 ticks, a plate is 4.
Part-local frame: the part's footprint covers x in [0, 10 * studs_x] and z in [0, 10 * studs_y], sitting on y = 0.
Meshes are exported centred on the footprint, so the game offsets them by half the footprint.
Slope rows are on the +Z side (the low edge); stud rows are on the -Z side.
"""
import json
import os

TICKS_PER_STUD, TICKS_PER_PLATE = 10, 4

# (group, [(studs_x, studs_y[, slope_rows])], plates, studs_on_top, colour in the Blender catalog render, slope default)
GROUPS = [
    ("brick", [(1, 1), (1, 2), (1, 3), (1, 4), (1, 6), (1, 8), (2, 2), (2, 3), (2, 4), (2, 6), (2, 8)], 3, True, "red", None),
    ("plate", [(1, 1), (1, 2), (1, 3), (1, 4), (1, 6), (1, 8), (2, 2), (2, 3), (2, 4), (2, 6), (2, 8),
               (4, 4), (4, 6), (4, 8), (6, 6), (6, 8), (8, 8)], 1, True, "blue", None),
    ("tile", [(1, 1), (1, 2), (1, 4), (2, 2), (2, 4)], 1, False, "tan", None),
    ("slope", [(1, 2, 1), (2, 2, 1), (4, 2, 1), (1, 3, 2), (2, 3, 2), (2, 4, 2)], 3, True, "orange", 1),
    ("brick_tall", [(1, 2), (2, 2)], 15, True, "teal", None),  # 5 bricks: pillars and door frames
]

CATEGORY = {"brick": "Bricks", "plate": "Plates", "tile": "Tiles", "slope": "Slopes", "brick_tall": "Bricks"}
NAME = {"brick": "Brick", "plate": "Plate", "tile": "Tile", "slope": "Slope", "brick_tall": "Tall brick"}

# Rough mass of ABS parts at toy scale: grams per (1 stud x 1 stud x 1 plate) of footprint volume, plus each stud.
# An estimate until the Blender build measures each mesh's volume.
GRAMS_PER_UNIT, GRAMS_PER_STUD = 0.096, 0.02


def specs():
    """Every part as a dict: name, group, sx, sy, plates, studs, slope."""
    out = []
    for group, sizes, plates, studs, colour, slope_default in GROUPS:
        for sx, sy, *rest in sizes:
            slope = (rest[0] if rest else slope_default) or 0
            out.append(dict(name=f"{group}_{sx}x{sy}", group=group, sx=sx, sy=sy, plates=plates,
                            studs=studs, slope=slope, colour=colour))
    return out


def part_data(p):
    sx, sy, plates = p["sx"], p["sy"], p["plates"]
    h = plates * TICKS_PER_PLATE
    stud_rows = sy - min(p["slope"], sy - 1)
    connectors = []
    if p["studs"]:
        for j in range(stud_rows):
            for i in range(sx):
                connectors.append({"type": "pb:stud", "pos": [5 + 10 * i, h, 5 + 10 * j], "dir": "+y"})
    for j in range(sy):
        for i in range(sx):
            connectors.append({"type": "pb:anti_stud", "pos": [5 + 10 * i, 0, 5 + 10 * j], "dir": "-y"})
    n_studs = sx * stud_rows if p["studs"] else 0
    mass = round(GRAMS_PER_UNIT * sx * sy * plates + GRAMS_PER_STUD * n_studs, 3)
    size = [sx * TICKS_PER_STUD, h, sy * TICKS_PER_STUD]
    dims = f"{sx} x {sy}"
    tags = [p["group"], f"{sx}x{sy}", f"{sy}x{sx}"]
    if p["slope"]:
        tags += ["roof", "angled"]
    if not p["studs"]:
        tags += ["smooth", "flat"]
    return {
        "id": f"pb:{p['name']}",
        "name": f"{NAME[p['group']]} {dims}",
        "category": CATEGORY[p["group"]],
        "tags": tags,
        "size": size,
        "solids": [[0, 0, 0] + size],
        "connectors": connectors,
        "mesh": f"art/bricks/export/obj/{p['name']}.obj",
        "mesh_far": f"art/bricks/export/obj_lod/{p['name']}.obj",
        "mass_g": mass,
        # Plastic first (the default). Survival players make parts from what they have: wood, stone, clay, metal.
        "materials": ["pb:abs", "pb:abs_clear", "pb:wood", "pb:stone", "pb:fired_clay", "pb:copper", "pb:bronze"],
        "colors": "pb:standard",
        "strength": 1,
        "cost": {"inputs": [{"item": "pb:plastic", "grams": mass}]},
        "mirror": f"pb:{p['name']}",  # every part in this kit is its own mirror image
    }


def write_data(path):
    data = {"format": "polybrick.parts", "version": 1,
            "generated_by": "art/bricks/catalog.py (do not edit by hand)",
            "parts": [part_data(p) for p in specs()]}
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w", newline="\n") as f:
        json.dump(data, f, indent=1, ensure_ascii=False)
        f.write("\n")
    return len(data["parts"])


if __name__ == "__main__":
    root = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    out = os.path.join(root, "data", "parts", "pb_bricks.json")
    n = write_data(out)
    print(f"wrote {n} parts to {os.path.relpath(out, root)}")
