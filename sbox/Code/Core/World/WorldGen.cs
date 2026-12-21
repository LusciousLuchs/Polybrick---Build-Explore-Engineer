// src/world/WorldGen.hpp/.cpp: the generator (World/WorldGen.Types.cs has the types it makes; World/Plates.cs has
// generator version 5's continents and rivers).
namespace PolyBrick;

public static partial class world {
	public sealed partial class WorldGen {
		public WorldGen(WorldSettings settings, FeatureLibrary features) {
			s_ = settings;
			features_ = features;
			s_.sizeKm = clamp(s_.sizeKm, 1, 32);
			s_.hills = clamp(s_.hills, 0.0f, 3.0f);
			uint hb = floatBits(s_.hills);
			uint lb = floatBits(s_.landAmount);
			dropKey_ = noise.mix64(s_.seed ^ noise.mix64((ulong)hb << 16 ^ (ulong)s_.sizeKm ^ (ulong)s_.generatorVersion << 48) ^
			                       noise.mix64((ulong)lb + 77));
			hillDropFn_ = hillDrop;
			mountainDropFn_ = mountainDrop;
		}

		public WorldSettings settings() => s_;

		// Does the land go on (generator version 3), rather than ending in a ring of ocean?
		public bool infinite() => s_.generatorVersion >= 3;

		// Half the world's width, in cells: a finite world's size, or an infinite one's far border (50,000 km out: the
		// world is 100,000 km across).
		public long halfCells() => (long)((infinite() ? WG.kBorderKm * 1000.0 : s_.sizeKm * 500.0) / kCellM);

		// How cold the region is, 0 (the hottest) to 1 (the coldest): latitude in a finite world, broad noise in an
		// infinite one, spread evenly either way.
		public double coldness(double mx, double mz) {
			if (s_.generatorVersion >= 4) {
				double sc = s_.generatorVersion >= 5 ? WG.kClimateScale5 : WG.kClimateScale4;
				double n = noise.fbm(s_.seed, WG.kClimate4, mx / sc, mz / sc, 3);
				return clamp(0.5 * erfc(-n / (WG.kClimateSpread * 1.4142135623730951)), 0.0, 1.0);
			}
			if (infinite()) {
				// Broad regions kilometres across, as much land at each coldness as the old latitudes gave: the noise is
				// mapped through its own distribution so it comes out even from 0 to 1.
				double n = noise.fbm(s_.seed, WG.kClimate, mx / WG.kClimateScale, mz / WG.kClimateScale, 3);
				return clamp(0.5 * erfc(-n / (WG.kClimateSpread * 1.4142135623730951)), 0.0, 1.0);
			}
			return min(1.0, fabs(mz) / (s_.sizeKm * 500.0));
		}

		// The yearly mean temperature there at sea level (degrees C), before height cools it.
		public double baseTemperature(double mx, double mz) {
			double c = coldness(mx, mz);
			if (s_.generatorVersion >= 4) {
				// Version 4: the same curve, with only a broad wobble, so the climate changes over kilometres, not metres.
				return 30.0 - 52.0 * (0.6 * c + 0.4 * pow(c, 8)) + noise.fbm(s_.seed, WG.kTemp4, mx / 3000.0, mz / 3000.0, 2) * 3.0;
			}
			double wobble = noise.fbm(s_.seed, WG.kTemp, mx / 900.0, mz / 900.0, 3) * 7.0;
			if (!infinite()) return 29.0 - 52.0 * pow(c, 1.25) + wobble;
			// Infinite worlds: the same range, but the cold comes on steeply only in the coldest tenth or so, so about a
			// quarter of the land is hot, two fifths mild, and a third taiga, tundra or ice.
			return 30.0 - 52.0 * (0.6 * c + 0.4 * pow(c, 8)) + wobble;
		}

		double continentV4(double mx, double mz) {
			ulong seed = s_.seed;
			// Sites on a jittered grid, each land or sea; the field blends them smoothly (a site counts for less the
			// further away it is, and nothing past 1.3 grid steps), so land sites side by side make one landmass. Seen
			// through a broad warp, so the shapes are free of the grid.
			double wx = mx + noise.fbm(seed, WG.kContinentWarp, mx / 50000.0, mz / 50000.0, 3) * 24000.0 +
			            noise.fbm(seed, WG.kContinentWarp + 2, mx / 9000.0, mz / 9000.0, 3) * 3000.0;
			double wz = mz + noise.fbm(seed, WG.kContinentWarp + 1, mx / 50000.0, mz / 50000.0, 3) * 24000.0 +
			            noise.fbm(seed, WG.kContinentWarp + 3, mx / 9000.0, mz / 9000.0, 3) * 3000.0;
			double land = clamp(WG.kLandShare + (s_.landAmount - 0.5) * 0.6, 0.0, 1.0);
			long ci = (long)floor(wx / WG.kContinentScale);
			long cj = (long)floor(wz / WG.kContinentScale);
			const double kReach = 1.3 * WG.kContinentScale;
			double sum = 0, weight = 0;
			for (long j = cj - 2; j <= cj + 2; ++j)
				for (long i = ci - 2; i <= ci + 2; ++i) {
					ulong h = noise.hash(seed, WG.kContinentSite, i, j);
					double sx = (i + 0.15 + 0.7 * noise.unit(h)) * WG.kContinentScale;
					double sz = (j + 0.15 + 0.7 * noise.unit(noise.mix64(h))) * WG.kContinentScale;
					double d2 = ((sx - wx) * (sx - wx) + (sz - wz) * (sz - wz)) / (kReach * kReach);
					if (d2 >= 1) continue;
					double w = (1 - d2) * (1 - d2) * (1 - d2);
					sum += w * (noise.unit(noise.mix64(h + 1)) < land ? 1.0 : -1.0);
					weight += w;
				}
			double c = weight > 0 ? 0.5 * sum / weight : -0.5;
			// Coasts: peninsulas and inland seas tens of kilometres across, bays and headlands a few, and islands offshore.
			c += noise.fbm(seed, WG.kContinent4, mx / 20000.0, mz / 20000.0, 3) * 0.25;
			c += noise.fbm(seed, WG.kCoast, mx / 3500.0, mz / 3500.0, 3) * 0.15;
			c += noise.fbm(seed, WG.kIslands, mx / 400.0, mz / 400.0, 3) * 0.06;
			return c;
		}

