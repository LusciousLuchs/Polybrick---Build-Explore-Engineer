// <cmath> and <algorithm> as the C++ game calls them: a float overload where C++ has one (std::sin(float) is sinf), so
// a translated call keeps the C++ precision; integer arguments go to the double overload, as in C++. std::sort and
// std::stable_sort, step for step as libstdc++ does them. See sbox/PORTING.md.
namespace PolyBrick;

public static partial class G {
	// ---------------------------------------------------------------- <cmath>
	public static double sqrt(double x) => Math.Sqrt(x);
	public static float sqrt(float x) => MathF.Sqrt(x);
	public static double sqrt(long x) => Math.Sqrt(x);
	public static double sin(double x) => Math.Sin(x);
	public static float sin(float x) => MathF.Sin(x);
	public static double sin(long x) => Math.Sin(x);
	public static double cos(double x) => Math.Cos(x);
	public static float cos(float x) => MathF.Cos(x);
	public static double cos(long x) => Math.Cos(x);
	public static double tan(double x) => Math.Tan(x);
	public static float tan(float x) => MathF.Tan(x);
	public static double asin(double x) => Math.Asin(x);
	public static float asin(float x) => MathF.Asin(x);
	public static double acos(double x) => Math.Acos(x);
	public static float acos(float x) => MathF.Acos(x);
	public static double atan(double x) => Math.Atan(x);
	public static float atan(float x) => MathF.Atan(x);
	public static double atan2(double y, double x) => Math.Atan2(y, x);
	public static float atan2(float y, float x) => MathF.Atan2(y, x);
	public static double exp(double x) => Math.Exp(x);
	public static float exp(float x) => MathF.Exp(x);
	public static double log(double x) => Math.Log(x);
	public static float log(float x) => MathF.Log(x);
	public static double log2(double x) => Math.Log2(x);
	public static float log2(float x) => MathF.Log2(x);
	public static double log10(double x) => Math.Log10(x);
	public static double pow(double x, double y) => Math.Pow(x, y);
	public static float pow(float x, float y) => MathF.Pow(x, y);
	public static double cbrt(double x) => Math.Cbrt(x);
	public static float cbrt(float x) => MathF.Cbrt(x);
	public static double floor(double x) => Math.Floor(x);
	public static float floor(float x) => MathF.Floor(x);
	public static double ceil(double x) => Math.Ceiling(x);
	public static float ceil(float x) => MathF.Ceiling(x);
	public static double trunc(double x) => Math.Truncate(x);
	public static float trunc(float x) => MathF.Truncate(x);
	public static double fabs(double x) => Math.Abs(x);
	public static float fabs(float x) => Math.Abs(x);
	public static double abs(double x) => Math.Abs(x);
	public static float abs(float x) => Math.Abs(x);
	public static int abs(int x) => x < 0 ? -x : x;               // std::abs(int): wraps at INT_MIN as C++ does
	public static long abs(long x) => x < 0 ? -x : x;
	public static long llabs(long x) => x < 0 ? -x : x;
	public static float fmod(float a, float b) => a % b;
	public static float round(float x) => MathF.Round(x, MidpointRounding.AwayFromZero);
	public static long lround(float x) => (long)MathF.Round(x, MidpointRounding.AwayFromZero);
	public static long llround(double x) => lround(x);
	public static long llround(float x) => lround(x);
	public static double fmin(double a, double b) => double.IsNaN(a) ? b : double.IsNaN(b) ? a : a < b ? a : b;
	public static double fmax(double a, double b) => double.IsNaN(a) ? b : double.IsNaN(b) ? a : a < b ? b : a;
	public static float fmin(float a, float b) => float.IsNaN(a) ? b : float.IsNaN(b) ? a : a < b ? a : b;
	public static float fmax(float a, float b) => float.IsNaN(a) ? b : float.IsNaN(b) ? a : a < b ? b : a;
	public static bool isfinite(float x) => float.IsFinite(x);
	public static bool isnan(float x) => float.IsNaN(x);
	public static float sq(float x) => x * x;
	public static float max(float a, float b, float c) => max(max(a, b), c);
	public static float min(float a, float b, float c) => min(min(a, b), c);
	public static int max(int a, int b, int c) => max(max(a, b), c);
	public static int min(int a, int b, int c) => min(min(a, b), c);
	public static ulong max(ulong a, ulong b) => a < b ? b : a;
	public static ulong min(ulong a, ulong b) => b < a ? b : a;
	public static ushort max(ushort a, ushort b) => a < b ? b : a;
	public static ushort min(ushort a, ushort b) => b < a ? b : a;
	public static byte max(byte a, byte b) => a < b ? b : a;
	public static byte min(byte a, byte b) => b < a ? b : a;
	public static uint clamp(uint v, uint lo, uint hi) => v < lo ? lo : hi < v ? hi : v;

