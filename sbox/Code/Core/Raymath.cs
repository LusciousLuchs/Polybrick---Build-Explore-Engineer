// foundry::compat's raylib-style maths (Foundry engine/compat/raymath.hpp), the part the game's CPU-side mesh work uses:
// the same types, field order and formulas, so results match the C++ to the bit. Matrices follow raylib's convention
// (row vector, v' = v * M, translation in m12..m14).
namespace PolyBrick;

public static partial class compat {
	public struct Vector3 {
		public float x, y, z;
		public Vector3(float x, float y, float z) { this.x = x; this.y = y; this.z = z; }
	}
	public struct Color {
		public byte r, g, b, a;
		public Color(byte r, byte g, byte b, byte a) { this.r = r; this.g = g; this.b = b; this.a = a; }
	}
	public struct Matrix {
		public float m0, m4, m8, m12;
		public float m1, m5, m9, m13;
		public float m2, m6, m10, m14;
		public float m3, m7, m11, m15;
		public Matrix(float m0, float m4, float m8, float m12, float m1, float m5, float m9, float m13, float m2, float m6,
		              float m10, float m14, float m3, float m7, float m11, float m15) {
			this.m0 = m0; this.m4 = m4; this.m8 = m8; this.m12 = m12;
			this.m1 = m1; this.m5 = m5; this.m9 = m9; this.m13 = m13;
			this.m2 = m2; this.m6 = m6; this.m10 = m10; this.m14 = m14;
			this.m3 = m3; this.m7 = m7; this.m11 = m11; this.m15 = m15;
		}
	}

	public static Matrix MatrixIdentity() => new(1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1);
	public static Matrix MatrixTranslate(float x, float y, float z) => new(1, 0, 0, x, 0, 1, 0, y, 0, 0, 1, z, 0, 0, 0, 1);
	public static Matrix MatrixScale(float x, float y, float z) => new(x, 0, 0, 0, 0, y, 0, 0, 0, 0, z, 0, 0, 0, 0, 1);
	public static Matrix MatrixRotateY(float a) {
		Matrix r = MatrixIdentity();
		float c = MathF.Cos(a), s = MathF.Sin(a);
		r.m0 = c; r.m2 = -s; r.m8 = s; r.m10 = c;
		return r;
	}
	public static Matrix MatrixMultiply(Matrix left, Matrix right) => new(
		left.m0 * right.m0 + left.m1 * right.m4 + left.m2 * right.m8 + left.m3 * right.m12,
		left.m4 * right.m0 + left.m5 * right.m4 + left.m6 * right.m8 + left.m7 * right.m12,
		left.m8 * right.m0 + left.m9 * right.m4 + left.m10 * right.m8 + left.m11 * right.m12,
		left.m12 * right.m0 + left.m13 * right.m4 + left.m14 * right.m8 + left.m15 * right.m12,
		left.m0 * right.m1 + left.m1 * right.m5 + left.m2 * right.m9 + left.m3 * right.m13,
		left.m4 * right.m1 + left.m5 * right.m5 + left.m6 * right.m9 + left.m7 * right.m13,
		left.m8 * right.m1 + left.m9 * right.m5 + left.m10 * right.m9 + left.m11 * right.m13,
		left.m12 * right.m1 + left.m13 * right.m5 + left.m14 * right.m9 + left.m15 * right.m13,
		left.m0 * right.m2 + left.m1 * right.m6 + left.m2 * right.m10 + left.m3 * right.m14,
		left.m4 * right.m2 + left.m5 * right.m6 + left.m6 * right.m10 + left.m7 * right.m14,
		left.m8 * right.m2 + left.m9 * right.m6 + left.m10 * right.m10 + left.m11 * right.m14,
		left.m12 * right.m2 + left.m13 * right.m6 + left.m14 * right.m10 + left.m15 * right.m14,
		left.m0 * right.m3 + left.m1 * right.m7 + left.m2 * right.m11 + left.m3 * right.m15,
		left.m4 * right.m3 + left.m5 * right.m7 + left.m6 * right.m11 + left.m7 * right.m15,
		left.m8 * right.m3 + left.m9 * right.m7 + left.m10 * right.m11 + left.m11 * right.m15,
		left.m12 * right.m3 + left.m13 * right.m7 + left.m14 * right.m11 + left.m15 * right.m15);
	public static Vector3 Vector3Transform(Vector3 v, Matrix m) => new(
		m.m0 * v.x + m.m4 * v.y + m.m8 * v.z + m.m12,
		m.m1 * v.x + m.m5 * v.y + m.m9 * v.z + m.m13,
		m.m2 * v.x + m.m6 * v.y + m.m10 * v.z + m.m14);
}
