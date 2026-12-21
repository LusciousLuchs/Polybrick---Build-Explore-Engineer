// src/core/assembly/Scene.hpp/.cpp. The construction model: placed parts, the connections between them, and the
// indexes that make placement checks, connection detection and picking fast. See docs/ARCHITECTURE.md, section 3.
//
// Phase 1 scope: one lattice frame (the world frame). Parts already record their frame, so hinged and moving frames
// (Phases 2 and 3) add to this model rather than change it. Assemblies are the connected groups of parts and are
// derived from the connection graph (assemblyOf), not stored.
//
// Edits go through commands (core/command), which call the low-level add/remove/set functions here.
namespace PolyBrick;

public static partial class G {
	public const PartId kGround = 0;
}

public record struct PartInstance {
	public PartId id = 0;
	public PartIndex def = kNoPart;
	public FrameId frame = 0;
	public IVec3 pos;              // ticks: where the part's local origin goes
	public Orientation rot;
	public ColorIndex color = 0;
	public MaterialIndex material = 0;
	public byte flags = 0;
	public PartInstance() {}
	public PartInstance(PartId id, PartIndex def, FrameId frame, IVec3 pos, Orientation rot = default, ColorIndex color = 0,
	                    MaterialIndex material = 0, byte flags = 0) {
		this.id = id; this.def = def; this.frame = frame; this.pos = pos; this.rot = rot;
		this.color = color; this.material = material; this.flags = flags;
	}
}

// A connection between connector `connA` of part `a` and connector `connB` of part `b`.
// b == kGround means the ground's stud grid (connB is unused).
public struct Connection {
	public PartId a = 0;
	public ushort connA = 0;
	public PartId b = 0;
	public ushort connB = 0;
	public JointKind kind = JointKind.Rigid;
	public Connection() {}
	public Connection(PartId a, ushort connA, PartId b, ushort connB, JointKind kind) {
		this.a = a; this.connA = connA; this.b = b; this.connB = connB; this.kind = kind;
	}
}

public struct Placement {
	public PartIndex def = kNoPart;
	public FrameId frame = 0;
	public IVec3 pos;
	public Orientation rot;
	public Placement() {}
	public Placement(PartIndex def, FrameId frame, IVec3 pos, Orientation rot = default) {
		this.def = def; this.frame = frame; this.pos = pos; this.rot = rot;
	}
}

public sealed class PlacementResult {
	public bool valid = false;
	public List<Connection> connections = new();  // a = the new part (id 0 until placed)
	public List<PartId> blockers = new();         // parts it would intersect (kGround for the ground)
	public string reason = "";                    // why it is invalid, for the UI
}

public struct PlacementOptions {
	public bool requireConnection = true;                         // a part must connect to something (no floating parts)
	public IReadOnlyList<PartId> ignore = Array.Empty<PartId>();  // parts treated as absent (for moving a selection)
	public PlacementOptions() {}
}

// A connector in world (frame) coordinates.
public struct WorldConnector {
	public ConnTypeIndex type;
	public IVec3 pos;
	public Dir dir;
	public WorldConnector(ConnTypeIndex type, IVec3 pos, Dir dir) { this.type = type; this.pos = pos; this.dir = dir; }
}

public enum EventType : byte { PartAdded, PartRemoved, PartChanged }
public struct Event {
	public EventType type;
	public PartId part;
	public Event(EventType type, PartId part) { this.type = type; this.part = part; }
}

public struct RayHit {
	public PartId part = 0;       // kGround if the ground was hit
	public double t = 0;          // distance along the ray, in ray-direction units
	public DVec3 point;           // ticks
	public Dir face = Dir.PosY;   // the face that was hit, as its outward direction
	public RayHit() {}
}

public sealed class Scene {
	public Scene(PartLibrary lib) { lib_ = lib; studType_ = lib.findConnectorType("pb:stud"); ground_ = flat_; }

	public PartLibrary library() => lib_;

