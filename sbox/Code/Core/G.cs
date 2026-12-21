// The core's global helpers: what the C++ took from <cmath>, <algorithm>, <cstdio> and <random>, written to behave the
// same way (std::clamp never throws, std::round rounds halves away from zero, std::max/min pick by `<` like C++, printf
// formats with a dot whatever the player's language). Taken from PolyGun's s&box port. See sbox/PORTING.md.
using System.Globalization;
using System.Text;

namespace PolyBrick;

// Where the game's files are read and written. Plain C# can't touch the disk inside s&box: the host (the s&box game, or
// the checks in Tests/) sets G.files. Paths use '/'.
public interface IFiles {
	string read(string path);                        // null if it isn't there
	bool write(string path, string text);
	byte[] readBytes(string path);                   // null if it isn't there
	bool writeBytes(string path, byte[] data);
	bool exists(string path);
	bool isDir(string path);
	bool makeDirs(string path);
	bool remove(string path);
	bool rename(string from, string to);
	List<string> list(string dir, string ext);       // file names (not paths) in dir ending in ext ("" = every file)
	List<string> dirs(string dir);                   // folder names in dir
}

public static partial class G {
	public const double PI = 3.14159265358979323846;

	public static IFiles files;   // set by the host

	// ---------------------------------------------------------------- <algorithm> / <cmath>, C++ semantics
	public static double clamp(double v, double lo, double hi) => v < lo ? lo : hi < v ? hi : v;   // std::clamp (no throw)
	public static float clamp(float v, float lo, float hi) => v < lo ? lo : hi < v ? hi : v;
	public static int clamp(int v, int lo, int hi) => v < lo ? lo : hi < v ? hi : v;
	public static long clamp(long v, long lo, long hi) => v < lo ? lo : hi < v ? hi : v;
	public static double max(double a, double b) => a < b ? b : a;   // std::max: the first unless the second is bigger
	public static double min(double a, double b) => b < a ? b : a;   // std::min: the first unless the second is smaller
	public static float max(float a, float b) => a < b ? b : a;
	public static float min(float a, float b) => b < a ? b : a;
	public static int max(int a, int b) => a < b ? b : a;
	public static int min(int a, int b) => b < a ? b : a;
	public static long max(long a, long b) => a < b ? b : a;
	public static long min(long a, long b) => b < a ? b : a;
	public static uint max(uint a, uint b) => a < b ? b : a;
	public static uint min(uint a, uint b) => b < a ? b : a;
	public static double max(double a, double b, double c) => max(max(a, b), c);   // std::max({a, b, c})
	public static double min(double a, double b, double c) => min(min(a, b), c);
	public static double round(double x) => Math.Round(x, MidpointRounding.AwayFromZero);   // std::round
	public static long lround(double x) => (long)Math.Round(x, MidpointRounding.AwayFromZero);
	// glibc's hypot (2.35+, the plain kernel, no fused multiply-add): the same last bit as the C++ game on Linux, which
	// the checks against it need (double.Hypot differed in the last place on 1 input in 8). Measured: 2,000,000 random
	// pairs, no difference from glibc.
	public static double hypot(double x, double y) {
		if (!double.IsFinite(x) || !double.IsFinite(y)) {
			if (double.IsInfinity(x) || double.IsInfinity(y)) return double.PositiveInfinity;
			return x + y;
		}
		x = Math.Abs(x); y = Math.Abs(y);
		double ax = x < y ? y : x, ay = x < y ? x : y;
		const double SCALE = 2.409919865102884e-181, LARGE_VAL = 6.703903964971299e153, TINY_VAL = 1.4916681462400413e-154, EPS = 5.551115123125783e-17;   // 0x1p-600, 0x1p+511, 0x1p-511, 0x1p-54
		if (ax > LARGE_VAL) { if (ay <= ax * EPS) return ax + ay; return hypotKernel(ax * SCALE, ay * SCALE) / SCALE; }
		if (ay < TINY_VAL) { if (ax >= ay / EPS) return ax + ay; return hypotKernel(ax / SCALE, ay / SCALE) * SCALE; }
		if (ay <= ax * EPS) return ax + ay;
		return hypotKernel(ax, ay);
	}
	static double hypotKernel(double ax, double ay) {
		double t1, t2;
		double h = Math.Sqrt(ax * ax + ay * ay);
		if (h <= 2.0 * ay) { double delta = h - ay; t1 = ax * (2.0 * delta - ax); t2 = (delta - 2.0 * (ax - ay)) * delta; }
		else { double delta = h - ax; t1 = 2.0 * delta * (ax - 2.0 * ay); t2 = (4.0 * delta - ay) * ay + delta * delta; }
		h -= (t1 + t2) / (2.0 * h);
		return h;
	}
	// libstdc++'s three-argument std::hypot (C++17): scaled by the largest.
	public static double hypot(double x, double y, double z) {
		x = Math.Abs(x); y = Math.Abs(y); z = Math.Abs(z);
		double a = x < y ? (y < z ? z : y) : (x < z ? z : x);
		if (a != 0) return a * Math.Sqrt((x / a) * (x / a) + (y / a) * (y / a) + (z / a) * (z / a));
		return 0;
	}
	public static double fmod(double a, double b) => a % b;   // same sign as a, as C's fmod
	public static double sq(double x) => x * x;
	public static double sign(double x) => x > 0 ? 1 : x < 0 ? -1 : 0;
	public static bool isfinite(double x) => double.IsFinite(x);
	public static bool isnan(double x) => double.IsNaN(x);
	public static double nextafter(double x, double toward) => toward > x ? Math.BitIncrement(x) : toward < x ? Math.BitDecrement(x) : toward;
	public static void swap<T>(ref T a, ref T b) { T t = a; a = b; b = t; }

