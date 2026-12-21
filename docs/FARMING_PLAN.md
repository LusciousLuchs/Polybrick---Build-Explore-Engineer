# Farming, food and villages: design and plan

How PolyBrick answers [SURVIVAL_SPEC.md](SURVIVAL_SPEC.md) sections 8–10 on seasons, crops, food spoilage, preserving,
livestock, butchering, alcohol, potions and villages. Everything here is **planned** (design only) unless a release in
the table at the end says it's built. [ARCHITECTURE.md](ARCHITECTURE.md) section 13 has what's built today.

## Goals

- **The year is the clock.** You grow and gather in the warm months, then preserve and store food for the cold ones.
  Winter is the test of how well you prepared.
- **Food is something you manage, not just eat.** It spoils, and keeping it fresh is a building problem: cellars,
  ice houses and, much later, fridges.
- **Everything ties back to building.** Cellars, pens, barns, drying racks and ice houses are things you build and dig.
  Mills, irrigation, fridges and tractors later give the engineering side work to do.
- **Pressure is a setting.** Spoilage has an Off / Slow / Normal / Fast setting, and the butchering mini-game can be
  turned off. Relaxed players can farm without worrying about rot.
- **Animals keep their personalities.** New animals get behaviours of their own, the way the wildlife does now:
  seagulls steal from your hand, geese chase you, swans guard their nests, llamas spit.
- **Ours, not Minecraft's.** There are no emerald villagers and no brewing stand. Villages are brick-built in regional
  styles, trade is in coin at prices that move with the seasons, and potions are herbal tinctures made with distilled
  spirits.

## What it builds on

These already exist:

- **Food:**
  - Nutrition with four food groups and food fatigue (eating the same food again fills you less).
  - Items, processes and stations as data.
  - Foods: berries, roots, greens, nuts, meat, stews, flatbread.
- **Nature:** harvested plants regrow after `regrowDays`.
- **Animals:**
  - Taming: feed an animal from your hand and it follows you, or stays where told.
  - Built parts block animals (`Habitat::blocked`), so a fence is a fence.
  - Butchering takes one click with a knife and gives the species' `drops`.
- **Sky:** `survival::Sky` has the moon's phases and a 48-day year of constellations (`kYearDays`).
- **Temperature:**
  - Each terrain column stores its yearly mean temperature.
  - Air temperature is that mean plus a day-night swing and the effect of altitude.
  - Felt temperature adds clothing and fires.
- **Terrain:** you can dig into the ground, so a cellar is a hole with a roof.

## 1. The calendar and seasons

- **Calendar.** The year starts on day 1 of spring and runs spring, summer, autumn, winter.
  - New world setting, **Season length**: 6, 12 or 24 days. The default is 12, which makes the 48-day year
    `Sky` already uses.
  - At the 20-minute day this is 4 hours of play per season.
  - The HUD shows "Day 5 of Spring, year 1".
- **The sun follows the year.** Its height swings ±23° over the year: summer days are longer and the sun stands
  higher, winter days are short, and winter nights (when monsters are out) are long.
  - At the world's 40° N, daylight runs from about 9 to 15 hours of the 24.
  - The warmest day comes a quarter of a season after the longest day, and the coldest a quarter of a season after the
    shortest, as on Earth.
- **Climate by biome.** Air temperature becomes the yearly mean, plus a seasonal swing, plus the day-night swing:

  | Biome | Seasons | Swing (±°C) | What winter is like |
  |---|---|---|---|
  | Arctic | Long winter, a short cool summer | 12 | Always frozen; nothing grows |
  | Tundra | Long winter, a short summer | 14 | Frozen; only summer is above freezing |
  | Taiga | Four, with a long winter | 16 | Deep snow; lakes freeze |
  | Temperate forest, grasslands | Four | 11 | Snow and frozen ponds; nothing grows |
  | Mountains | Four, colder with height | 10 | Snow above the tree line all year |
  | Swamp | Four, mild | 8 | Cold and wet; light frost |
  | Desert, badlands | Hot summer, mild winter | 8 | Cool days, freezing nights; plants grow if watered |
  | Savannah | Wet summer, dry winter | 3 | The dry season: grass browns; crops need watering |
  | Jungle, tropical coast | Hardly any | 2 | Grows all year |
  | Volcanic, ocean | Mild | 4–6 | Little change |

- **What changes with the seasons:**
  - Temperature, and so what can grow (section 3).
  - Snow lies when the region has been below 0 °C for half a day, and melts above 2 °C.
  - Still water freezes below −2 °C. You can walk on the ice and cut blocks from it (section 2).
  - Broadleaf trees turn orange in autumn and stand bare in winter. Savannah grass browns in the dry season.
  - Wild plants: berries and nuts only come back in their season. Greens and grain are scarce in winter.
  - Animals: bears sleep through winter, geese and swans fly south, and young are born in spring.
  - Villages: market prices follow the harvest (section 9).
- **Weather** (rain and snowfall) is planned for Phase 4. Seasons work without it. When it comes, rain waters crops and
  snowfall adds to the snow.
