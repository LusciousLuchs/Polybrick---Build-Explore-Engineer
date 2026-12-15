// Tests for vessels (src/survival/Vessel): brick hulls float at the right depth, flood through holes, row, steer, sail,
// anchor and rest on the bottom. On a calm, flat sea unless a test says otherwise. Run from the repository root.
#include <cmath>
#include <cstdio>
#include <functional>
#include <string>

#include "TestMain.hpp"
#include "survival/Vessel.hpp"

using namespace pb;
using namespace pb::survival;

static PartLibrary g_parts;

// The sea and sky for a test: a flat sea at y = 0, the bottom `depth` metres down (or a shape of its own), wind and
// current as set.
struct TestEnv : VesselEnv {
  double depth = 30;
  std::function<double(double, double)> bottom;
  DVec3 windV{}, currentV{};
  void water(double, double, float& swell, DVec3& current) const override {
    swell = 0;
    current = currentV;
  }
  double surface(double, double, double, float) const override { return 0; }
  double ground(double x, double z, double) const override { return bottom ? bottom(x, z) : -depth; }
  bool blocked(DVec3) const override { return false; }
  DVec3 wind(double) const override { return windV; }
};

static PartIndex part(const char* id) {
  const PartIndex p = g_parts.findPart(id);
  if (p == kNoPart) std::printf("missing part %s\n", id);
  return p;
}

static bool put(Vessel& v, const char* id, IVec3 pos, Orientation rot = {}, const char* mat = "pb:wood") {
  PartInstance p;
  p.id = v.scene().allocateId();
  p.def = part(id);
  p.pos = pos;
  p.rot = rot;
  p.material = g_parts.findMaterial(mat);
  PlacementOptions opt;
  opt.requireConnection = false;
  std::string why;
  const bool ok = v.scene().addPart(p, opt, &why);
  if (!ok) std::printf("  can't put %s at %lld %lld %lld: %s\n", id, (long long)pos.x, (long long)pos.y, (long long)pos.z,
                       why.c_str());
  return ok;
}

// An open boat `w` studs wide (x) and `l` long (z, the bow at +z): a floor of 1 x 1 plates and walls `bricks` bricks
// high. `hole`: leave the floor's middle plate out. Its floor's underside is at y = 0 in its lattice.
struct Boat {
  int w, l, bricks;
  std::int64_t top() const { return kTicksPerPlate + bricks * 3 * kTicksPerPlate; }  // the gunwale, in ticks
};

static Boat buildBoat(Vessel& v, int w, int l, int bricks, bool hole = false, const char* mat = "pb:wood") {
  for (int x = 0; x < w; ++x)
    for (int z = 0; z < l; ++z) {
      if (hole && x == w / 2 && z == l / 2) continue;
      CHECK(put(v, "pb:plate_1x1", {x * 10, 0, z * 10}, {}, mat));
    }
  for (int b = 0; b < bricks; ++b)
    for (int x = 0; x < w; ++x)
      for (int z = 0; z < l; ++z)
        if (x == 0 || z == 0 || x == w - 1 || z == l - 1) CHECK(put(v, "pb:brick_1x1", {x * 10, 4 + b * 12, z * 10}, {}, mat));
  return {w, l, bricks};
}

// A rudder on the middle of the stern, and an oar on each side wall halfway along.
static void fitOut(Vessel& v, const Boat& b, bool oars = true) {
  const std::int64_t y = b.top();
  CHECK(put(v, "pb:rudder", {(b.w / 2) * 10, y - 30, -20}));
  if (oars) {
    CHECK(put(v, "pb:oar", {(b.w - 1) * 10 - 20, y - 27, (b.l / 2) * 10}));                // port (+x), out to +x
    CHECK(put(v, "pb:oar", {30, y - 27, (b.l / 2) * 10 + 10}, Orientation::yaw(2)));      // starboard, out to -x
  }
}

static void run(Vessel& v, const VesselEnv& env, double seconds, double& t) {
  for (double end = t + seconds; t < end; t += 1.0 / 60) v.step(1.0f / 60, t, env);
}

