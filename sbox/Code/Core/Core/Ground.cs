// src/core/assembly/Ground.hpp: what parts stand on. The scene asks the ground three things: is a box inside it, where
// are its studs, and where does a ray hit it. The editor's build plate is a FlatGround (solid below y = 0, a stud at
// every stud centre on top); a survival world's terrain implements the same interface (world), so placing parts works
// the same everywhere.
namespace PolyBrick;

public abstract class Ground {
	// True if any of the box (ticks, max exclusive) is solid ground.
	public abstract bool intersects(TickBox box);
	// True if a ground stud stands with the centre of its base exactly at `pos`, facing up.
	public abstract bool studAt(IVec3 pos);
	// Calls `f` with the base centre of every ground stud whose keep-out could reach into `box`.
	public abstract void studsNear(TickBox box, Action<IVec3> f);
	// Nearest hit along the ray within `maxT` (in ray-direction units): its distance and the face it went in through.
	public abstract bool raycast(DVec3 origin, DVec3 dir, double maxT, ref double t, ref Dir face);
}

// An endless studded plate: solid below y = 0, studs at every stud centre on y = 0.
public sealed class FlatGround : Ground {
	public override bool intersects(TickBox box) => box.min.y < 0;
	public override bool studAt(IVec3 pos) =>
		pos.y == 0 && floorMod(pos.x, kTicksPerStud) == kTicksPerStud / 2 && floorMod(pos.z, kTicksPerStud) == kTicksPerStud / 2;
	public override void studsNear(TickBox box, Action<IVec3> f) {
		if (box.min.y > 2 || box.max.y < 0) return;
		for (long sx = floorDiv(box.min.x - 10, kTicksPerStud); sx * kTicksPerStud < box.max.x + 10; ++sx)
			for (long sz = floorDiv(box.min.z - 10, kTicksPerStud); sz * kTicksPerStud < box.max.z + 10; ++sz)
				f(new IVec3(sx * kTicksPerStud + kTicksPerStud / 2, 0, sz * kTicksPerStud + kTicksPerStud / 2));
	}
	public override bool raycast(DVec3 o, DVec3 d, double maxT, ref double t, ref Dir face) {
		if (d.y >= 0 || o.y <= 0) return false;
		t = -o.y / d.y;
		face = Dir.PosY;
		return t <= maxT;
	}
}
