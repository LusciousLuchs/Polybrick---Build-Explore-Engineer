// core/parts/PartLibrary.hpp, .cpp: the part library: connector types and rules, materials, colours and part
// definitions, loaded from a data pack. See docs/ARCHITECTURE.md, section 2. Read-only once loaded; construction data
// refers to it by index at runtime and by id string in saved files.
namespace PolyBrick;

// A connector's outward direction: one of the six axis directions.
public enum Dir : byte { PosX, NegX, PosY, NegY, PosZ, NegZ }

public enum JointKind : byte { Rigid, Revolute, Prismatic, Spherical }

public static partial class G {
	public const PartIndex kNoPart = 0xFFFFFFFFu;
	public const ushort kNone16 = 0xFFFF;

	public static IVec3 dirVector(Dir d) {
		switch (d) {
			case Dir.PosX: return new IVec3(1, 0, 0);
			case Dir.NegX: return new IVec3(-1, 0, 0);
			case Dir.PosY: return new IVec3(0, 1, 0);
			case Dir.NegY: return new IVec3(0, -1, 0);
			case Dir.PosZ: return new IVec3(0, 0, 1);
			case Dir.NegZ: return new IVec3(0, 0, -1);
		}
		return new IVec3(0, 1, 0);
	}
	public static Dir dirFromVector(IVec3 v) {
		if (v.x > 0) return Dir.PosX;
		if (v.x < 0) return Dir.NegX;
		if (v.y > 0) return Dir.PosY;
		if (v.y < 0) return Dir.NegY;
		if (v.z > 0) return Dir.PosZ;
		return Dir.NegZ;
	}
	public static Dir opposite(Dir d) => (Dir)((int)d ^ 1);
	public static Dir rotate(Orientation o, Dir d) => dirFromVector(o.apply(dirVector(d)));
	public static string dirName(Dir d) => PartLibraryL.dirNames[(int)d];   // "+x", "-y", ...
}

public struct ConnectorType {
	public string id, name;
	public int keepoutRadius;  // ticks: the solid volume a connector of this type pushes into a mating part (a stud)
	public int keepoutDepth;
	public ConnectorType() { id = ""; name = ""; keepoutRadius = 0; keepoutDepth = 0; }
}

public sealed class ConnectionRule {
	public ConnTypeIndex a = 0, b = 0;
	public JointKind kind = JointKind.Rigid;
	public float strength = 1.0f;
}

public struct ConnectorDef {
	public ConnTypeIndex type;
	public IVec3 pos;               // ticks, part-local; a stud's is the centre of its base
	public Dir dir;                 // pointing out of the part
	public ushort length;
	public ConnectorDef() { type = 0; pos = default; dir = Dir.PosY; length = 0; }
}

public struct ColorDef {
	public string id, name;
	public byte r, g, b;
	public ColorDef() { id = ""; name = ""; r = 255; g = 255; b = 255; }
}

public struct MaterialDef {
	public string id, name;
	public float density, friction, strength;
	public float roughness, metallic, opacity;
	// Natural materials (wood, stone, metal) show their own colour and can't be painted.
	public bool paintable;
	public byte r, g, b;
	public MaterialDef() {
		id = ""; name = "";
		density = 1; friction = 0.4f; strength = 1;
		roughness = 0.3f; metallic = 0; opacity = 1;
		paintable = true;
		r = 200; g = 200; b = 200;
	}
}

public sealed class PaletteDef {
	public string id = "";
	public List<ColorIndex> colors = new();
}

// An extra mesh drawn with a part in a fixed colour (a sail's cloth, iron fittings), shown always or only in one of
// the part's states.
public struct MeshLayer {
	public string mesh, meshFar;              // paths relative to the game root
	public byte r, g, b;
	public int when;                          // index into PartDef.states; -1: in every state
	public MeshLayer() { mesh = ""; meshFar = ""; r = 255; g = 255; b = 255; when = -1; }
}

// What a part does beyond being built with, for the game that uses it: "rudder", "oar", "sail", "anchor" (boats; see
// src/survival/Vessel.hpp). Empty for ordinary bricks.
public struct PartFunction {
	public string kind;
	public DVec3 a, b;                       // ticks, part-local: points that matter to the kind
	public float area;                       // square metres
	public float length;                     // metres
	public PartFunction() { kind = ""; a = default; b = default; area = 0; length = 0; }
}

