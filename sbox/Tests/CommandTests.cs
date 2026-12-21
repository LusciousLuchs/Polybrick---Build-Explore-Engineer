// tests/command_tests.cpp: commands, undo/redo and blueprints.
using PolyBrick;

static class CommandTests {
	static PartLibrary g_lib = new PartLibrary();
	static PartIndex P(string id) => g_lib.findPart(id);
	static IVec3 V(long x, long y, long z) => new IVec3(x, y, z);

	static PartInstance make(Scene s, string part, IVec3 pos, Orientation rot = default, ColorIndex color = 0) =>
		new PartInstance(s.allocateId(), P(part), 0, pos, rot, color, 0, 0);

	static string replaceFirst(string s, string what, string with) {
		int i = s.IndexOf(what, StringComparison.Ordinal);
		return i < 0 ? s : s.Substring(0, i) + with + s.Substring(i + what.Length);
	}

	static void testBasics() {
		var s = new Scene(g_lib);
		var h = new History();
		ulong empty = s.stateHash();
		CHECK(h.run(s, new PlaceParts(new[] { make(s, "pb:brick_2x4", V(0, 0, 0)) })));
		ulong one = s.stateHash();
		PartInstance top = make(s, "pb:brick_2x2", V(0, 12, 0));
		CHECK(h.run(s, new PlaceParts(new[] { top })));
		CHECK(s.partCount() == 2);

		// A part in mid-air is refused and leaves nothing behind: no part, no undo step, no events.
		s.takeEvents();
		string err = "";
		CHECK(!h.run(s, new PlaceParts(new[] { make(s, "pb:plate_1x1", V(200, 50, 200)) }), ref err));
		CHECK(err == "not connected to anything");
		CHECK(s.partCount() == 2 && h.undoCount() == 2 && s.takeEvents().Count == 0);

		CHECK(h.run(s, new PaintParts(new[] { top.id }, new ColorIndex[] { 4 })));
		CHECK(s.find(top.id).Value.color == 4);
		CHECK(h.undo(s));
		CHECK(s.find(top.id).Value.color == 0);
		CHECK(h.redo(s));
		CHECK(s.find(top.id).Value.color == 4);

		// Move the top brick one stud along: still on the brick below, so it's allowed.
		PartInstance moved = s.find(top.id).Value;
		moved.pos.x += 10;
		CHECK(h.run(s, new MoveParts(new[] { moved })));
		CHECK(s.find(top.id).Value.pos.x == 10);
		// Moving it off into the air is refused and it stays put.
		PartInstance away = moved;
		away.pos = V(500, 60, 500);
		CHECK(!h.run(s, new MoveParts(new[] { away })));
		CHECK(s.find(top.id).Value.pos.x == 10);
		CHECK(s.connectionsOf(top.id).Count == 2);

		CHECK(h.run(s, new RemoveParts(new[] { top.id })));
		CHECK(s.partCount() == 1 && s.stateHash() == one);
		while (h.undo(s)) {}
		CHECK(s.partCount() == 0 && s.stateHash() == empty);
		while (h.redo(s)) {}
		CHECK(s.partCount() == 1 && s.stateHash() == one);
	}

	// Random edits through the history, then undo everything and redo everything.
	static void fuzz(uint seed) {
		var s = new Scene(g_lib);
		var h = new History();
		var rng = new Mt19937(seed);
		int pick(int n) => (int)(rng.next() % (uint)n);
		ulong start = s.stateHash();
		var hashes = new List<ulong> { start };
		for (int step = 0; step < 300; ++step) {
			List<PartInstance> parts = s.parts();
			int kind = parts.Count == 0 ? 0 : pick(10);
			var cmds = new List<Command>();
			if (kind < 5) {  // place on the ground or on top of something
				string id = g_lib.part((PartIndex)pick(g_lib.partCount())).id;
				long x = 10 * (pick(12) - 6), z = 10 * (pick(12) - 6);
				Orientation rot = Orientation.yaw(pick(4));
				var color = (ColorIndex)pick(g_lib.colorCount());
				PartInstance p = make(s, id, V(x, 0, z), rot, color);
				if (parts.Count != 0 && pick(2) != 0) {
					TickBox b = s.worldBounds(parts[pick(parts.Count)]);
					p.pos.x = b.min.x + 10 * pick(3);
					p.pos.z = b.min.z + 10 * pick(3);
					p.pos.y = b.max.y;
				}
				// Yaw turns about the origin: keep the footprint where it was by moving the origin.
				TickBox local = place(g_lib.part(p.def).bounds, p.rot, V(0, 0, 0));
				p.pos = p.pos - V(local.min.x, 0, local.min.z);
				cmds.Add(new PlaceParts(new[] { p }));
			} else if (kind < 7) {
				cmds.Add(new RemoveParts(new[] { parts[pick(parts.Count)].id }));
			} else if (kind < 9) {
				PartId id = parts[pick(parts.Count)].id;
				cmds.Add(new PaintParts(new[] { id }, new[] { (ColorIndex)pick(g_lib.colorCount()) }));
			} else {
				PartInstance m = parts[pick(parts.Count)];
				m.pos.x += 10 * (pick(3) - 1);
				m.pos.z += 10 * (pick(3) - 1);
				cmds.Add(new MoveParts(new[] { m }));
			}
			ulong before = s.stateHash();
			int undoBefore = h.undoCount();
			if (h.run(s, cmds)) {
				hashes.Add(s.stateHash());
			} else {
				CHECK(s.stateHash() == before);  // a refused command changes nothing
				CHECK(h.undoCount() == undoBefore);
			}
		}
		ulong end = s.stateHash();
		// Undo walks back through every recorded state exactly.
		for (int i = hashes.Count - 1; i-- > 0;) {
			CHECK(h.undo(s));
			CHECK(s.stateHash() == hashes[i]);
		}
		CHECK(!h.undo(s));
		CHECK(s.partCount() == 0 && s.stateHash() == start);
		while (h.redo(s)) {}
		CHECK(s.stateHash() == end);
	}