		double moistScale() => s_.generatorVersion >= 5 ? WG.kMoistScale5 : 6000.0;       // metres: how broad wet and dry lands are
		double mountainScale() => s_.generatorVersion >= 5 ? WG.kMountainScale5 : 7000.0;  // metres: how broad mountain ranges are

		double mountainMask(double mx, double mz, double c) {
			if (s_.generatorVersion >= 4)  // broader ranges, rising a little way in from the coast
				return noise.smoothstep(0.10, 0.50, noise.fbm(s_.seed, WG.kMountainMask4, mx / mountainScale(), mz / mountainScale(), 3)) *
				       noise.smoothstep(0.02, 0.10, c);
			return noise.smoothstep(0.10, 0.50, noise.fbm(s_.seed, WG.kMountainMask, mx / 1700.0, mz / 1700.0, 3)) *
			       noise.smoothstep(0.03, 0.18, c);
		}

		double volcano(double mx, double mz) {
			if (s_.generatorVersion >= 4) return noise.fbm(s_.seed, WG.kVolcano4, mx / 4000.0, mz / 4000.0, 2);
			return noise.fbm(s_.seed, WG.kVolcano, mx / 2600.0, mz / 2600.0, 2);
		}

		// Climate pieces, for tests and the HUD. continent, mountainMask and plateEdge (as plateEdge() below) come out too.
		public double elevationM(double mx, double mz) => elevationM(mx, mz, out _, out _, out _);
		public double elevationM(double mx, double mz, out double continentOut, out double maskOut) => elevationM(mx, mz, out continentOut, out maskOut, out _);
		public double elevationM(double mx, double mz, out double continentOut, out double maskOut, out double edgeOut) {
			ulong seed = s_.seed;
			bool v4 = s_.generatorVersion >= 4;
			// Continents: large blobs of land; a finite world's edge sinks into ocean.
			double c;
			edgeOut = 1e9;
			if (s_.generatorVersion >= 5) {
				c = continentV5(mx, mz, out edgeOut);
			} else if (v4) {
				c = continentV4(mx, mz);
			} else {
				c = noise.fbm(seed, WG.kContinent, mx / 1500.0, mz / 1500.0, 5, 0.55);
				c += (s_.landAmount - 0.5) * 0.5 + 0.10;
				c += noise.fbm(seed, WG.kIslands, mx / 380.0, mz / 380.0, 3) * 0.12;  // islands and ragged coasts
			}
			if (!infinite()) {
				double edge = max(fabs(mx), fabs(mz)) / (s_.sizeKm * 500.0);
				c -= noise.smoothstep(0.62, 0.98, edge) * 1.3;
			}
			bool real = s_.generatorVersion >= 2 && features_ != null && !features_.topo().empty();
			double e;
			if (c < 0) {
				e = c * 48.0;  // continental shelf, then deep water
				e = max(e, -40.0);
			} else if (v4) {
				// The land rises gently inland and stops rising; the hills make the rest.
				e = 1.0 + min(c, 0.6) * 10.0 + noise.fbm(seed, WG.kHills, mx / 240.0, mz / 240.0, 4) * 2.5 * min(1.0, c * 12.0);
			} else if (real) {
				e = 1.0 + c * 12.0 + noise.fbm(seed, WG.kHills, mx / 240.0, mz / 240.0, 4) * 2.5 * min(1.0, c * 4.0);
			} else {
				e = 1.0 + c * 16.0 + noise.fbm(seed, WG.kHills, mx / 240.0, mz / 240.0, 4) * 5.0 * min(1.0, c * 4.0);
			}
			// Mountain ranges where a broad mask allows, rising from land only.
			double mask = mountainMask(mx, mz, c);
			if (real) {
				// Real hills over the land, fading out towards the coast; real ranges where the mask allows, with a little
				// of the old ridges to join them up.
				if (c > 0) e += hillsV2(mx, mz, c) * noise.smoothstep(0.0, v4 ? 0.08 : 0.2, c) * (1 - 0.6 * mask);
				if (mask > 0) {
					double ridge = noise.ridged(seed, WG.kRidge, mx / 430.0, mz / 430.0, 5);
					e += mask * (mountainsV2(mx, mz) + ridge * 25.0) * s_.mountains;
				}
			} else {
				double ridge = noise.ridged(seed, WG.kRidge, mx / 430.0, mz / 430.0, 5);
				e += mask * ridge * 115.0 * s_.mountains;
			}
			// Volcanoes: rare cones.
			double v = volcano(mx, mz);
			if (v > 0.55 && c > 0.05) {
				double k = noise.smoothstep(0.55, 0.75, v);
				e += k * k * 60.0;
			}
			continentOut = c;
			maskOut = mask;
			return e;
		}