- **Implementation:**
  - A `survival::Calendar` of pure functions from world time: day of the year, season, day of the season, the seasonal
    temperature offset per biome, and the sun's height.
  - It's the same arithmetic as `Sky`, so the rules and the sky agree. Only the season length is saved.
  - Snow, autumn colours and ice are tints on terrain tops and nature meshes, computed per chunk when the season
    changes. Nothing is re-meshed each frame.

## 2. Food spoilage

- **Freshness.** Every stack of perishable food has a freshness from 1 (fresh) to 0 (rotten).
  - An item's `"shelf"` is how many game days it lasts at 20 °C. Items without one never spoil.
  - When stacks merge, freshness is averaged by count.
  - Freshness falls at `1 / shelf` a day. Every 10 °C warmer doubles the rate and every 10 °C cooler halves it.
  - Frozen food (below 0 °C) spoils at a twentieth of the 0 °C rate.

  | Stage | Freshness | Eating it |
  |---|---|---|
  | Fresh | over 0.5 | Full value |
  | Stale | 0.2–0.5 | 70% of the value |
  | Spoiled | under 0.2 | 40% of the value, and a 50% chance of food poisoning (cooking it halves the chance) |
  | Rotten | 0 | Turns into **rot**, which goes in the compost |

- **Food poisoning** lasts 3–6 minutes:
  - hunger and thirst drain faster;
  - stamina comes back at half speed;
  - now and then you lose some of what you've eaten.
  - Remedies cure it (section 8).
- **Shelf life** in days at 20 °C (a season is 12 days):

  | Days | Foods |
  |---|---|
  | 1–2 | Milk, raw poultry, raw meat, wild greens |
  | 3–5 | Berries, strawberries, blueberries, mushrooms, cooked meat, stews, peaches, apricots, flatbread |
  | 6–15 | Bread, fresh cheese, butter, cabbage, eggs |
  | 20–60 | Carrots, apples, citrus, coconuts, onions, potatoes |
  | 90–240 | Nuts, aged cheese, salted meat, dried fruit, jerky, dried beans, peanuts, soybeans, grain, flour |
  | Years | Pemmican; wine, ale and spirits (they don't spoil, and wine improves with age) |

- **Where food is kept decides its temperature:**
  - **In your pack:** the air where you stand.
  - **In a container** at the storage temperature (below). Containers are a new kind of station with slots:
    - crate (9 slots; planks and cordage at a workbench);
    - chest (18 slots; planks and copper);
    - sealed storage jar (6 slots; clay, fired and sealed with resin): dry foods last twice as long;
    - barrel: for drinks and brine (with brewing).
  - **Storage temperature:** air temperature blended towards the ground's temperature (the column's yearly mean, a
    couple of degrees behind the seasons) by how buried the container is.
    - Out in the open with nothing over it, the sun warms it by day (up to 8 °C with the sun overhead). Any roof
      shades it.
    - A container fully counts as in a cellar when its middle is at least 1 m below the ground with at least 1 m of
      earth or bricks over it. Being below the ground counts for half, and the cover over it for the rest.
    - A temperate cellar sits near 10 °C all year: food lasts twice as long as at 20 °C, four times as long as outside
      in a 30 °C summer, and it never freezes in winter.
  - **Ice house and icebox (built, 0.14):** an insulated container that keeps its food at 2 °C while it holds ice.
    - You get ice by cutting blocks from frozen water in winter (a pick or an axe), or packing four snow into one.
    - Ice melts above freezing: a lone block lasts a day at 10 °C, and a heap of n blocks lasts n^(1/3) times as long
      each. An icebox (12 slots) slows that six times; an ice house (36 slots) twenty times.
    - Sunk into a cellar, an ice house keeps a winter's ice into the next summer: the old way to keep summer food.
  - **Fridge and freezer** (Phase 5–6 energy): a fridge holds 3 °C and a freezer −18 °C, for as long as they have
    power.
- **Freshness is worked out lazily.**
  - A container stores each stack's freshness and when it last updated, and catches up when opened, or every 10
    seconds while its chunk is loaded.
  - Over long gaps it steps a day at a time through the seasonal temperature curve.
  - Food in unloaded chunks costs nothing.
- **Setting:** Food spoilage Off / Slow (×0.5) / Normal / Fast (×1.5). The default is Normal, or Slow on Relaxed.
- **Saving:** stacks gain an optional `fresh`; a missing value reads as 1, so old saves load fresh.

## 3. Preserving

| Method | Where | Makes | Notes |
|---|---|---|---|
| Salting (built, 0.14) | By hand, with a knife | 2 raw meat + 1 salt → 2 salted meat | Keeps about 60 days. Eating it makes you thirsty. Later: soaked, it goes in stews |
| Salt (built, 0.14; salt flats 0.19.1) | A **salt pan** in the sun (a pot of seawater → 2 salt in 5 minutes); boiling a pot dry at a campfire (1 salt); **salt flats** in deserts and badlands, gathered by hand (1–3 salt, back in 12 days) | Salt | |
| Drying (built, 0.14) | **Drying rack**, outdoors | Raw meat → jerky; berries → dried berries; mushrooms → dried mushrooms | 0.2–2× speed by warmth and dry air; nothing dries at night or under a roof. Jerky keeps 90 days, dried fruit 120 |
| Pemmican (built, 0.14) | Workbench (pounded, with a hammer) | 2 jerky + 2 dried berries + 2 nuts → 3 pemmican | Protein, fat and produce in one; keeps about 240 days. Later: tallow can stand in for nuts |
| Sauerkraut (built, 0.19.1) | Crock | 2 cabbages + salt → 3 sauerkraut (4 minutes, with a knife) | Keeps about 90 days |
| Smoking (later) | Smokehouse | Smoked meat and fish | Works in any weather; keeps about 60 days |
| Dairy | Section 6 | Butter, fresh cheese, aged cheese | Cheese is how milk keeps |
| Drying grain and legumes | Threshing floor, granary | Grain, beans, peanuts, soybeans | Keep for a year or more if dry |