	// ---- Queries ----
	public PlacementResult evaluate(Placement p) => evaluate(p, new PlacementOptions());
	public PartInstance? find(PartId id) => slot_.TryGetValue(id, out uint s) ? parts_[(int)s] : null;
	public bool has(PartId id) => slot_.ContainsKey(id);
	public List<PartInstance> parts() => parts_;
	public int partCount() => parts_.Count;
	public int connectionCount() => connectionCount_;
	public List<Connection> connectionsOf(PartId id) => links_.TryGetValue(id, out var v) ? v : SceneL.none;
	public bool connectorUsed(PartId id, ushort conn) {
		foreach (Connection c in connectionsOf(id))
			if ((c.a == id && c.connA == conn) || (c.b == id && c.connB == conn)) return true;
		return false;
	}
	// Every part joined to `id` through connections (not through the ground), including `id` itself.
	public List<PartId> assemblyOf(PartId id) {
		var @out = new List<PartId>();
		if (!has(id)) return @out;
		var seen = new HashSet<PartId> { id };
		@out.Add(id);
		for (int i = 0; i < @out.Count; ++i)
			foreach (Connection c in connectionsOf(@out[i])) {
				PartId other = c.a == @out[i] ? c.b : c.a;
				if (other != kGround && seen.Add(other)) @out.Add(other);
			}
		return @out;
	}

	public TickBox worldBounds(PartInstance p) => place(lib_.part(p.def).bounds, p.rot, p.pos);

	public WorldConnector worldConnector(PartInstance p, ushort conn) {
		ConnectorDef c = lib_.part(p.def).connectors[conn];
		return new WorldConnector(c.type, p.rot.apply(c.pos) + p.pos, rotate(p.rot, c.dir));
	}

	public void worldConnectors(PartInstance p, List<WorldConnector> @out) {
		PartDef d = lib_.part(p.def);
		@out.Clear();
		for (ushort i = 0; i < d.connectors.Count; ++i) @out.Add(worldConnector(p, i));
	}

	// Does any part's solid body overlap `box` (ticks)? `top`, if given, gets the highest top among them.
	public bool solidIn(TickBox box) { long top = 0; return solidIn(box, ref top); }
	public bool solidIn(TickBox box, ref long top) {
		bool hit = false;
		long cx0 = floorDiv(box.min.x, SceneL.kCell), cx1 = floorDiv(box.max.x - 1, SceneL.kCell);
		long cy0 = floorDiv(box.min.y, SceneL.kCell), cy1 = floorDiv(box.max.y - 1, SceneL.kCell);
		long cz0 = floorDiv(box.min.z, SceneL.kCell), cz1 = floorDiv(box.max.z - 1, SceneL.kCell);
		for (long x = cx0; x <= cx1; ++x)
			for (long y = cy0; y <= cy1; ++y)
				for (long z = cz0; z <= cz1; ++z) {
					if (!cells_.TryGetValue(SceneL.cellKey(x, y, z), out var list)) continue;
					foreach (BoxEntry e in list) {
						if (e.conn != kNone16 || !SceneL.overlaps(e.box, box)) continue;
						top = hit ? max(top, e.box.max.y) : e.box.max.y;
						hit = true;
					}
				}
		return hit;
	}