		// ---- Real-world hills (generator version 2) ----

		TopoDrop cachedDrop(ulong layer, long i, long j, Func<TopoDrop> make) {
			ulong key = ((ulong)(uint)i << 32 | (uint)j) ^ (layer << 62);
			int slot = (int)((layer & 1) << 6 | ((ulong)i & 7) << 3 | ((ulong)j & 7));
			var slots = t_drops ??= WG.newDropSlots();
			ref WG.DropSlot s = ref slots[slot];
			if (s.key == key && s.seed == dropKey_ && s.gen == features_) return s.drop;
			s.key = key;
			s.seed = dropKey_;
			s.gen = features_;
			s.drop = make();
			return s.drop;
		}

		TopoDrop hillDrop(long i, long j) {
			return cachedDrop(0, i, j, () => {
				double mx = i * WG.kHillSpacing, mz = j * WG.kHillSpacing;
				double relief = clamp(noise.fbm(s_.seed, WG.kRelief, mx / 2400.0, mz / 2400.0, 3) * 0.75 + 0.5, 0.0, 1.0);
				TopoFamily f = s_.generatorVersion >= 4 ? WG.familyForBiome(region(mx, mz).biome, relief)
				                                        : WG.familyFor(s_.seed, mx, mz, baseTemperature(mx, mz), relief);
				TopoLibrary lib = features_.topo();
				List<int> pool = lib.family(f).Count == 0 ? lib.family(TopoFamily.Hills) : lib.family(f);
				double height = WG.kFamilyHeight[(int)f] * (0.6 + 0.8 * relief) * s_.hills;
				return WG.makeDrop(lib, pool, noise.hash(s_.seed, WG.kHillDrop, i, j), WG.kHillSpacing, height);
			});
		}

		TopoDrop mountainDrop(long i, long j) {
			return cachedDrop(1, i, j, () => {
				TopoLibrary lib = features_.topo();
				return WG.makeDrop(lib, lib.family(TopoFamily.Mountains), noise.hash(s_.seed, WG.kMountainDrop, i, j), WG.kMountainSpacing,
				                   WG.kFamilyHeight[(int)TopoFamily.Mountains]);
			});
		}

		double hillsV2(double mx, double mz, double _) => topoLayer(features_.topo(), mx, mz, WG.kHillSpacing, hillDropFn_);
		double mountainsV2(double mx, double mz) => topoLayer(features_.topo(), mx, mz, WG.kMountainSpacing, mountainDropFn_);

		// The real-world patch (and its family) most shaping the land at (mx, mz), or null (generator version 2).
		public TopoPatch topoAt(double mx, double mz) {
			if (s_.generatorVersion < 2 || features_ == null || features_.topo().empty()) return null;
			elevationM(mx, mz, out double c, out double mask);
			if (c < 0) return null;
			bool mountain = mask > 0.4;
			double sp = mountain ? WG.kMountainSpacing : WG.kHillSpacing;
			long i = llround(mx / sp), j = llround(mz / sp);
			TopoDrop d = mountain ? mountainDrop(i, j) : hillDrop(i, j);
			return d.patch < 0 ? null : features_.topo().patches()[d.patch];
		}

		// ---- Biome regions (generator version 4) ----

		Biome regionBiome(long i, long j, double sx, double sz) {
			ulong seed = s_.seed;
			ulong h = noise.hash(seed, WG.kRegion, i, j);
			double c = continentAt(sx, sz);
			if (volcano(sx, sz) > 0.58 && c > 0.05) return Biome.Volcanic;
			if (mountainMask(sx, sz, c) > 0.45) return Biome.Mountains;
			// The climate where the region's site is, nudged a little either way so neighbours don't all agree.
			double t = baseTemperature(sx, sz) + (noise.unit(h) * 2 - 1) * 2.0;
			double m = noise.fbm(seed, WG.kMoist4, sx / moistScale(), sz / moistScale(), 3) * 0.9 + 0.5;
			m += (noise.unit(noise.mix64(h)) * 2 - 1) * 0.08 + 0.12 * (1.0 - noise.smoothstep(0.0, 0.15, c));
			if (t < -8) return Biome.Arctic;
			if (t < 0) return Biome.Tundra;
			if (t < 7) return Biome.Taiga;
			if (t > 21) {
				if (c < 0.06) return Biome.TropicalCoast;
				if (m > 0.62) return Biome.Jungle;
				if (m > 0.42) return Biome.Savannah;
				double bs = s_.generatorVersion >= 5 ? WG.kBadlandsScale5 : 5000.0;
				return noise.fbm(seed, WG.kBadlands4, sx / bs, sz / bs, 2) > 0.1 ? Biome.Badlands : Biome.Desert;
			}
			if (m > 0.72 && c < 0.15) return Biome.Swamp;
			if (m > 0.46) return Biome.TemperateForest;
			return Biome.Grasslands;
		}

