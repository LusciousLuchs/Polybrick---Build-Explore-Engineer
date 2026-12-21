// core/util/Json.hpp, Json.cpp: a small, null-safe reading layer (the C++ wraps yyjson) and a deterministic writer.
// Reading a missing key gives an empty Value, so callers can chain lookups and supply defaults.
// The parser reads as yyjson does with its default flags: strict JSON, positive integers are unsigned and negative ones
// signed, integers too big for 64 bits become reals; members keep file order and get() finds the first of a name.
using System.Globalization;
using System.Text;

namespace PolyBrick;

public static partial class json {
	public enum Kind : byte { Null, Bool, SInt, UInt, Real, Str, Arr, Obj }

	// One parsed value (yyjson_val).
	public sealed class Node {
		public Kind kind;
		public bool b;
		public long i;     // SInt
		public ulong u;    // UInt
		public double d;   // Real
		public string s;
		public List<Node> items;                    // Arr
		public List<(string key, Node val)> members;   // Obj, in file order
	}

	public struct Value {
		readonly Node v_;
		public Value(Node v) { v_ = v; }

		public bool exists() => v_ != null;
		public bool isString() => v_ != null && v_.kind == Kind.Str;
		public bool isArray() => v_ != null && v_.kind == Kind.Arr;
		public bool isObject() => v_ != null && v_.kind == Kind.Obj;
		public bool isNumber() => v_ != null && (v_.kind == Kind.SInt || v_.kind == Kind.UInt || v_.kind == Kind.Real);

		public Value get(string key) {   // object member, or empty
			if (!isObject()) return new Value(null);
			foreach (var m in v_.members)
				if (m.key == key) return new Value(m.val);
			return new Value(null);
		}
		public Value at(long i) => new Value(isArray() && i >= 0 && i < v_.items.Count ? v_.items[(int)i] : null);   // array element, or empty
		public int size() => isArray() ? v_.items.Count : isObject() ? v_.members.Count : 0;   // array length or object member count

		public string asString(string def = "") => isString() ? v_.s : def;
		public double asNumber(double def = 0) {
			if (v_ == null) return def;
			switch (v_.kind) {
				case json.Kind.SInt: return v_.i;
				case json.Kind.UInt: return v_.u;
				case json.Kind.Real: return v_.d;
				default: return def;
			}
		}
		public long asInt(long def = 0) {
			if (v_ == null) return def;
			if (v_.kind == Kind.SInt) return v_.i;
			if (v_.kind == Kind.UInt) return (long)v_.u;
			return def;
		}
		public bool asBool(bool def = false) => v_ != null && v_.kind == Kind.Bool ? v_.b : def;

		public string str(string key, string def = "") => get(key).asString(def);
		public double number(string key, double def = 0) => get(key).asNumber(def);
		public long integer(string key, long def = 0) => get(key).asInt(def);

		// [x, y, z] of integers.
		public bool vec3(ref IVec3 @out) {
			var v = new long[3];
			if (!ints(v, 3)) return false;
			@out = new IVec3(v[0], v[1], v[2]);
			return true;
		}
		// An array of exactly n integers.
		public bool ints(long[] @out, int n) {
			if (!isArray() || size() != n) return false;
			for (int k = 0; k < n; ++k) {
				Node e = v_.items[k];
				if (e.kind != Kind.SInt && e.kind != Kind.UInt) return false;
				@out[k] = e.kind == Kind.SInt ? e.i : (long)e.u;
			}
			return true;
		}

		// An array's elements (nothing, for anything else).
		public IEnumerable<Value> items() {
			if (!isArray()) yield break;
			foreach (var e in v_.items) yield return new Value(e);
		}
		// An object's member names, in file order (nothing, for anything else).
		public List<string> keys() {
			var @out = new List<string>();
			if (!isObject()) return @out;
			foreach (var m in v_.members) @out.Add(m.key);
			return @out;
		}

		public Node raw() => v_;
	}

	public sealed class Document {
		Node doc_;

		// On failure, appends "<path>: <reason> at byte N" to errors.
		public bool loadFile(string path, ref string errors) {
			string text = files.read(path);
			if (text == null) {
				errors += path + ": cannot open\n";
				return false;
			}
			return parse(text, path, ref errors);
		}
		public bool parse(string text, string name, ref string errors) {
			doc_ = null;
			var p = new Parser(text);
			Node n = p.document(out string msg, out int pos);
			if (n == null) {
				errors += name + ": " + msg + " at byte " + toStr(pos) + "\n";
				return false;
			}
			doc_ = n;
			return true;
		}
		public Value root() => new Value(doc_);
	}