	// A deep copy of a list of things that copy themselves (std::vector<T> copied by value).
	public static List<T> cloneList<T>(List<T> l) where T : ICloneable<T> {
		if (l == null) return null;
		var r = new List<T>(l.Count);
		foreach (var x in l) r.Add(x == null ? x : x.Clone());
		return r;
	}
	// x.Clone() on a record: C# forbids a record member named Clone, so records implement ICloneable<T>.Clone()
	// explicitly and this makes x.Clone() read as it would on any class (null stays null, as cart?.Clone()).
	public static T Clone<T>(this T x) where T : class, ICloneable<T> => x == null ? null : ((ICloneable<T>)x).Clone();
	public static List<T> copyList<T>(List<T> l) where T : struct => l == null ? null : new List<T>(l);   // values: a plain copy
	public static List<List<T>> copyLists<T>(List<List<T>> l) where T : struct {
		if (l == null) return null;
		var r = new List<List<T>>(l.Count);
		foreach (var x in l) r.Add(x == null ? null : new List<T>(x));
		return r;
	}
	public static SortedDictionary<string, T> cloneMap<T>(SortedDictionary<string, T> m) where T : ICloneable<T> {
		if (m == null) return null;
		var r = new SortedDictionary<string, T>(StringComparer.Ordinal);
		foreach (var kv in m) r[kv.Key] = kv.Value == null ? kv.Value : kv.Value.Clone();
		return r;
	}
	public static SortedDictionary<string, T> copyMap<T>(SortedDictionary<string, T> m) {
		if (m == null) return null;
		var r = new SortedDictionary<string, T>(StringComparer.Ordinal);
		foreach (var kv in m) r[kv.Key] = kv.Value;
		return r;
	}
	public static SortedDictionary<string, T> newMap<T>() => new SortedDictionary<string, T>(StringComparer.Ordinal);   // std::map<std::string, T>
	public static SortedSet<string> newSet() => new SortedSet<string>(StringComparer.Ordinal);                         // std::set<std::string>

	// list.resize(n) / list.resize(n, v)
	public static void resize<T>(List<T> l, int n, T v = default) {
		if (n < l.Count) l.RemoveRange(n, l.Count - n);
		else { if (l.Capacity < n) l.Capacity = n; while (l.Count < n) l.Add(v); }
	}
	public static void resize<T>(List<T> l, int n, Func<T> make) {
		if (n < l.Count) l.RemoveRange(n, l.Count - n);
		else while (l.Count < n) l.Add(make());
	}
	public static T back<T>(List<T> l) => l[l.Count - 1];
	public static T popBack<T>(List<T> l) { T v = l[l.Count - 1]; l.RemoveAt(l.Count - 1); return v; }
	public static List<T> listOf<T>(int n, T v) { var l = new List<T>(n); for (int i = 0; i < n; i++) l.Add(v); return l; }   // std::vector<T>(n, v)
	public static List<T> listOf<T>(int n, Func<T> make) { var l = new List<T>(n); for (int i = 0; i < n; i++) l.Add(make()); return l; }
	// A copy of an array (s&box refuses Array.Clone()).
	public static T[] copyArr<T>(T[] a) {
		if (a == null) return null;
		var r = new T[a.Length];
		Array.Copy(a, r, a.Length);
		return r;
	}
	public static T[] arrayOf<T>(int n, Func<T> make) { var a = new T[n]; for (int i = 0; i < n; i++) a[i] = make(); return a; }

