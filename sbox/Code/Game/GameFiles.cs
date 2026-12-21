// The core's files. The game's own data (data/: parts, rules, species, features; art/: the models) ships in the
// project's Assets folder and is read from s&box's mounted files; everything the game writes (worlds, settings) goes to
// this game's data folder (FileSystem.Data). Paths are '/'-separated and relative, as in the C++ game's root folder:
// "data/survival/items.json", "worlds/My world/world.json".
using Sandbox;

namespace PolyBrick;

public sealed class GameFiles : IFiles {
	static string fix(string p) => (p ?? "").Replace('\\', '/').TrimStart('/');
	static bool shipped(string p) => p == "data" || p == "art" || p.StartsWith("data/", StringComparison.Ordinal) || p.StartsWith("art/", StringComparison.Ordinal);
	static BaseFileSystem fsFor(string p) => shipped(p) ? FileSystem.Mounted : FileSystem.Data;

	public string read(string p) {
		p = fix(p);
		try { var fs = fsFor(p); return fs.FileExists(p) ? fs.ReadAllText(p) : null; } catch (Exception) { return null; }
	}
	public byte[] readBytes(string p) {
		p = fix(p);
		try { var fs = fsFor(p); return fs.FileExists(p) ? fs.ReadAllBytes(p).ToArray() : null; } catch (Exception) { return null; }
	}
	public bool write(string p, string t) {
		p = fix(p);
		if (shipped(p)) return false;
		try {
			int s = p.LastIndexOf('/');
			if (s > 0) FileSystem.Data.CreateDirectory(p.Substring(0, s));
			FileSystem.Data.WriteAllText(p, t);
			return true;
		} catch (Exception) { return false; }
	}
	public bool writeBytes(string p, byte[] b) {
		p = fix(p);
		if (shipped(p)) return false;
		try {
			int s = p.LastIndexOf('/');
			if (s > 0) FileSystem.Data.CreateDirectory(p.Substring(0, s));
			FileSystem.Data.WriteAllBytes(p, b);
			return true;
		} catch (Exception) { return false; }
	}
	public bool exists(string p) { p = fix(p); var fs = fsFor(p); return fs.FileExists(p) || fs.DirectoryExists(p); }
	public bool isDir(string p) { p = fix(p); return fsFor(p).DirectoryExists(p); }
	public bool makeDirs(string p) {
		p = fix(p);
		if (shipped(p)) return FileSystem.Mounted.DirectoryExists(p);
		try { FileSystem.Data.CreateDirectory(p); return true; } catch (Exception) { return false; }
	}
	public bool remove(string p) {
		p = fix(p);
		if (shipped(p)) return false;
		try {
			if (FileSystem.Data.FileExists(p)) FileSystem.Data.DeleteFile(p);
			else if (FileSystem.Data.DirectoryExists(p)) FileSystem.Data.DeleteDirectory(p, true);
			return true;
		} catch (Exception) { return false; }
	}
	public bool rename(string a, string b) {   // (no rename here: copy, then delete)
		var t = readBytes(a);
		if (t == null || !writeBytes(b, t)) return false;
		return remove(a);
	}
	public List<string> list(string d, string ext) {
		d = fix(d);
		var fs = fsFor(d);
		if (!fs.DirectoryExists(d)) return new List<string>();
		var r = fs.FindFile(d, "*").Select(n => n.Replace('\\', '/')).Select(n => n.Substring(n.LastIndexOf('/') + 1))
			.Where(n => ext == "" || n.EndsWith(ext, StringComparison.Ordinal)).Distinct().ToList();
		r.Sort(StringComparer.Ordinal);
		return r;
	}
	public List<string> dirs(string d) {
		d = fix(d);
		var fs = fsFor(d);
		if (!fs.DirectoryExists(d)) return new List<string>();
		var r = fs.FindDirectory(d, "*").Select(n => n.Replace('\\', '/').TrimEnd('/')).Select(n => n.Substring(n.LastIndexOf('/') + 1)).Distinct().ToList();
		r.Sort(StringComparer.Ordinal);
		return r;
	}
}