static double bottomY(const Vessel& v) { return v.toWorld({0, 0, 0}).y; }

static void testFloats() {
  Vessel v(g_parts);
  const Boat b = buildBoat(v, 4, 8, 2);
  v.rebuild();
  CHECK(v.stats().massKg > 100 && v.stats().massKg < 1000);
  CHECK(v.stats().displacementKg > v.stats().massKg * 2);
  TestEnv env;
  double t = 0;
  run(v, env, 25, t);
  // Floating level, as deep as its weight: mass / (water density x the floor's area).
  const double area = b.w * b.l * kStudM * kStudM;
  const double draft = v.stats().massKg / (Vessel::kWaterDensity * area);
  std::printf("  boat %.0f kg, draft %.3f m (expected %.3f), floods %.2f\n", v.stats().massKg, -bottomY(v), draft, v.flooded());
  CHECK(std::fabs(-bottomY(v) - draft) < 0.2 * draft + 0.01);
  CHECK(std::hypot(v.vel.x, v.vel.y, v.vel.z) < 0.05);
  CHECK(v.dirToWorld({0, 1, 0}).y > 0.99);
  CHECK(v.flooded() < 0.01);
  CHECK(!v.aground());
}

static void testHoleFloods() {
  // A shallow boat (walls one brick high) with 200 kg aboard: water comes in through a hole in the floor up to the
  // level outside, so it sits lower than the same boat whole.
  TestEnv env;
  env.depth = 5;
  double drafts[2] = {};
  float flooded[2] = {};
  for (int holed = 0; holed < 2; ++holed) {
    Vessel v(g_parts);
    const Boat b = buildBoat(v, 4, 8, 1, holed);
    v.rebuild();
    const VesselLoad load{v.toWorld({b.w * kStudM / 2, kPlateM, b.l * kStudM / 2}), 200};
    double t = 0;
    float early = 0;
    for (int i = 0; i < 60 * 30; ++i, t += 1.0 / 60) {
      VesselLoad l = load;
      l.pos = v.toWorld({b.w * kStudM / 2, kPlateM, b.l * kStudM / 2});
      v.step(1.0f / 60, t, env, {&l, 1});
      if (i == 60 * 2) early = v.flooded();
    }
    drafts[holed] = -bottomY(v);
    flooded[holed] = v.flooded();
    std::printf("  %s with 200 kg aboard: floor %.3f m under, flooded %.2f (%.2f after 2 s)\n", holed ? "holed" : "whole",
                drafts[holed], flooded[holed], early);
    if (holed) CHECK(early < flooded[holed]);
  }
  CHECK(flooded[0] < 0.01f && flooded[1] > 0.15f);
  CHECK(drafts[1] > drafts[0] + 0.02);
  // With 750 kg aboard the whole boat still floats; holed, it goes down.
  for (int holed = 0; holed < 2; ++holed) {
    Vessel v(g_parts);
    const Boat b = buildBoat(v, 4, 8, 1, holed);
    v.rebuild();
    double t = 0;
    for (int i = 0; i < 60 * 40; ++i, t += 1.0 / 60) {
      const VesselLoad l{v.toWorld({b.w * kStudM / 2, kPlateM, b.l * kStudM / 2}), 750};
      v.step(1.0f / 60, t, env, {&l, 1});
    }
    std::printf("  %s with 750 kg aboard: floor at %.2f m, aground %d\n", holed ? "holed" : "whole", bottomY(v), int(v.aground()));
    CHECK(v.aground() == bool(holed));
  }
}

static void testStoneSinks() {
  Vessel v(g_parts);
  for (int y = 0; y < 3; ++y) CHECK(put(v, "pb:brick_2x2", {0, y * 12, 0}, {}, "pb:stone"));
  v.rebuild();
  TestEnv env;
  env.depth = 6;
  double t = 0;
  run(v, env, 15, t);
  std::printf("  a stone pillar: %.0f kg, rests at %.2f m on a bottom at -6 m\n", v.stats().massKg, bottomY(v));
  CHECK(v.aground());
  CHECK(std::fabs(bottomY(v) + 6) < 0.12);
}