		// The biome region at (mx, mz) (generator version 4): its biome, and how far it is (metres, about) to the nearest
		// region of another biome when that is within 150 m (further, 1e9). Older versions: the column's biome, no edge.
		public struct Region {
			public Biome biome = Biome.Grasslands;
			public double edge = 1e9;
			public long i = 0, j = 0;  // which region (its site on the grid)
			public Region() {}
		}
		public Region region(double mx, double mz) {
			var r = new Region();
			if (s_.generatorVersion < 4) {
				r.biome = column((long)floor(mx / kCellM), (long)floor(mz / kCellM)).biome;
				return r;
			}
			ulong seed = s_.seed;
			// The regions are the cells around sites on a jittered grid (the nearest site wins), seen through a gentle warp
			// so their borders wander instead of running straight. The warp is kept gentle enough never to fold, which
			// would leave scraps of a region inside another.
			double wx = mx + noise.fbm(seed, WG.kWarp, mx / 2200.0, mz / 2200.0, 2) * 450.0 +
			            noise.fbm(seed, WG.kWarp + 2, mx / 400.0, mz / 400.0, 2) * 40.0;
			double wz = mz + noise.fbm(seed, WG.kWarp + 1, mx / 2200.0, mz / 2200.0, 2) * 450.0 +
			            noise.fbm(seed, WG.kWarp + 3, mx / 400.0, mz / 400.0, 2) * 40.0;
			long ci = (long)floor(wx / WG.kRegionSpacing);
			long cj = (long)floor(wz / WG.kRegionSpacing);
			// The sites themselves are cheap (a hash each); a site's biome is not, so it is only worked out (or found in
			// the cache) for the nearest site and for neighbours whose border is close enough to matter.
			WG.Site[] st = t_sites25 ??= new WG.Site[25];
			int n = 0, best = 0;
			for (long j = cj - 2; j <= cj + 2; ++j)
				for (long i = ci - 2; i <= ci + 2; ++i) {
					ulong h = noise.hash(seed, WG.kRegionSite, i, j);
					double x = (i + 0.15 + 0.7 * noise.unit(h)) * WG.kRegionSpacing;
					double z = (j + 0.15 + 0.7 * noise.unit(noise.mix64(h))) * WG.kRegionSpacing;
					st[n] = new WG.Site { x = x, z = z, d2 = (x - wx) * (x - wx) + (z - wz) * (z - wz), i = i, j = j };
					if (st[n].d2 < st[best].d2) best = n;
					++n;
				}
			WG.Site b = st[best];
			r.i = b.i;
			r.j = b.j;
			r.biome = regionBiomeCached(b);
			// How far to the nearest region of another biome: the distance to the line halfway between the two sites.
			// Only borders within kEdgeFade matter; past that, the edge is just "far".
			for (int k = 0; k < 25; ++k) {
				if (k == best) continue;
				WG.Site o = st[k];
				double sep = hypot(o.x - b.x, o.z - b.z);
				if (sep <= 0) continue;
				double d = (o.d2 - b.d2) / (2.0 * sep);
				if (d < WG.kEdgeFade && d < r.edge && regionBiomeCached(o) != r.biome) r.edge = d;
			}
			return r;
		}
		Biome regionBiomeCached(WG.Site st) {
			ulong key = (ulong)(uint)st.i << 32 | (uint)st.j;
			var slots = t_regions ??= WG.newRegionSlots();
			ref WG.RegionSlot slot = ref slots[(int)(((ulong)st.i & 31) << 5 | ((ulong)st.j & 31))];
			if (slot.key != key || slot.gen != dropKey_) {
				slot.key = key;
				slot.gen = dropKey_;
				slot.biome = regionBiome(st.i, st.j, st.x, st.z);
			}
			return slot.biome;
		}

