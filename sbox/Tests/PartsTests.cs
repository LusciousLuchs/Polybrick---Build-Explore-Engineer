// tests/parts_tests.cpp: the part library and the pb data pack (data/).
using PolyBrick;

static class PartsTests {
	static void testDirections() {
		for (int i = 0; i < 6; ++i) {
			Dir d = (Dir)i;
			CHECK(dirFromVector(dirVector(d)) == d);
			CHECK(opposite(opposite(d)) == d);
			CHECK((dirVector(opposite(d)) == new IVec3(-dirVector(d).x, -dirVector(d).y, -dirVector(d).z)));
			for (int o = 0; o < Orientation.kCount; ++o) {
				Orientation r = Orientation.fromIndex(o);
				CHECK(dirVector(rotate(r, d)) == r.apply(dirVector(d)));
			}
		}
		CHECK(rotate(Orientation.about(Axis.X, 2), Dir.PosY) == Dir.NegY);  // upside down
	}

	static void testPack() {
		var lib = new PartLibrary();
		string errors = "";
		bool ok = lib.loadPack("data", ref errors);
		if (!ok) Console.Write(errors);
		CHECK(ok);
		CHECK(lib.partCount() == 47);  // 41 bricks, 6 boat parts
		CHECK(lib.colorCount() >= 16);
		CHECK(lib.materialCount() == 7);
		// Natural materials show their own colour and can't be painted; plastic can.
		CHECK(lib.material(lib.findMaterial("pb:abs")).paintable);
		CHECK(!lib.material(lib.findMaterial("pb:wood")).paintable);
		CHECK(lib.material(lib.findMaterial("pb:copper")).r > lib.material(lib.findMaterial("pb:copper")).b);
		CHECK(lib.findPart("pb:brick_2x4") != kNoPart);
		CHECK(lib.findPart("pb:nope") == kNoPart);
		ConnTypeIndex stud = lib.findConnectorType("pb:stud"), anti = lib.findConnectorType("pb:anti_stud");
		CHECK(stud != kNone16 && anti != kNone16);
		CHECK(lib.rule(stud, anti) != null && lib.rule(anti, stud) != null && lib.rule(stud, anti).kind == JointKind.Rigid);
		CHECK(lib.rule(stud, stud) == null);
		CHECK(lib.connectorType(stud).keepoutRadius == 3 && lib.connectorType(stud).keepoutDepth == 2);
		CHECK(!empty(lib.categories()));

		// 2 x 4 brick: 8 studs on top, 8 anti-studs underneath.
		PartDef b24 = lib.part(lib.findPart("pb:brick_2x4"));
		CHECK((b24.bounds.size() == new IVec3(20, 12, 40)));
		int studs = 0, antis = 0;
		foreach (ConnectorDef c in b24.connectors) if (c.type == stud) studs++; else antis++;
		CHECK(studs == 8 && antis == 8);
		CHECK(b24.mirror == lib.findPart("pb:brick_2x4"));

		// Tiles have no studs; slopes keep studs only on their back rows.
		PartDef tile = lib.part(lib.findPart("pb:tile_2x2"));
		foreach (ConnectorDef c in tile.connectors) CHECK(c.type == anti);
		PartDef slope = lib.part(lib.findPart("pb:slope_2x3"));  // 2 sloped rows of 3
		studs = 0;
		foreach (ConnectorDef c in slope.connectors)
			if (c.type == stud) {
				++studs;
				CHECK(c.pos.z == 5);  // the one stud row is at the back (-Z side)
			}
		CHECK(studs == 2);

		var ids = new HashSet<string>();
		for (int i = 0; i < lib.partCount(); ++i) {
			PartDef p = lib.part((PartIndex)i);
			CHECK(ids.Add(p.id));
			if (p.category == "Boat") continue;  // testBoatParts
			IVec3 size = p.bounds.size();
			CHECK(size.x % kTicksPerStud == 0 && size.z % kTicksPerStud == 0 && size.y % kTicksPerPlate == 0);

			// Every stud is on the top face at a stud centre; every stud position has an anti-stud underneath.
			var under = new HashSet<(long, long)>();
			foreach (ConnectorDef c in p.connectors) {
				CHECK(c.pos.x % 10 == 5 && c.pos.z % 10 == 5);
				if (c.type == stud) CHECK(c.pos.y == size.y && c.dir == Dir.PosY);
				if (c.type == anti) {
					CHECK(c.pos.y == 0 && c.dir == Dir.NegY);
					under.Add((c.pos.x, c.pos.z));
				}
			}
			CHECK((long)under.Count == (size.x / 10) * (size.z / 10));

			// The mesh exists and has the size the data says: footprint minus 0.1 mm clearance a side, height plus studs.
			foreach (string path in new[] { p.mesh, p.meshFar }) {
				var m = new scene.ObjMesh();
				string err = "";
				bool loaded = scene.loadObj(path, m, ref err);
				CHECK(loaded);
				if (!loaded) {
					Console.WriteLine(sprintf("  %s: %s", path, err));
					continue;
				}
				double tick = kToyTickMm / 1000.0, gap = 0.0001;
				double w = m.hi[0] - m.lo[0], h = m.hi[1] - m.lo[1], d = m.hi[2] - m.lo[2];
				CHECK(fabs(w - (size.x * tick - 2 * gap)) < 1e-5);
				CHECK(fabs(d - (size.z * tick - 2 * gap)) < 1e-5);
				CHECK(fabs(m.lo[1]) < 1e-6);
				CHECK(h >= size.y * tick - 1e-5);  // studs and logos stick up above the body
				CHECK(fabs(m.lo[0] + m.hi[0]) < 1e-5 && fabs(m.lo[2] + m.hi[2]) < 1e-5);  // centred footprint
			}
		}
	}

