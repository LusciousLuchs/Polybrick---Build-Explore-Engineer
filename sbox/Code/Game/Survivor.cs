// Survival on s&box: the one component the scene needs. It loads the game's data, opens (or makes) the world, and runs
// the survival client (Code/Core/Game/SurvivalClient, the C++ SurvivalGame's logic) every frame; then it shows the world
// through s&box: the camera at the player's eye, the sun and the sky's light, the ground (TerrainView), the trees,
// rocks, plants and workstations (NatureView) and the HUD.
//
// Worlds are folders under worlds/ in the game's data folder, saved as the C++ game saves them (the same files open in
// either game).
using Sandbox;

namespace PolyBrick;

[Title("PolyBrick survival")]
public sealed class Survivor : Component {
	[Property] public string WorldName { get; set; } = "My world";
	[Property] public long Seed { get; set; } = 0;   // for a new world: 0 picks one at random

	public SurvivalClient client;
	public ClientSettings settings = new();
	public string error = "";       // why the world couldn't be opened, for the HUD
	PartLibrary parts_;
	world.FeatureLibrary features_;
	survival.Rules rules_;
	life.SpeciesLibrary species_;
	SboxControls controls_;
	SboxHost host_;
	TerrainView terrain_;
	NatureView nature_;
	GameObject camObj_, sunObj_, terrainRoot_, natureRoot_;
	CameraComponent cam_;
	DirectionalLight sun_;
	AmbientLight ambient_;
	ScreenPanel screen_;
	Hud hud_;

	public int TerrainChunks => terrain_?.Count ?? 0;
	public int TerrainTriangles => terrain_?.Triangles ?? 0;
	public int NatureChunks => nature_?.Count ?? 0;
	public int NatureTriangles => nature_?.Triangles ?? 0;

	public static string WorldDir(string name) => "worlds/" + name;

	protected override void OnStart() {
		G.files = new GameFiles();
		string errors = "";
		parts_ = new PartLibrary();
		features_ = new world.FeatureLibrary();
		rules_ = new survival.Rules();
		species_ = new life.SpeciesLibrary();
		bool ok = parts_.loadPack("data", ref errors) && features_.load("data/world/features.json", ref errors) &&
		          rules_.load("data/survival", parts_, ref errors);
		bool haveSpecies = ok && species_.load("data/life/species.json", ref errors);
		if (!ok) {
			error = "The game's data couldn't be read: " + errors;
			Log.Warning($"{error}");
		}

		terrainRoot_ = new GameObject(GameObject, true, "terrain");
		// The scene's camera (survival.scene has one), or one of our own.
		cam_ = Scene.Camera;
		if (cam_ == null) {
			camObj_ = new GameObject(GameObject, true, "camera");
			cam_ = camObj_.AddComponent<CameraComponent>();
		} else camObj_ = cam_.GameObject;
		cam_.ZNear = 4;                 // inches: a tenth of a metre
		cam_.ZFar = 400 * Space.InchesPerMetre;
		cam_.FovAxis = CameraComponent.Axis.Vertical;
		sunObj_ = new GameObject(GameObject, true, "sun");
		sun_ = sunObj_.AddComponent<DirectionalLight>();
		sun_.Shadows = true;
		ambient_ = GameObject.AddComponent<AmbientLight>();
		screen_ = GameObject.GetComponent<ScreenPanel>() ?? GameObject.AddComponent<ScreenPanel>();

		if (ok) {
			survival.SurvivalWorld w = openWorld(WorldDir(WorldName), haveSpecies ? species_ : null, ref errors);
			if (w == null) error = "The world couldn't be opened: " + errors;
			else {
				terrain_ = new TerrainView(w.terrain(), terrainRoot_);
				host_ = new SboxHost(terrain_);
				controls_ = new SboxControls(settings);
				client = new SurvivalClient(rules_, features_, settings, controls_, host_, WorldDir(WorldName), w);
				natureRoot_ = new GameObject(GameObject, true, "nature");
				nature_ = new NatureView(features_, rules_, natureRoot_);
				if (nature_.errors.Length != 0) Log.Warning($"Some models couldn't be read:\n{nature_.errors}");
			}
		}
		hud_ = new Hud(this);
		screen_.GetPanel().AddChild(hud_);
	}

	survival.SurvivalWorld openWorld(string dir, life.SpeciesLibrary species, ref string errors) {
		if (G.files.exists(dir + "/world.json")) {
			var info = new survival.WorldInfo();
			double t = 0;
			if (!survival.SurvivalWorld.readInfo(dir, ref info, ref t, ref errors)) return null;
			var w = new survival.SurvivalWorld(rules_, features_, info, species);
			return w.load(dir, ref errors) ? w : null;
		}
		var @in = new survival.WorldInfo();
		@in.name = WorldName;
		@in.created = DateTime.Now.ToString("yyyy-MM-dd");
		@in.game = "s&box";
		@in.gen.seed = Seed != 0 ? (ulong)Seed : (ulong)new Random().NextInt64(1, long.MaxValue);
		var nw = new survival.SurvivalWorld(rules_, features_, @in, species);
		nw.startNew();
		if (!G.files.makeDirs(dir) || !nw.save(dir, ref errors)) return null;
		return nw;
	}

	protected override void OnUpdate() {
		if (client == null) return;
		float dt = Math.Min(Time.Delta, 0.1f);
		controls_.suppressed = hud_ != null && hud_.Typing;
		host_.typing_ = hud_ != null && hud_.Typing;
		Space.Follow(client.eye());
		client.update(dt);
		if (client.exitToMenu_ || client.quit_) {
			client.exitToMenu_ = client.quit_ = false;
			Game.Close();
			return;
		}
		Space.Follow(client.eye());   // (the update may have moved the player across a step)
		showView();
		showNature();
	}

	void showView() {
		DVec3 eye = client.eye();
		camObj_.WorldPosition = Space.ToWorld(eye);
		camObj_.WorldRotation = Rotation.LookAt(Space.Dir(client.forward()), Vector3.Up);
		cam_.FieldOfView = settings.fov;
		cam_.ZFar = (settings.terrainDistance + 60) * Space.InchesPerMetre;
		Daylight L = Daylight.of(client.world_, rules_, settings.brightness, eye);
		sunObj_.WorldRotation = Rotation.LookAt(-Space.Dir(L.sunDir), Vector3.Up);
		sun_.LightColor = new Color(L.sunCol.x, L.sunCol.y, L.sunCol.z);
		sun_.Shadows = settings.sunShadows > 0;
		ambient_.Color = new Color((L.ambSky.x + L.ambGround.x) * 0.5f, (L.ambSky.y + L.ambGround.y) * 0.5f, (L.ambSky.z + L.ambGround.z) * 0.5f);
		cam_.BackgroundColor = L.sky;
	}

	// Trees and the rest: studded up close, merged per chunk further off (SurvivalGame::draw's ranges).
	void showNature() {
		var rg = new NatureView.Ranges();
		rg.near = Math.Max(8f, settings.detailDistance);
		rg.middle = Math.Max(rg.near + 10, 64f);
		rg.far = client.natureDistance();
		nature_.update(client.featureCache_, client.eye(), rg, client.loading_ ? 40.0 : 4.0);
		SurvivalClient.Target t = client.target_;
		nature_.updateStations(client.world_, t.kind == SurvivalClient.TargetKind.Station ? t.station : 0);
	}

	protected override void OnDestroy() {
		client?.shutdown();
		terrain_?.clear();
		nature_?.clear();
		Mouse.Visibility = MouseVisibility.Auto;
	}
}
