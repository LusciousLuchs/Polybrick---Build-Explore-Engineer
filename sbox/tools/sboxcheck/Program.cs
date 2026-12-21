// Checks every framework type, method and field an assembly's code uses against s&box's code-access rules,
// the way the s&box compiler does for game code: hard blocks first, then the allow list for each member and type.
// The rules are read as data from the engine's own rule files (Sandbox.Compiling/Compiler/Access/Rules).
using System.Reflection;
using System.Reflection.Emit;
using System.Text;
using System.Text.RegularExpressions;

static class Program
{
    static readonly HashSet<string> wholesale = new(StringComparer.OrdinalIgnoreCase);
    static readonly List<Regex> allow = new(), deny = new(), block = new(), unblock = new();
    static Assembly target;
    static readonly SortedDictionary<string, SortedSet<string>> problems = new(StringComparer.Ordinal);
    static string where = "";

    static int Main(string[] args)
    {
        if (args.Length < 2) { Console.Error.WriteLine("usage: SboxCheck <rules folder> <assembly.dll>"); return 2; }
        LoadRules(args[0]);
        target = Assembly.LoadFrom(Path.GetFullPath(args[1]));
        var flags = BindingFlags.Public | BindingFlags.NonPublic | BindingFlags.Instance | BindingFlags.Static | BindingFlags.DeclaredOnly;
        int methods = 0;
        foreach (var t in target.GetTypes())
        {
            where = t.FullName;
            // A `delegate` declaration has no base list in the source, which is where s&box looks (AccessWalker.VisitBaseList):
            // MulticastDelegate only shows up in the compiled type, so it isn't held against one.
            bool isDelegate = t.BaseType == typeof(MulticastDelegate);
            if (t.BaseType != null && !isDelegate) CheckType(t.BaseType);
            // Only the interfaces this type names itself (an enum's or an exception's come with its base)
            var inherited = t.BaseType?.GetInterfaces() ?? Type.EmptyTypes;
            foreach (var i in t.GetInterfaces().Except(inherited)) CheckType(i);
            for (var b = isDelegate ? null : t.BaseType; b != null; b = b.BaseType)
                if (!Ours(b) && !Derivable(b)) { Report("derives from " + TypeName(b, false)); break; }
            foreach (var f in t.GetFields(flags)) { where = t.FullName + "." + f.Name; CheckType(f.FieldType); }
            foreach (var m in t.GetMethods(flags).Cast<MethodBase>().Concat(t.GetConstructors(flags)))
            {
                where = t.FullName + "." + m.Name;
                methods++;
                if (m is MethodInfo mi) CheckType(mi.ReturnType);
                foreach (var p in m.GetParameters()) CheckType(p.ParameterType);
                Body(m);
            }
        }
        Console.WriteLine($"Checked {methods} methods in {target.GetName().Name}.");
        if (problems.Count == 0) { Console.WriteLine("Nothing s&box would refuse."); return 0; }
        Console.WriteLine($"{problems.Count} things s&box would refuse:");
        foreach (var (k, v) in problems)
        {
            Console.WriteLine("  " + k);
            foreach (var w in v.Take(4)) Console.WriteLine("      used in " + w);
            if (v.Count > 4) Console.WriteLine($"      ... and {v.Count - 4} more");
        }
        return 1;
    }

    // ---- rules (AccessRules.cs) ----
    static void LoadRules(string dir)
    {
        var lines = new List<string>();
        foreach (var name in new[] { "BaseAccess", "Types", "Numerics", "Reflection", "Exceptions", "Diagnostics", "Async", "CompilerGenerated" })
            lines.AddRange(Literals(File.ReadAllText(Path.Combine(dir, name + ".cs"))));
        var all = File.ReadAllText(Path.Combine(dir, "Rules.cs"));
        int a = all.IndexOf("string[] All =>", StringComparison.Ordinal), b = all.IndexOf("];", a, StringComparison.Ordinal);
        lines.AddRange(Literals(all.Substring(a, b - a)));
        foreach (var raw in lines)
        {
            var line = raw.Trim();
            if (line.Length == 0) continue;
            switch (line[0])
            {
                case '-': block.Add(Rx(line[1..])); break;
                case '+': unblock.Add(Rx(line[1..])); break;
                case '!': deny.Add(Rx(line[1..])); break;
                default:
                    int s = line.IndexOf('/');
                    if (line[(s + 1)..] == "*") wholesale.Add(line[..s]); else allow.Add(Rx(line));
                    break;
            }
        }
        Console.WriteLine($"{lines.Count} rules read.");
    }

