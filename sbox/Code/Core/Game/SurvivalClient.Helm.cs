// src/game/SurvivalGame.cpp: vessels. A workstation set down on a deck, the line about the boat at its helm, and the
// helm itself (the keys row, steer and set sails).
using static PolyBrick.survival;

namespace PolyBrick;

public sealed partial class SurvivalClient {
	// A workstation from the hand aimed at a vessel's deck: which vessel, and the cell in its lattice.
	public bool vesselStationGhost(ref uint vid, ref world.CellPos cell) {
		Player pl = world_.player();
		ItemStack s = pl.inv.slots[pl.hotbar];
		if (s.empty() || rules_.item(s.item).placesStation == kHand) return false;
		if (target_.kind != TargetKind.VesselPart || target_.face != Dir.PosY) return false;
		world.CellPos lo = new world.CellPos(), hi = new world.CellPos();
		world_.stationBox(rules_.item(s.item).placesStation, new world.CellPos(0, 0, 0), stationRot_, ref lo, ref hi);
		// Centre the footprint on the aimed cell, standing on the deck's top.
		long x = floorDiv((long)floor(target_.local.x), kTicksPerStud);
		long z = floorDiv((long)floor(target_.local.z), kTicksPerStud);
		long y = floorDiv(lround(target_.local.y), kTicksPerPlate);
		cell = new world.CellPos(x - hi.x / 2, y, z - hi.z / 2);
		vid = target_.vessel;
		return true;
	}

	public string helmStatus() {
		Vessel v = world_.vessel(world_.helm());
		if (v == null) return "";
		// The wind as the helmsman feels it: from ahead, abeam or astern, and which side.
		DVec3 w = world_.wind(), f = v.forward();
		double ws = hypot(w.x, w.z);
		double a = atan2(f.x * w.z - f.z * w.x, f.x * w.x + f.z * w.z);  // heading to downwind, + to port
		double from = fabs(a) * 180 / 3.14159265358979;                   // 0: from astern, 180: from ahead
		string where = from < 35 ? "astern" : from < 75 ? "on the quarter" : from < 115 ? "abeam" : from < 150 ? "on the bow" : "ahead";
		string side = from < 35 || from >= 150 ? "" : a > 0 ? " (starboard)" : " (port)";
		return sprintf("%.1f m/s    wind %.0f m/s %s%s    sails %s%s%s", v.speed(), ws, where, side,
		               v.helm.sails ? "set" : "furled", v.anchored ? "    anchored" : "",
		               v.flooded() > 0.05f ? "    taking water" : "");
	}

	void updateHelm(float dt) {   // at a vessel's helm: the keys row, steer and set sails
		Player pl = world_.player();
		uint id = world_.helm();
		Vessel v = world_.vessel(id);
		if (v == null) return;
		bool input = !noInput_ && !paused_ && !showInventory_ && stationWindow_ == 0 && petWindow_ == 0 && !pc_.bindingInProgress() &&
		             !pl.dead;
		pc_.setGroups(ActionGroup.Vehicle);
		Helm h = v.helm;
		float want = 0;
		h.row = 0;
		if (scriptHelm_) {
			h.row = scriptRow_;
			want = scriptRudder_;
			h.sails = scriptSails_;
		}
		if (input) {
			h.row = (float)((pc_.down(Act.Accelerate) ? 1 : 0) - (pc_.down(Act.Brake) ? 1 : 0));
			want = (float)((pc_.down(Act.SteerRight) ? 1 : 0) - (pc_.down(Act.SteerLeft) ? 1 : 0));
			if (pc_.pressed(Act.Sails)) {
				if (v.stats().sails == 0) say("It has no sails: make a mast and a sail, and set them on its deck", true);
				else {
					h.sails = !h.sails;
					say(h.sails ? "Sails set" : "Sails furled");
				}
			}
			if (pc_.pressed(Act.Anchor)) {
				Result r = world_.toggleAnchor(id);
				say(r.message, !r.ok);
			}
		}
		// Rowing tires you; worn out, you pull feebly.
		if (h.row != 0 && v.stats().oars > 0) {
			pl.needs.stamina = max(0.0f, pl.needs.stamina - 3.0f * dt);
			if (pl.needs.stamina < 1) h.row *= 0.4f;
		}
		helmRudder_ += clamp(want - helmRudder_, -2.5f * dt, 2.5f * dt);
		h.rudder = helmRudder_;
		world_.steer(h);
		if (h.row != 0 || h.rudder != 0) oarPhase_ += dt * 2.4f * (h.row < 0 ? -1.0f : 1.0f);
		// You stand at the helm, looking where you like.
		DVec3 feet = new DVec3();
		if (world_.helmSpot(id, ref feet)) {
			pl.pos = feet;
			walk_.pos = feet;
		}
		walk_.vel = new DVec3();
		walk_.grounded = true;
		walk_.swimming = false;
		aboard_ = id;
		if (input && (pc_.pressed(Act.GetOut) || v.capsized())) {
			world_.leaveHelm();
			say(v.capsized() ? "Capsized!" : "You leave the helm", v.capsized());
			helmRudder_ = 0;
		}
	}
}
