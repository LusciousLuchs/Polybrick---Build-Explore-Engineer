// src/game/Walker.hpp/.cpp. A first-person body: walking, sprinting, sneaking, jumping, swimming and flying, with
// collision against whatever the mode says is solid. Survival and creative both walk with it, so moving feels and
// responds to the controls the same in every mode. It reads no input itself: the mode turns the player's bindings into
// a WalkInput.
namespace PolyBrick;

public struct WalkInput {
	public double forward = 0, side = 0;  // -1..1 each; side +1 is left
	public bool jump = false;             // jump; swim up; fly up
	public bool sprint = false;
	public bool sneak = false;            // sneak; fly down
	public WalkInput() {}
}

public sealed class Walker {
	public const double kHalfWidth = 0.3, kHeight = 1.8, kEyeHeight = 1.62,
	                    kStepUp = 0.37;  // a brick: walk up steps without jumping
	public const double kGravity = 22.0, kJumpSpeed = 6.6, kWalk = 4.3, kSprint = 6.6, kSwim = 2.6, kFly = 9.0,
	                    kFlySprint = 22.0;

	// Is anything solid in this box (metres)? If so, `top` is the highest top among what was hit. (The C++ passes a
	// null pointer where it doesn't want the top; here it always gets one.)
	public delegate bool SolidFn(DVec3 lo, DVec3 hi, ref double top);
	public delegate bool WaterFn(DVec3 p);

	public DVec3 pos;                     // feet, metres
	public DVec3 vel;
	public float yaw = 0, pitch = 0;      // radians; yaw 0 looks along +z
	public bool grounded = false, swimming = false, sprinting = false, sneaking = false, flying = false;
	public bool canSprint = true;         // survival: false when out of stamina
	public double speedScale = 1;         // survival: heavy armour, or a raised shield, slows you
	public float bob = 0, crouch = 0;
	// Set by the mode each frame: the height of the water's surface where the body is (metres; NaN where there's no open
	// water), so a swimmer floats with their head out and rides the swell; and the current (metres per second), which
	// carries a swimmer along.
	public double waterSurface = double.NaN;
	public DVec3 drift = new DVec3();
	public const double kFloatDepth = 1.3;  // how far the feet hang below the surface when floating

	// Mouse look.
	public void look(float dx, float dy, float sensitivity, bool invertY) {
		float s = 0.0024f * sensitivity;
		yaw -= dx * s;
		pitch += dy * s * (invertY ? 1.0f : -1.0f);
		pitch = clamp(pitch, -1.54f, 1.54f);
	}

	// Fly mode: on, off, or the other way. Landing doesn't end it; toggling does.
	public void setFlying(bool on) {
		flying = on;
		if (on) {
			vel.y = 0;
			grounded = false;
		}
	}

	public DVec3 eye(bool headBob = true) =>
		new DVec3(pos.x, pos.y + kEyeHeight - crouch * 0.4 + (headBob ? sin(bob) * 0.03 : 0.0), pos.z);

	// Where you look.
	public DVec3 forward() => new DVec3(cos(pitch) * sin(yaw), sin(pitch), cos(pitch) * cos(yaw));

	public DVec3 flatForward() => new DVec3(sin(yaw), 0, cos(yaw));

