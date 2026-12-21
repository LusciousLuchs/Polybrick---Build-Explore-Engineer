// core/Lattice.hpp: the brick lattice: units, world scale, chunk addressing and the 24 axis-aligned orientations.
// See docs/ARCHITECTURE.md, section 1.
namespace PolyBrick;

public static partial class G {
	// ---- Units ------------------------------------------------------------------------------------------------------
	// A tick is the smallest lattice step: 0.8 mm at toy scale. A stud is 10 ticks and a plate is 4. The grid is the same
	// in every direction, so a part turned onto its side still lands on whole ticks. Every connection point is a whole
	// number of ticks too: stud centres sit half a stud (5 ticks) in from a part's edge, and offset parts such as jumper
	// plates shift them by another half stud.
	public const long kTicksPerStud = 10;
	public const long kTicksPerPlate = 4;
	public const int kPlatesPerBrick = 3;

	public const double kToyTickMm = 0.8;     // part models in art/bricks are built at toy scale
	public const double kWorldScale = 37.5;   // toy millimetres to game millimetres
	public const double kTickM = kToyTickMm * kWorldScale / 1000.0;  // 0.03 m
	public const double kStudM = kTickM * kTicksPerStud;              // 0.30 m
	public const double kPlateM = kTickM * kTicksPerPlate;            // 0.12 m

	// Terrain is stored in cells of 1 stud x 1 plate x 1 stud, grouped into sections of 64 x 64 x 64 cells.
	// A chunk is one column of sections: 64 x 64 studs (19.2 m x 19.2 m).
	public const int kSectionCells = 64;

	// ---- Integer helpers --------------------------------------------------------------------------------------------
	public static long floorDiv(long a, long b) {
		long q = a / b;
		return (a % b != 0 && ((a < 0) != (b < 0))) ? q - 1 : q;
	}
	public static long floorMod(long a, long b) => a - floorDiv(a, b) * b;

	// ---- Ticks and metres -------------------------------------------------------------------------------------------
	public static DVec3 toMeters(IVec3 ticks) => new DVec3(ticks.x * kTickM, ticks.y * kTickM, ticks.z * kTickM);

	public static long roundToTick(double meters) {
		double t = meters / kTickM;
		return (long)(t < 0 ? t - 0.5 : t + 0.5);
	}
	public static IVec3 nearestTick(DVec3 m) => new IVec3(roundToTick(m.x), roundToTick(m.y), roundToTick(m.z));

	// The minimum corner of a cell, in ticks.
	public static IVec3 ticksOf(Cell c) => new IVec3(c.x * kTicksPerStud, c.y * kTicksPerPlate, c.z * kTicksPerStud);
	// The cell that contains a tick position.
	public static Cell cellContaining(IVec3 t) =>
		new Cell(floorDiv(t.x, kTicksPerStud), floorDiv(t.y, kTicksPerPlate), floorDiv(t.z, kTicksPerStud));

	public static SectionCoord sectionOf(Cell c) =>
		new SectionCoord(floorDiv(c.x, kSectionCells), floorDiv(c.y, kSectionCells), floorDiv(c.z, kSectionCells));
	public static LocalCell localOf(Cell c) =>
		new LocalCell((int)floorMod(c.x, kSectionCells), (int)floorMod(c.y, kSectionCells), (int)floorMod(c.z, kSectionCells));
	public static Cell cellOf(SectionCoord s, LocalCell l) =>
		new Cell(s.x * kSectionCells + l.x, s.y * kSectionCells + l.y, s.z * kSectionCells + l.z);
	// Index into a section's 64^3 cell array. X varies fastest, then Z, then Y, so one layer of a section is contiguous.
	public static int localIndex(LocalCell l) => l.x + kSectionCells * (l.z + kSectionCells * l.y);

	// ---- Boxes ------------------------------------------------------------------------------------------------------
	// The box a part occupies after turning it by `o` about its local origin and moving it to `at`.
	public static TickBox place(TickBox local, Orientation o, IVec3 at) {
		IVec3 a = o.apply(local.min), b = o.apply(local.max);
		static long lo(long p, long q) => p < q ? p : q;
		static long hi(long p, long q) => p < q ? q : p;
		return new TickBox(new IVec3(lo(a.x, b.x), lo(a.y, b.y), lo(a.z, b.z)) + at, new IVec3(hi(a.x, b.x), hi(a.y, b.y), hi(a.z, b.z)) + at);
	}