	// glibc's hypotf (sysdeps/ieee754/flt-32/e_hypotf.c): the sum of squares in double, rounded once.
	public static float hypot(float x, float y) {
		if (!float.IsFinite(x) || !float.IsFinite(y)) {
			if (float.IsInfinity(x) || float.IsInfinity(y)) return float.PositiveInfinity;
			return x + y;
		}
		double xd = x, yd = y;
		return (float)Math.Sqrt(xd * xd + yd * yd);
	}
	public static double hypot(long x, long y) => hypot((double)x, (double)y);

	// erfc as glibc's dbl-64 s_erf.c computes it (fdlibm's, with its polynomials split up as glibc has them).
	public static double erfc(double x) {
		const double tiny = 1e-300, half = 0.5, one = 1.0, two = 2.0, erx = 8.45062911510467529297e-01;
		const double pp0 = 1.28379167095512558561e-01, pp1 = -3.25042107247001499370e-01, pp2 = -2.84817495755985104766e-02,
			pp3 = -5.77027029648944159157e-03, pp4 = -2.37630166566501626084e-05;
		const double qq1 = 3.97917223959155352819e-01, qq2 = 6.50222499887672944485e-02, qq3 = 5.08130628187576562776e-03,
			qq4 = 1.32494738004321644526e-04, qq5 = -3.96022827877536812320e-06;
		const double pa0 = -2.36211856075265944077e-03, pa1 = 4.14856118683748331666e-01, pa2 = -3.72207876035701323847e-01,
			pa3 = 3.18346619901161753674e-01, pa4 = -1.10894694282396677476e-01, pa5 = 3.54783043256182359371e-02,
			pa6 = -2.16637559486879084300e-03;
		const double qa1 = 1.06420880400844228286e-01, qa2 = 5.40397917702171048937e-01, qa3 = 7.18286544141962662868e-02,
			qa4 = 1.26171219808761642112e-01, qa5 = 1.36370839120290507362e-02, qa6 = 1.19844998467991074170e-02;
		const double ra0 = -9.86494403484714822705e-03, ra1 = -6.93858572707181764372e-01, ra2 = -1.05586262253232909814e+01,
			ra3 = -6.23753324503260060396e+01, ra4 = -1.62396669462573470355e+02, ra5 = -1.84605092906711035994e+02,
			ra6 = -8.12874355063065934246e+01, ra7 = -9.81432934416914548592e+00;
		const double sa1 = 1.96512716674392571292e+01, sa2 = 1.37657754143519042600e+02, sa3 = 4.34565877475229228821e+02,
			sa4 = 6.45387271733267880336e+02, sa5 = 4.29008140027567833386e+02, sa6 = 1.08635005541779435134e+02,
			sa7 = 6.57024977031928170135e+00, sa8 = -6.04244152148580987438e-02;
		const double rb0 = -9.86494292470009928597e-03, rb1 = -7.99283237680523006574e-01, rb2 = -1.77579549177547519889e+01,
			rb3 = -1.60636384855821916062e+02, rb4 = -6.37566443368389627722e+02, rb5 = -1.02509513161107724954e+03,
			rb6 = -4.83519191608651397019e+02;
		const double sb1 = 3.03380607434824582924e+01, sb2 = 3.25792512996573918826e+02, sb3 = 1.53672958608443695994e+03,
			sb4 = 3.19985821950859553908e+03, sb5 = 2.55305040643316442583e+03, sb6 = 4.74528541206955367215e+02,
			sb7 = -2.24409524465858183362e+01;
		long bits = BitConverter.DoubleToInt64Bits(x);
		int hx = (int)(bits >> 32), ix = hx & 0x7fffffff;
		if (ix >= 0x7ff00000) return (double)(((uint)hx >> 31) << 1) + one / x;   // erfc(nan)=nan, erfc(+-inf)=0,2
		// glibc splits each polynomial into pairs (r1 + z2 r2 + z4 r3, not Horner's rule): the same here, step for step.
		if (ix < 0x3feb0000) {   // |x| < 0.84375
			if (ix < 0x3c700000) return one - x;   // |x| < 1/2**56
			double z = x * x;
			double r1 = pp0 + z * pp1, z2 = z * z;
			double r2 = pp2 + z * pp3, z4 = z2 * z2;
			double s1 = one + z * qq1;
			double s2 = qq2 + z * qq3;
			double s3 = qq4 + z * qq5;
			double r = r1 + z2 * r2 + z4 * pp4;
			double s = s1 + z2 * s2 + z4 * s3;
			double y = r / s;
			if (hx < 0x3fd00000) return one - (x + x * y);   // x < 1/4
			r = x * y;
			r += (x - half);
			return half - r;
		}
		if (ix < 0x3ff40000) {   // 0.84375 <= |x| < 1.25
			double s = Math.Abs(x) - one;
			double P1 = pa0 + s * pa1, s2 = s * s;
			double Q1 = one + s * qa1, s4 = s2 * s2;
			double P2 = pa2 + s * pa3, s6 = s4 * s2;
			double Q2 = qa2 + s * qa3;
			double P3 = pa4 + s * pa5;
			double Q3 = qa4 + s * qa5;
			double P4 = pa6;
			double Q4 = qa6;
			double P = P1 + s2 * P2 + s4 * P3 + s6 * P4;
			double Q = Q1 + s2 * Q2 + s4 * Q3 + s6 * Q4;
			if (hx >= 0) {
				double z = one - erx;
				return z - P / Q;
			} else {
				double z = erx + P / Q;
				return one + z;
			}
		}
		if (ix < 0x403c0000) {   // |x| < 28
			x = Math.Abs(x);
			double s = one / (x * x), R, S;
			if (ix < 0x4006db6d) {   // |x| < 1/.35 ~ 2.857143
				double R1 = ra0 + s * ra1, s2 = s * s;
				double S1 = one + s * sa1, s4 = s2 * s2;
				double R2 = ra2 + s * ra3, s6 = s4 * s2;
				double S2 = sa2 + s * sa3, s8 = s4 * s4;
				double R3 = ra4 + s * ra5;
				double S3 = sa4 + s * sa5;
				double R4 = ra6 + s * ra7;
				double S4 = sa6 + s * sa7;
				R = R1 + s2 * R2 + s4 * R3 + s6 * R4;
				S = S1 + s2 * S2 + s4 * S3 + s6 * S4 + s8 * sa8;
			} else {   // |x| >= 1/.35 ~ 2.857143
				if (hx < 0 && ix >= 0x40180000) return two - tiny;   // x < -6
				double R1 = rb0 + s * rb1, s2 = s * s;
				double S1 = one + s * sb1, s4 = s2 * s2;
				double R2 = rb2 + s * rb3, s6 = s4 * s2;
				double S2 = sb2 + s * sb3;
				double R3 = rb4 + s * rb5;
				double S3 = sb4 + s * sb5;
				double S4 = sb6 + s * sb7;
				R = R1 + s2 * R2 + s4 * R3 + s6 * rb6;
				S = S1 + s2 * S2 + s4 * S3 + s6 * S4;
			}
			double zz = BitConverter.Int64BitsToDouble(BitConverter.DoubleToInt64Bits(x) & unchecked((long)0xffffffff00000000UL));
			double r = Math.Exp(-zz * zz - 0.5625) * Math.Exp((zz - x) * (zz + x) + R / S);
			if (hx > 0) return r / x;
			return two - r / x;
		}
		if (hx > 0) return tiny * tiny;
		return two - tiny;
	}

