// src/editor/Placer.hpp/.cpp. Snapping a held group of parts to the construction under the mouse.
//
// The group has a "lead" connector (Tab picks another). Placing means mating the lead with a free connector of the
// scene, or with a ground stud: the group moves so the two connectors meet. The nearest few candidates to the point
// under the mouse are tried in order, and the first spot where every part fits and the group connects to something
// wins. This is pure construction logic (no rendering), so it is unit-tested.
namespace PolyBrick;

public struct GroupConnector {
	public uint part;           // index into HeldGroup.parts
	public ushort conn;         // connector index in that part's definition
	public ConnTypeIndex type;
	public IVec3 pos;           // group coordinates
	public Dir dir;
}

// Parts held by the mouse, in group coordinates (the group origin is arbitrary; snapping moves it).
public sealed class HeldGroup {
	public List<PartInstance> parts = new();

	public bool empty() => parts.Count == 0;

	// Turns the whole group about its origin.
	public void turn(Orientation o) {
		for (int i = 0; i < parts.Count; ++i) {
			PartInstance p = parts[i];
			p.pos = o.apply(p.pos);
			p.rot = o * p.rot;
			parts[i] = p;
		}
	}

	// Moves the parts so their bounding box starts at the origin on X and Z and sits on y = 0.
	public void normalize(PartLibrary lib) {
		if (parts.Count == 0) return;
		IVec3 shift = bounds(lib).min;
		for (int i = 0; i < parts.Count; ++i) {
			PartInstance p = parts[i];
			p.pos = p.pos - shift;
			parts[i] = p;
		}
	}

	public List<GroupConnector> connectors(PartLibrary lib) {
		var @out = new List<GroupConnector>();
		for (uint i = 0; i < parts.Count; ++i) {
			PartInstance p = parts[(int)i];
			PartDef d = lib.part(p.def);
			for (ushort c = 0; c < d.connectors.Count; ++c) {
				ConnectorDef cd = d.connectors[c];
				@out.Add(new GroupConnector { part = i, conn = c, type = cd.type, pos = p.rot.apply(cd.pos) + p.pos, dir = rotate(p.rot, cd.dir) });
			}
		}
		return @out;
	}

	public TickBox bounds(PartLibrary lib) {
		TickBox @out = default;
		bool first = true;
		foreach (PartInstance p in parts) {
			TickBox b = place(lib.part(p.def).bounds, p.rot, p.pos);
			if (first) {
				@out = b;
				first = false;
				continue;
			}
			@out.min = new IVec3(Math.Min(@out.min.x, b.min.x), Math.Min(@out.min.y, b.min.y), Math.Min(@out.min.z, b.min.z));
			@out.max = new IVec3(Math.Max(@out.max.x, b.max.x), Math.Max(@out.max.y, b.max.y), Math.Max(@out.max.z, b.max.z));
		}
		return @out;
	}
}

public sealed class PlacementTry {
	public bool found = false;      // a candidate spot exists (it may still be blocked)
	public bool valid = false;      // the group fits and connects there
	public IVec3 offset;            // add to every part's position
	public string reason = "";      // why the best spot is blocked
	public int leadsForDir = 0;     // how many lead connectors face the way the chosen one does (for "Tab: n")
}

public struct PlacerOptions {
	public int leadCycle = 0;                    // Tab presses: picks among the leads facing the same way
	public bool requireConnection = true;
	public IReadOnlyList<PartId> ignore = null;  // parts being moved
	public int maxCandidates = 16;
	public PlacerOptions() {}
}

public static partial class G {
	// The parts of the group moved by `offset`, keeping their ids.
	public static List<PartInstance> placedParts(HeldGroup group, IVec3 offset) {
		var @out = new List<PartInstance>(group.parts);
		for (int i = 0; i < @out.Count; ++i) {
			PartInstance p = @out[i];
			p.pos = p.pos + offset;
			@out[i] = p;
		}
		return @out;
	}

	// Checks the group at `offset`: every part fits, and (with requireConnection) the group connects to something.
	public static bool checkGroup(Scene scene, HeldGroup group, IVec3 offset, PlacerOptions opt) {
		string reason = "";
		return checkGroup(scene, group, offset, opt, ref reason);
	}
	public static bool checkGroup(Scene scene, HeldGroup group, IVec3 offset, PlacerOptions opt, ref string reason) {
		bool connected = false;
		var po = new PlacementOptions();
		po.requireConnection = false;
		po.ignore = opt.ignore;
		foreach (PartInstance p in group.parts) {
			PlacementResult r = scene.evaluate(new Placement(p.def, p.frame, p.pos + offset, p.rot), po);
			if (!r.valid) {
				reason = r.reason;
				return false;
			}
			connected = connected || r.connections.Count != 0;
		}
		if (opt.requireConnection && !connected) {
			reason = "not connected to anything";
			return false;
		}
		return true;
	}

