// The machine, for the survival client: s&box's mouse and window, and the views the client's update drives (the
// ground streams here; the sea, the hit effects and their like are drawn by the Survivor's views each frame).
using Sandbox;

namespace PolyBrick;

public sealed class SboxHost : IClientHost {
	readonly TerrainView terrain_;
	readonly System.Diagnostics.Stopwatch clock_ = System.Diagnostics.Stopwatch.StartNew();
	public bool typing_;            // a text box on the HUD has the keyboard
	public double meshBudgetMs = 5;  // per frame, once the world has loaded
	public readonly List<(life.HitEvent hit, byte[] body, byte[] blood)> hits = new();   // for the effects view

	public SboxHost(TerrainView terrain) { terrain_ = terrain; }

	public (float x, float y) mouseDelta() { var d = Input.MouseDelta; return (d.x, d.y); }
	public bool cursorHidden() => Mouse.Visibility == MouseVisibility.Hidden;
	public void showCursor(bool on) => Mouse.Visibility = on ? MouseVisibility.Visible : MouseVisibility.Hidden;
	public bool windowFocused() => Application.IsFocused;
	public bool typing() => typing_;
	public string screenshot() {
		Game.TakeScreenshot();
		return "your Steam screenshots";
	}
	public double nowMs() => clock_.Elapsed.TotalMilliseconds;

	bool loading_ = true;
	public void terrainUpdate(DVec3 eye, float distance, float natureDistance, double snowYear) {
		terrain_.setSnowYear(snowYear);
		terrain_.update(eye, distance, loading_ ? 40 : meshBudgetMs);
	}
	public bool terrainReadyAround(DVec3 eye, int chunks) => terrain_.readyAround(eye, chunks);
	public void waterUpdate(DVec3 eye, float distance, float dt, bool loading) { loading_ = loading; }
	public void hitEffect(life.HitEvent h, byte[] body, byte[] blood, string bloodEffects) {
		if (bloodEffects == "off") return;
		hits.Add((h, body, blood));
		if (hits.Count > 64) hits.RemoveAt(0);
	}
	public void effectsUpdate(float dt, Func<double, double, double> groundY) { }
	public void effectsClear() => hits.Clear();
}