	public PlacementResult evaluate(Placement p, PlacementOptions opt) {
		var r = new PlacementResult();
		if (p.def >= lib_.partCount()) {
			r.reason = "unknown part";
			return r;
		}
		IReadOnlyList<PartId> ign = opt.ignore ?? Array.Empty<PartId>();
		bool ignored(PartId id) { for (int k = 0; k < ign.Count; ++k) if (ign[k] == id) return true; return false; }
		var cand = new PartInstance(0, p.def, p.frame, p.pos, p.rot);

		// Connections: each connector of the new part mates with at most one free connector facing it at the same point.
		var wcs = new List<WorldConnector>();
		worldConnectors(cand, wcs);
		for (ushort i = 0; i < wcs.Count; ++i) {
			WorldConnector wc = wcs[i];
			bool mated = false;
			if (connectors_.TryGetValue(new ConnKey(wc.pos.x, wc.pos.y, wc.pos.z, opposite(wc.dir)), out var refs))
				foreach (ConnRef @ref in refs) {
					if (ignored(@ref.part) || connectorUsed(@ref.part, @ref.conn)) continue;
					PartInstance other = parts_[(int)slot_[@ref.part]];
					ConnectionRule rule = lib_.rule(wc.type, lib_.part(other.def).connectors[@ref.conn].type);
					if (rule == null) continue;
					r.connections.Add(new Connection(0, i, @ref.part, @ref.conn, rule.kind));
					mated = true;
					break;
				}
			if (!mated && groundEnabled && studType_ != kNone16 && wc.dir == Dir.NegY && ground_.studAt(wc.pos)) {
				ConnectionRule rule = lib_.rule(wc.type, studType_);
				if (rule != null) r.connections.Add(new Connection(0, i, kGround, 0, rule.kind));
			}
		}
		bool matedWith(PartId other, ushort otherConn) {
			foreach (Connection c in r.connections)
				if (c.b == other && c.connB == otherConn) return true;
			return false;
		}
		bool ownMated(ushort conn, PartId other) {
			foreach (Connection c in r.connections)
				if (c.connA == conn && c.b == other) return true;
			return false;
		}
		void block(PartId id) {
			if (!r.blockers.Contains(id)) r.blockers.Add(id);
		}

		// Intersections. Solid boxes may not overlap. A stud's keep-out volume may reach into another part only where it
		// plugs into that part's matching anti-stud.
		var boxes = new List<BoxEntry>();
		boxesOf(cand, boxes);
		foreach (BoxEntry cb in boxes) {
			long cx0 = floorDiv(cb.box.min.x, SceneL.kCell), cx1 = floorDiv(cb.box.max.x - 1, SceneL.kCell);
			long cy0 = floorDiv(cb.box.min.y, SceneL.kCell), cy1 = floorDiv(cb.box.max.y - 1, SceneL.kCell);
			long cz0 = floorDiv(cb.box.min.z, SceneL.kCell), cz1 = floorDiv(cb.box.max.z - 1, SceneL.kCell);
			for (long x = cx0; x <= cx1; ++x)
				for (long y = cy0; y <= cy1; ++y)
					for (long z = cz0; z <= cz1; ++z) {
						if (!cells_.TryGetValue(SceneL.cellKey(x, y, z), out var list)) continue;
						foreach (BoxEntry e in list) {
							if (ignored(e.part) || !SceneL.overlaps(cb.box, e.box)) continue;
							bool candSolid = cb.conn == kNone16, otherSolid = e.conn == kNone16;
							if (candSolid && otherSolid) block(e.part);
							else if (candSolid && !matedWith(e.part, e.conn)) block(e.part);
							else if (!candSolid && otherSolid && !ownMated(cb.conn, e.part)) block(e.part);
							else if (!candSolid && !otherSolid) block(e.part);
						}
					}
			if (!groundEnabled) continue;
			if (ground_.intersects(cb.box)) {
				block(kGround);
				continue;
			}
			// The ground's own studs stick up out of it: a solid may only cover one it plugs onto.
			if (cb.conn == kNone16 && studType_ != kNone16) {
				ConnectorType st = lib_.connectorType(studType_);
				long rad = st.keepoutRadius;
				ground_.studsNear(cb.box, s => {
					var stud = new TickBox(new IVec3(s.x - rad, s.y, s.z - rad), new IVec3(s.x + rad, s.y + st.keepoutDepth, s.z + rad));
					if (!SceneL.overlaps(cb.box, stud)) return;
					foreach (Connection c in r.connections)
						if (c.b == kGround && wcs[c.connA].pos == s) return;
					block(kGround);
				});
			}
		}

		if (r.blockers.Count != 0) {
			r.reason = r.blockers.Count == 1 && r.blockers[0] == kGround ? "would go into the ground" : "would intersect another part";
		} else if (opt.requireConnection && r.connections.Count == 0) {
			r.reason = "not connected to anything";
		} else {
			r.valid = true;
		}
		return r;
	}