	// ---------------------------------------------------------------- strings
	public static bool empty(string s) => string.IsNullOrEmpty(s);
	public static string lower(string s) => s.ToLowerInvariant();
	public static string upper(string s) => s.ToUpperInvariant();
	public static bool startsWith(string s, string p) => s.StartsWith(p, StringComparison.Ordinal);
	public static bool endsWith(string s, string p) => s.EndsWith(p, StringComparison.Ordinal);
	public static int find(string s, string what, int from = 0) => from > s.Length ? -1 : s.IndexOf(what, from, StringComparison.Ordinal);   // -1 = npos
	public static int find(string s, char what, int from = 0) => from > s.Length ? -1 : s.IndexOf(what, from);
	public static int rfind(string s, char what) => s.LastIndexOf(what);
	public static int rfind(string s, string what) => s.LastIndexOf(what, StringComparison.Ordinal);
	public static string substr(string s, int pos, int len = int.MaxValue) {   // std::string::substr (clamped)
		if (pos >= s.Length) return "";
		if (len > s.Length - pos) len = s.Length - pos;
		return s.Substring(pos, len);
	}
	public static int strcmp(string a, string b) => string.CompareOrdinal(a, b);
	public static string toStr(int v) => v.ToString(CultureInfo.InvariantCulture);                   // std::to_string
	public static string toStr(long v) => v.ToString(CultureInfo.InvariantCulture);
	public static string toStr(ulong v) => v.ToString(CultureInfo.InvariantCulture);   // (without it a ulong would go to toStr(double))
	public static string toStr(double v) => sprintf("%f", v);
	public static double atof(string s) { double.TryParse(lead(s, true), NumberStyles.Float, CultureInfo.InvariantCulture, out double v); return v; }
	public static int atoi(string s) { long.TryParse(lead(s, false), NumberStyles.Integer, CultureInfo.InvariantCulture, out long v); return (int)v; }
	// std::strtoull(s, nullptr, 10): leading space, a sign, then digits; too big reads as the largest; '-' negates
	// (modulo 2^64).
	public static ulong strtoull(string s) {
		if (s == null) return 0;
		int i = 0;
		while (i < s.Length && (s[i] == ' ' || (s[i] >= '\t' && s[i] <= '\r'))) i++;
		bool neg = false;
		if (i < s.Length && (s[i] == '+' || s[i] == '-')) neg = s[i++] == '-';
		ulong v = 0;
		bool over = false;
		for (; i < s.Length && s[i] >= '0' && s[i] <= '9'; ++i) {
			ulong digit = (ulong)(s[i] - '0');
			if (v > (ulong.MaxValue - digit) / 10) over = true;
			else v = v * 10 + digit;
		}
		if (over) return ulong.MaxValue;
		return neg ? unchecked(0 - v) : v;
	}
	static string lead(string s, bool fl) {   // the number at the start of s, as atof/atoi read it
		if (s == null) return "";
		int i = 0; while (i < s.Length && char.IsWhiteSpace(s[i])) i++;
		int st = i;
		if (i < s.Length && (s[i] == '+' || s[i] == '-')) i++;
		while (i < s.Length && (char.IsDigit(s[i]) || fl && (s[i] == '.' || s[i] == 'e' || s[i] == 'E' || (s[i] == '-' || s[i] == '+') && (s[i - 1] == 'e' || s[i - 1] == 'E')))) i++;
		return s.Substring(st, i - st);
	}
	// std::stod-like: false when there's no number
	public static bool tryNum(string s, out double v) => double.TryParse(s?.Trim(), NumberStyles.Float, CultureInfo.InvariantCulture, out v);