static void testRowing() {
  Vessel v(g_parts);
  const Boat b = buildBoat(v, 4, 8, 2);
  fitOut(v, b);
  v.rebuild();
  CHECK(v.stats().oars == 2 && v.stats().rudders == 1);
  CHECK((v.forwardLocal().z == 1 && v.forwardLocal().x == 0));
  TestEnv env;
  double t = 0;
  run(v, env, 5, t);
  const DVec3 start = v.middle();
  v.helm.row = 1;
  run(v, env, 30, t);
  const DVec3 end = v.middle();
  std::printf("  rowing: %.2f m/s, %.1f m forward, %.1f m sideways, heading %.3f\n", v.speed(), end.z - start.z,
              end.x - start.x, v.heading());
  CHECK(v.speed() > 2.2 && v.speed() < 4);
  CHECK(end.z - start.z > 60);
  CHECK(std::fabs(end.x - start.x) < 5);
  CHECK(std::fabs(v.heading()) < 0.2);
  // Easy oars: it glides to a stop.
  v.helm.row = 0;
  run(v, env, 30, t);
  CHECK(std::fabs(v.speed()) < 0.3);

  // Backing water goes astern.
  v.helm.row = -1;
  run(v, env, 10, t);
  CHECK(v.speed() < -0.5);
}

static void testSteering() {
  for (int dir : {1, -1}) {
    Vessel v(g_parts);
    const Boat b = buildBoat(v, 4, 8, 2);
    fitOut(v, b);
    v.rebuild();
    TestEnv env;
    double t = 0;
    v.helm.row = 1;
    run(v, env, 8, t);
    v.helm.rudder = float(dir);
    run(v, env, 6, t);
    std::printf("  tiller %+d: heading %.2f rad after 6 s\n", dir, v.heading());
    // Starboard (+1) turns right: the heading falls; port turns left.
    CHECK(v.heading() * dir < -0.3);
  }
  // With no way on, the oars turn it on the spot: one side pulls, the other backs water.
  Vessel v(g_parts);
  const Boat b = buildBoat(v, 4, 8, 2);
  fitOut(v, b);
  v.rebuild();
  TestEnv env;
  double t = 0;
  const DVec3 start = v.middle();
  v.helm.rudder = 1;
  run(v, env, 2, t);
  const DVec3 end = v.middle();
  std::printf("  turning on the spot: heading %.2f after 2 s, moved %.2f m\n", v.heading(), std::hypot(end.x - start.x, end.z - start.z));
  CHECK(v.heading() < -0.3);
  CHECK(std::hypot(end.x - start.x, end.z - start.z) < 2.5);
}

static void testSailing() {
  struct Case {
    const char* name;
    DVec3 wind;
    double minAhead, maxAhead;
  };
  // A sail on a mast in the middle; the wind at 8 m/s.
  for (const Case& c : {Case{"running", {0, 0, 8}, 60, 1e9}, Case{"beam reach", {8, 0, 0}, 40, 1e9},
                        Case{"into the wind", {0, 0, -8}, -1e9, 0.5}}) {
    Vessel v(g_parts);
    const Boat b = buildBoat(v, 4, 10, 2);
    fitOut(v, b, false);
    CHECK(put(v, "pb:mast", {10, 4, 40}));
    CHECK(put(v, "pb:sail", {10 + 5 - 32, 4 + 116 - 74, 40}));
    v.rebuild();
    CHECK(v.stats().sails == 1 && v.stats().sailArea > 3);
    TestEnv env;
    env.windV = c.wind;
    double t = 0;
    run(v, env, 3, t);
    const DVec3 start = v.middle();
    v.helm.sails = true;
    for (double end = t + 40; t < end; t += 1.0 / 60) {
      v.helm.rudder = float(std::clamp(2.0 * v.heading(), -1.0, 1.0));  // hold the course: bow to +z
      v.step(1.0f / 60, t, env);
    }
    const DVec3 end = v.middle();
    const double ahead = end.z - start.z;
    std::printf("  %s: %.1f m ahead, %.1f m to the side, %.2f m/s, heeled %.2f\n", c.name, ahead, end.x - start.x,
                v.speed(), v.dirToWorld({0, 1, 0}).y);
    CHECK(ahead > c.minAhead && ahead < c.maxAhead);
    CHECK(!v.capsized());
  }
  // Furled, the wind does nothing.
  Vessel v(g_parts);
  const Boat b = buildBoat(v, 4, 10, 2);
  CHECK(put(v, "pb:mast", {10, 4, 40}));
  CHECK(put(v, "pb:sail", {10 + 5 - 32, 4 + 116 - 74, 40}));
  v.rebuild();
  (void)b;
  TestEnv env;
  env.windV = {0, 0, 8};
  double t = 0;
  run(v, env, 20, t);
  CHECK(std::hypot(v.vel.x, v.vel.z) < 0.05);
}