public sealed class PartDef {
	public string id = "", name = "", category = "", description = "";
	public List<string> tags = new();
	public TickBox bounds;                         // ticks, part-local, from the origin
	public List<ConnectorDef> connectors = new();
	public List<TickBox> solids = new();           // collision boxes, ticks, part-local
	public string mesh = "", meshFar = "";         // paths relative to the game root
	public List<MeshLayer> layers = new();         // more meshes in fixed colours
	public List<string> states = new();            // looks it can switch between (a sail: furled, set); first is the default
	public PartFunction function = new PartFunction();
	public float massGrams = 0;
	public List<MaterialIndex> materials = new();  // allowed; first is the default
	public List<ColorIndex> colors = new();        // allowed
	public int strength = 1;
	public PartIndex mirror = kNoPart;
}

public sealed class PartLibrary {
	// Loads a data pack folder: connectors.json, materials.json, colors.json and every parts/*.json.
	// Returns false and describes every problem in `errors` (one per line) if anything is invalid.
	public bool loadPack(string dir, ref string errors) {
		int before = errors.Length;
		loadConnectors(dir + "/connectors.json", ref errors);
		loadMaterials(dir + "/materials.json", ref errors);
		loadColors(dir + "/colors.json", ref errors);
		if (errors.Length != before) return false;  // parts refer to all three

		var files = new List<string>();
		if (!G.files.isDir(dir + "/parts")) errors += dir + "/parts: No such file or directory\n";
		else
			foreach (string n in G.files.list(dir + "/parts", ".json")) files.Add(dir + "/parts/" + n);
		sort(files, (a, b) => string.CompareOrdinal(a, b) < 0);  // load order, and so part indexes, never depend on the file system
		var mirrors = new List<string>();
		foreach (string f in files) loadParts(f, ref errors, mirrors);

		for (int i = 0; i < parts_.Count; ++i) {
			PartIndex m = empty(mirrors[i]) ? (PartIndex)i : findPart(mirrors[i]);
			if (m == kNoPart) errors += parts_[i].id + ": mirror part \"" + mirrors[i] + "\" does not exist\n";
			parts_[i].mirror = m;
		}
		if (parts_.Count == 0 && errors.Length == before) errors += dir + ": no parts found\n";
		return errors.Length == before;
	}

	public int partCount() => parts_.Count;
	public PartDef part(PartIndex i) => parts_[(int)i];
	public List<PartDef> parts() => parts_;
	public PartIndex findPart(string id) => partIds_.TryGetValue(id ?? "", out PartIndex v) ? v : kNoPart;

	public int connectorTypeCount() => connTypes_.Count;
	public ConnectorType connectorType(ConnTypeIndex i) => connTypes_[i];
	public ConnTypeIndex findConnectorType(string id) => connIds_.TryGetValue(id ?? "", out ConnTypeIndex v) ? v : kNone16;
	// The rule that joins connectors of types a and b, in either order, or null.
	public ConnectionRule rule(ConnTypeIndex a, ConnTypeIndex b) {
		foreach (ConnectionRule r in rules_)
			if ((r.a == a && r.b == b) || (r.a == b && r.b == a)) return r;
		return null;
	}

	public int colorCount() => colors_.Count;
	public ColorDef color(ColorIndex i) => colors_[i];
	public ColorIndex findColor(string id) => colorIds_.TryGetValue(id ?? "", out ColorIndex v) ? v : kNone16;

	public int materialCount() => materials_.Count;
	public MaterialDef material(MaterialIndex i) => materials_[i];
	public MaterialIndex findMaterial(string id) => materialIds_.TryGetValue(id ?? "", out MaterialIndex v) ? v : kNone16;

	// Categories in the order parts first use them.
	public List<string> categories() => categories_;