	// Nearest part face or ground hit along a ray (origin and direction in ticks), no further than maxT (in the units of
	// `dir`: ticks for a unit direction). Ignores parts in `ignore`. Give a maxT whenever the ground is big: a ray that
	// misses a survival world's terrain otherwise walks a long way through it.
	public bool raycast(DVec3 o, DVec3 d, ref RayHit hit, IReadOnlyList<PartId> ignore = null, double maxT = double.PositiveInfinity) {
		double best = maxT;
		bool found = false;
		RayHit h = hit;
		void test(TickBox b, PartId id) {
			double t0 = 0, t1 = best;
			int axis = -1;
			bool negSide = false;
			double O0 = o.x, O1 = o.y, O2 = o.z, D0 = d.x, D1 = d.y, D2 = d.z;
			for (int k = 0; k < 3; ++k) {
				double Ok = k == 0 ? O0 : k == 1 ? O1 : O2, Dk = k == 0 ? D0 : k == 1 ? D1 : D2;
				double lo = k == 0 ? b.min.x : k == 1 ? b.min.y : b.min.z, hi = k == 0 ? b.max.x : k == 1 ? b.max.y : b.max.z;
				if (fabs(Dk) < 1e-12) {
					if (Ok < lo || Ok > hi) return;
					continue;
				}
				double a = (lo - Ok) / Dk, c = (hi - Ok) / Dk;
				bool enterLow = a < c;  // entering through the low face
				if (!enterLow) (a, c) = (c, a);
				if (a > t0) { t0 = a; axis = k; negSide = enterLow; }
				if (c < t1) t1 = c;
				if (t0 > t1) return;
			}
			if (axis < 0 || t0 >= best) return;  // started inside, or not nearer
			best = t0;
			found = true;
			h.part = id;
			h.t = t0;
			h.face = axis == 0 ? (negSide ? Dir.NegX : Dir.PosX) : axis == 1 ? (negSide ? Dir.NegY : Dir.PosY) : (negSide ? Dir.NegZ : Dir.PosZ);
		}
		foreach (PartInstance p in parts_) {
			if (ignore != null && ignore.Contains(p.id)) continue;
			TickBox wb = worldBounds(p);
			// Cheap reject with the whole part before testing its solids.
			double save = best;
			bool saveFound = found;
			RayHit saveHit = h;
			test(wb, p.id);
			if (!found || h.part != p.id) continue;
			best = save;
			found = saveFound;
			h = saveHit;
			foreach (TickBox s in lib_.part(p.def).solids) test(place(s, p.rot, p.pos), p.id);
		}
		if (groundEnabled) {
			double t = 0;
			Dir face = Dir.PosY;
			if (ground_.raycast(o, d, best, ref t, ref face) && t < best) {
				best = t;
				found = true;
				h.part = kGround;
				h.t = t;
				h.face = face;
			}
		}
		if (found) h.point = new DVec3(o.x + d.x * h.t, o.y + d.y * h.t, o.z + d.z * h.t);
		hit = h;
		return found;
	}

	// Stable fingerprint of the construction: the same parts and connections give the same hash, whatever order they
	// were added in. The id counter is not included, so undoing everything gets back the starting hash.
	public ulong stateHash() {
		var f = new SceneL.Fnv();
		var sorted = new List<PartInstance>(parts_);
		sorted.Sort((a, b) => a.id.CompareTo(b.id));  // ids are unique, so any sort gives this order
		foreach (PartInstance p in sorted) {
			f.i64(p.id);
			f.str(lib_.part(p.def).id);
			f.i64(p.frame);
			f.i64(p.pos.x); f.i64(p.pos.y); f.i64(p.pos.z);
			f.i64(p.rot.index());
			f.str(lib_.color(p.color).id);
			f.str(lib_.material(p.material).id);
			f.i64(p.flags);
		}
		var conns = new List<(long, long, long, long)>();
		foreach (var (id, list) in links_)
			foreach (Connection c in list)
				if (c.a == id) {  // each connection once, written the same way whichever end was placed first
					if (c.b != kGround && c.b < c.a) conns.Add((c.b, c.connB, c.a, c.connA));
					else conns.Add((c.a, c.connA, c.b, c.connB));
				}
		conns.Sort();  // equal entries are identical, so any sort gives this order
		foreach (var c in conns) { f.i64(c.Item1); f.i64(c.Item2); f.i64(c.Item3); f.i64(c.Item4); }
		return f.h;
	}