## 4. Crops

- **Fields.**
  - A **hoe** tills grass or soil into plots. One plot is 2 × 2 studs (0.6 m), and one swing tills one plot.
  - You can't till sand, stone, snow, frozen ground (in winter) or anything you've built on.
- **Seeds:**
  - from wild plants: dig them up, or gather the seed heads;
  - from villagers;
  - from your own harvest.
- **Growth.** Each game day a crop grows `1 / days` when all of these hold:
  - the day's mean temperature is in its range;
  - it's watered;
  - the soil is fertile. Fertility below 30 halves both the growth and the yield.
- **Frost.**
  - A night below 0 °C kills tender crops. Hardy crops shrug it off.
  - Below −8 °C everything dies except overwintering grains, which lie dormant until spring.
  - "Nothing grows in winter" falls out of these rules; nothing is scripted.
- **Water.**
  - A plot within 4 m of water stays wet.
  - Otherwise it needs a pot of water, a watering can or rain every 2 days. Dry plots stop growing, and wilt after 3
    dry days.
  - Irrigation ditches dug from water, and pumps later, keep whole fields wet.
- **Fertility.** Each plot has fertility from 0 to 100.
  - A harvest takes 15–30.
  - Legumes give 20 back.
  - Compost adds 25 (built, 0.19.1); later manure and bone meal.
  - Rotating crops, and leaving a field fallow, works the way it does on a real farm.
- **Harvest.**
  - A crop is ripe for 4 days, then overripe, at half the yield.
  - Pick ripe crops by hand. A **sickle** cuts 3 × 3 plots of grain at once (built, 0.19.1), and later a **scythe** cuts 5 × 5.
  - Every harvest gives some seed back.

| Crop | Kind | Sow | Days | Grows at | Frost | Water | Groups | Seed from |
|---|---|---|---|---|---|---|---|---|
| Wheat | Grain | Spring; or autumn as winter wheat | 12 | 5–30 °C | Hardy, overwinters | Medium | Starch | Wild wheat (grasslands) |
| Barley | Grain | Spring | 10 | 4–30 °C | Hardy | Low | Starch | Wild barley (grasslands, mountains) |
| Rye | Grain | Autumn | 14 | 2–28 °C | Very hardy, overwinters | Low | Starch | Wild rye (taiga, mountains) |
| Maize | Grain | Late spring | 14 | 12–35 °C | Tender | High | Starch | Villagers |
| Carrots | Root | Spring, summer | 8 | 5–28 °C | Hardy | Medium | Produce, starch | Wild carrot (grasslands, temperate forest) |
| Potatoes | Tuber | Spring | 10 | 8–28 °C | Tender | Medium | Starch | Wild potato (mountains) |
| Onions | Bulb | Spring | 10 | 5–30 °C | Hardy | Low | Produce | Wild onion (grasslands, mountains) |
| Cabbages | Leaf | Spring, late summer | 9 | 2–25 °C | Hardy | High | Produce | Wild cabbage (coasts) |
| Beans | Legume | Summer | 8 | 12–32 °C | Tender | Medium | Protein, starch | Villagers; wild beans (jungle) |
| Soybeans | Legume | Late spring | 10 | 15–32 °C | Tender | Medium | Protein, fat | Villagers |
| Peanuts | Legume | Late spring | 14 | 18–35 °C | Tender | Low | Protein, fat | Villagers; best in sandy ground |

- **From field to table (built, 0.19.1):**
  - Threshing with a flail on a threshing floor gives grain and straw.
  - A quern grinds grain into flour (later a millstone, then wind and water mills: section 12 energy).
  - A clay bread oven bakes bread, which is better than flatbread.
  - Maize makes cornmeal and cornbread. Potatoes are boiled or baked. Beans are dried and stewed. Peanuts are roasted.
  - Straw becomes hay (built) and compost (built); later bedding, thatch and ice-house lining.
- **Greenhouses** (later, once glass exists) keep plants above 10 °C so they grow in winter.
- **Implementation:**
  - Plots are world state, like harvested features: position, crop, planting day, growth, water, fertility, and when
    each last updated.
  - Growth is worked out a day at a time when a chunk loads, or each in-game hour while it's loaded, so a field you
    left grew while you were away.
  - Each crop has 4 growth stages, modelled in Blender (`art/farming/build_crops.py`) and drawn merged per chunk like
    nature.

## 5. Perennials: bushes, vines and fruit trees (built, 0.20.0)