		Column columnV4(long x, long z) {
			ulong seed = s_.seed;
			double mx = (x + 0.5) * kCellM, mz = (z + 0.5) * kCellM;
			bool v5 = s_.generatorVersion >= 5;
			double e = elevationM(mx, mz, out double c, out double mask, out double edge);
			Region reg = region(mx, mz);
			// Version 5: rivers cut to sea level in their valleys, and deltas lay low, flat land out into the sea.
			var riv = new River();
			double cut = v5 && e > -15.0 ? carveRivers(mx, mz, edge, mask, ref riv) : 1e9;  // (no river or delta out at sea)
			double deltaFlat(double h) =>
				riv.delta > 0 ? h + (riv.deltaLevel - h) * riv.delta * (1.0 - noise.smoothstep(3.5, 6.0, h)) : h;

			double t = baseTemperature(mx, mz) - max(0.0, e) * 0.16;  // colder higher up
			double m = noise.fbm(seed, WG.kMoist4, mx / moistScale(), mz / moistScale(), 3) * 0.9 + 0.5;
			m = clamp(m + 0.12 * (1.0 - noise.smoothstep(0.0, 0.15, c)), 0.0, 1.0);

			var col = new Column();
			col.temperature = (float)t;
			col.moisture = (float)m;
			// The whole region has one biome; only the sea is decided column by column (a river is the land's).
			Biome b = (v5 ? deltaFlat(e) : e) < -1.2 ? Biome.Ocean : reg.biome;
			col.biome = b;

			// A region's own shaping fades in from its border, so neighbours meet without a step.
			double inside = noise.smoothstep(0.0, WG.kEdgeFade, reg.edge);
			e += noise.gradient(seed, WG.kDetail, mx / 18.0, mz / 18.0) * 0.35;
			if (b == Biome.Swamp) e += (0.3 + (e - 0.3) * 0.25 - e) * inside;                                  // low and flat
			if (b == Biome.Desert) e += noise.ridged(seed, WG.kDetail + 1, mx / 60.0, mz / 60.0, 2) * 3.0 * inside;  // dunes
			if (v5) {
				e = deltaFlat(e);
				// The river cuts in: a smooth minimum, so the valley's walls meet the land without a crease.
				double k = 2.0, hk = max(k - fabs(e - cut), 0.0) / k;
				e = min(e, cut) - hk * hk * k * 0.25;
			}
			col.height = (int)floor(e / WG.kPlate);
			bool riverBed = v5 && riv.bank < 0 && e < 0.1 && b != Biome.Ocean;
			bool marsh = v5 && !riverBed && b != Biome.Ocean && riv.delta > 0.5 && e < 0.8 && t > 0;

			switch (b) {
				case Biome.Ocean: col.surface = e < -12 ? Mat.Gravel : Mat.Sand; col.sub = Mat.Sand; break;
				case Biome.TropicalCoast:
					col.surface = e < 2.5 ? Mat.Sand : Mat.Grass;
					col.sub = e < 2.5 ? Mat.Sand : Mat.Dirt;
					break;
				case Biome.Grasslands: col.surface = Mat.Grass; break;
				case Biome.TemperateForest: col.surface = Mat.ForestGrass; break;
				case Biome.Desert: col.surface = Mat.Sand; col.sub = Mat.Sand; col.subDepth = 12; break;
				case Biome.Jungle: col.surface = Mat.JungleGrass; break;
				case Biome.Savannah: col.surface = Mat.DryGrass; break;
				case Biome.Taiga: col.surface = Mat.ForestGrass; break;
				case Biome.Tundra: col.surface = Mat.Moss; col.sub = Mat.Gravel; break;
				case Biome.Arctic: col.surface = Mat.Snow; col.sub = Mat.Snow; col.subDepth = 6; break;
				case Biome.Mountains:
					if (e < 12 && mask < 0.35) {  // meadows in the valleys and foothills
						col.surface = t < 0 ? Mat.Moss : Mat.Grass;
					} else {
						col.surface = (t < -2 || e > 75) ? Mat.Snow : Mat.Stone;
						col.sub = Mat.Stone;
						col.subDepth = 2;
					}
					break;
				case Biome.Swamp: col.surface = Mat.Mud; col.sub = Mat.Mud; break;
				case Biome.Badlands: col.surface = Mat.RedRock; col.sub = Mat.RedRock; col.subDepth = 20; break;
				case Biome.Volcanic: col.surface = Mat.Basalt; col.sub = Mat.Basalt; col.subDepth = 20; break;
				default: break;
			}
			// Beaches along the sea, and sand or gravel under shallow water.
			bool shore = b != Biome.Ocean && b != Biome.Swamp && b != Biome.Volcanic && b != Biome.TropicalCoast &&
			             b != Biome.Arctic && !marsh;
			if (shore && (e < 0 || (e < 1.0 && c < 0.1))) {
				col.surface = col.sub = t < 2 ? Mat.Gravel : Mat.Sand;
				col.subDepth = 4;
			}
			// Clay banks by fresh, mild water's edge.
			if (b != Biome.Ocean && e > -0.5 && e < 2.2 && m > 0.5 && t > 2 && c > 0.1 &&
			    noise.fbm(seed, WG.kClay, mx / 40.0, mz / 40.0, 2) > 0.15) {
				col.surface = Mat.Clay;
				col.sub = Mat.Clay;
			}
			// Steep mountainsides show rock.
			if (b != Biome.Mountains && mask > 0.3 && e > 20 && col.surface != Mat.Snow) col.surface = Mat.Stone;
			if (riverBed) {
				// Gravel in cold rivers, mud in swampy and jungle ones and through deltas, sand in the rest.
				col.surface = col.sub = t < 2 ? Mat.Gravel : (b == Biome.Swamp || b == Biome.Jungle || riv.delta > 0.4) ? Mat.Mud : Mat.Sand;
				col.subDepth = 3;
			} else if (marsh) {
				// A delta's marsh: mud with patches of the land's own ground.
				if (noise.fbm(seed, WG.kClay + 1, mx / 70.0, mz / 70.0, 2) > -0.1) {
					col.surface = Mat.Mud;
					col.sub = Mat.Mud;
				}
			} else if (v5 && riv.bank < 2.5 && e < 0.9 && b != Biome.Ocean && b != Biome.Swamp && b != Biome.Volcanic) {
				col.surface = col.sub = t < 2 ? Mat.Gravel : Mat.Sand;  // a little beach on the bank
				col.subDepth = 3;
			}
			return col;
		}

