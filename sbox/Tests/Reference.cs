// The C# side of tools/pbref.cpp: each mode prints what the C++ prints, for tools/compare_ref.sh to compare.
using PolyBrick;

static class Reference {
	static PartLibrary g_lib;

	static string hex(ulong h) => h.ToString("x16");

	static void coreFuzz(uint seed) {
		var s = new Scene(g_lib);
		var h = new History();
		var rng = new Mt19937(seed);
		int pick(int n) => (int)(rng.next() % (uint)n);
		for (int step = 0; step < 300; ++step) {
			List<PartInstance> parts = s.parts();
			int kind = parts.Count == 0 ? 0 : pick(10);
			var cmds = new List<Command>();
			if (kind < 5) {
				string id = g_lib.part((PartIndex)pick(g_lib.partCount())).id;
				long x = 10 * (pick(12) - 6);
				long z = 10 * (pick(12) - 6);
				Orientation rot = Orientation.yaw(pick(4));
				var color = (ColorIndex)pick(g_lib.colorCount());
				var p = new PartInstance(s.allocateId(), g_lib.findPart(id), 0, new IVec3(x, 0, z), rot, color, 0, 0);
				if (parts.Count != 0 && pick(2) != 0) {
					TickBox b = s.worldBounds(parts[pick(parts.Count)]);
					p.pos.x = b.min.x + 10 * pick(3);
					p.pos.z = b.min.z + 10 * pick(3);
					p.pos.y = b.max.y;
				}
				TickBox local = place(g_lib.part(p.def).bounds, p.rot, new IVec3(0, 0, 0));
				p.pos = p.pos - new IVec3(local.min.x, 0, local.min.z);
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
			string err = "";
			bool ok = h.run(s, cmds, ref err);
			Console.Write(sprintf("%u %d %d %d %d %s %s\n", seed, step, ok ? 1 : 0, s.partCount(), s.connectionCount(), hex(s.stateHash()), err ?? ""));
		}
		var meta = new BlueprintMeta { name = "fuzz " + seed };
		Console.Write(writeBlueprint(blueprintFromScene(s, null, meta), g_lib));
		int undone = 0;
		while (h.undo(s)) ++undone;
		Console.Write(sprintf("undone %d %d %s\n", undone, s.partCount(), hex(s.stateHash())));
		int redone = 0;
		while (h.redo(s)) ++redone;
		Console.Write(sprintf("redone %d %d %s\n", redone, s.partCount(), hex(s.stateHash())));
	}

	static int core() {
		for (uint seed = 1; seed <= 12; ++seed) coreFuzz(seed);
		var s = new Scene(g_lib);
		var loose = new PlacementOptions { requireConnection = false };
		s.addPart(new PartInstance(1, g_lib.findPart("pb:brick_2x4"), 0, new IVec3(0, 0, 0)), loose);
		for (int i = 0; i < g_lib.partCount(); ++i)
			for (int o = 0; o < Orientation.kCount; ++o) {
				var p = new Placement((PartIndex)i, 0, new IVec3(0, 12, 0), Orientation.fromIndex(o));
				PlacementResult r = s.evaluate(p, loose);
				TickBox b = place(g_lib.part((PartIndex)i).bounds, p.rot, p.pos);
				Console.Write(sprintf("%s %d %d %d %d %s | %lld %lld %lld %lld %lld %lld\n", g_lib.part((PartIndex)i).id, o, r.valid ? 1 : 0,
				                      r.connections.Count, r.blockers.Count, r.reason, b.min.x, b.min.y, b.min.z, b.max.x, b.max.y, b.max.z));
			}
		return 0;
	}

	public static int Run(string[] args) {
		string errors = "";
		g_lib = new PartLibrary();
		if (!g_lib.loadPack("data", ref errors)) {
			Console.Write(errors);
			return 1;
		}
		string mode = args.Length > 1 ? args[1] : "";
		if (mode == "core") return core();
		Console.Error.WriteLine("usage: ref core");
		return 2;
	}
}
