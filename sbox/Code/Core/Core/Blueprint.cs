// src/core/blueprint/Blueprint.hpp/.cpp. Blueprints: saved constructions, in the versioned JSON format of
// docs/ARCHITECTURE.md, section 5.
//
// Version 1 stores metadata, id tables, parts (id, part, frame, position, orientation, colour, material), one frame,
// the connections (written for tools and later versions; connections are re-found from geometry on load), and
// "sections" for later systems. Sections and parts this build doesn't know are carried through unchanged.
namespace PolyBrick;

public sealed class BlueprintMeta {
	public string name = "", author = "", category = "", description = "", created = "";
	public List<string> tags = new();
}

// A part whose id the loaded library doesn't have (for example, from an uninstalled mod).
// Kept exactly as saved, so saving the blueprint again doesn't lose it.
public sealed class MissingPart {
	public string partId = "", colorId = "", materialId = "";
	public long[] row = new long[9];  // the saved row: id, part, frame, x, y, z, orientation, colour, material
}

public sealed class Blueprint {
	public BlueprintMeta meta = new();
	public string game = "0.1.0";
	public List<PartInstance> parts = new();     // positions in ticks, ids as saved
	public List<MissingPart> missing = new();
	public string sectionsJson = "{}";           // the "sections" object, as JSON text
}

public static partial class G {
	public const int kBlueprintVersion = 1;

	// Copies parts from a scene (all of them if `ids` is empty), ordered by id.
	public static Blueprint blueprintFromScene(Scene scene, IReadOnlyList<PartId> ids, BlueprintMeta meta) {
		var bp = new Blueprint { meta = meta };
		if (ids == null || ids.Count == 0) {
			bp.parts = new List<PartInstance>(scene.parts());
		} else {
			foreach (PartId id in ids) {
				PartInstance? p = scene.find(id);
				if (p != null) bp.parts.Add(p.Value);
			}
		}
		sort(bp.parts, (a, b) => a.id < b.id);
		return bp;
	}

	// Writes and reads blueprint text. Writing the result of a read gives back the same bytes.
	public static string writeBlueprint(Blueprint bp, PartLibrary lib) {
		// Rows in id order; missing parts keep their saved ids and slot in among the others.
		BlueprintL.Table parts = new(), colors = new(), materials = new();
		var rows = new List<long[]>();
		foreach (PartInstance p in bp.parts)
			rows.Add(new long[] { p.id, parts.add(lib.part(p.def).id), p.frame, p.pos.x, p.pos.y, p.pos.z, p.rot.index(),
			                      colors.add(lib.color(p.color).id), materials.add(lib.material(p.material).id) });
		foreach (MissingPart m in bp.missing) {
			var r = (long[])m.row.Clone();
			r[1] = parts.add(m.partId);
			r[7] = colors.add(m.colorId);
			r[8] = materials.add(m.materialId);
			rows.Add(r);
		}
		sort(rows, (a, b) => a[0] < b[0]);

		// Connections among the saved parts, recomputed from geometry in a scratch scene.
		var scratch = new Scene(lib);
		var loose = new PlacementOptions { requireConnection = false };
		foreach (PartInstance p in bp.parts) scratch.addPart(p, loose);
		var conns = new List<(long, long, long, long)>();
		foreach (PartInstance p in bp.parts)
			foreach (Connection c in scratch.connectionsOf(p.id))
				if (c.a == p.id) conns.Add((c.a, c.connA, c.b, c.connB));
		conns.Sort();  // equal entries are identical, so any sort gives this order

		var w = new json.Writer();
		w.beginObject();
		w.newline().key("format").value("polybrick.blueprint");
		w.key("version").value(kBlueprintVersion);
		w.key("game").value(bp.game);
		w.newline().key("meta").beginObject();
		w.key("name").value(bp.meta.name);
		w.key("author").value(bp.meta.author);
		w.key("category").value(bp.meta.category);
		w.key("description").value(bp.meta.description);
		w.key("created").value(bp.meta.created);
		w.key("tags");
		BlueprintL.writeStrings(w, bp.meta.tags);
		w.endObject();
		w.newline().key("parts_table");
		BlueprintL.writeStrings(w, parts.names);
		w.newline().key("colors_table");
		BlueprintL.writeStrings(w, colors.names);
		w.newline().key("materials_table");
		BlueprintL.writeStrings(w, materials.names);
		w.newline().key("frames").beginArray().beginObject();
		w.key("id").value(0).key("parent").value(-1);
		w.key("pos").beginArray().value(0).value(0).value(0).endArray();
		w.key("rot").beginArray().value(0).value(0).value(0).value(1).endArray();
		w.endObject().endArray();
		w.newline().key("parts").beginArray();
		foreach (long[] r in rows) {
			w.newline().beginArray();
			foreach (long v in r) w.value(v);
			w.endArray();
		}
		w.newline().endArray();
		w.newline().key("connections").beginArray();
		foreach (var c in conns) {
			w.newline().beginArray();
			w.value(c.Item1).value(c.Item2).value(c.Item3).value(c.Item4);
			w.endArray();
		}
		w.newline().endArray();
		w.newline().key("sections").raw(empty(bp.sectionsJson) ? "{}" : bp.sectionsJson);
		w.newline().endObject();
		return w.text() + "\n";
	}

