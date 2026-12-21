// Core meshes as s&box models. The core's meshes are unindexed triangle lists in metres with y up (world.MeshArrays:
// positions, normals, uvs and an RGBA colour per vertex); here they are turned into s&box's frame (Space.Local) and
// given an index buffer that counts along.
using Sandbox;

namespace PolyBrick;

public static class Meshes {
	static Material ground_;
	// The vertex-colour material: our own shader (matte), or the engine's vertex_color.shader if ours can't be had.
	public static Material Ground => ground_ ??= Material.Create("polybrick_ground", "shaders/polybrick_vertex.shader")
	                                             ?? Material.FromShader("shaders/vertex_color.shader");

	public static Model FromArrays(world.MeshArrays a, Material mat) {
		int n = a.pos.Count / 3;
		if (n < 3) return null;
		var verts = new List<Vertex>(n);
		var idx = new List<int>(n);
		float lx = float.MaxValue, ly = float.MaxValue, lz = float.MaxValue, hx = float.MinValue, hy = float.MinValue, hz = float.MinValue;
		bool hasUv = a.uv.Count >= n * 2, hasCol = a.col.Count >= n * 4, hasNrm = a.nrm.Count >= n * 3;
		for (int i = 0; i < n; i++) {
			Vector3 p = Space.Local(a.pos[i * 3], a.pos[i * 3 + 1], a.pos[i * 3 + 2]);
			Vector3 nr = hasNrm ? Space.Dir(a.nrm[i * 3], a.nrm[i * 3 + 1], a.nrm[i * 3 + 2]) : Vector3.Up;
			var uv = hasUv ? new Vector4(a.uv[i * 2], a.uv[i * 2 + 1], 0, 0) : new Vector4(0, 0, 0, 0);
			var v = new Vertex(p, nr, Tangent(nr), uv);
			if (hasCol) v.Color = new Color32(a.col[i * 4], a.col[i * 4 + 1], a.col[i * 4 + 2], a.col[i * 4 + 3]);
			verts.Add(v);
			idx.Add(i);
			lx = MathF.Min(lx, p.x); ly = MathF.Min(ly, p.y); lz = MathF.Min(lz, p.z);
			hx = MathF.Max(hx, p.x); hy = MathF.Max(hy, p.y); hz = MathF.Max(hz, p.z);
		}
		var mesh = new Mesh(mat);
		mesh.CreateVertexBuffer(n, verts);
		mesh.CreateIndexBuffer(n, idx);
		mesh.Bounds = new BBox(new Vector3(lx, ly, lz), new Vector3(hx, hy, hz));
		return Model.Builder.AddMesh(mesh).Create();
	}

	// Any direction across the normal (the material has no picture to line up).
	public static Vector3 Tangent(Vector3 n) {
		var a = MathF.Abs(n.z) < 0.9f ? new Vector3(0, 0, 1) : new Vector3(1, 0, 0);
		var t = Vector3.Cross(a, n);
		float l = t.Length;
		return l > 1e-6f ? t / l : new Vector3(1, 0, 0);
	}
}