// Left to itself, a boat with its mast a stud off the middle (the nearest it can be on a hull an even number of studs
// wide) and a crew standing to one side runs before the wind, and a wind on the beam turns it to run before it.
static void testSailingHandsOff() {
  for (const DVec3 wind : {DVec3{0, 0, 8}, DVec3{8, 0, 0}}) {
    Vessel v(g_parts);
    const Boat b = buildBoat(v, 8, 8, 3);
    fitOut(v, b, false);
    CHECK(put(v, "pb:plate_8x8", {0, -4, 0}));  // one plate under the floor: one piece
    CHECK(put(v, "pb:mast", {50, 4, 60}));
    CHECK(put(v, "pb:sail", {50 + 5 - 32, 4 + 116 - 74, 60}));
    v.rebuild();
    TestEnv env;
    env.windV = wind;
    double t = 0;
    run(v, env, 3, t);
    const DVec3 start = v.middle();
    v.helm.sails = true;
    for (double end = t + 40; t < end; t += 1.0 / 60) {
      const VesselLoad crew{v.toWorld({1.65, 0.12, 1.2}), 80};
      v.step(1.0f / 60, t, env, std::span<const VesselLoad>(&crew, 1));
    }
    const DVec3 end = v.middle(), d{end.x - start.x, 0, end.z - start.z};
    const double downwind = (d.x * wind.x + d.z * wind.z) / 8;
    std::printf("  hands off, wind %.0f %.0f: %.1f m downwind, heading %.2f, %.2f m/s\n", wind.x, wind.z, downwind,
                v.heading(), v.speed());
    CHECK(downwind > 40);
    // Running before it: within about 20 degrees of dead downwind.
    CHECK(std::cos(v.heading() - std::atan2(wind.x, wind.z)) > 0.94);
    CHECK(!v.capsized());
  }
}

static void testAnchor() {
  for (bool anchored : {false, true}) {
    Vessel v(g_parts);
    const Boat b = buildBoat(v, 4, 8, 2);
    CHECK(put(v, "pb:anchor", {(b.w - 1) * 10, b.top() - 20, 30}));
    v.rebuild();
    CHECK(v.stats().anchors == 1);
    TestEnv env;
    env.depth = 8;
    env.currentV = {1.0, 0, 0};
    double t = 0;
    DVec3 h;
    double rope = 0;
    CHECK(v.hawse(h, &rope));
    CHECK(rope >= 20);
    const DVec3 start = v.middle();
    v.anchored = anchored;
    v.anchorAt = {h.x, -env.depth, h.z};
    run(v, env, 40, t);
    const DVec3 end = v.middle();
    const double moved = std::hypot(end.x - start.x, end.z - start.z);
    std::printf("  %s in a 1 m/s current: moved %.1f m in 40 s\n", anchored ? "anchored" : "adrift", moved);
    if (anchored) CHECK(moved < 8);
    else CHECK(moved > 20);
  }
}