- **Planting (built).**
  - Bushes are planted from runners or seedlings, vines from cuttings, trees from saplings: picking a wild plant in
    season gives its fruit and, with luck, one. They go on a tilled plot like seeds (`perennial: true` in
    `crops.json`).
  - A tree takes 18 days (one and a half seasons) to grow, strawberries 10, blueberries 14; watered like any crop
    until then, and a young plant dies of thirst. Then it stays: each of its fruit seasons it sets fruit on the first
    wet day that's warm enough (once a season, so lemons bear twice a year and limes in every season), and the fruit
    hangs for kRotDays before it drops. Picking takes the fruit and leaves the plant. A grown plant doesn't die of
    thirst; it just sets no fruit while it's dry. A hoe grubs up a plant that isn't in fruit.
  - Later: saplings bought from farmers; grafting; pruning for yield.
- **Climate matters (built):**
  - Apples need a freezing night between crops, so they won't fruit in the jungle.
  - Citrus dies in frost, so it only grows where it never freezes.
  - Peaches and apricots blossom early, so a freezing night in the twelve days before summer takes that year's crop.
  - In the tropics every season counts as a fruit season.

| Plant | Fruits | Climate | Wild in |
|---|---|---|---|
| Strawberries | Spring | Temperate (5–30 C), hardy | Grasslands, temperate forest |
| Blueberries | Summer | Cool (2–28 C), very hardy | Taiga, temperate forest, tundra |
| Grape vine | Autumn | Warm (8–36 C), dry summers, hardy | Grasslands, warm coasts, savannah. Needed for wine |
| Apple | Autumn | 2–30 C, very hardy; needs a freezing night between crops | Temperate forest, grasslands |
| Peach | Summer | 5–34 C, hardy; a late frost takes the blossom | Grasslands, savannah |
| Apricot | Summer | 4–34 C, dry, hardy; a late frost takes the blossom | Mountains, badlands |
| Orange | Winter | 10–38 C, frost-free | Tropical coast, jungle edge |
| Lemon | Winter and spring | 10–38 C, frost-free | Tropical coast |
| Lime | All year | 14–40 C, frost-free, hot | Jungle, tropical coast |

## 6. Animals: birds and livestock

**Birds (built, 0.21.0).** Two new ways of moving, as locomotion modes of the existing behaviour system:

- **Flying:** take off (`takeOff`), climb to the species' `cruise` height and fly to a point (`flyTo`, `steerAir`),
  glide now and then, come down on a clear spot (`landSpot`) or a perch (`Habitat::findPerch`: the crown of a tree, or
  a rooftop of yours), and roost there at night (`Mode::Perch`). A startled bird flees on the wing to 25–45 m off
  (`fleeFlight`); a flock takes off after its leader and flies in a V behind it; a bird shot in the air falls. Flight
  checks only the ground height and built parts along the way.
- **Swimming:** species with `swim` can stand on water (at `Habitat::waterY`), and prefer it when they wander;
  dabblers tip tail-up to feed. Animals that can't swim don't follow them in.

Other bird traits: `steal` (gulls chase the food in your hand, snatch it and make off, then leave you be for half a
minute), `hiss` (geese and swans warn, then buffet with their wings: a blunt blow with knockback), `guard_nest`
(robbing a nest within 16 m angers them), `crow` (the rooster, once each dawn), `fan` (the leader's tail, shown
fanned, and a call when you come near), `migrate` (none spawn in winter), `honk` (a tame goose warns of enemies),
`dabble`, `perch`. A tameable species with `lays` lays an egg a day when tame (collected from its card). Nests are
features (`nest`, `nest_waterfowl`) with eggs in spring and summer that regrow in five days.

| Bird | Where | Behaviour | Gives | Tame |
|---|---|---|---|---|
| Pigeon | Cliffs, villages, near your builds | Flocks; roosts on rooftops; bursts into the air when you run at it | Poultry, feathers | Yes (a dovecote) |
| Seagull | Tropical coast, shores | Wheels over the shore; bold: swoops on food in your hand and steals it | Feathers | No |
| Wild chicken | Jungle, tropical coast | Scratches and pecks; roosts in trees; roosters crow at dawn | Eggs, poultry, feathers | Yes: chickens |
| Wild turkey | Temperate forest, grasslands | Flocks; males puff up and fan their tails | Poultry, feathers | Yes: turkeys |
| Peacock | Jungle, savannah edges | Males fan their tails at each other and call loudly | Feathers (decoration), poultry | Yes |
| Swan | Lakes, rivers, swamps | Swims in pairs; guards its nest: hisses, then attacks with its wings | Feathers | No (defensive) |
| Goose | Grassland lakes, swamps | Grazes; flies in a V; flies south in winter; hisses and chases intruders | Eggs, poultry, down | Yes: honks when monsters come near |
| Duck | Swamps, lakes, rivers | Swims and dabbles; flies up when startled | Eggs, poultry, feathers | Yes: ducks |

**Livestock.**

- They're found as feral herds in their home biomes, so you can start a farm before you meet a village, and villagers
  sell them too.
- The wild boar stays a separate wild animal.
- The horse (0.10.3) joins them as livestock once riding comes.