	// Builds JSON text. Output is deterministic: the same calls give the same bytes.
	public sealed class Writer {
		readonly StringBuilder out_ = new StringBuilder();
		bool needComma_ = false;
		bool breakNext_ = false;
		int depth_ = 0;

		void comma() {
			if (needComma_) out_.Append(breakNext_ ? ",\n" : ",");
			else if (breakNext_) out_.Append('\n');
			if (breakNext_) out_.Append(' ', depth_);
			breakNext_ = false;
		}
		public Writer newline() {   // a line break before the next item, for readable files
			breakNext_ = true;
			return this;
		}
		public Writer beginObject() {
			comma();
			out_.Append('{');
			needComma_ = false;
			++depth_;
			return this;
		}
		public Writer endObject() {
			--depth_;
			if (breakNext_) {
				out_.Append('\n');
				out_.Append(' ', max(0, depth_));
				breakNext_ = false;
			}
			out_.Append('}');
			needComma_ = true;
			return this;
		}
		public Writer beginArray() {
			comma();
			out_.Append('[');
			needComma_ = false;
			++depth_;
			return this;
		}
		public Writer endArray() {
			--depth_;
			if (breakNext_) {
				out_.Append('\n');
				out_.Append(' ', max(0, depth_));
				breakNext_ = false;
			}
			out_.Append(']');
			needComma_ = true;
			return this;
		}
		public Writer key(string k) {
			value(k);
			out_.Append(':');
			needComma_ = false;
			return this;
		}
		public Writer value(string s) {
			comma();
			L.quote(out_, s, false);
			needComma_ = true;
			return this;
		}
		public Writer value(long v) {
			comma();
			out_.Append(v.ToString(CultureInfo.InvariantCulture));
			needComma_ = true;
			return this;
		}
		public Writer value(int v) => value((long)v);
		public Writer value(uint v) => value((long)v);
		public Writer value(double v) {
			comma();
			if (!double.IsFinite(v)) v = 0;
			out_.Append(toChars(v));   // the shortest text that reads back as exactly the same double
			needComma_ = true;
			return this;
		}
		public Writer value(float v) => value((double)v);
		public Writer value(bool v) {
			comma();
			out_.Append(v ? "true" : "false");
			needComma_ = true;
			return this;
		}
		public Writer raw(string jsonText) {   // an already-valid JSON value
			comma();
			out_.Append(jsonText);
			needComma_ = true;
			return this;
		}

		public string text() => out_.ToString();
	}

	// Serializes a parsed value back to compact JSON text, as yyjson_val_write does (used to carry unknown sections
	// through a save).
	public static string toText(Value v) {
		if (!v.exists()) return "null";
		var sb = new StringBuilder();
		L.write(sb, v.raw());
		return sb.ToString();
	}

	// The shortest digits of a finite double and where the decimal point goes in them: v = 0.digits * 10^point.
	public static void shortest(double v, out string digits, out int point) {
		string r = Math.Abs(v).ToString("R", CultureInfo.InvariantCulture);   // shortest round-trip (.NET Core 3.0+)
		int e = r.IndexOfAny(new[] { 'E', 'e' });
		string mant = e < 0 ? r : r.Substring(0, e);
		int exp = e < 0 ? 0 : int.Parse(r.Substring(e + 1), CultureInfo.InvariantCulture);
		int dot = mant.IndexOf('.');
		digits = mant.Replace(".", "");
		point = (dot < 0 ? mant.Length : dot) + exp;
		int lead = 0;
		while (lead < digits.Length - 1 && digits[lead] == '0') { lead++; point--; }
		digits = digits.Substring(lead).TrimEnd('0');
		if (digits.Length == 0) { digits = "0"; point = 1; }
	}

	// std::to_chars(double) with no format: the shortest round-trip digits as %f or %e, whichever is shorter (%f on a tie).
	public static string toChars(double v) {
		if (v == 0) return double.IsNegative(v) ? "-0" : "0";
		shortest(v, out string d, out int p);
		int n = d.Length, X = p - 1;
		string fx = p <= 0 ? "0." + new string('0', -p) + d : p >= n ? d + new string('0', p - n) : d.Substring(0, p) + "." + d.Substring(p);
		string sc = d.Substring(0, 1) + (n > 1 ? "." + d.Substring(1) : "") + "e" + (X < 0 ? "-" : "+") + Math.Abs(X).ToString("00", CultureInfo.InvariantCulture);
		return (v < 0 ? "-" : "") + (fx.Length <= sc.Length ? fx : sc);
	}

	// A strict JSON reader with yyjson's number types and error messages (positions are UTF-16 offsets).
	sealed class Parser {
		readonly string t;
		int p;
		string err;
		int errPos;
		public Parser(string text) { t = text ?? ""; }