	// ---------------------------------------------------------------- <algorithm>
	// std::sort as libstdc++ does it (introsort, median of three, a final insertion sort over runs of 16): elements that
	// compare equal end up where the C++ game puts them.
	public static void sort<T>(List<T> v, Func<T, T, bool> less) => sort(v, 0, v.Count, less);
	public static void sort<T>(List<T> v, int first, int last, Func<T, T, bool> less) {
		if (last - first < 2) return;
		Sorter<T>.introsortLoop(v, first, last, 2 * lg(last - first), less);
		Sorter<T>.finalInsertionSort(v, first, last, less);
	}
	public static void sort<T>(T[] a, Func<T, T, bool> less) {
		var v = new List<T>(a);
		sort(v, less);
		v.CopyTo(a);
	}
	public static void sort<T>(List<T> v) where T : IComparable<T> => sort(v, (a, b) => a.CompareTo(b) < 0);
	static int lg(int n) { int k = 0; while ((n >>= 1) != 0) k++; return k; }

	// std::stable_sort: equal elements keep their order (any stable sort gives the same result).
	public static void stableSort<T>(List<T> v, Func<T, T, bool> less) {
		if (v.Count < 2) return;
		var tmp = new T[v.Count];
		mergeSort(v, tmp, 0, v.Count, less);
	}
	static void mergeSort<T>(List<T> v, T[] tmp, int lo, int hi, Func<T, T, bool> less) {
		if (hi - lo < 2) return;
		int mid = lo + (hi - lo) / 2;
		mergeSort(v, tmp, lo, mid, less);
		mergeSort(v, tmp, mid, hi, less);
		int i = lo, j = mid, k = lo;
		while (i < mid && j < hi) tmp[k++] = less(v[j], v[i]) ? v[j++] : v[i++];
		while (i < mid) tmp[k++] = v[i++];
		while (j < hi) tmp[k++] = v[j++];
		for (k = lo; k < hi; ++k) v[k] = tmp[k];
	}