		// The column at cell (x, z). Pure: the same answer for the same settings, always.
		public Column column(long x, long z) {
			if (s_.generatorVersion >= 4) return columnV4(x, z);
			ulong seed = s_.seed;
			double mx = (x + 0.5) * kCellM, mz = (z + 0.5) * kCellM;
			double e = elevationM(mx, mz, out double c, out double mask);

			// Climate. A finite world's latitude runs along Z: warm in the middle of the map, cold towards both ends. An
			// infinite world has broad warm and cold regions instead.
			double t = baseTemperature(mx, mz);
			t -= max(0.0, e) * 0.16;  // colder higher up (exaggerated so a mountain gets a snow cap)
			double m = noise.fbm(seed, WG.kMoist, mx / 800.0, mz / 800.0, 4) * 0.5 + 0.5;
			m += 0.18 * (1.0 - noise.smoothstep(0.0, 0.25, c));  // wetter near the sea
			m = clamp(m, 0.0, 1.0);
			double vol = noise.fbm(seed, WG.kVolcano, mx / 2600.0, mz / 2600.0, 2);

			var col = new Column();
			col.temperature = (float)t;
			col.moisture = (float)m;
			Biome b;
			if (e < -1.2) b = Biome.Ocean;
			else if (vol > 0.6 && c > 0.05) b = Biome.Volcanic;
			else if (e < 1.6 && c < 0.07) b = t > 19 ? Biome.TropicalCoast : (t < -8 ? Biome.Arctic : Biome.Grasslands);
			else if (mask > 0.45 && e > 32) b = Biome.Mountains;
			else if (t < -8) b = Biome.Arctic;
			else if (t < 0) b = Biome.Tundra;
			else if (t < 7) b = Biome.Taiga;
			else if (t > 21) {
				if (m > 0.62) b = Biome.Jungle;
				else if (m > 0.42) b = Biome.Savannah;
				else if (noise.fbm(seed, WG.kBadlands, mx / 700.0, mz / 700.0, 3) > 0.12) b = Biome.Badlands;
				else b = Biome.Desert;
			} else if (m > 0.68 && e < 7) b = Biome.Swamp;
			else if (m > 0.46) b = Biome.TemperateForest;
			else b = Biome.Grasslands;
			col.biome = b;

			// Small detail so flat land isn't perfectly flat.
			e += noise.gradient(seed, WG.kDetail, mx / 18.0, mz / 18.0) * 0.35;
			if (b == Biome.Swamp) e = 0.3 + (e - 0.3) * 0.25;  // swamps are low and flat
			if (b == Biome.Desert) e += noise.ridged(seed, WG.kDetail + 1, mx / 60.0, mz / 60.0, 2) * 3.0;  // dunes
			col.height = (int)floor(e / WG.kPlate);

			switch (b) {
				case Biome.Ocean: col.surface = e < -12 ? Mat.Gravel : Mat.Sand; col.sub = Mat.Sand; break;
				case Biome.TropicalCoast: col.surface = Mat.Sand; col.sub = Mat.Sand; break;
				case Biome.Grasslands: col.surface = e < 1.2 ? Mat.Sand : Mat.Grass; col.sub = e < 1.2 ? Mat.Sand : Mat.Dirt; break;
				case Biome.TemperateForest: col.surface = Mat.ForestGrass; break;
				case Biome.Desert: col.surface = Mat.Sand; col.sub = Mat.Sand; col.subDepth = 12; break;
				case Biome.Jungle: col.surface = Mat.JungleGrass; break;
				case Biome.Savannah: col.surface = Mat.DryGrass; break;
				case Biome.Taiga: col.surface = Mat.ForestGrass; break;
				case Biome.Tundra: col.surface = Mat.Moss; col.sub = Mat.Gravel; break;
				case Biome.Arctic: col.surface = Mat.Snow; col.sub = Mat.Snow; col.subDepth = 6; break;
				case Biome.Mountains:
					col.surface = (t < -2 || e > 75) ? Mat.Snow : Mat.Stone;
					col.sub = Mat.Stone;
					col.subDepth = 2;
					break;
				case Biome.Swamp: col.surface = Mat.Mud; col.sub = Mat.Mud; break;
				case Biome.Badlands: col.surface = Mat.RedRock; col.sub = Mat.RedRock; col.subDepth = 20; break;
				case Biome.Volcanic: col.surface = Mat.Basalt; col.sub = Mat.Basalt; col.subDepth = 20; break;
				default: break;
			}
			// Clay banks by fresh, mild water's edge.
			if (b != Biome.Ocean && e > -0.5 && e < 2.2 && m > 0.5 && t > 2 &&
			    noise.fbm(seed, WG.kClay, mx / 40.0, mz / 40.0, 2) > 0.15) {
				col.surface = Mat.Clay;
				col.sub = Mat.Clay;
			}
			// Steep mountainsides show rock.
			if (b != Biome.Mountains && mask > 0.3 && e > 20 && col.surface != Mat.Snow) col.surface = Mat.Stone;
			return col;
		}

		// Natural features standing in chunk (cx, cz), in a fixed order.
		public void features(long cx, long cz, List<Feature> @out) {
			if (features_ == null || features_.defs().Count == 0) return;
			const long GS = 6;  // grid cell: 6 x 6 columns (1.8 m) (the C++ calls it G)
			long x0 = cx * kChunkCells, z0 = cz * kChunkCells;
			long lim = halfCells();
			double area = (double)(GS * GS) * kCellM * kCellM;  // square metres per grid cell
			List<FeatureDef> defs = features_.defs();
			for (long gz = floorDiv(z0, GS); gz * GS < z0 + kChunkCells; ++gz)
				for (long gx = floorDiv(x0, GS); gx * GS < x0 + kChunkCells; ++gx) {
					ulong h = noise.hash(s_.seed, WG.kFeatureJitter, gx, gz);
					long fx = gx * GS + (long)(h % GS), fz = gz * GS + (long)((h >> 8) % GS);
					if (fx < x0 || fx >= x0 + kChunkCells || fz < z0 || fz >= z0 + kChunkCells) continue;
					if (llabs(fx) > lim || llabs(fz) > lim) continue;
					Column col = column(fx, fz);
					// Pick at most one feature: each has a chance (its density for this biome) of taking the grid cell.
					double roll = noise.unit(noise.hash(s_.seed, WG.kFeature, gx, gz));
					int chosen = -1;
					for (int i = 0; i < defs.Count; ++i) {
						FeatureDef fd = defs[i];
						if (col.height <= 0 && !fd.onWater) continue;
						if (col.height < -3) continue;  // nothing on the sea floor
						double dens = fd.density[(int)col.biome];
						dens *= fd.mineral ? s_.resourceAbundance : s_.vegetation;
						double p = dens * area / 100.0;
						if (roll < p) {
							chosen = i;
							break;
						}
						roll -= p;
					}
					if (chosen < 0) continue;
					// Not on a cliff: the ground around must be within a brick's height.
					Column n1 = column(fx + 1, fz), n2 = column(fx, fz + 1);
					if (abs(n1.height - col.height) > 3 || abs(n2.height - col.height) > 3) continue;
					FeatureDef d = defs[chosen];
					var f = new Feature();
					f.id = ((ulong)(uint)gx << 32) | (uint)gz;
					f.def = (ushort)chosen;
					f.x = (fx + 0.5) * kCellM;
					f.z = (fz + 0.5) * kCellM;
					f.y = (double)Math.Max(col.height, 0) * kPlateM;
					f.biome = col.biome;
					f.temperature = col.temperature;
					ulong h2 = noise.mix64(h);
					f.yaw = (float)(noise.unit(h2) * 6.283185307179586);
					f.scale = d.scaleMin + (float)noise.unit(noise.mix64(h2)) * (d.scaleMax - d.scaleMin);
					@out.Add(f);
				}
		}