		Node fail(string msg, int at) {
			if (err == null) { err = msg; errPos = at; }
			return null;
		}

		public Node document(out string msg, out int pos) {
			msg = null;
			pos = 0;
			if (t.Length == 0) { msg = "input length is 0"; return null; }
			ws();
			Node n = value();
			if (n != null) {
				ws();
				if (p < t.Length) n = fail("unexpected content after document", p);
			}
			if (n == null) { msg = err ?? "unexpected character"; pos = errPos; }
			return n;
		}

		void ws() {
			while (p < t.Length && (t[p] == ' ' || t[p] == '\t' || t[p] == '\n' || t[p] == '\r')) p++;
		}

		Node value() {
			if (p >= t.Length) return fail("unexpected end of data", p);
			char c = t[p];
			switch (c) {
				case '{': return obj();
				case '[': return arr();
				case '"': {
					string s = str();
					return s == null ? null : new Node { kind = Kind.Str, s = s };
				}
				case 't': return lit("true", new Node { kind = Kind.Bool, b = true }, "invalid literal, expected a valid literal such as 'true'");
				case 'f': return lit("false", new Node { kind = Kind.Bool, b = false }, "invalid literal, expected a valid literal such as 'false'");
				case 'n': return lit("null", new Node { kind = Kind.Null }, "invalid literal, expected a valid literal such as 'null'");
				default:
					if (c == '-' || (c >= '0' && c <= '9')) return num();
					return fail("unexpected character", p);
			}
		}

		Node lit(string word, Node n, string msg) {
			if (string.CompareOrdinal(t, p, word, 0, word.Length) != 0) return fail(msg, p);
			p += word.Length;
			return n;
		}

		Node num() {
			int st = p;
			bool neg = false;
			if (t[p] == '-') { neg = true; p++; }
			if (p >= t.Length) return fail("unexpected end of data", p);
			if (t[p] < '0' || t[p] > '9') return fail("no digit after minus sign", p);
			if (t[p] == '0' && p + 1 < t.Length && t[p + 1] >= '0' && t[p + 1] <= '9') return fail("number with leading zero is not allowed", p);
			while (p < t.Length && t[p] >= '0' && t[p] <= '9') p++;
			bool real = false;
			if (p < t.Length && t[p] == '.') {
				real = true;
				p++;
				if (p >= t.Length || t[p] < '0' || t[p] > '9') return fail("no digit after decimal point", p);
				while (p < t.Length && t[p] >= '0' && t[p] <= '9') p++;
			}
			if (p < t.Length && (t[p] == 'e' || t[p] == 'E')) {
				real = true;
				p++;
				if (p < t.Length && (t[p] == '+' || t[p] == '-')) p++;
				if (p >= t.Length || t[p] < '0' || t[p] > '9') return fail("no digit after exponent sign", p);
				while (p < t.Length && t[p] >= '0' && t[p] <= '9') p++;
			}
			string s = t.Substring(st, p - st);
			if (!real) {
				if (neg) {
					if (long.TryParse(s, NumberStyles.AllowLeadingSign, CultureInfo.InvariantCulture, out long iv)) return new Node { kind = Kind.SInt, i = iv };
				} else if (ulong.TryParse(s, NumberStyles.None, CultureInfo.InvariantCulture, out ulong uv)) return new Node { kind = Kind.UInt, u = uv };
			}
			double d = double.Parse(s, NumberStyles.Float, CultureInfo.InvariantCulture);
			if (double.IsInfinity(d)) return fail("number is infinity when parsed as double", st);
			return new Node { kind = Kind.Real, d = d };
		}

		string str() {
			p++;   // the opening quote
			var sb = new StringBuilder();
			while (true) {
				if (p >= t.Length) { fail("unexpected end of data", p); return null; }
				char c = t[p];
				if (c == '"') { p++; return sb.ToString(); }
				if (c == '\\') {
					p++;
					if (p >= t.Length) { fail("unexpected end of data", p); return null; }
					char e = t[p++];
					switch (e) {
						case '"': sb.Append('"'); break;
						case '\\': sb.Append('\\'); break;
						case '/': sb.Append('/'); break;
						case 'b': sb.Append('\b'); break;
						case 'f': sb.Append('\f'); break;
						case 'n': sb.Append('\n'); break;
						case 'r': sb.Append('\r'); break;
						case 't': sb.Append('\t'); break;
						case 'u': {
							if (p + 4 > t.Length || !int.TryParse(t.Substring(p, 4), NumberStyles.HexNumber, CultureInfo.InvariantCulture, out int cp)) {
								fail("invalid escaped sequence in string", p - 2);
								return null;
							}
							sb.Append((char)cp);
							p += 4;
							break;
						}
						default: fail("invalid escaped sequence in string", p - 2); return null;
					}
					continue;
				}
				if (c < 0x20) { fail("unexpected control character in string", p); return null; }
				sb.Append(c);
				p++;
			}
		}