	public static bool readBlueprint(string text, PartLibrary lib, ref Blueprint @out, ref string errors) {
		var doc = new json.Document();
		if (!doc.parse(text, "blueprint", ref errors)) return false;
		json.Value root = doc.root();
		if (root.str("format") != "polybrick.blueprint") {
			errors += "not a PolyBrick blueprint\n";
			return false;
		}
		long version = root.integer("version", 0);
		if (version > kBlueprintVersion) {
			errors += "made by a newer version of PolyBrick (blueprint version " + version + ")\n";
			return false;
		}
		if (version < 1) {
			errors += "missing or invalid blueprint version\n";
			return false;
		}
		@out = new Blueprint();
		@out.game = root.str("game");
		json.Value m = root.get("meta");
		@out.meta.name = m.str("name");
		@out.meta.author = m.str("author");
		@out.meta.category = m.str("category");
		@out.meta.description = m.str("description");
		@out.meta.created = m.str("created");
		foreach (json.Value t in m.get("tags").items()) @out.meta.tags.Add(t.asString());

		var partNames = new List<string>(); var colorNames = new List<string>(); var materialNames = new List<string>();
		foreach (json.Value v in root.get("parts_table").items()) partNames.Add(v.asString());
		foreach (json.Value v in root.get("colors_table").items()) colorNames.Add(v.asString());
		foreach (json.Value v in root.get("materials_table").items()) materialNames.Add(v.asString());

		int before = errors.Length;
		foreach (json.Value row in root.get("parts").items()) {
			var r = new long[9];
			if (!row.ints(r, 9) || r[1] < 0 || r[1] >= partNames.Count || r[7] < 0 || r[7] >= colorNames.Count || r[8] < 0 ||
			    r[8] >= materialNames.Count || r[6] < 0 || r[6] >= Orientation.kCount || r[0] <= 0 || r[2] != 0) {
				errors += "a part row is malformed\n";
				continue;
			}
			PartIndex def = lib.findPart(partNames[(int)r[1]]);
			ColorIndex col = lib.findColor(colorNames[(int)r[7]]);
			MaterialIndex mat = lib.findMaterial(materialNames[(int)r[8]]);
			if (def == kNoPart || col == kNone16 || mat == kNone16) {
				var mp = new MissingPart();
				mp.partId = partNames[(int)r[1]];
				mp.colorId = colorNames[(int)r[7]];
				mp.materialId = materialNames[(int)r[8]];
				Array.Copy(r, mp.row, 9);
				@out.missing.Add(mp);
				continue;
			}
			@out.parts.Add(new PartInstance((PartId)r[0], def, (FrameId)r[2], new IVec3(r[3], r[4], r[5]), Orientation.fromIndex((int)r[6]), col, mat, 0));
		}
		json.Value sections = root.get("sections");
		@out.sectionsJson = sections.isObject() ? json.toText(sections) : "{}";
		return errors.Length == before;
	}

	public static bool saveBlueprintFile(string path, Blueprint bp, PartLibrary lib, ref string errors) {
		string text = writeBlueprint(bp, lib);
		string tmp = path + ".tmp";
		if (!files.write(tmp, text)) {
			errors += path + ": can't write\n";
			return false;
		}
		files.remove(path);
		if (!files.rename(tmp, path)) {
			errors += path + ": can't replace the old file\n";
			return false;
		}
		return true;
	}

	public static bool loadBlueprintFile(string path, PartLibrary lib, ref Blueprint @out, ref string errors) {
		string text = files.read(path);
		if (text == null) {
			errors += path + ": can't open\n";
			return false;
		}
		string e = "";
		bool ok = readBlueprint(text, lib, ref @out, ref e);
		if (!ok) errors += path + ": " + e;
		return ok;
	}
}

static class BlueprintL {
	// Builds a table of names in first-use order and returns each name's index.
	public sealed class Table {
		public List<string> names = new();
		public Dictionary<string, long> index = new();
		public long add(string n) {
			if (index.TryGetValue(n, out long i)) return i;
			index[n] = names.Count;
			names.Add(n);
			return names.Count - 1;
		}
	}

	public static void writeStrings(json.Writer w, List<string> v) {
		w.beginArray();
		foreach (string s in v) w.value(s);
		w.endArray();
	}
}
