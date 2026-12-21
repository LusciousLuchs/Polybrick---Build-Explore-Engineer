// src/world/WorldGen.hpp. World generation: a pure function of (seed, settings, generator version, position). See
// docs/ARCHITECTURE.md section 9 and docs/SURVIVAL_SPEC.md sections 1 and 2.
//
// Terrain is a field of cells on the lattice, one stud across (0.30 m) and one plate tall (0.12 m). Generation gives
// each column a height (in plates; sea level is 0), a surface material and the material under it, from:
//   1. continents and oceans (low-frequency noise: from version 4, landmasses tens of kilometres across with seas
//      between; finite worlds from before version 3 have an ocean ring at the edge),
//   2. hills and mountain ranges: from generator version 2, patches of real-world elevation (world/Topo) scattered
//      over the land by climate and a relief field; version 1 worlds keep their noise hills and ridged ranges,
//   3. climate: temperature from broad warm and cold regions (version 3; latitude before) and height, moisture from
//      noise and nearness to the sea,
//   4. a biome from the climate, so neighbouring biomes make sense together. From version 4 the land is cut into
//      regions about 1.5 km across, each with one biome (so no small patches); before, each column had its own.
// Then natural features (trees, bushes, rocks, ore outcrops) are scattered on a jittered grid by biome.
// From version 5 continents have open sea all round them (a strait wherever two come close), and rivers run from their
// middles to the sea, building deltas where they reach it (World/Plates.cs).
namespace PolyBrick;

public static partial class world {
	// 5: continents with open sea between them, rivers and deltas (0.16); 4: continents, biome regions (0.15.1);
	// 3: infinite worlds, climate regions from noise (0.15); 2: real-world hills (0.11); 1: noise only
	public const int kGeneratorVersion = 5;
	public const int kChunkCells = 32;            // columns per chunk side (9.6 m)
	public const double kCellM = G.kStudM;        // a cell: one stud across, one plate (kPlateM) tall

	public enum Biome : byte {
		Ocean, TropicalCoast, Grasslands, TemperateForest, Desert, Jungle, Savannah, Taiga, Tundra, Arctic, Mountains,
		Swamp, Badlands, Volcanic, Count
	}
	public const int kBiomeCount = (int)Biome.Count;
	public static string biomeName(Biome b) => WGL.kBiomeNames[Math.Min((int)b, kBiomeCount - 1)];  // "Temperate Forest"
	public static string biomeId(Biome b) => WGL.kBiomeIds[Math.Min((int)b, kBiomeCount - 1)];      // "temperate_forest" (data files)
	public static bool biomeFromId(string id, ref Biome @out) {
		for (int i = 0; i < kBiomeCount; ++i)
			if (id == WGL.kBiomeIds[i]) {
				@out = (Biome)i;
				return true;
			}
		return false;
	}

	// Terrain materials. Air is 0. The order is saved in world files: only append.
	public enum Mat : byte {
		Air, Grass, ForestGrass, DryGrass, JungleGrass, Moss, Snow, Ice, Sand, Dirt, Stone, Gravel, Clay, RedRock, Basalt,
		Mud, Tilled, TilledWet, Count
	}
	// Earth a hoe has turned: a plot for crops (survival), dry or watered.
	public static bool tilled(Mat m) => m == Mat.Tilled || m == Mat.TilledWet;
	public const int kMatCount = (int)Mat.Count;
	public sealed class MatInfo {
		public readonly string id;        // "pb:grass"
		public readonly string name;      // "Grass"
		public readonly byte r, g, b;
		public readonly string digItem;   // what digging it gives ("" for nothing)
		public readonly string tool;      // the tool that digs it well: "shovel" or "pick"
		public readonly float hardness;   // seconds to dig a cell by hand
		public MatInfo(string id, string name, byte r, byte g, byte b, string digItem, string tool, float hardness) {
			this.id = id; this.name = name; this.r = r; this.g = g; this.b = b; this.digItem = digItem; this.tool = tool; this.hardness = hardness;
		}
	}
	public static MatInfo matInfo(Mat m) => WGL.kMats[Math.Min((int)m, kMatCount - 1)];
	public static bool matFromId(string id, ref Mat @out) {
		for (int i = 0; i < kMatCount; ++i)
			if (id == WGL.kMats[i].id) {
				@out = (Mat)i;
				return true;
			}
		return false;
	}

