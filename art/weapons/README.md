# Tools and weapons

What the player holds, and what bows and slings shoot, made in Blender by a script.

    blender -b -P art/weapons/build_weapons.py

- `build_weapons.py` defines every model as a few boxes in millimetres (game axes: x the edge or blade side, y along
  the handle, z across), with small studs on the boxes marked studded. The origin is where the hand grips.
- `models/<model>_<group>.obj`: one mesh per colour group, in metres, Y up, for the game. Groups: `grip` (dark wood
  and leather), `head` (tinted with the item's own colour: copper, bronze, stone, wood), `string`, `shaft`, `fletch`.
- `glb/weapons.glb`: the lineup with colours, for viewers.
- `weapons.blend`: the lineup, to open in Blender. `renders/weapons.png` is the preview.

Models: knife, sword, axe, war_axe, pick, hammer, shovel, spear, club, mace, bow, sling, arrow, stone, and item (a
2 x 2 brick in the item's colour, for anything else in hand). The game picks a model by the tool's kind
(`data/survival/items.json`), arrows by their ammo kind, and falls back to item.
