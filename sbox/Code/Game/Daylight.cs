// The light of the hour (SurvivalGame::lighting): the sun and moon where survival.skyAt puts them, the sky's colour, and
// the ambient light from above and below; firelight from lit stations nearby. Colours are 0..1 (the C++ game's).
using Sandbox;

namespace PolyBrick;

public struct Daylight {
	public DVec3 sunDir;         // towards the light (the sun, or the moon by night), world axes, unit
	public Vector3 sunCol, fillCol, ambSky, ambGround;
	public Color sky;
	public List<(DVec3 pos, Vector3 color, float reach)> lamps;

	static float smooth(float a, float b, float x) {
		float t = Math.Clamp((x - a) / (b - a), 0f, 1f);
		return t * t * (3 - 2 * t);
	}
	static Vector3 lerp3(Vector3 a, Vector3 b, float t) => a + (b - a) * t;
	static Color lerpC(Color a, Color b, float t) => new Color(a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t, 1);

	public static Daylight of(survival.SurvivalWorld w, survival.Rules rules, float brightness, DVec3 eye) {
		var L = new Daylight();
		survival.SkyState sky = w.sky();
		float sunY = (float)sky.sun.y;
		float day = smooth(-0.12f, 0.25f, sunY);       // 0 night, 1 day
		float dusk = (1 - smooth(0.0f, 0.35f, Math.Abs(sunY))) * smooth(-0.25f, 0.0f, sunY);
		// By night the moon lights the land, as brightly as it's full and high; with no moon, only starlight.
		float moonUp = smooth(-0.05f, 0.2f, (float)sky.moon.y);
		float moon = 0.3f + 0.7f * sky.moonLit * moonUp;
		DVec3 sun = sky.sun;
		if (sunY < 0) {
			sun = moonUp > 0 ? new DVec3(sky.moon.x, Math.Max(0.2, sky.moon.y), sky.moon.z) : new DVec3(-sky.sun.x, 0.6, -sky.sun.z);
			double l = Math.Sqrt(sun.x * sun.x + sun.y * sun.y + sun.z * sun.z);
			sun = new DVec3(sun.x / l, sun.y / l, sun.z / l);
		}
		L.sunDir = sun;
		Vector3 dayCol = new(1.0f, 0.96f, 0.88f), duskCol = new(1.0f, 0.62f, 0.36f), moonCol = new(0.16f * moon, 0.2f * moon, 0.32f * moon);
		L.sunCol = lerp3(lerp3(moonCol, dayCol, day), duskCol, dusk * 0.7f);
		float nightAmb = 0.85f + 0.3f * sky.moonLit * moonUp;
		L.fillCol = lerp3(new Vector3(0.08f, 0.1f, 0.18f) * nightAmb, new Vector3(0.75f, 0.84f, 1.0f), day);
		L.ambSky = lerp3(new Vector3(0.09f, 0.11f, 0.2f) * nightAmb, new Vector3(0.74f, 0.80f, 0.90f), day);
		L.ambGround = lerp3(new Vector3(0.05f, 0.05f, 0.07f) * nightAmb, new Vector3(0.46f, 0.44f, 0.40f), day);
		// Settings > Graphics > Brightness lifts shadows, mostly at night.
		float b = 1.0f + (brightness - 1.0f) * (1.0f - 0.8f * day);
		L.ambSky *= b;
		L.ambGround *= b;
		L.fillCol *= b;
		Color nightSky = Color.FromBytes(12, 18, 36), daySky = Color.FromBytes(148, 196, 236), duskSky = Color.FromBytes(236, 150, 96);
		L.sky = lerpC(lerpC(nightSky, daySky, day), duskSky, dusk * 0.6f);
		// Lit fires and furnaces near the eye, nearest first.
		var lamps = new List<(double d, DVec3 pos, Vector3 color, float reach)>();
		foreach (survival.Station s in w.stations()) {
			survival.StationDef d = rules.station(s.def);
			if (!s.lit || !d.hasLight) continue;
			DVec3 c = w.stationCenter(s);
			double dist = Math.Sqrt((c.x - eye.x) * (c.x - eye.x) + (c.z - eye.z) * (c.z - eye.z));
			if (dist > 80) continue;
			float power = 1.2f + 2.4f * (1 - day);
			lamps.Add((dist, new DVec3(c.x, c.y + 0.4, c.z), new Vector3(d.light[0] / 255f, d.light[1] / 255f, d.light[2] / 255f) * power, 10));
		}
		lamps.Sort((x, y) => x.d.CompareTo(y.d));
		L.lamps = lamps.Take(16).Select(x => (x.pos, x.color, x.reach)).ToList();
		return L;
	}
}