	bool loadConnectors(string path, ref string errors) {
		var doc = new json.Document();
		if (!doc.loadFile(path, ref errors)) return false;
		json.Value root = doc.root();
		if (!PartLibraryL.checkHeader(root, "polybrick.connectors", path, ref errors)) return false;
		bool ok = true;
		foreach (json.Value t in root.get("types").items()) {
			var ct = new ConnectorType();
			ct.id = t.str("id");
			ct.name = t.str("name", ct.id);
			json.Value k = t.get("keepout");
			ct.keepoutRadius = (int)k.integer("radius", 0);
			ct.keepoutDepth = (int)k.integer("depth", 0);
			if (empty(ct.id) || connIds_.ContainsKey(ct.id)) {
				errors += path + ": connector type with a missing or repeated id \"" + ct.id + "\"\n";
				ok = false;
				continue;
			}
			connIds_[ct.id] = (ConnTypeIndex)connTypes_.Count;
			connTypes_.Add(ct);
		}
		foreach (json.Value r in root.get("rules").items()) {
			var rule = new ConnectionRule();
			rule.a = findConnectorType(r.str("a"));
			rule.b = findConnectorType(r.str("b"));
			rule.strength = (float)r.number("strength", 1.0);
			if (rule.a == kNone16 || rule.b == kNone16 || !PartLibraryL.parseJoint(r.str("joint"), ref rule.kind)) {
				errors += path + ": rule " + r.str("a") + " + " + r.str("b") + " names an unknown type or joint\n";
				ok = false;
				continue;
			}
			rules_.Add(rule);
		}
		return ok;
	}

	bool loadMaterials(string path, ref string errors) {
		var doc = new json.Document();
		if (!doc.loadFile(path, ref errors)) return false;
		json.Value root = doc.root();
		if (!PartLibraryL.checkHeader(root, "polybrick.materials", path, ref errors)) return false;
		bool ok = true;
		foreach (json.Value m in root.get("materials").items()) {
			var md = new MaterialDef();
			md.id = m.str("id");
			md.name = m.str("name", md.id);
			md.density = (float)m.number("density", 1);
			md.friction = (float)m.number("friction", 0.4);
			md.strength = (float)m.number("strength", 1);
			json.Value r = m.get("render");
			md.roughness = (float)r.number("roughness", 0.3);
			md.metallic = (float)r.number("metallic", 0);
			md.opacity = (float)r.number("opacity", 1);
			md.paintable = m.get("paintable").asBool(true);
			long[] rgb = { 200, 200, 200 };
			if (m.get("color").exists() && !m.get("color").ints(rgb, 3)) {
				errors += path + ": material " + md.id + ": color must be [r, g, b]\n";
				ok = false;
			}
			md.r = (byte)clamp(rgb[0], 0L, 255L);
			md.g = (byte)clamp(rgb[1], 0L, 255L);
			md.b = (byte)clamp(rgb[2], 0L, 255L);
			if (empty(md.id) || materialIds_.ContainsKey(md.id)) {
				errors += path + ": material with a missing or repeated id \"" + md.id + "\"\n";
				ok = false;
				continue;
			}
			materialIds_[md.id] = (MaterialIndex)materials_.Count;
			materials_.Add(md);
		}
		return ok;
	}

	bool loadColors(string path, ref string errors) {
		var doc = new json.Document();
		if (!doc.loadFile(path, ref errors)) return false;
		json.Value root = doc.root();
		if (!PartLibraryL.checkHeader(root, "polybrick.colors", path, ref errors)) return false;
		bool ok = true;
		foreach (json.Value c in root.get("colors").items()) {
			var cd = new ColorDef();
			cd.id = c.str("id");
			cd.name = c.str("name", cd.id);
			if (empty(cd.id) || colorIds_.ContainsKey(cd.id) || !PartLibraryL.parseHexColor(c.str("rgb"), ref cd.r, ref cd.g, ref cd.b)) {
				errors += path + ": colour \"" + cd.id + "\" has a missing or repeated id, or an rgb that is not #rrggbb\n";
				ok = false;
				continue;
			}
			colorIds_[cd.id] = (ColorIndex)colors_.Count;
			colors_.Add(cd);
		}
		foreach (json.Value p in root.get("palettes").items()) {
			var pd = new PaletteDef();
			pd.id = p.str("id");
			foreach (json.Value c in p.get("colors").items()) {
				ColorIndex ci = findColor(c.asString());
				if (ci == kNone16) {
					errors += path + ": palette " + pd.id + " names unknown colour \"" + c.asString() + "\"\n";
					ok = false;
				} else {
					pd.colors.Add(ci);
				}
			}
			palettes_.Add(pd);
		}
		return ok;
	}