	// ---------------------------------------------------------------- printf
	// C's printf formatting: %d %i %u %x %X %o %c %s %f %F %e %E %g %G %%, flags -+ 0#, width and precision (or *),
	// length modifiers ignored. Always a '.' for decimals.
	public static string sprintf(string fmt, params object[] a) {
		var sb = new StringBuilder();
		int ai = 0;
		for (int i = 0; i < fmt.Length; i++) {
			char ch = fmt[i];
			if (ch != '%') { sb.Append(ch); continue; }
			if (i + 1 < fmt.Length && fmt[i + 1] == '%') { sb.Append('%'); i++; continue; }
			bool left = false, plus = false, space = false, zero = false, alt = false;
			int j = i + 1;
			for (; j < fmt.Length; j++) {
				char f = fmt[j];
				if (f == '-') left = true; else if (f == '+') plus = true; else if (f == ' ') space = true; else if (f == '0') zero = true; else if (f == '#') alt = true; else break;
			}
			int width = -1, prec = -1;
			if (j < fmt.Length && fmt[j] == '*') { width = Convert.ToInt32(a[ai++], CultureInfo.InvariantCulture); if (width < 0) { left = true; width = -width; } j++; }
			else { int w = 0; bool any = false; while (j < fmt.Length && char.IsDigit(fmt[j])) { w = w * 10 + (fmt[j] - '0'); j++; any = true; } if (any) width = w; }
			if (j < fmt.Length && fmt[j] == '.') {
				j++;
				if (j < fmt.Length && fmt[j] == '*') { prec = Convert.ToInt32(a[ai++], CultureInfo.InvariantCulture); j++; }
				else { int p = 0; while (j < fmt.Length && char.IsDigit(fmt[j])) { p = p * 10 + (fmt[j] - '0'); j++; } prec = p; }
			}
			while (j < fmt.Length && "hlLqjzt".IndexOf(fmt[j]) >= 0) j++;
			if (j >= fmt.Length) { sb.Append(fmt, i, fmt.Length - i); break; }
			char conv = fmt[j];
			i = j;
			object arg = ai < a.Length ? a[ai++] : null;
			string body; bool neg = false, numeric = true;
			switch (conv) {
				case 'd': case 'i': {
					long v = arg is double dv ? (long)dv : arg is float fv ? (long)fv : arg is char cv ? cv : arg is bool bv ? (bv ? 1 : 0) : Convert.ToInt64(arg, CultureInfo.InvariantCulture);
					neg = v < 0; ulong u = neg ? (ulong)(-(v + 1)) + 1 : (ulong)v;
					body = u.ToString(CultureInfo.InvariantCulture);
					if (prec >= 0) { body = body.PadLeft(prec, '0'); if (prec == 0 && u == 0) body = ""; zero = false; }
					break;
				}
				case 'u': case 'x': case 'X': case 'o': {
					ulong u = arg is long lv ? (ulong)lv : arg is int iv ? (uint)iv : arg is double dv ? (ulong)(long)dv : arg is char cv ? cv : Convert.ToUInt64(arg, CultureInfo.InvariantCulture);
					body = conv == 'u' ? u.ToString(CultureInfo.InvariantCulture) : conv == 'o' ? Convert.ToString((long)u, 8) : u.ToString(conv == 'x' ? "x" : "X", CultureInfo.InvariantCulture);
					if (alt && u != 0) body = (conv == 'x' ? "0x" : conv == 'X' ? "0X" : conv == 'o' ? "0" : "") + body;
					if (prec >= 0) { body = body.PadLeft(prec, '0'); zero = false; }
					break;
				}
				case 'c': body = arg is char c ? c.ToString() : ((char)Convert.ToInt32(arg, CultureInfo.InvariantCulture)).ToString(); numeric = false; break;
				case 's': body = arg?.ToString() ?? "(null)"; if (prec >= 0 && body.Length > prec) body = body.Substring(0, prec); numeric = false; break;
				case 'f': case 'F': case 'e': case 'E': case 'g': case 'G': {
					double v = Convert.ToDouble(arg, CultureInfo.InvariantCulture);
					neg = v < 0 || v == 0 && double.IsNegative(v);
					double m = Math.Abs(v);
					if (double.IsNaN(v)) { body = char.IsUpper(conv) ? "NAN" : "nan"; neg = false; zero = false; }
					else if (double.IsInfinity(v)) { body = char.IsUpper(conv) ? "INF" : "inf"; zero = false; }
					else body = fmtFloat(m, conv, prec < 0 ? 6 : prec, alt);
					break;
				}
				case 'p': body = "0x0"; numeric = false; break;
				default: body = conv.ToString(); numeric = false; break;
			}
			string signS = numeric && conv != 'u' && conv != 'x' && conv != 'X' && conv != 'o' ? (neg ? "-" : plus ? "+" : space ? " " : "") : "";
			int len = signS.Length + body.Length;
			if (width > len) {
				if (left) sb.Append(signS).Append(body).Append(' ', width - len);
				else if (zero && numeric) sb.Append(signS).Append('0', width - len).Append(body);
				else sb.Append(' ', width - len).Append(signS).Append(body);
			} else sb.Append(signS).Append(body);
		}
		return sb.ToString();
	}
	static string fmtFloat(double m, char conv, int prec, bool alt) {   // m >= 0, finite
		char c = char.ToLowerInvariant(conv);
		bool up = char.IsUpper(conv);
		if (c == 'f') {
			string s = m.ToString("F" + prec, CultureInfo.InvariantCulture);
			if (alt && prec == 0) s += ".";
			return s;
		}
		if (c == 'e') return fmtExp(m, prec, alt, up);
		// %g
		int P = prec == 0 ? 1 : prec;
		if (m == 0) {
			string z = "0";
			if (alt) z = P > 1 ? "0." + new string('0', P - 1) : "0.";
			return z;
		}
		string es = m.ToString("E" + (P - 1), CultureInfo.InvariantCulture);   // its exponent after rounding to P figures
		int X = int.Parse(es.Substring(es.IndexOf('E') + 1), CultureInfo.InvariantCulture);
		string r;
		if (P > X && X >= -4) r = m.ToString("F" + (P - 1 - X), CultureInfo.InvariantCulture);
		else r = fmtExp(m, P - 1, alt, up);
		if (!alt) {
			int e = r.IndexOfAny(new[] { 'e', 'E' });
			string mant = e >= 0 ? r.Substring(0, e) : r, ex = e >= 0 ? r.Substring(e) : "";
			if (mant.IndexOf('.') >= 0) { mant = mant.TrimEnd('0'); if (mant.EndsWith(".")) mant = mant.Substring(0, mant.Length - 1); }
			r = mant + ex;
		}
		return r;
	}
	static string fmtExp(double m, int prec, bool alt, bool up) {
		string s = m.ToString((up ? "E" : "e") + prec, CultureInfo.InvariantCulture);   // 1.234560e+003
		int e = s.IndexOfAny(new[] { 'e', 'E' });
		string mant = s.Substring(0, e);
		int x = int.Parse(s.Substring(e + 1), CultureInfo.InvariantCulture);
		if (alt && prec == 0) mant += ".";
		return mant + (up ? "E" : "e") + (x < 0 ? "-" : "+") + Math.Abs(x).ToString("00", CultureInfo.InvariantCulture);
	}
}