	public struct WorldSettings {
		public ulong seed = 1;
		public int sizeKm = 4;                  // generator versions 1 and 2: the world is sizeKm x sizeKm, ringed by ocean
		public float resourceAbundance = 1.0f;  // multiplies ore and rock density
		public float vegetation = 1.0f;         // multiplies tree and bush density
		public float mountains = 1.0f;          // height of mountain ranges
		public float hills = 1.0f;              // height of hills, highlands, mesas and karst (generator version 2)
		public float landAmount = 0.5f;         // 0 = mostly ocean and islands, 1 = mostly land
		public int generatorVersion = kGeneratorVersion;
		public WorldSettings() {}
	}

	// A column of terrain. A C# struct's default (default(Column), or a new array's elements) skips these initial
	// values: make columns with new Column().
	public struct Column {
		public int height = 0;              // solid cells occupy y < height (plates); sea level is y = 0
		public Mat surface = Mat.Grass;     // the top cell
		public Mat sub = Mat.Dirt;          // the next subDepth cells
		public byte subDepth = 4;
		public Biome biome = Biome.Grasslands;
		public float temperature = 15;      // degrees C at the surface, yearly average
		public float moisture = 0.5f;       // 0..1
		public Column() {}
		public Mat materialAt(int y) {
			if (y >= height) return Mat.Air;
			if (y == height - 1) return surface;
			if (y >= height - 1 - subDepth) return sub;
			return Mat.Stone;
		}
	}

	// ---- Natural features (trees, bushes, rocks, ores) ----

	// Seasons as bits, for what's only there some of the year (fruit, nuts, leaves to gather).
	public const byte kSpringBit = 1, kSummerBit = 2, kAutumnBit = 4, kWinterBit = 8, kAllSeasons = 15;
	// How a plant's leaves change through the year: evergreens don't; deciduous leaves turn and fall; grass and bushes
	// wither brown in the cold.
	public enum Foliage : byte { Evergreen, Deciduous, Withers }
	// How a feature's leaves look today. Bare: a deciduous plant has none; a withering one is brown.
	public enum LeafStage : byte { Green, Budding, Turning, Autumn, Bare }

	public sealed class FeatureModel {
		public string mesh = "";             // OBJ, relative to the game root
		public byte r = 255, g = 255, b = 255;
		public bool leaves = false;          // changes with the seasons (Foliage)
		public byte seasons = kAllSeasons;   // only shown in these (berries)
	}
	public sealed class FeatureDrop {
		public string item = "";
		public int min = 1, max = 1;
		public byte seasons = kAllSeasons;   // only given in these
	}
	public sealed class FeatureDef {
		public string id = "", name = "";
		public List<FeatureModel> models = new();   // drawn together, each in its own colour
		public float scaleMin = 1, scaleMax = 1;
		public float radius = 0.3f;                 // metres: the solid trunk or body, for walking into it
		public float height = 1.0f;                 // metres
		public float[] density = new float[kBiomeCount];  // per 100 square metres, by biome
		public Foliage foliage = Foliage.Evergreen;
		public bool onWater = false;                // may stand in shallow water
		public bool mineral = false;                // scaled by resource abundance instead of vegetation
		// Harvesting (survival reads the item ids)
		public string tool = "hand";                // "hand", "axe", "pick", "shovel"
		public int tier = 0;                        // the lowest tool tier that can harvest it
		public float seconds = 2;                   // time to harvest with a tier-1 tool of the right kind
		public List<FeatureDrop> drops = new();
		public float regrowDays = 0;                // 0 = never comes back
		public bool crop = false;                   // a growth stage of a farmed crop: never scattered; stands on a plot (survival)
	}

