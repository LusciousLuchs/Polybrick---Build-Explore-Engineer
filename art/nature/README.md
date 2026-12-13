# Nature and workstation models

Brick-built trees, bushes, rocks, ores and survival workstations, made in Blender by a script.

    blender -b -P art/nature/build_nature.py

- `build_nature.py` defines every model as lattice cells (one stud across, one plate tall) per colour group, meshes
  the outside faces and adds studs on open tops.
- `nature.blend` holds the built models laid out in a row.
- `models/` has one OBJ per colour group in world metres, Y up, origin at the centre of the base. `models_far/` has
  the same shapes without studs, for distant drawing.
- `renders/nature.png` is the preview.

The game colours each group from `data/world/features.json` (natural features) and `data/survival/stations.json`
(workstations), so the OBJ files carry no materials. To add a model, add a function to `MODELS_DEF`, run the
script, then point a feature or station at the new OBJ files.