// A deep copy of itself (C++ copies structs by value: in C#, classes that hold lists copy themselves with Clone()).
public interface ICloneable<T> { T Clone(); }

// std::mt19937 and libstdc++'s std::uniform_real_distribution<double>, exactly: the same seed gives the C++ game's numbers.
public sealed class Mt19937 {
	readonly uint[] mt = new uint[624];
	int mti;
	public Mt19937(uint seed = 5489u) { this.seed(seed); }
	public void seed(uint s) {
		mt[0] = s;
		for (mti = 1; mti < 624; mti++) mt[mti] = unchecked(1812433253u * (mt[mti - 1] ^ (mt[mti - 1] >> 30)) + (uint)mti);
	}
	public uint next() {   // operator()
		if (mti >= 624) {
			for (int k = 0; k < 624; k++) {
				uint y = (mt[k] & 0x80000000u) | (mt[(k + 1) % 624] & 0x7fffffffu);
				mt[k] = mt[(k + 397) % 624] ^ (y >> 1) ^ ((y & 1u) != 0 ? 0x9908b0dfu : 0u);
			}
			mti = 0;
		}
		uint z = mt[mti++];
		z ^= z >> 11;
		z ^= (z << 7) & 0x9d2c5680u;
		z ^= (z << 15) & 0xefc60000u;
		z ^= z >> 18;
		return z;
	}
	// std::generate_canonical<double, 53>(g) as libstdc++ does it: two 32-bit draws
	public double canonical() {
		const double R = 4294967296.0;
		double sum = 0, mult = 1;
		for (int k = 0; k < 2; k++) { sum += next() * mult; mult *= R; }
		double r = sum / mult;
		if (r >= 1.0) r = Math.BitDecrement(1.0);
		return r;
	}
	public double uniform(double a, double b) => canonical() * (b - a) + a;   // std::uniform_real_distribution<double>(a, b)(g)
	// std::uniform_int_distribution<int>(a, b)(g) as libstdc++ does it for a 32-bit engine
	public int uniformInt(int a, int b) {
		ulong urange = (ulong)((long)b - a);
		const ulong urngrange = 0xffffffffUL;
		ulong ret;
		if (urngrange > urange) {
			ulong uerange = urange + 1;
			ulong scaling = urngrange / uerange, past = uerange * scaling;
			do ret = next(); while (ret >= past);
			ret /= scaling;
		} else ret = next();
		return (int)((long)ret + a);
	}
}