	public static PlacementTry findPlacement(Scene scene, HeldGroup group, RayHit hit, PlacerOptions opt) {
		var @out = new PlacementTry();
		if (group.empty()) return @out;
		PartLibrary lib = scene.library();
		List<GroupConnector> conns = group.connectors(lib);
		if (conns.Count == 0) return @out;

		// The leads for each direction, the ones nearest the middle of the group's footprint first.
		TickBox gb = group.bounds(lib);
		var mid = new DVec3((gb.min.x + gb.max.x) * 0.5, (gb.min.y + gb.max.y) * 0.5, (gb.min.z + gb.max.z) * 0.5);
		var leads = new List<int>[6];
		for (int d = 0; d < 6; ++d) leads[d] = new List<int>();
		for (int i = 0; i < conns.Count; ++i) leads[(int)conns[i].dir].Add(i);
		// Leads on the group's outer face in their direction come first (a stacked group's bottom studs, not the ones
		// hidden between its parts), then the ones nearest the middle of that face.
		for (int d = 0; d < 6; ++d) {
			IVec3 n = dirVector((Dir)d);
			(double, double) key(GroupConnector c) {
				double o = (double)(c.pos.x * n.x + c.pos.y * n.y + c.pos.z * n.z);
				double dx = n.x != 0 ? 0.0 : c.pos.x - mid.x, dy = n.y != 0 ? 0.0 : c.pos.y - mid.y,
				       dz = n.z != 0 ? 0.0 : c.pos.z - mid.z;
				return (-o, dx * dx + dy * dy + dz * dz);
			}
			stableSort(leads[d], (a, b) => {
				var ka = key(conns[a]);
				var kb = key(conns[b]);
				return ka.Item1 < kb.Item1 || (!(kb.Item1 < ka.Item1) && ka.Item2 < kb.Item2);  // std::pair's <
			});
		}
		int leadFor(Dir d) {
			List<int> l = leads[(int)d];
			if (l.Count == 0) return -1;
			int n = l.Count;
			return l[((opt.leadCycle % n) + n) % n];
		}

		// Candidate targets: free connectors of parts near the point, and ground studs.
		var targets = new List<PlacerL.Target>();
		double reach = 3.0 * kTicksPerStud;
		bool near(TickBox b) =>
			hit.point.x > b.min.x - reach && hit.point.x < b.max.x + reach && hit.point.y > b.min.y - reach &&
			hit.point.y < b.max.y + reach && hit.point.z > b.min.z - reach && hit.point.z < b.max.z + reach;
		bool ignored(PartId id) => opt.ignore != null && opt.ignore.Contains(id);
		double score(IVec3 pos, Dir dir) {
			double s = PlacerL.dist2(hit.point, pos);
			// Pointing at a face prefers the connectors on that face.
			if (dir != hit.face) s += 12.0 * 12.0;
			return s;
		}
		var wc = new List<WorldConnector>();
		foreach (PartInstance p in scene.parts()) {
			if (ignored(p.id) || !near(scene.worldBounds(p))) continue;
			wc.Clear();
			scene.worldConnectors(p, wc);
			for (ushort c = 0; c < wc.Count; ++c) {
				if (scene.connectorUsed(p.id, c)) continue;
				// A connector stays free while its mate is being moved; worth offering either way (evaluate decides).
				targets.Add(new PlacerL.Target { pos = wc[c].pos, dir = wc[c].dir, type = wc[c].type, score = score(wc[c].pos, wc[c].dir) });
			}
		}
		ConnTypeIndex stud = lib.findConnectorType("pb:stud");
		if (scene.groundEnabled && stud != kNone16) {
			// Ground studs within two studs of the point under the mouse (on flat ground or terrain alike).
			var c = new IVec3(llround(hit.point.x), llround(hit.point.y), llround(hit.point.z));
			var around = new TickBox(new IVec3(c.x - 2 * kTicksPerStud, c.y - 3 * kTicksPerPlate, c.z - 2 * kTicksPerStud),
			                         new IVec3(c.x + 2 * kTicksPerStud, c.y + 3 * kTicksPerPlate, c.z + 2 * kTicksPerStud));
			RayHit h = hit;
			scene.ground().studsNear(around, pos => {
				if (llabs(pos.x - c.x) > 2 * kTicksPerStud + 5 || llabs(pos.z - c.z) > 2 * kTicksPerStud + 5) return;
				double s = PlacerL.dist2(h.point, pos);
				if (h.part != kGround) s += 12.0 * 12.0;  // pointing at a part: its studs first
				targets.Add(new PlacerL.Target { pos = pos, dir = Dir.PosY, type = stud, score = s });
			});
		}
		sort(targets, (a, b) => a.score < b.score);

		// The group footprint should land under the mouse, not just the lead: aim the lead at the target, then try.
		var tried = new List<IVec3>();
		int tries = 0;
		foreach (PlacerL.Target t in targets) {
			if (tries >= opt.maxCandidates) break;
			int li = leadFor(opposite(t.dir));
			if (li < 0) continue;
			GroupConnector lead = conns[li];
			if (lib.rule(lead.type, t.type) == null) continue;
			IVec3 offset = t.pos - lead.pos;
			if (tried.Contains(offset)) continue;
			tried.Add(offset);
			++tries;
			string reason = "";
			bool ok = checkGroup(scene, group, offset, opt, ref reason);
			if (!@out.found || ok) {
				@out.found = true;
				@out.offset = offset;
				@out.valid = ok;
				@out.reason = ok ? "" : reason;
				@out.leadsForDir = leads[(int)lead.dir].Count;
			}
			if (ok) break;
		}
		return @out;
	}
}

static class PlacerL {
	public static double dist2(DVec3 a, IVec3 b) {
		double dx = a.x - (double)b.x, dy = a.y - (double)b.y, dz = a.z - (double)b.z;
		return dx * dx + dy * dy + dz * dz;
	}

	public struct Target {
		public IVec3 pos;
		public Dir dir;
		public ConnTypeIndex type;
		public double score;
	}
}