		bool goodSpawn(long x, long z, bool mildOnly) {
			// Version 5: the sea, the shore and steep ground are ruled out first, cheaply (a column's rivers take a while
			// to work out the first time).
			if (s_.generatorVersion >= 5) {
				double mx = (x + 0.5) * kCellM, mz = (z + 0.5) * kCellM;
				if (continentAt(mx, mz) < 0.01) return false;
				double e = elevationM(mx, mz);
				if (e < 1.5) return false;
				for (int d = -1; d <= 1; d += 2)
					if (fabs(elevationM(mx + d * 3 * kCellM, mz) - e) > 0.5 || fabs(elevationM(mx, mz + d * 3 * kCellM) - e) > 0.5)
						return false;
			}
			Column c = column(x, z);
			if (c.biome == Biome.Ocean || c.height < 12) return false;  // dry land, above the beach
			if (mildOnly && c.biome != Biome.Grasslands && c.biome != Biome.TemperateForest && c.biome != Biome.Savannah)
				return false;
			for (int d = -3; d <= 3; d += 3)
				for (int e = -3; e <= 3; e += 3)
					if (abs(column(x + d, z + e).height - c.height) > 2) return false;
			return true;
		}

		// A good place to start: dry, gentle land. In an infinite world, in any biome, anywhere within a dozen km of the
		// middle; in a finite one, in a mild biome near the middle. Cell coordinates.
		public void findSpawn(ref long x, ref long z) {
			if (infinite()) {
				// Anywhere on dry, gentle land, in whatever biome the seed lands on: points scattered over a wide square until
				// one is good (so every biome gets its share, not just coasts).
				for (long i = 0; i < 4000; ++i) {
					// From version 4 the square widens as the tries go, so a start out at sea still finds a continent
					// (version 5's oceans can be hundreds of kilometres across).
					double grow = s_.generatorVersion >= 5 ? 40.0 : s_.generatorVersion >= 4 ? 400.0 : 0.0;
					double range = (grow > 0 ? 12000.0 * (1.0 + i / grow) : 12000.0) / kCellM;
					ulong h = noise.hash(s_.seed, WG.kSpawn, i, 0);
					long cx = (long)((noise.unit(h) * 2 - 1) * range);
					long cz = (long)((noise.unit(noise.mix64(h)) * 2 - 1) * range);
					if (!goodSpawn(cx, cz, false)) continue;
					x = cx;
					z = cz;
					return;
				}
			}
			// Walk a spiral out from the middle until we find mild, dry, gentle ground.
			double step = 30.0 / kCellM;
			for (int ring = 0; ring < 120; ++ring) {
				int n = Math.Max(1, ring * 8);
				for (int i = 0; i < n; ++i) {
					double a = 6.283185307179586 * i / n;
					long cx = (long)(cos(a) * ring * step), cz = (long)(sin(a) * ring * step);
					if (!goodSpawn(cx, cz, !infinite())) continue;
					x = cx;
					z = cz;
					return;
				}
			}
			x = z = 0;
		}

		WorldSettings s_;
		readonly FeatureLibrary features_;
		readonly ulong dropKey_ = 0;  // what the drop cache must match: the seed and settings that shape the drops
		readonly Func<long, long, TopoDrop> hillDropFn_, mountainDropFn_;
		[ThreadStatic] static WG.DropSlot[] t_drops;
		[ThreadStatic] static WG.RegionSlot[] t_regions;
		[ThreadStatic] static WG.Site[] t_sites25;  // region()'s 25 sites (a std::array on the stack in the C++)
	}

	static class WG {
		// Salts keep each noise field independent of the others.
		public const ulong kContinent = 101, kHills = 202, kMountainMask = 303, kRidge = 404, kTemp = 505, kMoist = 606, kBadlands = 707,
			kVolcano = 808, kClay = 909, kDetail = 1010, kFeature = 1111, kFeatureJitter = 1212, kIslands = 1313,
			kRelief = 1414, kHillDrop = 1515, kMountainDrop = 1616, kClimate = 1717, kSpawn = 1818,
			// Generator version 4
			kContinent4 = 1919, kCoast = 2020, kWarp = 2121 /* to 2124 */, kRegion = 2525, kRegionSite = 2626, kClimate4 = 2727,
			kMoist4 = 2828, kMountainMask4 = 2929, kVolcano4 = 3030, kBadlands4 = 3131, kTemp4 = 3232,
			kContinentSite = 3333, kContinentWarp = 3434 /* to 3437 */;