	// std::lower_bound over a sorted list.
	public static int lowerBound<T>(List<T> v, T value, Func<T, T, bool> less) {
		int first = 0, count = v.Count;
		while (count > 0) {
			int step = count / 2, it = first + step;
			if (less(v[it], value)) { first = it + 1; count -= step + 1; }
			else count = step;
		}
		return first;
	}
	// std::remove_if + erase
	public static int eraseIf<T>(List<T> v, Predicate<T> pred) => v.RemoveAll(pred);
}

file static class Sorter<T> {
	const int threshold = 16;

	public static void introsortLoop(List<T> v, int first, int last, int depth, Func<T, T, bool> less) {
		while (last - first > threshold) {
			if (depth == 0) {
				makeHeap(v, first, last, less);
				sortHeap(v, first, last, less);
				return;
			}
			--depth;
			int cut = partitionPivot(v, first, last, less);
			introsortLoop(v, cut, last, depth, less);
			last = cut;
		}
	}

	static void swap(List<T> v, int a, int b) { T t = v[a]; v[a] = v[b]; v[b] = t; }

	static void moveMedianToFirst(List<T> v, int result, int a, int b, int c, Func<T, T, bool> less) {
		if (less(v[a], v[b])) {
			if (less(v[b], v[c])) swap(v, result, b);
			else if (less(v[a], v[c])) swap(v, result, c);
			else swap(v, result, a);
		} else if (less(v[a], v[c])) swap(v, result, a);
		else if (less(v[b], v[c])) swap(v, result, c);
		else swap(v, result, b);
	}

	static int unguardedPartition(List<T> v, int first, int last, int pivot, Func<T, T, bool> less) {
		while (true) {
			while (less(v[first], v[pivot])) ++first;
			--last;
			while (less(v[pivot], v[last])) --last;
			if (!(first < last)) return first;
			swap(v, first, last);
			++first;
		}
	}

	static int partitionPivot(List<T> v, int first, int last, Func<T, T, bool> less) {
		int mid = first + (last - first) / 2;
		moveMedianToFirst(v, first, first + 1, mid, last - 1, less);
		return unguardedPartition(v, first + 1, last, first, less);
	}

	public static void finalInsertionSort(List<T> v, int first, int last, Func<T, T, bool> less) {
		if (last - first > threshold) {
			insertionSort(v, first, first + threshold, less);
			for (int i = first + threshold; i != last; ++i) unguardedLinearInsert(v, i, less);
		} else insertionSort(v, first, last, less);
	}

	static void insertionSort(List<T> v, int first, int last, Func<T, T, bool> less) {
		if (first == last) return;
		for (int i = first + 1; i != last; ++i) {
			if (less(v[i], v[first])) {
				T val = v[i];
				for (int k = i; k > first; --k) v[k] = v[k - 1];
				v[first] = val;
			} else unguardedLinearInsert(v, i, less);
		}
	}

	static void unguardedLinearInsert(List<T> v, int last, Func<T, T, bool> less) {
		T val = v[last];
		int next = last - 1;
		while (less(val, v[next])) {
			v[last] = v[next];
			last = next;
			--next;
		}
		v[last] = val;
	}

	static void adjustHeap(List<T> v, int first, int hole, int len, T value, Func<T, T, bool> less) {
		int top = hole, second = hole;
		while (second < (len - 1) / 2) {
			second = 2 * (second + 1);
			if (less(v[first + second], v[first + second - 1])) second--;
			v[first + hole] = v[first + second];
			hole = second;
		}
		if ((len & 1) == 0 && second == (len - 2) / 2) {
			second = 2 * (second + 1);
			v[first + hole] = v[first + second - 1];
			hole = second - 1;
		}
		int parent = (hole - 1) / 2;
		while (hole > top && less(v[first + parent], value)) {
			v[first + hole] = v[first + parent];
			hole = parent;
			parent = (hole - 1) / 2;
		}
		v[first + hole] = value;
	}

	static void makeHeap(List<T> v, int first, int last, Func<T, T, bool> less) {
		int len = last - first;
		if (len < 2) return;
		int parent = (len - 2) / 2;
		while (true) {
			adjustHeap(v, first, parent, len, v[first + parent], less);
			if (parent == 0) return;
			parent--;
		}
	}

	static void sortHeap(List<T> v, int first, int last, Func<T, T, bool> less) {
		while (last - first > 1) {
			--last;
			T value = v[last];
			v[last] = v[first];
			adjustHeap(v, first, 0, last - first, value, less);
		}
	}
}

public static partial class G {
	// .size() and .empty() on any container or string, so translated code reads as the C++.
	public static int size(string s) => s.Length;
	public static int size<T>(ICollection<T> c) => c.Count;
	public static bool empty<T>(ICollection<T> c) => c.Count == 0;
}

public static partial class G {
	// std::memcpy of a float into a uint32 (its IEEE 754 bits). BitConverter is on s&box's allow list.
	public static uint floatBits(float f) => BitConverter.SingleToUInt32Bits(f);
}