	// The boat parts (art/boat): meshes and layers load, sit inside the part's size and are centred on its footprint;
	// each has the connector it plugs in with, and the working ones say what they do.
	static void testBoatParts() {
		var lib = new PartLibrary();
		string errors = "";
		CHECK(lib.loadPack("data", ref errors));
		ConnTypeIndex anti = lib.findConnectorType("pb:anti_stud");
		MaterialIndex wood = lib.findMaterial("pb:wood");
		int boat = 0;
		foreach (PartDef p in lib.parts()) {
			if (p.category != "Boat") continue;
			++boat;
			CHECK(!empty(p.description));
			CHECK(p.materials.Count == 1 && p.materials[0] == wood);
			bool plugs = false;
			foreach (ConnectorDef c in p.connectors) plugs |= c.type == anti && c.dir == Dir.NegY;
			CHECK(plugs);
			IVec3 size = p.bounds.size();
			double tick = kToyTickMm / 1000.0;
			var meshes = new List<string> { p.mesh };
			foreach (MeshLayer l in p.layers) {
				meshes.Add(l.mesh);
				CHECK(l.when < p.states.Count);
			}
			foreach (string path in meshes) {
				var m = new scene.ObjMesh();
				string err = "";
				bool loaded = scene.loadObj(path, m, ref err);
				CHECK(loaded);
				if (!loaded) {
					Console.WriteLine(sprintf("  %s: %s", path, err));
					continue;
				}
				// Inside the part's size (a stud may stand on top), measured from the footprint's centre.
				CHECK(m.lo[0] >= -size.x * tick / 2 - 1e-5 && m.hi[0] <= size.x * tick / 2 + 1e-5);
				CHECK(m.lo[2] >= -size.z * tick / 2 - 1e-5 && m.hi[2] <= size.z * tick / 2 + 1e-5);
				CHECK(m.lo[1] >= -1e-5 && m.hi[1] <= (size.y + 3) * tick);
			}
		}
		CHECK(boat == 6);
		PartFunction fn(string id) => lib.part(lib.findPart(id)).function;
		CHECK(fn("pb:rudder").kind == "rudder" && fn("pb:rudder").area > 0);
		CHECK(fn("pb:oar").kind == "oar" && fn("pb:oar").b.x > fn("pb:oar").a.x && fn("pb:oar").b.y < fn("pb:oar").a.y);
		CHECK(fn("pb:sail").kind == "sail" && fn("pb:sail_large").area > fn("pb:sail").area * 2);
		CHECK(fn("pb:anchor").kind == "anchor" && fn("pb:anchor").length >= 20);
		CHECK(empty(fn("pb:mast").kind));
		// A sail is furled until it's set: two states, the cloth showing in one and the roll in the other.
		PartDef sail = lib.part(lib.findPart("pb:sail"));
		CHECK(sail.states.SequenceEqual(new[] { "furled", "set" }));
		int set = 0, furled = 0;
		foreach (MeshLayer l in sail.layers)
			if (l.when >= 0) { if (l.when == 0) furled++; else set++; }
		CHECK(set == 1 && furled == 2);
	}