static void testGrounding() {
  // Shallows 10 cm deep: it settles on the bottom rather than floating or sinking through.
  Vessel v(g_parts);
  buildBoat(v, 4, 8, 2);
  v.rebuild();
  v.pos = {0, 1, 0};
  TestEnv env;
  env.depth = 0.1;
  double t = 0;
  run(v, env, 10, t);
  std::printf("  in 10 cm of water: floor at %.3f m, aground %d\n", bottomY(v), int(v.aground()));
  CHECK(v.aground());
  CHECK(bottomY(v) > -0.16 && bottomY(v) < -0.02);
  CHECK(std::hypot(v.vel.x, v.vel.y, v.vel.z) < 0.05);

  // Run onto a beach: it slows and stops where the bottom comes up, rather than flying up it.
  Vessel w(g_parts);
  const Boat b = buildBoat(w, 4, 8, 2);
  fitOut(w, b);
  w.rebuild();
  TestEnv beach;
  beach.bottom = [](double, double z) { return z < 10 ? -3.0 : -3.0 + (z - 10) * 0.15; };  // shelving up from z = 10
  double t2 = 0;
  w.helm.row = 1;
  run(w, beach, 60, t2);
  const DVec3 m = w.middle();
  std::printf("  rowed up the beach: stopped at z = %.1f m, floor at %.2f m, %.2f m/s\n", m.z, bottomY(w), w.speed());
  CHECK(w.aground());
  CHECK(m.z > 20 && m.z < 40);
  CHECK(std::fabs(w.speed()) < 0.5);
  CHECK(bottomY(w) < 1.0);
}

static void testHeelAndRight() {
  Vessel v(g_parts);
  const Boat b = buildBoat(v, 4, 8, 2);
  v.rebuild();
  TestEnv env;
  double t = 0;
  run(v, env, 10, t);
  // Someone standing on the port gunwale heels it to port.
  const VesselLoad crew{v.toWorld({(b.w - 0.5) * kStudM, b.top() * kTickM, b.l * kStudM / 2}), 80};
  for (int i = 0; i < 600; ++i, t += 1.0 / 60) v.step(1.0f / 60, t, env, {&crew, 1});
  const DVec3 up = v.dirToWorld({0, 1, 0});
  std::printf("  80 kg on the port gunwale: heeled %.1f degrees\n", std::asin(std::clamp(up.x, -1.0, 1.0)) * 57.3);
  CHECK(up.x > 0.02 && up.y > 0.9);
  // Upside down: capsized, and righted again it floats.
  v.rot = quatAxisAngle({0, 0, 1}, 3.14159);
  CHECK(v.capsized());
  v.right();
  CHECK(!v.capsized());
  CHECK(std::fabs(v.heading()) < 0.01);
  run(v, env, 10, t);
  CHECK(!v.capsized());
}

static void testRebuild() {
  Vessel v(g_parts);
  const Boat b = buildBoat(v, 4, 8, 2);
  v.rebuild();
  const double before = v.stats().massKg;
  CHECK(v.stats().oars == 0 && v.stats().rudders == 0);
  fitOut(v, b);
  v.setExtras({{{{10, b.top(), 20}, {40, b.top() + 12, 40}}, 60}});
  v.rebuild();
  CHECK(v.stats().oars == 2 && v.stats().rudders == 1);
  CHECK(v.stats().massKg > before + 60);
  // The rudder says which way is forward: turned round, the bow is at -z.
  Vessel w(g_parts);
  buildBoat(w, 4, 8, 2);
  CHECK(put(w, "pb:rudder", {10, b.top() - 30, 80 + 20}, Orientation::yaw(2)));
  w.rebuild();
  CHECK((w.forwardLocal().z == -1));
}

int main() {
  std::string errors;
  if (!g_parts.loadPack("data", errors)) {
    std::printf("can't load data: %s\n", errors.c_str());
    return 1;
  }
  testFloats();
  testHoleFloods();
  testStoneSinks();
  testRowing();
  testSteering();
  testSailing();
  testSailingHandsOff();
  testAnchor();
  testGrounding();
  testHeelAndRight();
  testRebuild();
  return testResult();
}