	bool loadParts(string path, ref string errors, List<string> mirrors) {
		var doc = new json.Document();
		if (!doc.loadFile(path, ref errors)) return false;
		json.Value root = doc.root();
		if (!PartLibraryL.checkHeader(root, "polybrick.parts", path, ref errors)) return false;
		bool ok = true;
		foreach (json.Value p in root.get("parts").items()) {
			var d = new PartDef();
			d.id = p.str("id");
			string where = path + ": part \"" + d.id + "\": ";
			string errs = errors;
			int before = errs.Length;
			void fail(string msg) { errs += where + msg + "\n"; }

			if (empty(d.id) || find(d.id, ':') == -1) fail("id must be namespaced, like pb:brick_2x4");
			if (partIds_.ContainsKey(d.id)) fail("repeated id");
			d.name = p.str("name", d.id);
			d.category = p.str("category", "Other");
			d.description = p.str("description");
			foreach (json.Value t in p.get("tags").items()) d.tags.Add(t.asString());

			IVec3 size = default;
			if (!p.get("size").vec3(ref size) || size.x <= 0 || size.y <= 0 || size.z <= 0) fail("size must be three positive integers");
			d.bounds = new TickBox(new IVec3(0, 0, 0), size);

			foreach (json.Value s in p.get("solids").items()) {
				var v = new long[6];
				if (!s.ints(v, 6)) {
					fail("each solid must be six integers: min x, y, z, max x, y, z");
					continue;
				}
				var b = new TickBox(new IVec3(v[0], v[1], v[2]), new IVec3(v[3], v[4], v[5]));
				if (b.min.x >= b.max.x || b.min.y >= b.max.y || b.min.z >= b.max.z || !PartLibraryL.contains(d.bounds, b))
					fail("a solid box is empty or sticks out of the part's size");
				d.solids.Add(b);
			}
			if (d.solids.Count == 0) fail("needs at least one solid box");

			foreach (json.Value c in p.get("connectors").items()) {
				var cd = new ConnectorDef();
				cd.type = findConnectorType(c.str("type"));
				if (cd.type == kNone16) fail("connector type \"" + c.str("type") + "\" does not exist");
				if (!c.get("pos").vec3(ref cd.pos) || !PartLibraryL.inside(d.bounds, cd.pos)) fail("a connector position is missing or outside the part");
				if (!PartLibraryL.parseDir(c.str("dir"), ref cd.dir)) fail("a connector dir must be one of +x -x +y -y +z -z");
				cd.length = (ushort)c.integer("length", 0);
				d.connectors.Add(cd);
			}

			d.mesh = p.str("mesh");
			d.meshFar = p.str("mesh_far", d.mesh);
			if (empty(d.mesh)) fail("needs a mesh");
			foreach (json.Value st in p.get("states").items()) d.states.Add(st.asString());
			foreach (json.Value l in p.get("layers").items()) {
				var ml = new MeshLayer();
				ml.mesh = l.str("mesh");
				ml.meshFar = l.str("mesh_far", ml.mesh);
				if (empty(ml.mesh)) fail("a layer needs a mesh");
				long[] rgb = { 255, 255, 255 };
				if (l.get("color").exists() && !l.get("color").ints(rgb, 3)) fail("a layer's color must be three integers");
				ml.r = (byte)clamp(rgb[0], 0L, 255L);
				ml.g = (byte)clamp(rgb[1], 0L, 255L);
				ml.b = (byte)clamp(rgb[2], 0L, 255L);
				string when = l.str("when");
				if (!empty(when)) {
					int it = d.states.IndexOf(when);
					if (it < 0) fail("a layer shows in state \"" + when + "\", which the part doesn't list in states");
					else ml.when = it;
				}
				d.layers.Add(ml);
			}
			json.Value fn = p.get("function");
			if (fn.exists()) {
				d.function.kind = fn.str("kind");
				if (empty(d.function.kind)) fail("a function needs a kind");
				void point(string key, ref DVec3 @out) {
					json.Value v = fn.get(key);
					if (!v.exists()) return;
					var xyz = new double[3];
					int n = 0;
					foreach (json.Value c in v.items())
						if (n < 3) xyz[n++] = c.asNumber(0);
					if (n != 3) fail("function." + key + " must be three numbers");
					else @out = new DVec3(xyz[0], xyz[1], xyz[2]);
				}
				point("a", ref d.function.a);
				point("b", ref d.function.b);
				d.function.area = (float)fn.number("area", 0);
				d.function.length = (float)fn.number("length", 0);
			}
			d.massGrams = (float)p.number("mass_g", 0);
			if (d.massGrams <= 0) fail("mass_g must be positive");
			foreach (json.Value m in p.get("materials").items()) {
				MaterialIndex mi = findMaterial(m.asString());
				if (mi == kNone16) fail("material \"" + m.asString() + "\" does not exist");
				else d.materials.Add(mi);
			}
			if (d.materials.Count == 0) fail("needs at least one material");

			json.Value colors = p.get("colors");
			if (colors.isString()) {
				PaletteDef it = palettes_.Find(pd => pd.id == colors.asString());
				if (it == null) fail("palette \"" + colors.asString() + "\" does not exist");
				else d.colors = new List<ColorIndex>(it.colors);
			} else {
				foreach (json.Value c in colors.items()) {
					ColorIndex ci = findColor(c.asString());
					if (ci == kNone16) fail("colour \"" + c.asString() + "\" does not exist");
					else d.colors.Add(ci);
				}
			}
			if (d.colors.Count == 0) fail("needs at least one colour");
			d.strength = (int)p.integer("strength", 1);

			errors = errs;
			if (errors.Length != before) {
				ok = false;
				continue;
			}
			if (!categories_.Contains(d.category)) categories_.Add(d.category);
			partIds_[d.id] = (PartIndex)parts_.Count;
			mirrors.Add(p.str("mirror"));
			parts_.Add(d);
		}
		return ok;
	}