	public sealed class FeatureLibrary {
		public bool load(string path, ref string errors) {
			var doc = new json.Document();
			if (!doc.loadFile(path, ref errors)) return false;
			{
				int slash = Math.Max(path.LastIndexOf('/'), path.LastIndexOf('\\'));
				string dir = slash < 0 ? "topo" : path.Substring(0, slash) + "/topo";
				if (!topo_.load(dir, ref errors)) return false;
			}
			defs_.Clear();
			bool ok = true;
			string errs = errors;
			foreach (json.Value f in doc.root().get("features").items()) {
				var d = new FeatureDef();
				d.id = f.str("id");
				d.name = f.str("name", d.id);
				if (empty(d.id)) {
					errs += path + ": a feature has no id\n";
					ok = false;
					continue;
				}
				void seasons(json.Value v, ref byte @out) {
					if (!v.isArray()) return;
					@out = 0;
					foreach (json.Value n in v.items()) {
						string name = n.asString();
						bool known = false;
						for (int i = 0; i < 4; ++i)
							if (name == WGL.kSeasonNames[i]) {
								@out |= (byte)(1 << i);
								known = true;
							}
						if (!known) {
							errs += path + ": feature " + d.id + " names an unknown season '" + name + "'\n";
							ok = false;
						}
					}
				}
				foreach (json.Value m in f.get("models").items()) {
					var fm = new FeatureModel();
					fm.mesh = m.str("mesh");
					fm.leaves = m.get("leaves").asBool(false);
					seasons(m.get("seasons"), ref fm.seasons);
					long[] c = { 200, 200, 200 };
					m.get("color").ints(c, 3);
					fm.r = (byte)c[0];
					fm.g = (byte)c[1];
					fm.b = (byte)c[2];
					d.models.Add(fm);
				}
				d.scaleMin = (float)f.number("scaleMin", 1);
				d.scaleMax = (float)f.number("scaleMax", d.scaleMin);
				d.radius = (float)f.number("radius", 0.3);
				d.height = (float)f.number("height", 1);
				d.onWater = f.get("onWater").asBool(false);
				{
					string fol = f.str("foliage", "evergreen");
					if (fol == "deciduous") d.foliage = Foliage.Deciduous;
					else if (fol == "withers") d.foliage = Foliage.Withers;
					else if (fol != "evergreen") {
						errs += path + ": feature " + d.id + " has unknown foliage '" + fol + "'\n";
						ok = false;
					}
				}
				json.Value dens = f.get("density");
				for (int b = 0; b < kBiomeCount; ++b) d.density[b] = (float)dens.number(WGL.kBiomeIds[b], 0);
				foreach (string key in dens.keys()) {
					Biome b = default;
					if (!biomeFromId(key, ref b)) {
						errs += path + ": feature " + d.id + " names an unknown biome '" + key + "'\n";
						ok = false;
					}
				}
				json.Value h = f.get("harvest");
				d.tool = h.str("tool", "hand");
				d.tier = (int)h.integer("tier", 0);
				d.seconds = (float)h.number("seconds", 2);
				d.regrowDays = (float)h.number("regrowDays", 0);
				d.mineral = f.get("mineral").asBool(d.tool == "pick");
				d.crop = f.get("crop").asBool(false);
				foreach (json.Value dr in h.get("drops").items()) {
					var fd = new FeatureDrop();
					fd.item = dr.str("item");
					fd.min = (int)dr.integer("min", 1);
					fd.max = (int)dr.integer("max", fd.min);
					seasons(dr.get("seasons"), ref fd.seasons);
					d.drops.Add(fd);
				}
				if (find(d.id) >= 0) {
					errs += path + ": feature " + d.id + " is defined twice\n";
					ok = false;
					continue;
				}
				defs_.Add(d);
			}
			errors = errs;
			return ok;
		}
		public List<FeatureDef> defs() => defs_;
		public FeatureDef def(ushort i) => defs_[i];
		public int find(string id) {
			for (int i = 0; i < defs_.Count; ++i)
				if (defs_[i].id == id) return i;
			return -1;
		}
		// Real-world terrain patches, read by load() from the topo/ folder beside the features file.
		public TopoLibrary topo() => topo_;