	// One frame of movement. Returns true if the body jumped (survival charges stamina for it).
	public bool step(WalkInput @in, float dt, SolidFn solid, WaterFn water = null) {
		ref DVec3 p = ref pos;
		double none = 0;
		// In the water when it's up to the chest; on the swell, measured against the moving surface.
		bool surface = isfinite(waterSurface);
		swimming = !flying && water != null &&
		           (water(new DVec3(p.x, p.y + 0.9, p.z)) || (surface && p.y + 0.9 < waterSurface && water(new DVec3(p.x, -0.05, p.z))));
		sneaking = @in.sneak && !flying;
		crouch += ((sneaking && !swimming ? 1.0f : 0.0f) - crouch) * min(1.0f, dt * 10);
		sprinting = @in.sprint && canSprint && (flying || (@in.forward > 0 && !swimming && !sneaking));
		double speed = (flying ? (sprinting ? kFlySprint : kFly)
		               : swimming ? kSwim
		               : sprinting ? kSprint
		               : sneaking ? kWalk * 0.45
		                          : kWalk) * (flying ? 1.0 : speedScale);
		double sy = sin((double)yaw), cy = cos((double)yaw);
		var want = new DVec3(sy * @in.forward + cy * @in.side, 0, cy * @in.forward - sy * @in.side);
		double len = sqrt(want.x * want.x + want.z * want.z);
		if (len > 1e-6) {
			want.x *= speed / max(1.0, len);
			want.z *= speed / max(1.0, len);
		}
		// Snappy on the ground and in the air when flying, floaty when falling and in water.
		double accel = flying ? 10.0 : grounded ? 14.0 : swimming ? 4.0 : 2.5;
		vel.x += (want.x - vel.x) * min(1.0, accel * dt);
		vel.z += (want.z - vel.z) * min(1.0, accel * dt);

		bool jumped = false;
		if (flying) {
			double up = (@in.jump ? 1.0 : 0.0) - (@in.sneak ? 1.0 : 0.0);
			vel.y += (up * speed * 0.8 - vel.y) * min(1.0, 10.0 * dt);
		} else if (swimming) {
			// Jump swims up (and out onto a bank), sneak dives; otherwise float with the head out, riding the swell.
			double target = -0.6;
			if (@in.jump) target = 2.4;
			else if (@in.sneak) target = -1.8;
			else if (surface) target = clamp((waterSurface - kFloatDepth - p.y) * 3.0, -1.2, 1.6);
			vel.y += (target - vel.y) * min(1.0, 3.0 * dt);
		} else {
			vel.y -= kGravity * dt;
			if (@in.jump && grounded) {
				vel.y = kJumpSpeed;
				jumped = true;
			}
		}
		vel.y = max(vel.y, -40.0);

		// Move in small steps, one axis at a time; step up low ledges while on the ground.
		double cx = swimming ? drift.x : 0.0, cz = swimming ? drift.z : 0.0;
		int steps = Math.Max(1, (int)ceil(max(abs(vel.x + cx), abs(vel.y), abs(vel.z + cz)) * dt / 0.08));
		double h = dt / steps;
		bool landed = false;
		for (int i = 0; i < steps; ++i) {
			for (int axis = 0; axis < 2; ++axis) {
				// A current carries swimmers along with it.
				double carry = swimming ? (axis == 0 ? drift.x : drift.z) : 0.0;
				double dv = ((axis == 0 ? vel.x : vel.z) + carry) * h;
				if (dv == 0) continue;
				DVec3 np = p;
				if (axis == 0) np.x += dv;
				else np.z += dv;
				var lo = new DVec3(np.x - kHalfWidth, np.y, np.z - kHalfWidth);
				var hi = new DVec3(np.x + kHalfWidth, np.y + kHeight, np.z + kHalfWidth);
				double top = 0;
				if (!solid(lo, hi, ref top)) {
					p = np;
					continue;
				}
				double rise = top - np.y;
				if ((grounded || swimming) && !flying && rise > 0 && rise <= kStepUp + 1e-6) {
					var lo2 = new DVec3(lo.x, top + 1e-4, lo.z);
					var hi2 = new DVec3(hi.x, top + 1e-4 + kHeight, hi.z);
					if (!solid(lo2, hi2, ref none)) {
						np.y = top + 1e-4;
						p = np;
						continue;
					}
				}
				if (axis == 0) vel.x = 0;
				else vel.z = 0;
			}
			double dy = vel.y * h;
			if (dy == 0) continue;
			DVec3 np2 = p;
			np2.y += dy;
			var lo3 = new DVec3(np2.x - kHalfWidth, np2.y, np2.z - kHalfWidth);
			var hi3 = new DVec3(np2.x + kHalfWidth, np2.y + kHeight, np2.z + kHalfWidth);
			double top3 = 0;
			if (solid(lo3, hi3, ref top3)) {
				if (dy < 0) {
					p.y = max(p.y + dy, top3 + 1e-4);
					landed = true;
				}
				vel.y = 0;
			} else {
				p = np2;
			}
		}
		// Grounded: something solid just under the feet.
		grounded = landed || solid(new DVec3(p.x - kHalfWidth, p.y - 0.03, p.z - kHalfWidth), new DVec3(p.x + kHalfWidth, p.y, p.z + kHalfWidth), ref none);
		double hv = sqrt(vel.x * vel.x + vel.z * vel.z);
		if (grounded && !flying && hv > 0.5) bob += (float)(hv * dt * 2.2);
		return jumped;
	}
}
