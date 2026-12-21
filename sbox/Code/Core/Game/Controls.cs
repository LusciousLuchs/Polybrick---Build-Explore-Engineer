// What the survival client (SurvivalClient.cs, from src/game/SurvivalGame) needs from the machine it runs on, kept to
// plain C# so the client stays in Code/Core. The action list is app/Controls.hpp's, in its order; the keys behind them
// are the host's business (s&box's input actions). The settings are the fields of app/Settings.hpp the client reads,
// with the same defaults.
namespace PolyBrick;

public enum ActionGroup : byte { General, OnFoot, Building, Vehicle, Orbit, Editing }

// Every action. The order is the order in the Settings window and in settings.json.
public enum Act : ushort {
	// General
	Pause, Help, HideHud, Stats, Fullscreen, Screenshot,
	// On foot
	Forward, Back, Left, Right, Jump, Sprint, Sneak, Fly, Work, UseItem, Interact, CallPets, Block, Inventory, BuildMode, TurnStation,
	NextItem, PrevItem, Slot1, Slot2, Slot3, Slot4, Slot5, Slot6, Slot7, Slot8, Slot9,
	// Building
	PlacePart, TurnPart, TurnPartBack, TipPart, TipPartSide, NextStud,
	// Vehicle
	Accelerate, Brake, SteerLeft, SteerRight, Handbrake, Boost, GearUp, GearDown, PitchDown, PitchUp, RollLeft,
	RollRight, Rise, Sink, Horn, Lights, Function1, Function2, Function3, Function4, VehicleCamera, LookBehind,
	FreeLook, GetOut, Sails, Anchor,
	// Orbit camera
	OrbitTurn, OrbitSlide, OrbitZoomIn, OrbitZoomOut, OrbitFrame,
	// Editing
	OrbitView, AddSelect, SelectBuild, Grab, PickPart, Delete, Undo, Redo, Copy, Cut, Paste, Duplicate, SelectAll,
	FileNew, FileOpen, FileSave, FileSaveAs,
	Count
}

// The player's controls in a mode (app/ControlsInput.hpp PlayerControls). The mode says which groups are on; General
// is always on.
public interface IControls {
	void setGroups(params ActionGroup[] on);
	void enable(ActionGroup g, bool on);
	bool pressed(Act a);              // pressed this frame
	bool down(Act a);                 // held now
	float wheel(Act a);               // wheel notches this frame on a wheel binding of the action (>= 0)
	WalkInput walk();                 // the movement keys, with the hold/toggle choice for Sprint and Sneak
	void resetToggles();
	string keys(Act a);               // actionKeys: "W / Up", for help text and hints; "unbound" if none
	bool bindingInProgress();         // the settings are waiting for a key: games ignore input then
}

// The rest of the machine: the mouse, the window, and the parts of drawing that the client's update drives (the
// terrain and water renderers' streaming, the hit effects).
public interface IClientHost {
	(float x, float y) mouseDelta();  // GetMouseDelta: pixels the mouse moved this frame
	bool cursorHidden();
	void showCursor(bool on);         // EnableCursor / DisableCursor
	bool windowFocused();
	bool typing();                    // a text box has the keyboard (ImGui's WantTextInput)
	string screenshot();              // takes one; where it went, or "" if it couldn't
	double nowMs();                   // a steady clock, for the update's time budget
	// TerrainRenderer and WaterRenderer: stream the ground and the sea around the eye.
	void terrainUpdate(DVec3 eye, float distance, float natureDistance, double snowYear);  // snowYear: setSnowYear's year fraction
	bool terrainReadyAround(DVec3 eye, int chunks);
	void waterUpdate(DVec3 eye, float distance, float dt, bool loading);
	// HitEffects: a blow landed on an animal near you (its body and blood colours, RGB); and the effects' own update,
	// with the ground's height under a point (metres) for where blood lands.
	void hitEffect(life.HitEvent h, byte[] body, byte[] blood, string bloodEffects);
	void effectsUpdate(float dt, Func<double, double, double> groundY);
	void effectsClear();
}

// The settings the client reads (app/Settings.hpp), with its defaults.
public sealed class ClientSettings {
	public bool invertY = false;            // invert vertical camera turning
	public float mouseSensitivity = 1.0f;   // looking around in survival (first person)
	public bool headBob = true;             // the view bobs as you walk
	public bool pauseWhenUnfocused = true;  // survival pauses when you switch to another window
	public float messageSeconds = 6.0f;     // how long messages stay on screen
	public bool showAimText = true;         // the name of what you aim at, under the crosshair
	public bool showAnimalNames = true;     // names over the animals you've tamed
	public float crosshairSize = 1.0f;      // 0.5..2.5
	public int crosshairColour = 0;         // index into kCrosshairColours
	public bool showHitMarker = true;       // a cross over the crosshair when a blow lands
	public bool showHeldItem = true;        // what's in your hand, drawn in first person
	public float hurtFlash = 1.0f;          // 0..1: how strongly the screen edge flashes red when you're hurt
	public bool showPosition = false;       // survival: where you are and which way you face
	public float fov = 50.0f;               // degrees, vertical
	public float detailDistance = 25.0f;    // metres: parts nearer than this use their detailed model
	public float uiScale = 1.0f;
	public float terrainDistance = 201.6f;  // metres: survival render distance (21 chunks of 9.6 m)
	public float brightness = 1.0f;         // 0.5..2: survival ambient light (shadows and nights)
	public int sunShadows = 2;              // shadows cast by the sun (and a bright moon): 0 off, 1 short (25 m), 2 long (50 m)
	public float animalDistance = 160.0f;   // metres: animals further than this aren't drawn (they still live)
	public float renderScale = 1.0f;        // 0.5..1: the 3D view is drawn at this fraction of the window's size
	public int autosaveMinutes = 2;         // 0 = off
	public string bloodEffects = "stylized";
}