		Node arr() {
			p++;
			var n = new Node { kind = Kind.Arr, items = new List<Node>() };
			ws();
			if (p < t.Length && t[p] == ']') { p++; return n; }
			int comma = -1;
			while (true) {
				ws();
				if (p < t.Length && t[p] == ']') return fail("trailing comma is not allowed", comma);
				Node v = value();
				if (v == null) return null;
				n.items.Add(v);
				ws();
				if (p >= t.Length) return fail("unexpected end of data", p);
				if (t[p] == ',') { comma = p++; continue; }
				if (t[p] == ']') { p++; return n; }
				return fail("unexpected character, expected a comma or a closing bracket", p);
			}
		}

		Node obj() {
			p++;
			var n = new Node { kind = Kind.Obj, members = new List<(string, Node)>() };
			ws();
			if (p < t.Length && t[p] == '}') { p++; return n; }
			int comma = -1;
			while (true) {
				ws();
				if (p >= t.Length) return fail("unexpected end of data", p);
				if (t[p] == '}') return fail("trailing comma is not allowed", comma);
				if (t[p] != '"') return fail("unexpected character, expected a string for object key", p);
				string k = str();
				if (k == null) return null;
				ws();
				if (p >= t.Length) return fail("unexpected end of data", p);
				if (t[p] != ':') return fail("unexpected character, expected a colon after object key", p);
				p++;
				ws();
				Node v = value();
				if (v == null) return null;
				n.members.Add((k, v));
				ws();
				if (p >= t.Length) return fail("unexpected end of data", p);
				if (t[p] == ',') { comma = p++; continue; }
				if (t[p] == '}') { p++; return n; }
				return fail("unexpected character, expected a comma or a closing brace", p);
			}
		}
	}
}

file static class L {
	public static void quote(StringBuilder o, string s, bool yy) {
		o.Append('"');
		foreach (char c in s) {
			switch (c) {
				case '"': o.Append("\\\""); break;
				case '\\': o.Append("\\\\"); break;
				case '\n': o.Append("\\n"); break;
				case '\r': o.Append("\\r"); break;
				case '\t': o.Append("\\t"); break;
				case '\b' when yy: o.Append("\\b"); break;
				case '\f' when yy: o.Append("\\f"); break;
				default:
					if (c < 0x20) o.Append("\\u").Append(((int)c).ToString(yy ? "X4" : "x4", CultureInfo.InvariantCulture));
					else o.Append(c);
					break;
			}
		}
		o.Append('"');
	}

	// yyjson's real format: fixed with ".0" for whole numbers up to 21 digits, 0.000ddd down to 1e-6, else 1.5e-7 / 1e22.
	public static string yyReal(double v) {
		if (v == 0) return double.IsNegative(v) ? "-0.0" : "0.0";
		if (!double.IsFinite(v)) return "null";
		json.shortest(v, out string d, out int p);
		int n = d.Length;
		string body;
		if (n <= p && p <= 21) body = d + new string('0', p - n) + ".0";
		else if (0 < p && p <= 21) body = d.Substring(0, p) + "." + d.Substring(p);
		else if (-6 < p && p <= 0) body = "0." + new string('0', -p) + d;
		else body = d.Substring(0, 1) + (n > 1 ? "." + d.Substring(1) : "") + "e" + (p - 1).ToString(CultureInfo.InvariantCulture);
		return (v < 0 ? "-" : "") + body;
	}

	public static void write(StringBuilder o, json.Node n) {
		switch (n.kind) {
			case json.Kind.Null: o.Append("null"); break;
			case json.Kind.Bool: o.Append(n.b ? "true" : "false"); break;
			case json.Kind.SInt: o.Append(n.i.ToString(CultureInfo.InvariantCulture)); break;
			case json.Kind.UInt: o.Append(n.u.ToString(CultureInfo.InvariantCulture)); break;
			case json.Kind.Real: o.Append(yyReal(n.d)); break;
			case json.Kind.Str: quote(o, n.s, true); break;
			case json.Kind.Arr:
				o.Append('[');
				for (int k = 0; k < n.items.Count; ++k) {
					if (k > 0) o.Append(',');
					write(o, n.items[k]);
				}
				o.Append(']');
				break;
			case json.Kind.Obj:
				o.Append('{');
				for (int k = 0; k < n.members.Count; ++k) {
					if (k > 0) o.Append(',');
					quote(o, n.members[k].key, true);
					o.Append(':');
					write(o, n.members[k].val);
				}
				o.Append('}');
				break;
		}
	}
}