| Animal | Feral in | Behaviour | Gives |
|---|---|---|---|
| Cow | Grasslands, temperate forest edges | Herds; bulls guard the herd and charge | Milk, beef, hide, tallow, manure; later oxen for ploughing |
| Pig | Temperate forest, swamp | Roots and wallows; big litters | Pork, lard, hide, manure |
| Sheep | Mountains, grasslands | Tight flocks that follow a leader; skittish | Wool, milk, mutton |
| Goat | Mountains, badlands | Climbs steep slopes; eats anything; butts when cornered | Milk, meat, hide |
| Llama | High mountains | Herds; spits when annoyed (no damage, blurs your view) | Wool, meat; later a pack animal |

## 7. Animal husbandry

**Livestock (built, 0.22.0).** Five farm animals in Blender (`art/creatures/build_creatures.py`: `cow`, `pig`,
`sheep`, `goat`, `llama`), each with parts drawn for one sex only (`maleOnly`/`femaleOnly` in the rig: a bull's
tusks are a boar's, a cow's udder, a ram's and a billy's horns, a nanny's small ones) and, for sheep and llamas, a
`wool` colour group that isn't drawn while the animal is shorn. Wild herds live by biome: cows on the grasslands,
pigs in forest, swamp and jungle, sheep and goats in the hills and mountains, llamas on the high ground. Every one is
male or female, the young grow up, and the tame ones give milk and wool as below. `SpeciesDef::growDays`, `milk` and
`wool` (`{item, count, days}`), `Creature::female/grow/adultScale/milked/shornAt/shorn`, `Ecosystem::milk/shear`,
`SurvivalWorld::canMilk/milk/canShear/shear`. Pens, care, breeding, manure and dairy are 0.22.1 and later.

- **Male and female.** Every animal is male or female, rolled at birth. A herd's leader is male, except an elephant
  herd, which is led by a female (`matriarch`). The aim text says which ("Cow  -  neutral, female").
- **Young grow up.** Young grow to adult size over their species' `growDays` of world time (a night slept through
  counts): size, health and the milk and wool come with adulthood.
- **Pens:**
  - A fence is any built barrier, plus a craftable **gate** that opens with Interact.
  - The new "Keep here" command makes a tame animal roam inside the enclosure around it. It's found by a flood fill
    over walkable ground, up to 2,000 cells. If the fill escapes, it says "This pen has a gap".
- **Care.** Contentment from 0 to 1 sets an animal's yield and its chance to breed. It comes from:
  - **Food:** grass in the pen, eaten down and regrowing in season. Without grass they need hay, grain or scraps in a
    **trough**, so in winter you feed the hay you made in summer.
  - **Water:** within 10 m, or a water trough you fill.
  - **Shelter:** in winter they need a roof somewhere in the pen.
- **Breeding.**
  - Two content adults of opposite sex and the same species in one pen get a daily chance to breed. The Animal
    Husbandry skill raises it.
  - After the gestation below the young are born, and the mother rests for twice that long.
  - Birds lay eggs instead. With a male about, an egg left in the nest box hatches in 3 days.

  | Animal | Gestation (days) | Young |
  |---|---|---|
  | Pig | 3 | 3–6 |
  | Sheep, goat | 4 | 1–2 |
  | Cow, horse, llama | 6 | 1 |
  | Chicken, duck, goose, turkey | Eggs, 3 to hatch | 1 per egg |

- **Products:**
  - **Milk (built):** an adult female cow, goat or sheep gives milk once a day (cow 4, goat 2, sheep 1). Hold a bucket
    (four planks and cordage at a workbench) and use it on her. Milk is a drink and a food that keeps a day.
  - **Eggs:** hens lay daily in summer, every other day in spring and autumn, and rarely in winter. Ducks, geese and
    turkeys lay less often.
  - **Wool (built, as an item):** shear sheep and llamas with iron shears (two ingots at an anvil) every 6 days (sheep 3,
    llama 4); a shorn animal shows its skin till the fleece grows back. Wool is to be spun into yarn and woven into
    cloth for warmer clothes (later).
  - **Meat (built):** beef, pork and mutton, raw and roast, from cows, pigs and sheep; goats and llamas leave meat.
  - **Manure:** builds up in a pen. Shovel it into the compost.
- **Dairy:**
  - A churn makes butter.
  - Milk warmed in a pot over a fire with rennet (from butchering a calf or kid) or lemon juice makes fresh cheese.
  - Pressed and salted in a **cheese press**, it becomes a wheel.
  - A wheel aged 6 days at 5–15 °C (a cellar) becomes aged cheese, which is worth more and keeps about 90 days.
- **Working animals** (later): riding horses, oxen pulling ploughs and carts, llamas carrying packs.

## 8. Butchering

- **Small animals** (rabbits, foxes, birds) are butchered where they lie, as now.
- **Big animals** (deer and up) can be butchered two ways:
  - **Field-dressed on the ground:** quick, but about a quarter less meat and no prime hide.
  - **Hung from the meathook of a butchering frame**, for the full yield. You get them there by carrying a small
    carcass (under 60 kg, slowly), dragging a big one (very slowly), or later by cart or horse.
  - Elephants and giraffes are too big for the frame. You butcher them where they fall.