    static IEnumerable<string> Literals(string src)
    {
        foreach (var l in src.Split('\n'))
        {
            var t = l.Trim();
            if (t.StartsWith("//")) continue;
            foreach (Match m in Regex.Matches(t, "\"((?:[^\"\\\\]|\\\\.)*)\""))
                yield return Regex.Unescape(m.Groups[1].Value);
        }
    }

    static Regex Rx(string w) => new("^" + Regex.Escape(w).Replace("\\*", ".*") + "$", RegexOptions.Compiled);
    static bool Any(List<Regex> rs, string s) { foreach (var r in rs) if (r.IsMatch(s)) return true; return false; }
    static bool Allowed(string s) => !Any(deny, s) && Any(allow, s);
    static bool Blocked(string s) => Any(block, s) && !Any(unblock, s);

    static void Report(string what) { if (!problems.TryGetValue(what, out var s)) problems[what] = s = new(StringComparer.Ordinal); s.Add(where); }
    static bool Ours(Type t) => t.Assembly == target;
    static string Asm(Type t) => t.Assembly.GetName().Name;

    // Rules.DerivableFramework*: what a game type may have in its base chain
    static readonly string[] derivableTypes = { "System.Object", "System.MarshalByRefObject", "System.StringComparer", "System.Random", "System.Lazy`1",
        "System.Threading.CancellationTokenSource", "System.ValueType", "System.Enum" };
    static readonly string[] derivableFamilies = { "System.Attribute", "System.EventArgs", "System.Exception", "System.IO.Stream", "System.IO.TextReader",
        "System.IO.TextWriter", "System.IO.BinaryReader", "System.IO.BinaryWriter" };
    static bool Derivable(Type t)
    {
        var d = t.IsConstructedGenericType ? t.GetGenericTypeDefinition() : t;
        if (derivableTypes.Contains(TypeName(d, false))) return true;
        if (d.Namespace is "System.Collections.Generic" or "System.Collections.ObjectModel") return true;
        for (var c = d; c != null; c = c.BaseType) if (derivableFamilies.Contains(TypeName(c, false))) return true;
        return false;
    }

    // ---- signatures (MemberSignature.cs) ----
    static string TypeName(Type t, bool withArgs)
    {
        if (t.IsArray) return TypeName(t.GetElementType(), withArgs) + "[]";
        if (t.IsPointer || t.IsByRef) return TypeName(t.GetElementType(), withArgs) + (t.IsPointer ? "*" : "");
        if (t.IsGenericParameter) return t.Name;
        string full = t.IsNested ? TypeName(t.DeclaringType, false) + "/" + t.Name : string.IsNullOrEmpty(t.Namespace) ? t.Name : t.Namespace + "." + t.Name;
        if (withArgs && t.IsGenericType)
        {
            var args = t.GetGenericArguments();
            int outer = t.IsNested ? t.DeclaringType.GetGenericArguments().Length : 0;
            if (args.Length > outer) full += "<" + string.Join(",", args.Skip(outer).Select(x => TypeName(x, true))) + ">";
        }
        return full;
    }

    static MethodBase Definition(MethodBase m)
    {
        if (m is MethodInfo { IsGenericMethod: true, IsGenericMethodDefinition: false } g) m = g.GetGenericMethodDefinition();
        if (m.DeclaringType is { IsConstructedGenericType: true } d) m = (MethodBase)d.GetGenericTypeDefinition().GetMemberWithSameMetadataDefinitionAs(m);
        return m;
    }

    static string MethodSig(MethodBase m)
    {
        m = Definition(m);
        var sb = new StringBuilder(TypeName(m.DeclaringType, false)).Append('.').Append(m.Name);
        if (m.IsGenericMethod) sb.Append('<').Append(string.Join(",", m.GetGenericArguments().Select(p => p.Name))).Append('>');
        var ps = m.GetParameters();
        if (ps.Length > 0) sb.Append("( ").Append(string.Join(", ", ps.Select(p => TypeName(p.ParameterType, true) + (p.ParameterType.IsByRef ? "&" : "")))).Append(" )");
        else sb.Append("()");
        return sb.ToString();
    }

    // ---- checks (AccessWalker.cs) ----
    static readonly HashSet<Type> seenTypes = new();
    static void CheckType(Type t)
    {
        if (t == typeof(System.Runtime.CompilerServices.DefaultInterpolatedStringHandler)) return;   // (see CheckMethod)
        if (t == null) return;
        if (t.IsArray || t.IsByRef || t.IsPointer) { CheckType(t.GetElementType()); return; }
        if (t.IsGenericParameter) return;
        if (!seenTypes.Add(t)) return;
        if (!Ours(t))
        {
            var sig = TypeName(t.IsConstructedGenericType ? t.GetGenericTypeDefinition() : t, false);
            if (Blocked(sig)) Report(sig);
            else if (!wholesale.Contains(Asm(t)) && !Allowed(Asm(t) + "/" + sig)) Report(Asm(t) + "/" + sig);
        }
        if (t.IsGenericType) foreach (var a in t.GetGenericArguments()) CheckType(a);
    }