	// ---- Low-level edits (commands use these) ----
	public PartId allocateId() => nextId_++;
	public PartId nextId() => nextId_;
	public void setNextId(PartId id) { nextId_ = id; }
	// Adds a part (its id must be non-zero and unused) and the connections evaluate() finds. Returns false, changing
	// nothing, if the placement is invalid under `opt`.
	public bool addPart(PartInstance p, PlacementOptions opt) { string reason = null; return addPart(p, opt, ref reason); }
	public bool addPart(PartInstance p, PlacementOptions opt, ref string reason) {
		if (p.id == kGround || slot_.ContainsKey(p.id)) {
			reason = "part id is zero or already in use";
			return false;
		}
		if (p.def >= lib_.partCount() || p.color >= lib_.colorCount() || p.material >= lib_.materialCount()) {
			reason = "unknown part, colour or material";
			return false;
		}
		PlacementResult r = evaluate(new Placement(p.def, p.frame, p.pos, p.rot), opt);
		if (!r.valid) {
			reason = r.reason;
			return false;
		}
		slot_[p.id] = (uint)parts_.Count;
		parts_.Add(p);
		index(p);
		foreach (Connection c0 in r.connections) {
			Connection c = c0;
			c.a = p.id;
			links(p.id).Add(c);
			if (c.b != kGround) links(c.b).Add(c);
			++connectionCount_;
		}
		if (p.id >= nextId_) nextId_ = p.id + 1;
		events_.Add(new Event(EventType.PartAdded, p.id));
		return true;
	}
	public bool removePart(PartId id) { PartInstance removed = default; return removePart(id, ref removed); }
	public bool removePart(PartId id, ref PartInstance removed) {
		if (!slot_.TryGetValue(id, out uint s)) return false;
		PartInstance p = parts_[(int)s];
		removed = p;
		if (links_.TryGetValue(id, out var mine)) {
			foreach (Connection c in mine) {
				PartId other = c.a == id ? c.b : c.a;
				if (other != kGround && links_.TryGetValue(other, out var v)) {
					v.RemoveAll(o => o.a == id || o.b == id);
					if (v.Count == 0) links_.Remove(other);
				}
				--connectionCount_;
			}
			links_.Remove(id);
		}
		unindex(p);
		slot_.Remove(id);
		if (s != parts_.Count - 1) {
			parts_[(int)s] = parts_[parts_.Count - 1];
			slot_[parts_[(int)s].id] = s;
		}
		parts_.RemoveAt(parts_.Count - 1);
		events_.Add(new Event(EventType.PartRemoved, id));
		return true;
	}
	public bool setColor(PartId id, ColorIndex c) {
		if (!slot_.TryGetValue(id, out uint s) || c >= lib_.colorCount()) return false;
		PartInstance p = parts_[(int)s];
		p.color = c;
		parts_[(int)s] = p;
		events_.Add(new Event(EventType.PartChanged, id));
		return true;
	}
	public void clear() {
		foreach (PartInstance p in parts_) events_.Add(new Event(EventType.PartRemoved, p.id));
		parts_.Clear();
		slot_.Clear();
		links_.Clear();
		connectors_.Clear();
		cells_.Clear();
		connectionCount_ = 0;
		nextId_ = 1;
	}

	public List<Event> takeEvents() {
		var @out = events_;
		events_ = new List<Event>();
		return @out;
	}
	// Lets a command that fails part-way withdraw the events of the edits it rolled back.
	public int eventMark() => events_.Count;
	public void dropEventsSince(int mark) { if (mark < events_.Count) events_.RemoveRange(mark, events_.Count - mark); }

	// Rules
	public bool groundEnabled = true;  // parts stand on (and plug into) the ground
	// The ground: a flat studded plate at y = 0 unless set (a survival world sets its terrain). Not owned.
	public void setGround(Ground g) { ground_ = g ?? flat_; }
	public Ground ground() => ground_;

	struct BoxEntry {
		public PartId part;
		public TickBox box;
		public ushort conn;  // kNone16 for a solid box; else the stud whose keep-out volume this is
		public BoxEntry(PartId part, TickBox box, ushort conn) { this.part = part; this.box = box; this.conn = conn; }
	}
	record struct ConnKey(long x, long y, long z, Dir dir);
	struct ConnRef {
		public PartId part;
		public ushort conn;
		public ConnRef(PartId part, ushort conn) { this.part = part; this.conn = conn; }
	}

	List<Connection> links(PartId id) {
		if (!links_.TryGetValue(id, out var v)) links_[id] = v = new List<Connection>();
		return v;
	}

	void index(PartInstance p) {
		PartDef d = lib_.part(p.def);
		for (ushort i = 0; i < d.connectors.Count; ++i) {
			WorldConnector wc = worldConnector(p, i);
			var key = new ConnKey(wc.pos.x, wc.pos.y, wc.pos.z, wc.dir);
			if (!connectors_.TryGetValue(key, out var v)) connectors_[key] = v = new List<ConnRef>();
			v.Add(new ConnRef(p.id, i));
		}
		var boxes = new List<BoxEntry>();
		boxesOf(p, boxes);
		foreach (BoxEntry b in boxes)
			forCells(b.box, key => {
				if (!cells_.TryGetValue(key, out var v)) cells_[key] = v = new List<BoxEntry>();
				v.Add(b);
			});
	}