- **Hung meat** drains for an in-game hour and keeps a quarter longer.
- **The mini-game:**
  - Each species has 4–6 cuts: skin, open, gut, split, quarter.
  - For each cut a dotted line appears on the hanging carcass. Hold Use and draw the knife along it at an even pace.
  - Staying on the line scores well. Wandering off it or rushing nicks the meat.
  - The gutting cut is the risky one: too deep ruptures the gut and taints a share of the meat, which then spoils
    three times as fast.
  - The skinning cut decides the hide: a clean one gives a **prime hide**, worth two.
  - A better knife and the Survival skill widen the line.
- **Yield.**
  - The cuts average to a score from 0 to 1, and meat = the species' most × (0.4 + 0.6 × score).
  - A score of 0.95 or more is **perfect**: everything, plus extra fat and sinew.
  - Setting **Butchering mini-game: Off** gives a fair job (score 0.75) every time.
- **Meat and by-products:**
  - Meat comes in kinds: game (wild), beef, pork, mutton, poultry, and fish later. Variety counts against food fatigue.
  - Fat renders at a fire into tallow or lard, for pemmican, candles and soap.
  - Bones become tools and bone meal (fertiliser), sinew becomes bowstrings, and feathers fletch arrows.

## 9. Alcohol and potions

- **Fermenting (built, 0.20.1):**
  - Fruit or grain and a pot of water go in a **crock** (three jugs, 2.5–5 minutes) or a **barrel** (eight planks and
    two cords at a workbench; eight jugs). The pot comes back.
  - Drinks: grape wine, berry wine and peach wine; cider (apples); ale (barley); kvass (rye bread). Later: mead
    (honey, once there are bees), malting.
  - Later: warm speeds it up, but above 30 °C it sours.
- **Ageing (built, 0.20.1).** Four jugs of wine in a barrel become aged wine in ten minutes: it keeps for years and
  is a little healthful. Later: quality by age, cellars, and what villagers pay.
- **Distilling.** A copper **still** over a fire turns wine into brandy and ale into spirits: strong alcohol for
  tinctures, and the best price at market.
- **Drinking (built, 0.20.1):**
  - It quenches some thirst and warms you a little (up to 4 C at the top of the scale).
  - Each drink adds its strength to a tipsy scale (wine 25, cider and ale 15, kvass 5) that fades over eight minutes:
    tipsy from 20 (your hands are slower, up to 30% at the top), drunk from 60, and past 100 you're sick with it for a
    minute (as food poisoning) and drop back to 60. The HUD shows Tipsy and Drunk. Later: the view sways, aim worsens.
  - It wears off over a few minutes.
- **Selling.** Innkeepers, cooks and nobles buy drink for coins. Brewing is a way to earn money.
- **Potions are tinctures.** Alcohol extracts herbs, as real tinctures do.
  - Spirits make full-strength potions. Wine makes half-strength ones.
  - They're made at an **apothecary table** from new wild herbs (yarrow, willow bark, ginseng, chamomile, garlic,
    wild mint) and mushrooms.

  | Tincture | Made from (with spirits) | Effect |
  |---|---|---|
  | Healing | Yarrow, garlic | Health regenerates three times as fast for 2 minutes |
  | Antidote | Charcoal, wild mint | Cures venom and food poisoning |
  | Warming draught | Ginseng, spirits | Feel 8 °C warmer for 5 minutes |
  | Stamina tonic | Ginseng, berries | Stamina comes back twice as fast for 3 minutes |
  | Night eye | Blueberries, chamomile | See better in the dark for 5 minutes |
  | Calm | Chamomile, willow bark | Animals you approach stay calmer for 3 minutes (taming, milking, herding) |

## 10. Villages and villagers

**Three kinds of settlement:**

| Kind | Size | Defences | How common |
|---|---|---|---|
| Hamlet (unwalled) | 4–8 buildings, 6–15 villagers | None. Monsters can wander in at night | Common |
| Palisade village | 10–20 buildings, 20–40 villagers | Log palisade, a gate, watchtowers, guards | One every 2–3 km |
| Castle town | 30–50 buildings, 50–80 villagers | Stone walls and towers, a gatehouse, a castle keep, many guards | Rare: one every 8 km or so |

**Regional styles:**

| Style | Biomes | Look | Walls and castle |
|---|---|---|---|
| Nordic | Taiga, tundra | Log longhouses with turf roofs, a timber hall, carved gables, drying racks | Log palisade; a timber hillfort with a stone keep |
| Middle Eastern | Desert, badlands | Flat-roofed mud-brick houses round courtyards, domes, wind towers, palm-shaded oasis gardens | Mud-brick walls; a citadel |
| European | Temperate forest, grasslands, mountains | Timber-framed houses with thatch, a stone chapel, a village green, fields and pens round about | Palisade; a stone keep with a curtain wall |
| Roman | Coasts (tropical coast, and the coastal edge of grasslands and temperate forest) | Whitewashed walls, terracotta roofs, columns, a forum market, a bathhouse | Stone walls; a walled town with a governor's villa |

- **Jungle, savannah, swamp and volcanic** get no villages at first (see the open questions).
- **Built from bricks.**
  - Buildings are brick assemblies, made by a Blender build script per style (`art/villages/build_villages.py`) from
    the brick kit. Each one is exported as a `.glb` to view and a blueprint (`.pbb`) for the game.
  - World generation picks flat-ish sites, levels them, stamps the buildings, and lays out paths, fields and pens.
  - Villages are real builds, so you can walk in, see how they're made and learn from them.