    static readonly HashSet<MethodBase> seenMethods = new();
    static void CheckMethod(MethodBase m)
    {
        if (m is MethodInfo mi && mi.IsVirtual) { var root = mi.GetBaseDefinition(); if (root != null) m = root; }
        if (!seenMethods.Add(m)) return;
        var c = m.DeclaringType;
        // $"..." text: C# turns it into these calls only after s&box's check, which reads the source and allows it
        if (c == typeof(System.Runtime.CompilerServices.DefaultInterpolatedStringHandler)) return;
        if (!Ours(c))
        {
            var sig = MethodSig(m);
            if (Blocked(sig)) { Report(sig); return; }
            if (!wholesale.Contains(Asm(c)) && !Allowed(Asm(c) + "/" + sig)) Report(Asm(c) + "/" + sig);
        }
        if (m is MethodInfo r) CheckType(r.ReturnType);
        foreach (var p in m.GetParameters()) CheckType(p.ParameterType);
        if (m.IsGenericMethod) foreach (var a in m.GetGenericArguments()) CheckType(a);
        if (c.IsGenericType) foreach (var a in c.GetGenericArguments()) CheckType(a);
    }

    static void CheckField(FieldInfo f)
    {
        var c = f.DeclaringType;
        if (c != null && !Ours(c))
        {
            var sig = TypeName(c.IsConstructedGenericType ? c.GetGenericTypeDefinition() : c, false) + "." + f.Name;
            if (Blocked(sig)) { Report(sig); return; }
            if (!wholesale.Contains(Asm(c)) && Allowed(Asm(c) + "/" + sig)) { foreach (var a in c.GetGenericArguments()) CheckType(a); }
            else CheckType(c);
        }
        CheckType(f.FieldType);
    }

    // ---- IL ----
    static readonly OpCode[] one = new OpCode[256], two = new OpCode[256];
    static Program()
    {
        foreach (var fi in typeof(OpCodes).GetFields(BindingFlags.Public | BindingFlags.Static))
        {
            var op = (OpCode)fi.GetValue(null);
            ushort v = (ushort)op.Value;
            if (op.Size == 1) one[v] = op; else two[v & 0xff] = op;
        }
    }

    static void Body(MethodBase m)
    {
        var body = m.GetMethodBody();
        if (body == null) return;
        foreach (var l in body.LocalVariables) CheckType(l.LocalType);
        var il = body.GetILAsByteArray();
        var mod = m.Module;
        var targs = m.DeclaringType.IsGenericType ? m.DeclaringType.GetGenericArguments() : null;
        var margs = m.IsGenericMethod ? m.GetGenericArguments() : null;
        int i = 0;
        while (i < il.Length)
        {
            OpCode op;
            if (il[i] == 0xFE) { op = two[il[i + 1]]; i += 2; } else { op = one[il[i]]; i += 1; }
            switch (op.OperandType)
            {
                case OperandType.InlineNone: break;
                case OperandType.ShortInlineBrTarget: case OperandType.ShortInlineI: case OperandType.ShortInlineVar: i += 1; break;
                case OperandType.InlineVar: i += 2; break;
                case OperandType.InlineI8: case OperandType.InlineR: i += 8; break;
                case OperandType.InlineSwitch: { int n = BitConverter.ToInt32(il, i); i += 4 + 4 * n; break; }
                case OperandType.InlineString: case OperandType.InlineSig: case OperandType.InlineBrTarget:
                case OperandType.InlineI: case OperandType.ShortInlineR: i += 4; break;
                case OperandType.InlineMethod: case OperandType.InlineField: case OperandType.InlineType: case OperandType.InlineTok:
                {
                    int tok = BitConverter.ToInt32(il, i); i += 4;
                    MemberInfo mem;
                    try { mem = mod.ResolveMember(tok, targs, margs); } catch { continue; }
                    switch (mem)
                    {
                        case MethodBase mb: CheckMethod(mb); break;
                        case FieldInfo fi: CheckField(fi); break;
                        case Type ty: CheckType(ty); break;
                    }
                    break;
                }
                default: throw new Exception("operand " + op.OperandType);
            }
        }
    }
}
