// The player's controls (app/ControlsInput PlayerControls) on s&box's input actions. The keys live in
// ProjectSettings/Input.config, where s&box lets the player change them; this maps each of the game's actions onto one
// of those (s&box tracks at most 64, so actions that share a key in the C++ game's defaults share an input action here:
// the helm's Accelerate is Forward, Get out is Interact, Sails is Tip, Anchor is Call your animals, placing a part is
// Use). Pause is Esc, s&box's own escape.
//
// The rules are the C++ game's: General is always on; the Building overlay takes an input from an On foot action that
// doesn't stay on (R turns the part, not the workstation; the right button places the part, not what's in your hand);
// of two actions on the same key, the one that wants Shift answers when Shift is held, and the other when it isn't.
using Sandbox;

namespace PolyBrick;

public sealed class SboxControls : IControls {
	struct Info {
		public string name;        // the input action
		public ActionGroup group;
		public bool staysOn;       // an On foot action that still works under Building
		public int shift;          // 1: only with Shift held; -1: only without (another action has the Shift form)
	}
	static readonly Dictionary<Act, Info> map = new();
	static void add(Act a, string name, ActionGroup g, bool staysOn = false, int shift = 0) =>
		map[a] = new Info { name = name, group = g, staysOn = staysOn, shift = shift };
	static SboxControls() {
		var G = ActionGroup.General; var F = ActionGroup.OnFoot; var B = ActionGroup.Building; var V = ActionGroup.Vehicle;
		add(Act.Help, "Help", G); add(Act.HideHud, "HideHud", G); add(Act.Stats, "Stats", G); add(Act.Screenshot, "Screenshot", G);
		add(Act.Forward, "Forward", F, true); add(Act.Back, "Back", F, true); add(Act.Left, "Left", F, true); add(Act.Right, "Right", F, true);
		add(Act.Jump, "Jump", F, true); add(Act.Sprint, "Sprint", F, true); add(Act.Sneak, "Sneak", F, true); add(Act.Fly, "Fly", F, true);
		add(Act.Work, "Work", F, true); add(Act.UseItem, "UseItem", F); add(Act.Interact, "Interact", F, true);
		add(Act.CallPets, "CallPets", F); add(Act.Block, "Block", F); add(Act.Inventory, "Inventory", F);
		add(Act.BuildMode, "BuildMode", F, true); add(Act.TurnStation, "TurnPart", F);
		for (int i = 0; i < 9; i++) add((Act)((int)Act.Slot1 + i), "Slot" + (i + 1), F, true);
		add(Act.PlacePart, "UseItem", B); add(Act.TurnPart, "TurnPart", B, shift: -1); add(Act.TurnPartBack, "TurnPart", B, shift: 1);
		add(Act.TipPart, "TipPart", B, shift: -1); add(Act.TipPartSide, "TipPart", B, shift: 1); add(Act.NextStud, "NextStud", B);
		add(Act.Accelerate, "Forward", V); add(Act.Brake, "Back", V); add(Act.SteerLeft, "Left", V); add(Act.SteerRight, "Right", V);
		add(Act.GetOut, "Interact", V); add(Act.Sails, "TipPart", V); add(Act.Anchor, "CallPets", V);
	}

	readonly ClientSettings s_;
	uint groups_ = 1u << (int)ActionGroup.General;
	bool sprintOn_, sneakOn_;
	public bool sprintToggle, sneakToggle;   // Settings: press once to start, again to stop
	public bool suppressed;                  // a text box has the keyboard, or a window took the mouse

	public SboxControls(ClientSettings s) { s_ = s; }

	public void setGroups(params ActionGroup[] on) {
		groups_ = 1u << (int)ActionGroup.General;
		foreach (var g in on) groups_ |= 1u << (int)g;
	}
	public void enable(ActionGroup g, bool on) => groups_ = on ? groups_ | (1u << (int)g) : groups_ & ~(1u << (int)g);
	bool isOn(ActionGroup g) => (groups_ & (1u << (int)g)) != 0;

	// Not taken by an overlay that's on, and with Shift as the action wants it.
	bool usable(Act a, out string name) {
		name = null;
		if (suppressed || !map.TryGetValue(a, out Info i) || !isOn(i.group)) return false;
		if (i.group == ActionGroup.OnFoot && !i.staysOn && isOn(ActionGroup.Building))
			foreach (var (b, o) in map)
				if (o.group == ActionGroup.Building && o.name == i.name) return false;
		if (i.shift != 0 && (Input.Keyboard.Down("shift") ? 1 : -1) != i.shift) return false;
		name = i.name;
		return true;
	}

	public bool pressed(Act a) {
		if (a == Act.Pause) {
			if (!Input.EscapePressed) return false;
			Input.EscapePressed = false;   // ours: s&box's own menu doesn't open
			return true;
		}
		if (a == Act.NextItem || a == Act.PrevItem) return wheel(a) > 0;
		return usable(a, out string n) && Input.Pressed(n);
	}
	public bool down(Act a) => usable(a, out string n) && Input.Down(n);
	public float wheel(Act a) {
		if (suppressed || !isOn(ActionGroup.OnFoot)) return 0;
		float y = Input.MouseWheel.y;
		if (a == Act.NextItem) return y < 0 ? -y : 0;   // wheel down: the next slot, as in the C++ game
		if (a == Act.PrevItem) return y > 0 ? y : 0;
		return 0;
	}
	public WalkInput walk() {
		var @in = new WalkInput();
		if (down(Act.Forward)) @in.forward += 1;
		if (down(Act.Back)) @in.forward -= 1;
		if (down(Act.Left)) @in.side += 1;
		if (down(Act.Right)) @in.side -= 1;
		@in.jump = down(Act.Jump);
		if (sprintToggle) {
			if (pressed(Act.Sprint)) sprintOn_ = !sprintOn_;
			if (@in.forward <= 0 && @in.side == 0) sprintOn_ = false;  // stopping ends a toggled sprint
			@in.sprint = sprintOn_;
		} else @in.sprint = down(Act.Sprint);
		if (sneakToggle) {
			if (pressed(Act.Sneak)) sneakOn_ = !sneakOn_;
			@in.sneak = sneakOn_;
		} else @in.sneak = down(Act.Sneak);
		return @in;
	}
	public void resetToggles() { sprintOn_ = sneakOn_ = false; }
	public string keys(Act a) {
		if (a == Act.Pause) return "Esc";
		if (a == Act.NextItem) return "Wheel Down";
		if (a == Act.PrevItem) return "Wheel Up";
		if (!map.TryGetValue(a, out Info i)) return "unbound";
		string k = Input.GetButtonOrigin(i.name) ?? "";
		if (k == "") return "unbound";
		k = k.Length == 1 ? k.ToUpperInvariant() : k;
		return i.shift == 1 ? "Shift+" + k : k;
	}
	public bool bindingInProgress() => false;   // s&box's own settings take the keys
}
