# Nature and workstation models

Brick-built trees, bushes, rocks, ores and survival workstations, made in Blender by a script.

    blender -b -P art/nature/build_nature.py

- `build_nature.py` defines most models as lattice cells (one stud across, one plate tall) per colour group, meshes
  the outside faces and adds studs on open tops.
- Foliage is free-form instead: leaf sprays, fir boughs, palm fronds, grass blades, reeds and berries, thin and
  curved and double-sided (the game culls back faces), round a dark, lumpy core that fills the gaps. Each vertex has
  a grey shade, written to the OBJ as a vertex colour (`v x y z r g b`), which the game multiplies by the group's
  colour: dark inside a canopy and at the foot of a blade, light at the tips. A free group still lists cells, which
  centre the model.
- `nature.blend` holds the built models laid out in a row.
- `models/` has one OBJ per colour group in world metres, Y up, origin at the centre of the base, studs and all: the
  game draws these near the player.
- `models_far/` has the same shapes without studs and with every flat stretch merged into rectangles, for the middle
  distance (a quarter or less of the triangles).
- `models_lod2/` coarsens each shape to blocks of 2 x 2 studs by 2 bricks, merged the same way, for far away (a
  tree is a few dozen faces); the blocks' grid is shifted per model so a two-stud trunk stays one block wide. A
  canopy's far version is a few low, lumpy balls (or cones, or flat pads) the size of its leaves. A group with
  nothing left at that size (berries, crystals) is an empty file and just isn't drawn that far off.
- Foliage's middle version has fewer, simpler leaves (one flat blade each, no midrib).
- `renders/nature.png` is the preview. While working on a few models, `NATURE_FOCUS=tree_broadleaf,bush
  NATURE_NO_PREVIEW=1` renders just those, close up, to `renders/focus.png` (see the script's docstring).

The game colours each group from `data/world/features.json` (natural features) and `data/survival/stations.json`
(workstations), so the OBJ files carry no materials. To add a model, add a function to `MODELS_DEF`, run the
script, then point a feature or station at the new OBJ files.