	void unindex(PartInstance p) {
		PartDef d = lib_.part(p.def);
		for (ushort i = 0; i < d.connectors.Count; ++i) {
			WorldConnector wc = worldConnector(p, i);
			var key = new ConnKey(wc.pos.x, wc.pos.y, wc.pos.z, wc.dir);
			if (!connectors_.TryGetValue(key, out var v)) continue;
			ushort ci = i;
			v.RemoveAll(r => r.part == p.id && r.conn == ci);
			if (v.Count == 0) connectors_.Remove(key);
		}
		var boxes = new List<BoxEntry>();
		boxesOf(p, boxes);
		foreach (BoxEntry b in boxes)
			forCells(b.box, key => {
				if (!cells_.TryGetValue(key, out var v)) return;
				v.RemoveAll(e => e.part == p.id);
				if (v.Count == 0) cells_.Remove(key);
			});
	}

	void boxesOf(PartInstance p, List<BoxEntry> @out) {
		PartDef d = lib_.part(p.def);
		@out.Clear();
		foreach (TickBox s in d.solids) @out.Add(new BoxEntry(p.id, place(s, p.rot, p.pos), kNone16));
		for (ushort i = 0; i < d.connectors.Count; ++i) {
			ConnectorType t = lib_.connectorType(d.connectors[i].type);
			if (t.keepoutDepth <= 0) continue;
			WorldConnector wc = worldConnector(p, i);
			@out.Add(new BoxEntry(p.id, SceneL.keepoutBox(wc.pos, wc.dir, t.keepoutRadius, t.keepoutDepth), i));
		}
	}

	static void forCells(TickBox b, Action<ulong> f) {
		for (long x = floorDiv(b.min.x, SceneL.kCell); x <= floorDiv(b.max.x - 1, SceneL.kCell); ++x)
			for (long y = floorDiv(b.min.y, SceneL.kCell); y <= floorDiv(b.max.y - 1, SceneL.kCell); ++y)
				for (long z = floorDiv(b.min.z, SceneL.kCell); z <= floorDiv(b.max.z - 1, SceneL.kCell); ++z) f(SceneL.cellKey(x, y, z));
	}

	readonly PartLibrary lib_;
	readonly ConnTypeIndex studType_ = kNone16;
	readonly List<PartInstance> parts_ = new();
	readonly Dictionary<PartId, uint> slot_ = new();
	readonly Dictionary<PartId, List<Connection>> links_ = new();  // both ends of each connection
	int connectionCount_ = 0;
	readonly Dictionary<ConnKey, List<ConnRef>> connectors_ = new();
	readonly Dictionary<ulong, List<BoxEntry>> cells_ = new();
	List<Event> events_ = new();
	PartId nextId_ = 1;
	readonly FlatGround flat_ = new FlatGround();
	Ground ground_;
}

static class SceneL {
	public const long kCell = 80;  // spatial hash cell: 8 x 8 studs, 20 plates
	public static readonly List<Connection> none = new();

	public static bool overlaps(TickBox a, TickBox b) =>
		a.min.x < b.max.x && b.min.x < a.max.x && a.min.y < b.max.y && b.min.y < a.max.y && a.min.z < b.max.z && b.min.z < a.max.z;

	public static ulong cellKey(long x, long y, long z) {
		const ulong m = 0x1FFFFF;  // 21 bits each: +-1 million cells (+-24 km) per axis
		return (((ulong)x & m) << 42) | (((ulong)y & m) << 21) | ((ulong)z & m);
	}

	// The volume a connector pushes into a mating part: `depth` ticks along its direction, `radius` ticks around it.
	public static TickBox keepoutBox(IVec3 pos, Dir dir, int radius, int depth) {
		IVec3 v = dirVector(dir);
		var b = new TickBox(pos - new IVec3(radius, radius, radius), pos + new IVec3(radius, radius, radius));
		void axis(long d, long p, ref long lo, ref long hi) {
			if (d > 0) { lo = p; hi = p + depth; }
			else if (d < 0) { lo = p - depth; hi = p; }
		}
		axis(v.x, pos.x, ref b.min.x, ref b.max.x);
		axis(v.y, pos.y, ref b.min.y, ref b.max.y);
		axis(v.z, pos.z, ref b.min.z, ref b.max.z);
		return b;
	}

	// FNV-1a over the bytes the C++ hashes (little-endian int64s, and strings as their length then UTF-8 bytes).
	public sealed class Fnv {
		public ulong h = 0xcbf29ce484222325ul;
		public void @byte(byte b) { h ^= b; h *= 0x100000001b3ul; }
		public void i64(long v) { for (int i = 0; i < 8; ++i) @byte((byte)((ulong)v >> (8 * i))); }
		public void str(string s) {
			byte[] b = System.Text.Encoding.UTF8.GetBytes(s);
			i64(b.Length);
			foreach (byte x in b) @byte(x);
		}
	}
}