- **Villagers:**
  - Brick figures built in Blender from the house figure designs, dressed and equipped for their jobs.
  - They walk on two legs. This biped rig is shared with the skeletons and zombies of the night.
  - Each keeps a schedule: work at the job site by day, eat at home or the inn in the evening, sleep at night.
- **Jobs:**

  | Job | Works at | Sells | Buys | Also |
  |---|---|---|---|---|
  | Shepherd | Pasture | Wool, mutton, milk, lambs, kids, shears | Grain, hay, salt | |
  | Cattleman | Cattle yard | Beef, milk, cheese, hides, calves | Hay, grain, salt | |
  | Pig farmer | Sty | Pork, lard, piglets | Scraps, grain, nuts | |
  | Chicken farmer | Coop | Eggs, poultry, chicks, feathers | Grain | |
  | Farmer | Fields | Grain, vegetables, seeds, saplings, straw | Tools, manure | Tells you what to sow when |
  | Mason | Quarry, stone yard | Stone, dressed stone, clay bricks, mortar | Picks, food | |
  | Smith | Forge | Tools, weapons, armour, nails | Ore, ingots, charcoal | Repairs metal |
  | Carpenter | Workshop | Planks, furniture, barrels, carts | Logs | Repairs wood |
  | Miner | Mine | Ore, coal, salt | Picks, food | |
  | Woodcutter | Woods | Logs, firewood, charcoal | Axes, food | |
  | Cleric | Infirmary | Bandages, remedies, tinctures | Herbs, spirits | Heals, cures poison |
  | Priest | Temple | Candles, the almanac (frost dates, the calendar) | Wine, tallow | Holds the seasonal festival days, when markets are bigger |
  | Cook | Kitchen | Meals, bread, pies | Meat, vegetables, eggs, milk | |
  | Innkeeper | Inn | A bed for the night (safe, and sets your respawn), meals, ale, wine | Drink, food | Rumours: where to find things |
  | Guard | Walls, gate, rounds | — | — | Fights monsters and raiders; turns on you if you harm villagers |
  | Laborer | Fields, building sites | — | — | Can be hired to haul, build and farm |
  | Layabout | Anywhere | — | — | Does nothing useful. Naps in the sun, loafs at the inn, asks you for coin. Takes a job if paid, then quits |
  | Noble | The castle (castle towns) | — | Luxuries: aged wine, aged cheese, fine weapons, at high prices | Offers big contracts |

- **Money:**
  - Trade is in **coins**: one item, stacking to 999. Players can't make them.
  - Every item has a base `value`.
  - Villagers buy at about half its value and sell at full value or a little over. The price depends on your
    reputation, how much they have, and the season: food is dear in late winter and cheap at harvest.
  - Each villager has stock and wants, which refresh every few days.
- **Reputation** with each village rises as you trade, finish contracts and help in fights, and falls if you steal or
  harm anyone. Prices, stock, hiring and the noble's contracts open up as it grows.
- **Contracts** go up on a notice board: "20 logs by day 5 of summer: 30 coins".
- **Villages you're not in aren't simulated.** Like containers and crops, a village catches up on stock, prices and
  growth from the elapsed time when you arrive.

## 11. Skills

The skills planned earlier (Mining, Farming, Animal Husbandry, Crafting, Survival) rise by doing, and show on a Skills
page. Here's what each one changes in these systems:

| Skill | Rises from | Changes |
|---|---|---|
| Farming | Tilling, sowing, harvesting, grafting | Yield (up to +30%), seed back, slower fertility loss, slightly faster growth |
| Animal Husbandry | Taming, feeding, milking, shearing, breeding | Fewer feeds to tame, breeding chance, milk, eggs and wool |
| Survival | Hunting, butchering, drying, foraging | Wider butchering line, faster drying and salting, more from wild plants |
| Crafting | Cooking, cheese, brewing, tinctures | Quality of cheese, drink and tinctures (strength and value) |

## 12. Releases

Each release is playable and tested, with screenshots and release notes. The order is a proposal: say if you want
something sooner.

