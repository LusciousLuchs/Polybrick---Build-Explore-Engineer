// Checks for the core game code built outside s&box: the C++ test suites translated to C#, and comparisons with the
// C++ game's own output. Run: dotnet run -c Release [suite | ref <what>]
using System.IO;
using System.Runtime.CompilerServices;
using PolyBrick;

sealed class DiskFiles : IFiles {   // the checks read and write real files
	public string read(string p) => File.Exists(p) ? File.ReadAllText(p) : null;
	public bool write(string p, string t) { try { var d = Path.GetDirectoryName(p); if (!string.IsNullOrEmpty(d)) Directory.CreateDirectory(d); File.WriteAllText(p, t); return true; } catch (Exception) { return false; } }
	public byte[] readBytes(string p) => File.Exists(p) ? File.ReadAllBytes(p) : null;
	public bool writeBytes(string p, byte[] b) { try { var d = Path.GetDirectoryName(p); if (!string.IsNullOrEmpty(d)) Directory.CreateDirectory(d); File.WriteAllBytes(p, b); return true; } catch (Exception) { return false; } }
	public bool exists(string p) => File.Exists(p) || Directory.Exists(p);
	public bool isDir(string p) => Directory.Exists(p);
	public bool makeDirs(string p) { try { Directory.CreateDirectory(p); return true; } catch (Exception) { return false; } }
	public bool remove(string p) { try { if (File.Exists(p)) File.Delete(p); else if (Directory.Exists(p)) Directory.Delete(p, true); return true; } catch (Exception) { return false; } }
	public bool rename(string a, string b) { try { File.Move(a, b, true); return true; } catch (Exception) { return false; } }
	public List<string> list(string d, string ext) => Directory.Exists(d) ? Directory.GetFiles(d).Select(Path.GetFileName).Where(n => ext == "" || n.EndsWith(ext, StringComparison.Ordinal)).OrderBy(n => n, StringComparer.Ordinal).ToList() : new List<string>();
	public List<string> dirs(string d) => Directory.Exists(d) ? Directory.GetDirectories(d).Select(Path.GetFileName).OrderBy(n => n, StringComparer.Ordinal).ToList() : new List<string>();
}

static partial class Checks {
	public static int checks, failures;
	// The C++ suites' CHECK: counts, and prints the expression and line of a failure.
	public static void CHECK(bool ok, [CallerArgumentExpression("ok")] string expr = "", [CallerFilePath] string file = "", [CallerLineNumber] int line = 0) {
		checks++;
		if (!ok) { failures++; Console.WriteLine($"FAIL {Path.GetFileName(file)}:{line}: {expr}"); }
	}

	// The game's root (where data/ and art/ are): the repository, two folders up from sbox/Tests.
	public static string root;
	public static readonly string tempDir = Path.GetTempPath().TrimEnd('/', '\\');  // fs::temp_directory_path()

	static int Main(string[] args) {
		G.files = new DiskFiles();
		root = FindRoot();
		Directory.SetCurrentDirectory(root);
		if (args.Length > 0 && args[0] == "ref") return RefMain(args);
		string only = args.Length > 0 ? args[0] : "";
		var suites = new List<(string name, Action run)> {
			("base", BaseChecks),
		};
		AddSuites(suites);
		foreach (var (name, run) in suites) {
			if (only != "" && only != name) continue;
			int before = failures, n0 = checks;
			var t0 = DateTime.UtcNow;
			run();
			Console.WriteLine($"{name}: {checks - n0} checks, {failures - before} failures ({(DateTime.UtcNow - t0).TotalSeconds:F1} s)");
		}
		Console.WriteLine(failures > 0 ? $"\n{failures} check(s) failed" : $"\nAll {checks} checks passed");
		return failures > 0 ? 1 : 0;
	}

	static string FindRoot() {
		var d = new DirectoryInfo(AppContext.BaseDirectory);
		while (d != null && !(Directory.Exists(Path.Combine(d.FullName, "data")) && Directory.Exists(Path.Combine(d.FullName, "src")))) d = d.Parent;
		return d?.FullName ?? Directory.GetCurrentDirectory();
	}

	static partial void AddSuitesImpl(List<(string, Action)> suites);
	static void AddSuites(List<(string, Action)> suites) => AddSuitesImpl(suites);
	static partial void RefImpl(string[] args, ref int rc);
	static int RefMain(string[] args) { int rc = 2; RefImpl(args, ref rc); return rc; }