	// The box of a brick-family part `studsX` x `studsZ` studs and `plates` plates tall, sitting on its local origin.
	public static TickBox partBox(int studsX, int studsZ, int plates) =>
		new TickBox(new IVec3(0, 0, 0), new IVec3(studsX * kTicksPerStud, plates * kTicksPerPlate, studsZ * kTicksPerStud));
}

public struct IVec3 : IEquatable<IVec3> {
	public long x, y, z;
	public IVec3(long x, long y, long z) { this.x = x; this.y = y; this.z = z; }
	public static IVec3 operator +(IVec3 a, IVec3 o) => new IVec3(a.x + o.x, a.y + o.y, a.z + o.z);
	public static IVec3 operator -(IVec3 a, IVec3 o) => new IVec3(a.x - o.x, a.y - o.y, a.z - o.z);
	public static bool operator ==(IVec3 a, IVec3 b) => a.x == b.x && a.y == b.y && a.z == b.z;
	public static bool operator !=(IVec3 a, IVec3 b) => !(a == b);
	public bool Equals(IVec3 o) => this == o;
	public override bool Equals(object o) => o is IVec3 v && this == v;
	public override int GetHashCode() => HashCode.Combine(x, y, z);
	public override string ToString() => sprintf("(%d, %d, %d)", x, y, z);
}

public struct DVec3 {
	public double x, y, z;
	public DVec3(double x, double y, double z) { this.x = x; this.y = y; this.z = z; }
	public override string ToString() => sprintf("(%g, %g, %g)", x, y, z);
}

// ---- Terrain cells and sections ---------------------------------------------------------------------------------
// A cell coordinate counts studs on X and Z and plates on Y.
public struct Cell : IEquatable<Cell> {
	public long x, y, z;
	public Cell(long x, long y, long z) { this.x = x; this.y = y; this.z = z; }
	public static bool operator ==(Cell a, Cell b) => a.x == b.x && a.y == b.y && a.z == b.z;
	public static bool operator !=(Cell a, Cell b) => !(a == b);
	public bool Equals(Cell o) => this == o;
	public override bool Equals(object o) => o is Cell v && this == v;
	public override int GetHashCode() => HashCode.Combine(x, y, z);
}
public struct SectionCoord : IEquatable<SectionCoord> {
	public long x, y, z;
	public SectionCoord(long x, long y, long z) { this.x = x; this.y = y; this.z = z; }
	public static bool operator ==(SectionCoord a, SectionCoord b) => a.x == b.x && a.y == b.y && a.z == b.z;
	public static bool operator !=(SectionCoord a, SectionCoord b) => !(a == b);
	public bool Equals(SectionCoord o) => this == o;
	public override bool Equals(object o) => o is SectionCoord v && this == v;
	public override int GetHashCode() => HashCode.Combine(x, y, z);
}
public struct LocalCell : IEquatable<LocalCell> {
	public int x, y, z;
	public LocalCell(int x, int y, int z) { this.x = x; this.y = y; this.z = z; }
	public static bool operator ==(LocalCell a, LocalCell b) => a.x == b.x && a.y == b.y && a.z == b.z;
	public static bool operator !=(LocalCell a, LocalCell b) => !(a == b);
	public bool Equals(LocalCell o) => this == o;
	public override bool Equals(object o) => o is LocalCell v && this == v;
	public override int GetHashCode() => HashCode.Combine(x, y, z);
}

// ---- Orientations -----------------------------------------------------------------------------------------------
public enum Axis : byte { X, Y, Z }

// One of the 24 rotations that map lattice axes onto lattice axes. Index 0 is the identity.
// Rotations are right-handed: about(Axis.Y, 1) turns +X into -Z and +Z into +X.
public struct Orientation : IEquatable<Orientation> {
	public const int kCount = 24;

	public static Orientation fromIndex(int i) => new Orientation(i);
	public static Orientation yaw(int quarterTurns) => about(Axis.Y, quarterTurns);