		readonly List<FeatureDef> defs_ = new();
		readonly TopoLibrary topo_ = new();
	}

	public struct Feature {
		public ulong id = 0;                // unique in the world (from its grid cell); harvested ids are saved
		public ushort def = 0;
		public double x = 0, y = 0, z = 0;  // metres: where it stands (y = the ground under it)
		public float yaw = 0;               // radians
		public float scale = 1;
		// The climate where it stands (its column's biome and yearly mean, C), so its look needs no ground.
		public Biome biome = Biome.Grasslands;
		public float temperature = 15;
		// Today's look, set by the survival world from the season and the climate where it stands.
		public LeafStage leaves = LeafStage.Green;
		public byte inSeason = kAllSeasons;  // the season bit now (all of them where there are no seasons)
		public Feature() {}
	}

	static class WGL {
		public static readonly string[] kSeasonNames = { "spring", "summer", "autumn", "winter" };
		public static readonly string[] kBiomeNames = { "Ocean", "Tropical Coast", "Grasslands", "Temperate Forest", "Desert",
			"Jungle", "Savannah", "Taiga", "Tundra", "Arctic", "Mountains", "Swamp", "Badlands", "Volcanic" };
		public static readonly string[] kBiomeIds = { "ocean", "tropical_coast", "grasslands", "temperate_forest", "desert",
			"jungle", "savannah", "taiga", "tundra", "arctic", "mountains", "swamp", "badlands", "volcanic" };
		public static readonly MatInfo[] kMats = {
			new("pb:air", "Air", 0, 0, 0, "", "hand", 0),
			new("pb:grass", "Grass", 98, 152, 70, "pb:dirt", "shovel", 1.0f),
			new("pb:forest_grass", "Forest floor", 72, 122, 56, "pb:dirt", "shovel", 1.0f),
			new("pb:dry_grass", "Dry grass", 182, 164, 92, "pb:dirt", "shovel", 1.0f),
			new("pb:jungle_grass", "Jungle floor", 58, 134, 62, "pb:dirt", "shovel", 1.0f),
			new("pb:moss", "Tundra moss", 132, 142, 112, "pb:dirt", "shovel", 1.0f),
			new("pb:snow", "Snow", 236, 241, 246, "pb:snow", "shovel", 0.6f),
			new("pb:ice", "Ice", 186, 214, 236, "pb:ice", "pick", 2.0f),
			new("pb:sand", "Sand", 224, 206, 152, "pb:sand", "shovel", 0.8f),
			new("pb:dirt", "Dirt", 130, 94, 64, "pb:dirt", "shovel", 1.0f),
			new("pb:stone", "Stone", 132, 132, 138, "pb:stone", "pick", 3.0f),
			new("pb:gravel", "Gravel", 152, 146, 140, "pb:gravel", "shovel", 1.2f),
			new("pb:clay", "Clay", 178, 112, 82, "pb:clay", "shovel", 1.2f),
			new("pb:red_rock", "Red rock", 184, 98, 64, "pb:stone", "pick", 2.6f),
			new("pb:basalt", "Basalt", 60, 58, 62, "pb:stone", "pick", 3.5f),
			new("pb:mud", "Mud", 94, 80, 58, "pb:clay", "shovel", 1.2f),
			new("pb:tilled", "Tilled earth", 104, 72, 46, "pb:dirt", "shovel", 0.8f),
			new("pb:tilled_wet", "Watered earth", 70, 48, 32, "pb:dirt", "shovel", 0.8f),
		};
	}
}