	static void BaseChecks() {
		CHECK(sprintf("%5.2f|%-4d|%04d|%s|%x|%g|%g|%g", 3.14159, 7, 42, "ab", 255, 0.0001, 123456789.0, 2.5) == " 3.14|7   |0042|ab|ff|0.0001|1.23457e+08|2.5");
		CHECK(round(2.5) == 3 && round(-2.5) == -3 && clamp(5.0, 6.0, 1.0) == 6.0);
		// JSON as yyjson reads and writes it, and the writer's numbers as std::to_chars.
		string err = "";
		var doc = new json.Document();
		CHECK(doc.parse("{\"a\":[1,-2,2.5,1.0,1e20,1e-7,0.1,123456789012345678901,-0,-0.0,3.0e2,18446744073709551615,9223372036854775808,-9223372036854775809],\"s\":\"x\\u00e9\\n\",\"o\":{}}", "t", ref err));
		CHECK(json.toText(doc.root()) == "{\"a\":[1,-2,2.5,1.0,100000000000000000000.0,1e-7,0.1,123456789012345680000.0,0,-0.0,300.0,18446744073709551615,9223372036854775808,-9223372036854776000.0],\"s\":\"x\u00e9\\n\",\"o\":{}}");
		CHECK(doc.root().get("a").at(0).asInt(-1) == 1 && doc.root().get("a").at(2).asInt(-1) == -1 && doc.root().get("a").at(2).asNumber() == 2.5);
		CHECK(doc.parse("{\"a\":[1e22,1.5e22,1e21,1e-6,1.5e-7,0.000001,1.23e-10,123.456,1e300,5e-324,-1.5e-9,0.5],\"s\":\"\",\"o\":{}}", "t", ref err));
		CHECK(json.toText(doc.root()) == "{\"a\":[1e22,1.5e22,1e21,0.000001,1.5e-7,0.000001,1.23e-10,123.456,1e300,5e-324,-1.5e-9,0.5],\"s\":\"\",\"o\":{}}");
		var w = new json.Writer();
		w.beginArray();
		foreach (double v in new[] { 0.0, -0.0, 1.0, 0.1, 1e20, 1e21, 1.5e-7, 123456.789, 1e15, 1e16, 2.0 / 3, 100.0, 1e-5 }) w.value(v);
		w.endArray();
		CHECK(w.text() == "[0,-0,1,0.1,1e+20,1e+21,1.5e-07,123456.789,1e+15,1e+16,0.6666666666666666,100,1e-05]");
		err = "";
		doc.parse("{\"a\":1,}", "t", ref err); doc.parse("{\"a\" 1}", "t", ref err); doc.parse("[1,2", "t", ref err); doc.parse("", "t", ref err);
		doc.parse("{\"a\":tru}", "t", ref err); doc.parse("[1] x", "t", ref err); doc.parse("{\"a\":\"b}", "t", ref err); doc.parse("{\"a\":01}", "t", ref err);
		CHECK(err == "t: trailing comma is not allowed at byte 6\nt: unexpected character, expected a colon after object key at byte 5\nt: unexpected end of data at byte 4\nt: input length is 0 at byte 0\nt: invalid literal, expected a valid literal such as 'true' at byte 5\nt: unexpected content after document at byte 4\nt: unexpected end of data at byte 8\nt: number with leading zero is not allowed at byte 5\n");
		if (Environment.GetEnvironmentVariable("PB_SHOW") == "1") Console.Write(err);
		// std::sort's order for ties (libstdc++), checked against values the C++ printed.
		var l = new List<(int k, int i)>();
		for (int i = 0; i < 40; ++i) l.Add(((i * 7) % 5, i));
		sort(l, (a, b) => a.k < b.k);
		CHECK(string.Join(",", l.Select(x => x.i)) == SortRef);
		// The 24 orientations.
		CHECK(Orientation.yaw(1).apply(new IVec3(1, 0, 0)) == new IVec3(0, 0, -1) && Orientation.yaw(4) == new Orientation());
		CHECK((Orientation.about(Axis.X, 1) * Orientation.about(Axis.X, 1).inverse()).index() == 0);
		CHECK(floorDiv(-1, 10) == -1 && floorMod(-1, 10) == 9);
	}
	public static string SortRef = "10,20,25,15,30,35,5,0,33,8,28,13,3,38,23,18,31,1,36,26,21,6,16,11,39,19,4,34,9,29,14,24,12,27,32,7,17,37,2,22";
}