	public int index() => idx_;
	public IVec3 apply(IVec3 v) {
		long[] m = L.table[idx_];
		return new IVec3(m[0] * v.x + m[1] * v.y + m[2] * v.z, m[3] * v.x + m[4] * v.y + m[5] * v.z,
		                 m[6] * v.x + m[7] * v.y + m[8] * v.z);
	}
	// (a * b).apply(v) == a.apply(b.apply(v)): b first, then a.
	public static Orientation operator *(Orientation a, Orientation b) {
		long[] A = L.table[a.idx_], B = L.table[b.idx_];
		var m = new long[9];
		for (int r = 0; r < 3; ++r)
			for (int c = 0; c < 3; ++c) m[r * 3 + c] = A[r * 3 + 0] * B[0 * 3 + c] + A[r * 3 + 1] * B[1 * 3 + c] + A[r * 3 + 2] * B[2 * 3 + c];
		return new Orientation(L.find(m));
	}
	public Orientation inverse() {
		long[] A = L.table[idx_];
		var m = new long[9];
		for (int r = 0; r < 3; ++r)
			for (int c = 0; c < 3; ++c) m[r * 3 + c] = A[c * 3 + r];  // a rotation's inverse is its transpose
		return new Orientation(L.find(m));
	}
	// True if the part keeps its top facing up (one of the four yaw turns).
	public bool upright() => apply(new IVec3(0, 1, 0)) == new IVec3(0, 1, 0);

	public static bool operator ==(Orientation a, Orientation b) => a.idx_ == b.idx_;
	public static bool operator !=(Orientation a, Orientation b) => a.idx_ != b.idx_;
	public bool Equals(Orientation o) => idx_ == o.idx_;
	public override bool Equals(object o) => o is Orientation v && v.idx_ == idx_;
	public override int GetHashCode() => idx_;

	Orientation(int i) { idx_ = (byte)(i >= 0 && i < kCount ? i : 0); }

	public static Orientation about(Axis axis, int quarterTurns) {
		int q = (int)floorMod(quarterTurns, 4);
		// One right-handed quarter turn about each axis.
		long[] m = axis switch {
			Axis.X => new long[] { 1, 0, 0, 0, 0, -1, 0, 1, 0 },
			Axis.Y => new long[] { 0, 0, 1, 0, 1, 0, -1, 0, 0 },
			_ => new long[] { 0, -1, 0, 1, 0, 0, 0, 0, 1 },
		};
		Orientation step = new Orientation(L.find(m)), @out = new Orientation();
		for (int i = 0; i < q; ++i) @out = step * @out;
		return @out;
	}

	byte idx_;

}

// A half-open box of ticks: it covers min.x <= x < max.x, and the same on Y and Z.
public struct TickBox : IEquatable<TickBox> {
	public IVec3 min, max;
	public TickBox(IVec3 min, IVec3 max) { this.min = min; this.max = max; }
	public IVec3 size() => max - min;
	public static bool operator ==(TickBox a, TickBox b) => a.min == b.min && a.max == b.max;
	public static bool operator !=(TickBox a, TickBox b) => !(a == b);
	public bool Equals(TickBox o) => this == o;
	public override bool Equals(object o) => o is TickBox v && this == v;
	public override int GetHashCode() => HashCode.Combine(min, max);
}

file static class L {
	// Every signed permutation matrix with determinant +1, identity first (row-major 3x3).
	public static readonly long[][] table = build();
	static long[][] build() {
		var @out = new long[24][];
		int[][] perms = { new[] { 0, 1, 2 }, new[] { 0, 2, 1 }, new[] { 1, 0, 2 }, new[] { 1, 2, 0 }, new[] { 2, 0, 1 }, new[] { 2, 1, 0 } };
		int n = 0;
		foreach (int[] p in perms)
			for (int signs = 0; signs < 8; ++signs) {
				var m = new long[9];
				for (int r = 0; r < 3; ++r) m[r * 3 + p[r]] = ((signs >> r) & 1) != 0 ? -1 : 1;
				long det = m[0] * (m[4] * m[8] - m[5] * m[7]) - m[1] * (m[3] * m[8] - m[5] * m[6]) + m[2] * (m[3] * m[7] - m[4] * m[6]);
				if (det == 1) @out[n++] = m;
			}
		return @out;
	}
	public static int find(long[] m) {
		for (int i = 0; i < 24; ++i) {
			bool same = true;
			for (int k = 0; k < 9 && same; ++k) same = table[i][k] == m[k];
			if (same) return i;
		}
		return 0;
	}
}