| Version | Contents |
|---|---|
| 0.11 Sky and calendar (built) | Sun, moon and stars drawn in the sky; moon phases; constellations; 20-minute days; the calendar on the HUD with a Season length setting; long summer days and long winter nights; more spiders and scorpions out at night |
| 0.12 Seasons (built) | Seasonal temperature by biome; snow; autumn colours and bare trees; the savannah's dry season; wild plants by season; bears sleep through winter |
| 0.13 Spoilage and storage (built) | Freshness on food; stale, spoiled and rotten food; rot; food poisoning; crates, chests and storage jars; cellars, and the sun warming food left out; the Food spoilage setting |
| 0.14 Preserving and ice (built) | Frozen ponds and sea you can walk on and cut ice from; snow to gather; ice that melts; iceboxes and ice houses; salt pans, salting, drying racks and jerky, dried berries and mushrooms, pemmican |
| 0.15 Infinite worlds (built) | Worlds that go on as far as you walk, made as you go; climate from broad warm and cold regions; a random start in any biome; drawn from a floating origin so far lands stay sharp; no moon-phase readout |
| 0.15.1 Continents (built) | Continents a few hundred km across with seas between; biomes in regions a kilometre or two across, with no small patches; climates that change over tens of kilometres; worlds 100,000 km across |
| 0.16 Rivers and seaways (built) | Continents with Earth-like shapes, every one reached by open sea from every other; rivers from inland to the sea, tributaries, lakes, deltas with marshes; water with swell, reflections, foam and river currents (0.16.1) |
| 0.17 Boats (built) | Boats built from wood bricks in any shape and launched from a rudder: buoyancy, flooding, waves, wind and currents; oars, sails, a rudder and an anchor; walking and building aboard; workbenches, furnaces and campfires aboard |
| 0.18 Sun shadows (built) | Shadows from the sun and a bright moon on the ground, trees, rocks, animals, boats and builds, in survival and the editor; things out of view still shade what you see; Off, Short and Long |
| 0.18.1 Leaves and grass (built) | Leafy trees and bushes, grass blades and reeds from Blender, shaded dark inside and light at the tips; aiming no longer walks the terrain far ahead |
| 0.18.2 Area digging (built) | Shovels, picks and axes on ice break a patch up to 5 × 5 studs across the face you dig, outlined before you dig; sneak for one stud |
| 0.19 Farming (built) | Skills (all five); the hoe, plots, seeds from wild plants; the eleven crops in four stages; watering, fertility, frost, overwintering grains; crops that go over and rot |
| 0.19.1 From field to table (built) | Compost heaps and compost on plots; sickles that reap a 3 × 3 of grain plots; sheaves, the threshing floor and flail; quern, flour and cornmeal; the bread oven and four breads; crock and sauerkraut; salt flats; straw to hay for the animals (thatch waits for building parts) |
| 0.20 Orchards (built) | Strawberries, blueberries, grapes and six fruit trees as perennial crops: planted from runners, cuttings and saplings off the wild plants; grown in 10–18 days, then fruit in season year after year; apples need a cold night between crops, a late frost takes the peach and apricot blossom, citrus dies in a frost; grubbing up with a hoe |
| 0.20.1 Brewing (built) | Wine, berry and peach wine, cider, ale and kvass fermented in a crock; a barrel that brews by the batch and ages wine; drinks warm you and make you tipsy, then drunk, then sick (distilling and mead wait for the still and for bees) |
| 0.21 Birds (built) | Flying (take-off, cruise, landing, V flocks, roosting in trees and on roofs) and swimming; the eight birds in Blender; nests with eggs in spring and summer; seagulls stealing from your hand; geese and swans hissing, beating with their wings and guarding nests; geese gone in winter; tame birds laying; poultry, eggs, feathers and down |
| 0.22 Livestock (built, part 1) | Cows, pigs, sheep, goats, llamas (Blender); male and female; young that grow up; milk (bucket), wool (shears), beef, pork and mutton; wild herds by biome |
| 0.22.1 Pens | Gates, "Keep here" pens, troughs and hay, water and shelter, contentment, breeding and birth, manure |
| 0.23 Dairy and butchering | Butter; cheese and ageing; the butchering frame and meathook; carrying and dragging carcasses; the cut mini-game; fat, tallow, bone meal, sinew, feathers |
| 0.24 Two-legged bodies | Blender humanoids and a biped walk; skeletons and zombies at night |
| 0.25 Villages | Hamlets in the four styles; villagers with jobs and schedules; coins; trading; the inn |
| 0.26 Towns | Palisade villages and castle towns; guards, nobles, laborers, layabouts; reputation; contracts |
| 0.27 Distilling and potions | The still; herbs; the apothecary table; the six tinctures; clerics |
| Later | Fridges and freezers (with electricity); greenhouses (glass); smokehouse; irrigation ditches and pumps; mills; riding and pack animals; ox ploughs; tractors (Phase 3 mechanics) |

## 13. Performance

- **Lazy catch-up, not ticking.** Food freshness, crop growth, pens, ice melting and village stock all keep a "last
  updated" time and catch up when looked at. A world full of farms costs nothing while you're away.
- **Livestock in pens** are tame animals, which are never put away with their region. A few hundred stay cheap, as the
  wildlife already is. Animals out of sight think once a second.
- **Villagers** are only simulated within about 150 m. Farther out a village is a set of numbers.
- **Seasonal looks** (snow, autumn leaves) are per-chunk tints, redone when the season changes, not every frame.

## 14. Open questions

1. **Villages in the jungle, savannah, swamp and volcanic lands:** none, the nearest style, or new styles?
2. **Season length:** is 12 days per season (4 hours of play at 20-minute days) right, or should seasons be longer?
3. **Potions:** tinctures with grounded effects, as above, or should some be fantastical?
4. **Feral livestock:** should cows, pigs, sheep, goats and llamas also live wild, as proposed, or only come from
   villages?
5. **Crime:** should taking a villager's crops or animals count as theft (guards, reputation)?
6. **Where new worlds start:** every new world starts on the savannah near the warm middle of the map, where the
   seasons are only wet and dry. Should new worlds start in temperate land instead, where the four seasons (and
   winter) are felt from the first year?