	// Writes a small data pack with one broken thing in it and checks the error names the problem.
	static void expectError(string label, string partsJson, string expected) {
		string dir = tempDir + "/pb_parts_test_" + label;
		files.remove(dir);
		files.makeDirs(dir + "/parts");
		foreach (string f in new[] { "connectors.json", "materials.json", "colors.json" }) files.write(dir + "/" + f, files.read("data/" + f));
		files.write(dir + "/parts/test.json", partsJson);
		var lib = new PartLibrary();
		string errors = "";
		bool ok = lib.loadPack(dir, ref errors);
		CHECK(!ok);
		bool found = errors.Contains(expected, StringComparison.Ordinal);
		CHECK(found);
		if (!found) Console.Write(sprintf("  [%s] expected \"%s\" in:\n%s", label, expected, errors));
		files.remove(dir);
	}

	static string part(string fields) =>
		"{\"format\":\"polybrick.parts\",\"version\":1,\"parts\":[{\"id\":\"t:p\",\"size\":[10,4,10],\"solids\":[[0,0,0,10,4,10]]," +
		"\"mesh\":\"m.obj\",\"mass_g\":1,\"materials\":[\"pb:abs\"],\"colors\":\"pb:standard\"," + fields + "}]}";

	static void testBrokenPacks() {
		expectError("syntax", "{ \"format\": ", "test.json");
		expectError("version", """{"format":"polybrick.parts","version":7,"parts":[]}""", "unsupported version");
		expectError("conntype", part("""
			"connectors":[{"type":"pb:warp","pos":[5,4,5],"dir":"+y"}]
			"""), "\"pb:warp\" does not exist");
		expectError("connpos", part("""
			"connectors":[{"type":"pb:stud","pos":[5,40,5],"dir":"+y"}]
			"""), "outside the part");
		expectError("conndir", part("""
			"connectors":[{"type":"pb:stud","pos":[5,4,5],"dir":"up"}]
			"""), "dir must be one of");
		expectError("mirror", part("""
			"mirror":"t:gone"
			"""), "mirror part \"t:gone\" does not exist");
		expectError("color", part("""
			"connectors":[], "tags":[]}, {"id":"t:q","size":[10,4,10],"solids":[[0,0,0,10,4,10]],"mesh":"m.obj","mass_g":1,"materials":["pb:abs"],"colors":["pb:plaid"]
			"""), "colour \"pb:plaid\" does not exist");
		expectError("solid", """{"format":"polybrick.parts","version":1,"parts":[{"id":"t:p","size":[10,4,10],"solids":[[0,0,0,20,4,10]],"mesh":"m.obj","mass_g":1,"materials":["pb:abs"],"colors":"pb:standard"}]}""",
		            "sticks out");
		expectError("namespace", """{"format":"polybrick.parts","version":1,"parts":[{"id":"plain","size":[10,4,10],"solids":[[0,0,0,10,4,10]],"mesh":"m.obj","mass_g":1,"materials":["pb:abs"],"colors":"pb:standard"}]}""",
		            "namespaced");
	}

	public static void Run() {
		testDirections();
		testPack();
		testBoatParts();
		testBrokenPacks();
	}
}
