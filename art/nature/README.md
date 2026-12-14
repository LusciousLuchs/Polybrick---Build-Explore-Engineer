# Nature and workstation models

Brick-built trees, bushes, rocks, ores and survival workstations, made in Blender by a script.

    blender -b -P art/nature/build_nature.py

- `build_nature.py` defines every model as lattice cells (one stud across, one plate tall) per colour group, meshes
  the outside faces and adds studs on open tops.
- `nature.blend` holds the built models laid out in a row.
- `models/` has one OBJ per colour group in world metres, Y up, origin at the centre of the base, studs and all: the
  game draws these near the player.
- `models_far/` has the same shapes without studs and with every flat stretch merged into rectangles, for the middle
  distance (a quarter or less of the triangles).
- `models_lod2/` coarsens each shape to blocks of 2 x 2 studs by 2 bricks, merged the same way, for far away (a
  tree is a few dozen faces). A group with nothing left at that size (berries, crystals) is an empty file and just
  isn't drawn that far off.
- `renders/nature.png` is the preview.

The game colours each group from `data/world/features.json` (natural features) and `data/survival/stations.json`
(workstations), so the OBJ files carry no materials. To add a model, add a function to `MODELS_DEF`, run the
script, then point a feature or station at the new OBJ files.
