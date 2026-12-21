// Where things are. The core works in metres with y up: yaw 0 looks along +z, and +x is on your left. s&box works in
// inches with z up: x forward, y left. A point goes over as (x, y, z) -> (z, x, y), a turn of the axes (so triangles
// keep their winding and the world isn't mirrored), and from metres to inches.
//
// The world is up to 100,000 km across, far past what floats hold to the millimetre, so s&box is shown everything
// relative to an origin near the player (the C++ renderer's floating origin, BrickRenderer::setOrigin). The origin jumps
// in steps of 256 m; whatever was placed relative to the old one is placed again (Moved counts the jumps).
using Sandbox;

namespace PolyBrick;

public static class Space {
	public const float InchesPerMetre = 1f / 0.0254f;
	public const double Step = 256.0;   // metres between the origins the view can use

	public static DVec3 Origin { get; private set; }
	public static int Moved { get; private set; }

	// Keep the origin within a step of the eye; true when it moved (everything must be placed again).
	public static bool Follow(DVec3 eye) {
		double ox = Math.Floor(eye.x / Step) * Step, oz = Math.Floor(eye.z / Step) * Step;
		if (ox == Origin.x && oz == Origin.z && Moved > 0) return false;
		Origin = new DVec3(ox, 0, oz);
		Moved++;
		return true;
	}

	// A point in the world (metres) as an s&box position.
	public static Vector3 ToWorld(DVec3 p) =>
		new Vector3((float)(p.z - Origin.z), (float)(p.x - Origin.x), (float)(p.y - Origin.y)) * InchesPerMetre;
	public static Vector3 ToWorld(double x, double y, double z) => ToWorld(new DVec3(x, y, z));
	// A point relative to some corner (metres, small): no origin, just the turn and the scale.
	public static Vector3 Local(float x, float y, float z) => new Vector3(z, x, y) * InchesPerMetre;
	// A direction (no scale).
	public static Vector3 Dir(DVec3 d) => new Vector3((float)d.z, (float)d.x, (float)d.y);
	public static Vector3 Dir(float x, float y, float z) => new Vector3(z, x, y);
	// And back: an s&box position as world metres.
	public static DVec3 FromWorld(Vector3 w) =>
		new DVec3(w.y / InchesPerMetre + Origin.x, w.z / InchesPerMetre + Origin.y, w.x / InchesPerMetre + Origin.z);

	// The view's turn for the core's yaw and pitch (radians): s&box yaws to the left as the core does, and pitches down.
	public static Rotation Look(float yaw, float pitch) => Rotation.From(-pitch * 180f / MathF.PI, yaw * 180f / MathF.PI, 0);
}
