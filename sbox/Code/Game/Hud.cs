// The survival HUD on s&box's panels, after SurvivalGame's drawHud: the crosshair and what you aim at, your needs and
// diet, the hotbar, messages, and the loading, pause, death, help and figures screens. It reads the client's state each
// frame (SurvivalClient's public fields, named as the C++ members) and sets it back where a button does something.
using Sandbox;
using Sandbox.UI;

namespace PolyBrick;

public sealed class Hud : Panel {
	readonly Survivor s_;
	readonly Panel cross_, needsBox_, hotbar_, msgBox_, loading_, pause_, death_, help_, stats_, errorBox_, inventory_;
	readonly Label aim_, held_, loadingText_, deathText_, deathNote_, helpText_, statsText_, errorText_, pauseInfo_, invText_, position_;
	readonly List<(Panel fill, Panel bar)> needBars_ = new();
	readonly List<(Panel slot, Panel swatch, Label name, Label count, Panel wear)> slots_ = new();
	readonly List<Label> msgLabels_ = new();
	public bool Typing => false;

	const string CSS = @"
Hud { position: absolute; left: 0; top: 0; width: 100%; height: 100%; pointer-events: none; font-size: 15px; color: #f0f2f4; font-family: Poppins; }
.cross { position: absolute; left: 50%; top: 50%; width: 6px; height: 6px; margin-left: -3px; margin-top: -3px; border-radius: 3px; background-color: #ffffffd0; border: 1px solid #00000080; }
.aim { position: absolute; left: 0; right: 0; top: 52%; justify-content: center; text-align: center; white-space: pre-line; text-shadow: 1px 1px 2px #000000; }
.needs { position: absolute; left: 14px; bottom: 14px; flex-direction: column; gap: 6px; }
.need { flex-direction: row; align-items: center; gap: 8px; }
.need .bar { width: 180px; height: 12px; background-color: #0000008c; border-radius: 3px; }
.need .bar.low { border: 2px solid #ff3c3cc8; }
.need .fill { height: 100%; border-radius: 3px; }
.need .name { font-size: 13px; text-shadow: 1px 1px 2px #000000; }
.hotbar { position: absolute; left: 0; right: 0; bottom: 14px; flex-direction: row; justify-content: center; gap: 6px; }
.slot { width: 52px; height: 52px; background-color: #14181eaa; border-radius: 6px; border: 1px solid #ffffff3c; }
.slot.sel { border: 3px solid #ffdc5a; }
.slot .swatch { position: absolute; left: 9px; top: 9px; right: 9px; bottom: 9px; border-radius: 4px; }
.slot .name { position: absolute; left: 11px; top: 10px; right: 4px; font-size: 10px; text-shadow: 1px 1px 1px #000000; }
.slot .count { position: absolute; right: 4px; bottom: 2px; font-size: 13px; text-shadow: 1px 1px 1px #000000; }
.slot .key { position: absolute; right: 4px; top: 1px; font-size: 10px; color: #ffffff96; }
.slot .wear { position: absolute; left: 5px; bottom: 3px; height: 3px; border-radius: 1px; }
.held { position: absolute; left: 0; right: 0; bottom: 76px; justify-content: center; text-shadow: 1px 1px 2px #000000; }
.messages { position: absolute; right: 20px; top: 50px; flex-direction: column; align-items: flex-end; gap: 8px; }
.messages .msg { padding: 3px 6px; background-color: #00000078; border-radius: 4px; }
.messages .msg.bad { color: #ff9682; }
.screen { position: absolute; left: 0; top: 0; width: 100%; height: 100%; justify-content: center; align-items: center; pointer-events: all; }
.screen.dim { background-color: #00000078; }
.screen.dead { background-color: #5a000078; }
.box { width: 340px; padding: 16px; background-color: #1b1e24f0; border-radius: 8px; flex-direction: column; gap: 8px; border-top: 3px solid #e0a040; }
.box.wide { width: 720px; max-height: 85%; overflow: scroll; }
.box .title { font-size: 20px; font-weight: bold; }
.box .note { color: #aab2c0; white-space: pre-line; }
.button { padding: 8px 12px; background-color: #2c313b; border-radius: 4px; color: #e8eaee; pointer-events: all; cursor: pointer; justify-content: center; }
.button:hover { background-color: #3a414e; }
.corner { position: absolute; left: 14px; top: 12px; font-size: 13px; color: #e8eaee; text-shadow: 1px 1px 2px #000000; white-space: pre-line; }
.stats { position: absolute; right: 14px; bottom: 80px; font-size: 12px; color: #d0ffd0; text-shadow: 1px 1px 2px #000000; white-space: pre-line; text-align: right; }
.hidden { display: none; }
";

	static Panel box(Panel parent, string classes) => parent.AddChild(new Panel(parent, classes));

	public Hud(Survivor s) {
		s_ = s;
		StyleSheet.Parse(CSS);
		cross_ = box(this, "cross");
		aim_ = AddChild(new Label("", "aim"));
		position_ = AddChild(new Label("", "corner"));

		needsBox_ = box(this, "needs");
		foreach (var (name, col) in new[] { ("Health", "#dc4646"), ("Food", "#e6963c"), ("Water", "#50a0f0"), ("Stamina", "#e6dc5a"), ("Warmth", "#f078aa") }) {
			var row = box(needsBox_, "need");
			var bar = box(row, "bar");
			var fill = box(bar, "fill");
			fill.Style.BackgroundColor = Color.Parse(col);
			row.AddChild(new Label(name, "name"));
			needBars_.Add((fill, bar));
		}

		held_ = AddChild(new Label("", "held"));
		hotbar_ = box(this, "hotbar");
		for (int i = 0; i < survival.Inventory.kHotbar; i++) {
			var slot = box(hotbar_, "slot");
			var sw = box(slot, "swatch");
			var name = slot.AddChild(new Label("", "name"));
			var count = slot.AddChild(new Label("", "count"));
			slot.AddChild(new Label((i + 1).ToString(), "key"));
			var wear = box(slot, "wear");
			slots_.Add((slot, sw, name, count, wear));
		}
		msgBox_ = box(this, "messages");
		stats_ = box(this, "stats");
		statsText_ = stats_.AddChild(new Label("", ""));

		// Inventory (for now a list of what you carry; the crafting windows come with the station panels).
		inventory_ = box(this, "screen dim");
		{
			var b = box(inventory_, "box wide");
			b.AddChild(new Label("Inventory", "title"));
			invText_ = b.AddChild(new Label("", "note"));
			b.AddChild(new Button("Close", () => { if (s_.client != null) s_.client.showInventory_ = false; }));
		}

		loading_ = box(this, "screen dim");
		{
			var b = box(loading_, "box");
			loadingText_ = b.AddChild(new Label("", "title"));
			b.AddChild(new Label("Shaping the land...", "note"));
		}

		pause_ = box(this, "screen dim");
		{
			var b = box(pause_, "box");
			b.AddChild(new Label("Paused", "title"));
			b.AddChild(new Button("Resume", () => { if (s_.client != null) s_.client.paused_ = false; }));
			b.AddChild(new Button("Save", () => { if (s_.client != null && s_.client.save()) s_.client.say("Saved"); }));
			b.AddChild(new Button("Controls", () => { if (s_.client != null) s_.client.showHelp_ = !s_.client.showHelp_; }));
			b.AddChild(new Button("Save and quit", () => { if (s_.client != null) s_.client.quit_ = true; }));
			pauseInfo_ = b.AddChild(new Label("", "note"));
		}

		death_ = box(this, "screen dead");
		{
			var b = box(death_, "box");
			b.AddChild(new Label("You died", "title"));
			deathText_ = b.AddChild(new Label("", ""));
			deathNote_ = b.AddChild(new Label("", "note"));
			b.AddChild(new Button("Try again", () => {
				if (s_.client == null) return;
				s_.client.world_.respawn();
				s_.client.walk_.vel = new DVec3();
			}));
		}

		help_ = box(this, "screen");
		{
			var b = box(help_, "box wide");
			b.AddChild(new Label("Controls", "title"));
			helpText_ = b.AddChild(new Label("", "note"));
			b.AddChild(new Button("Close", () => { if (s_.client != null) s_.client.showHelp_ = false; }));
		}

		errorBox_ = box(this, "screen dim");
		{
			var b = box(errorBox_, "box");
			b.AddChild(new Label("PolyBrick can't start", "title"));
			errorText_ = b.AddChild(new Label("", "note"));
		}
	}

	static string deathCause(survival.Player p) {
		string by = p.killedBy;
		if (!string.IsNullOrEmpty(by)) {
			if (by == "venom") return "Venom killed you.";
			if (by == "an animal") return "You were killed by an animal.";
			string n = char.ToLowerInvariant(by[0]) + by.Substring(1);
			return "You were killed by " + ("aeiou".IndexOf(n[0]) >= 0 ? "an " : "a ") + n + ".";
		}
		var n2 = p.needs;
		return n2.thirst <= 0 ? "You died of thirst." : n2.hunger <= 0 ? "You starved." : n2.warmth <= 0 ? "You froze." : "You died.";
	}

	public override void Tick() {
		base.Tick();
		var c = s_.client;
		bool err = c == null;
		errorBox_.SetClass("hidden", !err);
		if (err) { errorText_.Text = s_.error; hideGame(); return; }

		var w = c.world_;
		var pl = w.player();
		bool hide = c.hideHud_;
		loading_.SetClass("hidden", !c.loading_);
		loadingText_.Text = "Building " + w.info().name + "...";
		if (c.loading_) { hideGame(); return; }

		bool dead = pl.dead;
		death_.SetClass("hidden", !dead);
		if (dead) {
			deathText_.Text = deathCause(pl);
			deathNote_.Text = survival.difficultyRules(w.info().difficulty).keepInventory ? "You keep what you carried." : "What you carried is lost.";
		}
		pause_.SetClass("hidden", !c.paused_ || dead);
		pauseInfo_.Text = sprintf("%s, %s\nSeed %llu", w.info().name, survival.difficultyName(w.info().difficulty), w.info().gen.seed);
		help_.SetClass("hidden", !c.showHelp_);
		if (c.showHelp_) helpText_.Text = helpText(s_.client);
		inventory_.SetClass("hidden", !c.showInventory_);
		if (c.showInventory_) invText_.Text = inventoryText(c);

		bool play = !hide && !c.paused_ && !dead;
		cross_.SetClass("hidden", !play || c.showInventory_);
		aim_.SetClass("hidden", !play || !s_.settings.showAimText);
		string aim = c.targetText_;
		if (!string.IsNullOrEmpty(c.targetWhy_)) aim += "\n" + c.targetWhy_;
		if (!string.IsNullOrEmpty(c.targetHint_)) aim += "\n" + c.targetHint_;
		aim_.Text = aim;
		uint tc = c.targetColour_;
		aim_.Style.FontColor = Color.FromBytes((int)(tc & 255), (int)((tc >> 8) & 255), (int)((tc >> 16) & 255), (int)(tc >> 24));

		needsBox_.SetClass("hidden", hide);
		float[] vals = { pl.needs.health, pl.needs.hunger, pl.needs.thirst, pl.needs.stamina, pl.needs.warmth };
		for (int i = 0; i < needBars_.Count; i++) {
			needBars_[i].fill.Style.Width = Length.Percent(Math.Clamp(vals[i], 0, 100));
			needBars_[i].bar.SetClass("low", vals[i] < 20);
		}

		hotbar_.SetClass("hidden", hide);
		held_.SetClass("hidden", hide || c.buildMode_);
		var rules = w.rules();
		for (int i = 0; i < slots_.Count; i++) {
			var (slot, sw, name, count, wear) = slots_[i];
			slot.SetClass("sel", i == pl.hotbar && !c.buildMode_);
			survival.ItemStack st = pl.inv.slots[i];
			bool has = !st.empty();
			sw.SetClass("hidden", !has);
			name.Text = has ? c.itemLabel(st.item) : "";
			count.Text = has && st.count > 1 ? st.count.ToString() : "";
			if (has) {
				var d = rules.item(st.item);
				sw.Style.BackgroundColor = Color.FromBytes(d.r, d.g, d.b);
				float md = d.maxDurability();
				wear.SetClass("hidden", md <= 0);
				if (md > 0) {
					float f = Math.Clamp(st.durability / md, 0, 1);
					wear.Style.Width = Length.Pixels(42 * f);
					wear.Style.BackgroundColor = f > 0.3f ? Color.FromBytes(120, 220, 120) : Color.FromBytes(240, 120, 80);
				}
			} else wear.SetClass("hidden", true);
		}
		survival.ItemStack cur = pl.inv.slots[pl.hotbar];
		held_.Text = cur.empty() ? "" : rules.item(cur.item).name;

		// Messages, newest last.
		while (msgLabels_.Count < c.messages_.Count) msgLabels_.Add(msgBox_.AddChild(new Label("", "msg")));
		for (int i = 0; i < msgLabels_.Count; i++) {
			bool on = i < c.messages_.Count;
			msgLabels_[i].SetClass("hidden", !on || hide);
			if (!on) continue;
			var m = c.messages_[i];
			msgLabels_[i].Text = m.text;
			msgLabels_[i].SetClass("bad", m.bad);
			msgLabels_[i].Style.Opacity = Math.Clamp(s_.settings.messageSeconds - m.age, 0f, 1f);
		}

		position_.SetClass("hidden", hide || !s_.settings.showPosition);
		if (s_.settings.showPosition)
			position_.Text = sprintf("%.1f, %.1f, %.1f  facing %d°", pl.pos.x, pl.pos.y, pl.pos.z, (int)Math.Round(c.walk_.yaw * 180 / Math.PI) % 360);

		stats_.SetClass("hidden", !c.showStats_);
		if (c.showStats_)
			statsText_.Text = sprintf("%.0f fps\nterrain: %d chunks, %d triangles\nnature: %d chunks, %d triangles", 1.0 / Math.Max(1e-4, Time.Delta),
			                         s_.TerrainChunks, s_.TerrainTriangles, s_.NatureChunks, s_.NatureTriangles);
	}

	void hideGame() {
		foreach (var p in new Panel[] { cross_, aim_, needsBox_, hotbar_, held_, pause_, death_, help_, inventory_, stats_, position_ }) p.SetClass("hidden", true);
		foreach (var l in msgLabels_) l.SetClass("hidden", true);
	}

	static string inventoryText(SurvivalClient c) {
		var w = c.world_;
		var rules = w.rules();
		var lines = new List<string>();
		var slots = w.player().inv.slots;
		for (int i = 0; i < slots.Length; i++) {
			if (slots[i].empty()) continue;
			lines.Add(sprintf("%d. %s x%d", i + 1, rules.item(slots[i].item).name, slots[i].count));
		}
		return lines.Count == 0 ? "You carry nothing." : string.Join("\n", lines);
	}

	static string helpText(SurvivalClient c) {
		IControls k = c.pc_;
		(Act a, string what)[] rows = {
			(Act.Forward, "Walk forward"), (Act.Back, "Walk back"), (Act.Left, "Step left"), (Act.Right, "Step right"),
			(Act.Jump, "Jump / swim up"), (Act.Sprint, "Sprint"), (Act.Sneak, "Sneak"),
			(Act.Work, "Work: chop, dig, mine, strike (hold)"), (Act.UseItem, "Use what's in your hand"),
			(Act.Interact, "Open a workstation / drink / your animal"), (Act.CallPets, "Call your animals"),
			(Act.Block, "Raise your shield"), (Act.Inventory, "Inventory"), (Act.BuildMode, "Building mode"),
			(Act.TurnStation, "Turn a workstation"), (Act.NextItem, "Next item"), (Act.PrevItem, "Previous item"),
			(Act.PlacePart, "Building: place the part"), (Act.TurnPart, "Building: turn the part"),
			(Act.TipPart, "Building: tip the part"), (Act.NextStud, "Building: next attachment point"),
			(Act.Sails, "At the helm: set / furl the sails"), (Act.Anchor, "At the helm: the anchor"),
			(Act.Help, "Show the controls"), (Act.HideHud, "Hide the interface"), (Act.Stats, "Performance figures"),
			(Act.Pause, "Pause / back"),
		};
		return string.Join("\n", rows.Select(r => k.keys(r.a) + "  -  " + r.what));
	}
}
