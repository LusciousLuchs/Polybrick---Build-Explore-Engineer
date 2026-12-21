#!/usr/bin/env python3
"""A first pass from PolyBrick's C++ to C#: the mechanical rewrites only (types, std:: names, casts, ->, ::, range
for, push_back). Its output is a draft to finish by hand with the compiler and sbox/PORTING.md: it marks with /*REF*/
every `auto&` and `X&` local (a reference in C++; in C# a struct copy unless it's a class or a `ref` local), and
leaves anything it doesn't know alone.

    python3 sbox/tools/cpp2cs.py src/life/Species.cpp > draft.cs
"""
import re
import sys

TYPES = [
    (r'std::int64_t', 'long'), (r'std::uint64_t', 'ulong'), (r'std::uint32_t', 'uint'), (r'std::int32_t', 'int'),
    (r'std::uint16_t', 'ushort'), (r'std::int16_t', 'short'), (r'std::uint8_t', 'byte'), (r'std::int8_t', 'sbyte'),
    (r'std::size_t', 'int'), (r'\bsize_t\b', 'int'), (r'std::ptrdiff_t', 'long'), (r'\bunsigned long long\b', 'ulong'),
    (r'\bunsigned\b', 'uint'), (r'\blong long\b', 'long'),
    (r'std::string_view', 'string'), (r'std::string', 'string'), (r'const char\s*\*', 'string'),
    (r'std::vector<', 'List<'), (r'std::unordered_map<', 'Dictionary<'), (r'std::map<', 'SortedDictionary<'),
    (r'std::unordered_set<', 'HashSet<'), (r'std::set<', 'SortedSet<'), (r'std::deque<', 'List<'),
    (r'std::pair<', 'ValueTuple<'), (r'std::optional<', 'Nullable<'),
]

MATH = ['floor', 'ceil', 'sqrt', 'sin', 'cos', 'tan', 'asin', 'acos', 'atan', 'atan2', 'exp', 'log', 'log2', 'pow',
        'fabs', 'abs', 'llabs', 'hypot', 'fmod', 'cbrt', 'erfc', 'round', 'lround', 'llround', 'trunc', 'isfinite',
        'isnan', 'fmin', 'fmax', 'max', 'min', 'clamp', 'swap']

CAST_TYPES = r'(float|double|int|long|uint|ulong|byte|sbyte|ushort|short|bool|char)'


def convert(src):
    out = []
    for line in src.split('\n'):
        s = line
        if re.match(r'\s*#\s*(include|pragma)', s):
            continue
        if re.match(r'\s*(namespace [\w:]+ \{|\}\s*//\s*namespace|using namespace)', s):
            continue
        for a, b in TYPES:
            s = re.sub(a, b, s)
        # std::array<T, N> name -> T[] name
        s = re.sub(r'std::array<([^,<>]+),\s*([^<>]+)>', r'\1[] /*\2*/', s)
        # static_cast<T>(x) -> (T)(x)
        s = re.sub(r'static_cast<([^<>]+)>\(', r'(\1)(', s)
        s = re.sub(r'reinterpret_cast<([^<>]+)>\(', r'(\1)(', s)
        # std::max<T>( -> max(
        s = re.sub(r'std::(max|min|clamp)<[^<>()]+>\(', r'\1(', s)
        for m in MATH:
            s = re.sub(r'std::' + m + r'\(', m + '(', s)
        s = s.replace('std::to_string(', 'toStr(')
        s = s.replace('std::move(', '(')
        s = s.replace('std::numeric_limits<float>::max()', 'float.MaxValue')
        s = s.replace('std::numeric_limits<double>::max()', 'double.MaxValue')
        s = s.replace('std::numeric_limits<double>::infinity()', 'double.PositiveInfinity')
        s = s.replace('std::numeric_limits<float>::infinity()', 'float.PositiveInfinity')
        s = s.replace('nullptr', 'null')
        s = s.replace('->', '.')
        # functional casts: float(x) -> (float)(x), not after an identifier (a declaration) or a dot
        s = re.sub(r'(?<![\w.])' + CAST_TYPES + r'\(', r'(\1)(', s)
        # literals
        s = re.sub(r'\b(0x[0-9a-fA-F]+|\d+)ull\b', r'\1UL', s)
        s = re.sub(r'\b(0x[0-9a-fA-F]+|\d+)ULL\b', r'\1UL', s)
        s = re.sub(r'\b(0x[0-9a-fA-F]+|\d+)ll\b', r'\1L', s)
        s = re.sub(r'\b(0x[0-9a-fA-F]+|\d+)LL\b', r'\1L', s)
        # range for
        s = re.sub(r'for \(const auto& (\w+) : ', r'foreach (var \1 in ', s)
        s = re.sub(r'for \(auto& (\w+) : ', r'foreach (var /*REF*/ \1 in ', s)
        s = re.sub(r'for \(auto (\w+) : ', r'foreach (var \1 in ', s)
        s = re.sub(r'for \(const ([\w.<>, ]+?)& (\w+) : ', r'foreach (\1 \2 in ', s)
        s = re.sub(r'for \(([\w.<>, ]+?)& (\w+) : ', r'foreach (\1 /*REF*/ \2 in ', s)
        s = re.sub(r'for \(([\w.<>]+) (\w+) : ', r'foreach (\1 \2 in ', s)
        # locals and parameters
        s = re.sub(r'\bconst auto& ', 'var ', s)
        s = re.sub(r'\bauto& ', 'var /*REF*/ ', s)
        s = re.sub(r'\bconst auto\b', 'var', s)
        s = re.sub(r'\bauto\b', 'var', s)
        s = re.sub(r'\bconst ([\w.<>, ]+?)& ', r'\1 ', s)
        s = re.sub(r'(?<=[(,] )([\w.<>]+)& (\w+)', r'ref \1 \2', s)
        s = re.sub(r'^(\s+)([\w.<>]+)& (\w+) = ', r'\1\2 /*REF*/ \3 = ', s)
        s = s.replace('constexpr ', 'const ')
        s = re.sub(r'\bconst override\b', 'override', s)
        s = re.sub(r'\) const \{', ') {', s)
        s = re.sub(r'\) const;', ');', s)
        s = re.sub(r'\) const$', ')', s)
        s = re.sub(r'\binline\b ', '', s)
        # containers
        s = s.replace('.push_back(', '.Add(').replace('.emplace_back(', '.Add(')
        s = re.sub(r'(\w+(?:\[[^\]]*\])?(?:\.\w+)*)\.size\(\)', r'size(\1)', s)
        s = re.sub(r'(\w+(?:\[[^\]]*\])?(?:\.\w+)*)\.empty\(\)', r'empty(\1)', s)
        s = s.replace('.clear()', '.Clear()')
        s = re.sub(r'(\w+(?:\.\w+)*)\.back\(\)', r'back(\1)', s)
        s = re.sub(r'(\w+(?:\.\w+)*)\.front\(\)', r'\1[0]', s)
        s = re.sub(r'(\w+(?:\.\w+)*)\.pop_back\(\)', r'popBack(\1)', s)
        s = s.replace('std::printf(', 'Console.Write(sprintf(')
        # namespaces: a::b -> a.b
        s = re.sub(r'std::', '', s)
        s = s.replace('::', '.')
        out.append(s)
    return '\n'.join(out)


if __name__ == '__main__':
    for path in sys.argv[1:]:
        with open(path) as f:
            sys.stdout.write('// ---- ' + path + '\n' + convert(f.read()) + '\n')