		// Generator version 3 (infinite worlds): warm and cold regions come from noise this broad (metres), not from
		// latitude. Infinite worlds (versions 3 and on) go on to a border this far out (km): the world is 100,000 km across.
		public const double kClimateScale = 7000;
		public const double kClimateSpread = 0.200;  // the standard deviation of a 3-octave fbm, measured
		public const double kBorderKm = 50000;

		// Generator version 4: continent sites this far apart (metres: a lone land site makes a landmass about this wide,
		// sites side by side ones hundreds of kilometres across), biome regions this far apart (each about this wide, all
		// one biome), and the warm and cold regions this broad.
		public const double kContinentScale = 60000, kRegionSpacing = 1500, kClimateScale4 = 25000;
		// Version 5's continents are hundreds of kilometres across, so its climate, wet and dry lands and mountain ranges
		// are broader too (metres): a continent spans a few climates, not dozens.
		public const double kClimateScale5 = 160000, kMoistScale5 = 22000, kMountainScale5 = 16000, kBadlandsScale5 = 12000;
		public const double kLandShare = 0.45;  // of continent sites: a little less land than sea, so landmasses stay apart
		public const double kEdgeFade = 150;    // metres inside a region over which its own shaping (dunes, flat swamp) comes in

		// Real-world hills (generator version 2): drops of each layer this far apart (metres), and how high each family
		// stands at its tallest (metres, before the world's Hills or Mountains setting).
		public const double kHillSpacing = 520, kMountainSpacing = 900;
		public static readonly double[] kFamilyHeight = { 18, 35, 52, 110, 36, 42 };

		public const double kPlate = G.kPlateM;

		// The climate a drop's centre will have, roughly (as column() works it out, before height): which family suits it.
		public static TopoFamily familyFor(ulong seed, double mx, double mz, double t, double relief) {
			double m = noise.fbm(seed, kMoist, mx / 800.0, mz / 800.0, 4) * 0.5 + 0.5;
			if (t > 21 && m < 0.42) return relief > 0.3 ? TopoFamily.Canyon : TopoFamily.Rolling;  // desert, badlands
			if (t > 21 && m > 0.62) return relief > 0.5 ? TopoFamily.Karst : TopoFamily.Hills;     // jungle
			if (relief < 0.33) return TopoFamily.Rolling;
			if (relief < 0.68) return TopoFamily.Hills;
			return TopoFamily.Highlands;
		}

		// A small cache per thread: neighbouring columns ask about the same few drops (terrain is meshed on worker
		// threads). A drop's slot comes from where it is on its grid (8 x 8 per layer), so the drops one column blends
		// never push each other out.
		public struct DropSlot {
			public ulong key, seed;
			public object gen;
			public TopoDrop drop;
		}
		public static DropSlot[] newDropSlots() {
			var s = new DropSlot[128];
			for (int i = 0; i < s.Length; ++i) { s[i].key = ~0ul; s[i].drop = new TopoDrop(); }
			return s;
		}

		// Version 4: the family suits the region's biome.
		public static TopoFamily familyForBiome(Biome b, double relief) {
			switch (b) {
				case Biome.Desert:
				case Biome.Badlands: return relief > 0.3 ? TopoFamily.Canyon : TopoFamily.Rolling;
				case Biome.Jungle: return relief > 0.5 ? TopoFamily.Karst : TopoFamily.Hills;
				case Biome.Swamp:
				case Biome.TropicalCoast: return TopoFamily.Rolling;
				default: break;
			}
			if (relief < 0.33) return TopoFamily.Rolling;
			if (relief < 0.68) return TopoFamily.Hills;
			return TopoFamily.Highlands;
		}

		// Version 4's biome regions, a thousand per thread: a column looks at the 25 around it, and its neighbours at the
		// same ones. A region's slot comes from where it is on the grid (32 x 32), so those 25 never push each other out.
		public struct Site {
			public double x, z, d2;
			public long i, j;
		}
		public struct RegionSlot {
			public ulong key, gen;
			public Biome biome;
		}
		public static RegionSlot[] newRegionSlots() {
			var s = new RegionSlot[1024];
			for (int i = 0; i < s.Length; ++i) { s[i].key = ~0ul; s[i].biome = Biome.Grasslands; }
			return s;
		}

		public static TopoDrop makeDrop(TopoLibrary lib, List<int> choices, ulong h, double spacing, double height) {
			var d = new TopoDrop();
			if (choices.Count == 0) return d;
			d.patch = choices[(int)(noise.mix64(h) % (ulong)choices.Count)];
			TopoPatch p = lib.patches()[d.patch];
			d.turn = (int)(noise.mix64(h + 1) & 7);
			// The footprint takes a quarter of the patch across (so a real hill a kilometre wide is about 300 m here), its
			// centre anywhere that keeps it inside.
			d.radiusPx = p.size * 0.125 * (spacing / 520.0);
			double slack = p.size * 0.5 - d.radiusPx - 1;
			d.u = p.size * 0.5 + (noise.unit(noise.mix64(h + 2)) * 2 - 1) * slack;
			d.v = p.size * 0.5 + (noise.unit(noise.mix64(h + 3)) * 2 - 1) * slack;
			d.amplitude = height * (0.75 + 0.5 * noise.unit(noise.mix64(h + 4)));
			topoFitDrop(lib, ref d);
			// A window that's nearly flat in a hilly patch stays fairly flat, not stretched into cliffs.
			double span = d.hi - d.lo;
			if (span < 0.25) d.amplitude *= span / 0.25;
			return d;
		}
	}
}
