// foundry::scene::loadObj (Foundry engine/scene/Obj.cpp): Wavefront OBJ as an unindexed triangle list.
// The game's part, creature and nature meshes are exported from Blender as OBJ; the s&box side builds models from this.
using System.Globalization;

namespace PolyBrick;

public static partial class scene {
	public sealed class ObjMesh {
		public List<float> positions = new();  // 3 per vertex, unindexed triangle list
		public List<float> normals = new();    // 3 per vertex (file normals, or flat face normals)
		public List<float> colors = new();     // 3 per vertex, 0..1 as written in the file; empty when no vertex has a colour
		public float[] lo = { 0, 0, 0 }, hi = { 0, 0, 0 };
		public int triangleCount() => positions.Count / 9;
	}

	public static bool loadObj(string path, ObjMesh @out, ref string error) {
		string text = G.files.read(path);
		if (text == null) { error = "cannot open " + path; return false; }
		var v = new List<float>(); var vn = new List<float>(); var vc = new List<float>();  // vc: a colour per position, white where the file gives none
		bool anyColor = false;
		@out.positions.Clear(); @out.normals.Clear(); @out.colors.Clear();
		for (int j = 0; j < 3; ++j) { @out.lo[j] = 0; @out.hi[j] = 0; }
		int lineNo = 0;
		var poly = new List<(long p, long n)>();
		foreach (string line in ObjL.lines(text)) {
			++lineNo;
			string[] t = line.Split((char[])null, StringSplitOptions.RemoveEmptyEntries);
			if (t.Length == 0) continue;
			string tag = t[0];
			if (tag == "v") {
				if (ObjL.floats(t, 1, 3, out float x, out float y, out float z)) {
					v.Add(x); v.Add(y); v.Add(z);
					if (ObjL.floats(t, 4, 3, out float r, out float g, out float b)) { vc.Add(r); vc.Add(g); vc.Add(b); anyColor = true; }
					else { vc.Add(1.0f); vc.Add(1.0f); vc.Add(1.0f); }
				}
			}
			else if (tag == "vn") { if (ObjL.floats(t, 1, 3, out float x, out float y, out float z)) { vn.Add(x); vn.Add(y); vn.Add(z); } }
			else if (tag == "f") {
				poly.Clear();
				for (int k = 1; k < t.Length; ++k) {
					string tok = t[k];
					// forms: p, p/t, p//n, p/t/n
					int a = tok.IndexOf('/'), b = a < 0 ? -1 : tok.IndexOf('/', a + 1);
					string ps = a < 0 ? tok : tok.Substring(0, a), ns = b < 0 ? "" : tok.Substring(b + 1);
					bool ok = true;
					long p = ObjL.idx(ps, v.Count / 3, ref ok), n = -1;
					if (ns.Length != 0) { bool okn = true; n = ObjL.idx(ns, vn.Count / 3, ref okn); if (!okn) n = -1; }
					if (!ok) { error = path + ":" + lineNo + ": bad vertex index '" + tok + "'"; return false; }
					poly.Add((p, n));
				}
				if (poly.Count < 3) { error = path + ":" + lineNo + ": face with fewer than 3 vertices"; return false; }
				for (int i = 1; i + 1 < poly.Count; ++i) {
					var c = new[] { poly[0], poly[i], poly[i + 1] };
					var p = new float[3, 3];
					for (int k = 0; k < 3; ++k) for (int j = 0; j < 3; ++j) p[k, j] = v[(int)c[k].p * 3 + j];
					float e10 = p[1, 0] - p[0, 0], e11 = p[1, 1] - p[0, 1], e12 = p[1, 2] - p[0, 2];
					float e20 = p[2, 0] - p[0, 0], e21 = p[2, 1] - p[0, 1], e22 = p[2, 2] - p[0, 2];
					float f0 = e11 * e22 - e12 * e21, f1 = e12 * e20 - e10 * e22, f2 = e10 * e21 - e11 * e20;
					float l = sqrt(f0 * f0 + f1 * f1 + f2 * f2);
					if (l > 0) { f0 /= l; f1 /= l; f2 /= l; }
					for (int k = 0; k < 3; ++k) {
						@out.positions.Add(p[k, 0]); @out.positions.Add(p[k, 1]); @out.positions.Add(p[k, 2]);
						int ci = (int)c[k].p * 3;
						@out.colors.Add(vc[ci]); @out.colors.Add(vc[ci + 1]); @out.colors.Add(vc[ci + 2]);
						if (c[k].n >= 0) { int ni = (int)c[k].n * 3; @out.normals.Add(vn[ni]); @out.normals.Add(vn[ni + 1]); @out.normals.Add(vn[ni + 2]); }
						else { @out.normals.Add(f0); @out.normals.Add(f1); @out.normals.Add(f2); }
					}
				}
			}
		}
		if (@out.positions.Count == 0) { error = path + ": no faces found"; return false; }
		if (!anyColor) @out.colors.Clear();
		for (int j = 0; j < 3; ++j) { @out.lo[j] = 1e30f; @out.hi[j] = -1e30f; }
		for (int i = 0; i < @out.positions.Count; i += 3)
			for (int j = 0; j < 3; ++j) { @out.lo[j] = min(@out.lo[j], @out.positions[i + j]); @out.hi[j] = max(@out.hi[j], @out.positions[i + j]); }
		return true;
	}
}

static class ObjL {
	public static IEnumerable<string> lines(string text) {
		int s = 0;
		while (s < text.Length) {
			int e = text.IndexOf('\n', s);
			if (e < 0) e = text.Length;
			yield return text.Substring(s, e - s);
			s = e + 1;
		}
	}

	// istream >> float, three times from token `from`: false if any is missing or isn't a number.
	public static bool floats(string[] t, int from, int n, out float x, out float y, out float z) {
		x = y = z = 0;
		if (t.Length < from + 3) return false;
		return num(t[from], out x) && num(t[from + 1], out y) && num(t[from + 2], out z);
	}
	static bool num(string s, out float f) => float.TryParse(s, NumberStyles.Float, CultureInfo.InvariantCulture, out f);

	// An OBJ index (1-based, or negative from the end) as a 0-based one; ok = false when it's empty or out of range.
	public static long idx(string s, int count, ref bool ok) {
		if (s.Length == 0) { ok = false; return 0; }
		long i = atol(s);
		if (i < 0) i += count; else i -= 1;
		if (i < 0 || i >= count) ok = false;
		return i;
	}

	static long atol(string s) {  // strtol: leading digits, 0 if none
		int k = 0; bool neg = false;
		if (k < s.Length && (s[k] == '-' || s[k] == '+')) neg = s[k++] == '-';
		long v = 0;
		while (k < s.Length && s[k] >= '0' && s[k] <= '9') v = v * 10 + (s[k++] - '0');
		return neg ? -v : v;
	}
}