	readonly List<ConnectorType> connTypes_ = new();
	readonly List<ConnectionRule> rules_ = new();
	readonly List<MaterialDef> materials_ = new();
	readonly List<ColorDef> colors_ = new();
	readonly List<PaletteDef> palettes_ = new();
	readonly List<PartDef> parts_ = new();
	readonly List<string> categories_ = new();
	readonly Dictionary<string, PartIndex> partIds_ = new();
	readonly Dictionary<string, ConnTypeIndex> connIds_ = new();
	readonly Dictionary<string, ColorIndex> colorIds_ = new();
	readonly Dictionary<string, MaterialIndex> materialIds_ = new();
}

// File-local in the C++ (PartLibrary.cpp's anonymous namespace); internal here because G.dirName uses the names too.
static class PartLibraryL {
	public static readonly string[] dirNames = { "+x", "-x", "+y", "-y", "+z", "-z" };

	public static bool parseDir(string s, ref Dir @out) {
		for (int i = 0; i < 6; ++i)
			if (s == dirNames[i]) {
				@out = (Dir)i;
				return true;
			}
		return false;
	}

	public static bool parseJoint(string s, ref JointKind @out) {
		if (s == "rigid") @out = JointKind.Rigid;
		else if (s == "revolute") @out = JointKind.Revolute;
		else if (s == "prismatic") @out = JointKind.Prismatic;
		else if (s == "spherical") @out = JointKind.Spherical;
		else return false;
		return true;
	}

	public static bool parseHexColor(string s, ref byte r, ref byte g, ref byte b) {
		if (s.Length != 7 || s[0] != '#') return false;
		static int hex(char c) {
			if (c >= '0' && c <= '9') return c - '0';
			if (c >= 'a' && c <= 'f') return c - 'a' + 10;
			if (c >= 'A' && c <= 'F') return c - 'A' + 10;
			return -1;
		}
		var v = new int[6];
		for (int i = 0; i < 6; ++i)
			if ((v[i] = hex(s[i + 1])) < 0) return false;
		r = (byte)(v[0] * 16 + v[1]);
		g = (byte)(v[2] * 16 + v[3]);
		b = (byte)(v[4] * 16 + v[5]);
		return true;
	}

	public static bool inside(TickBox outer, IVec3 p) =>
		p.x >= outer.min.x && p.x <= outer.max.x && p.y >= outer.min.y && p.y <= outer.max.y && p.z >= outer.min.z && p.z <= outer.max.z;
	public static bool contains(TickBox outer, TickBox b) => inside(outer, b.min) && inside(outer, b.max);

	// Checks a file's "format" and "version" header.
	public static bool checkHeader(json.Value root, string format, string path, ref string errors) {
		if (root.str("format") != format) {
			errors += path + ": expected \"format\": \"" + format + "\"\n";
			return false;
		}
		if (root.integer("version", 0) != 1) {
			errors += path + ": unsupported version (this build reads version 1)\n";
			return false;
		}
		return true;
	}
}
