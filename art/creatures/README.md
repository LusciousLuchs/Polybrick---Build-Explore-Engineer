# Creature models

PolyBrick's wild animals, brick-built in Blender by a script, in moving parts.

    blender -b -P art/creatures/build_creatures.py

- `build_creatures.py` builds each animal from lattice cells (one stud across, one plate tall) scaled per animal, so a
  rabbit is made of small bricks and an elephant of full-size ones. Each animal is a set of parts (body, neck, head,
  legs, tail, and extras such as a trunk, ears, claws or a stinger), each with a joint (its pivot) and colour groups.
- `creatures.blend` has every animal with its parts parented on their joints: select a part and rotate it to pose.
- `models/<animal>_<part>_<group>.obj` is one mesh per part and colour group, in the animal's own space (metres, Y up,
  facing +Z, feet at y = 0, centred on its footprint). `models/<animal>.rig.json` lists the parts, their pivots,
  parents, roles (`body`, `neck`, `head`, `leg`, `tail`, `trunk`, `ear`, `claw`, `stinger`, `wing`, `decor`), leg
  phases and colours; the game reads it (`data/life/species.json` points at it) and animates the parts procedurally.
  Parts marked `leaderOnly` (a stag's antlers, a lion's mane, a tom's fanned tail, a peacock's train) are drawn only
  on the leader of a group; `maleOnly` and `femaleOnly` parts (a boar pig's tusks, a cow's udder, a ram's horns) on
  that sex. Every mesh carries its colour `group`; the `wool` group of a sheep or llama (`fleece`) isn't drawn while
  the animal is shorn.
- Livestock (cow, pig, sheep, goat, llama) are the farm animals of 0.22: a sheep is a dark `skin` core under a
  `wool` fleece, a llama the same with a wool-wrapped upright neck and banana ears, a cow a white coat with black
  patches, horns and a tufted tail, a goat tan with a beard and a nanny's small horns or a billy's big ones.
- Birds (pigeon, seagull, chicken, turkey, peacock, swan, goose, duck) stand on two legs (`two_legs`) and have a
  `wing` part each side (`wings`), jointed at the shoulder: folded along the body on the ground, swept out and beaten
  in the air. The fanned tails are flat half-ellipses (`fan`). A `waddle` gait rolls the body from side to side.
- `models_far/<animal>_<group>.obj` is the whole animal per colour group without studs, for far away.
- `models/fx_*.obj` are the hit-effect pieces: a 1x1 round plate, a 1x1 square plate and a flat 2x2 round splat.
- `glb/<animal>.glb` is the posable animal for viewers. `renders/creatures.png` is the lineup.

To add an animal, add a function to `ANIMALS`, run the script, and add a species to `data/life/species.json`.