	static void testBlueprints() {
		var s = new Scene(g_lib);
		var h = new History();
		h.run(s, new PlaceParts(new[] { make(s, "pb:plate_4x4", V(0, 0, 0), default, 2) }));
		h.run(s, new PlaceParts(new[] { make(s, "pb:brick_1x2", V(0, 4, 0), Orientation.yaw(0), 5) }));
		h.run(s, new PlaceParts(new[] { make(s, "pb:slope_2x2", V(20, 4, 20), default, 7) }));
		PartInstance side = make(s, "pb:brick_1x4", V(100, 40, 0), Orientation.about(Axis.Z, 1));
		h.run(s, new PlaceParts(new[] { side }, false));

		var meta = new BlueprintMeta();
		meta.name = "Test \"hut\"\n";
		meta.tags = new List<string> { "test", "hut" };
		Blueprint bp = blueprintFromScene(s, null, meta);
		CHECK(bp.parts.Count == 4);
		string text = writeBlueprint(bp, g_lib);

		var back = new Blueprint();
		string errors = "";
		CHECK(readBlueprint(text, g_lib, ref back, ref errors));
		CHECK(back.meta.name == meta.name && back.meta.tags.SequenceEqual(meta.tags));
		CHECK(back.parts.SequenceEqual(bp.parts));
		CHECK(writeBlueprint(back, g_lib) == text);  // byte-identical round trip

		// Loading into an empty scene rebuilds the same construction.
		var s2 = new Scene(g_lib);
		CHECK(execute(s2, new PlaceParts(back.parts, false)).ok);
		CHECK(s2.stateHash() == s.stateHash());

		// A part this build doesn't have (an uninstalled mod) and an unknown section survive a load and save.
		string modded = text;
		modded = replaceFirst(modded, "\"pb:slope_2x2\"", "\"zz:gizmo\"");
		modded = replaceFirst(modded, "\"sections\":{}", "\"sections\":{\"mechanical\":{\"gears\":[1,2]}}");
		var m = new Blueprint();
		errors = "";
		CHECK(readBlueprint(modded, g_lib, ref m, ref errors));
		CHECK(m.parts.Count == 3 && m.missing.Count == 1 && m.missing[0].partId == "zz:gizmo");
		CHECK(m.sectionsJson == "{\"mechanical\":{\"gears\":[1,2]}}");
		string again = writeBlueprint(m, g_lib);
		CHECK(again.Contains("zz:gizmo") && again.Contains("\"gears\":[1,2]"));
		var m2 = new Blueprint();
		CHECK(readBlueprint(again, g_lib, ref m2, ref errors));
		CHECK(writeBlueprint(m2, g_lib) == again);

		// Bad files fail clearly.
		var bad = new Blueprint();
		errors = "";
		CHECK(!readBlueprint("{\"format\":\"polybrick.blueprint\",\"version\":9}", g_lib, ref bad, ref errors));
		CHECK(errors.Contains("newer version"));
		errors = "";
		CHECK(!readBlueprint("{\"format\":\"something\"}", g_lib, ref bad, ref errors));
		errors = "";
		CHECK(!readBlueprint("{ nope", g_lib, ref bad, ref errors));

		// File save and load.
		string path = tempDir + "/build_blueprint_test.pbb";
		errors = "";
		CHECK(saveBlueprintFile(path, bp, g_lib, ref errors));
		var f = new Blueprint();
		CHECK(loadBlueprintFile(path, g_lib, ref f, ref errors));
		CHECK(f.parts.SequenceEqual(bp.parts));
		files.remove(path);
	}

	public static void Run() {
		string errors = "";
		g_lib = new PartLibrary();
		if (!g_lib.loadPack("data", ref errors)) {
			Console.Write(errors);
			CHECK(false);
			return;
		}
		testBasics();
		for (uint seed = 1; seed <= 40; ++seed) fuzz(seed);
		testBlueprints();
	}
}
