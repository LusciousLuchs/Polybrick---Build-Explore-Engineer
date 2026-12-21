// The animals of a world: where they spawn, what each one is doing, and fights between them and with the player.
//
// Spawning is by region (64 m squares). When the player comes near a region its animals appear: how many of each
// species is a pure function of the world seed, the region and its biomes, less the ones killed there that haven't
// been replaced yet (each comes back after its species' regrowDays). When the player goes far away the region's
// animals are put away again; only the kills are saved. So a region you hunt out stays empty for a while, and the
// world doesn't fill up with animals no one can see.
//
// Each animal thinks a few times a second: it senses the player and other animals, picks what to do (graze, rest,
// flee, stalk, warn, charge, ...) from its species' temperament, schedule and traits, and steers over the ground the
// Habitat describes. Animals far from the player think less often (docs/ARCHITECTURE.md section 10).
//
// Taming: an animal whose species has a "tame" entry comes up to a player holding one of its foods (enemies only if
// the player crouches), and takes it from their hand. After a few feeds it's the player's: it follows them, rests
// where they tell it to stay, fights for them if it fights at all, is never put away with its region, and is saved
// with the world. Its home region gets a replacement after the species' regrowDays, as if it had been hunted.
//
// Birds (0.21): a species with a flying speed takes to the air to flee (up and away to a spot well off, or a tree if it
// perches), to travel (the flock in a V behind its leader) and to roost at night; one that swims floats on the water,
// where no fox can follow. A seagull swoops on food in your hand; geese and swans hiss and beat with their wings, and
// come at whoever robs a nest near them; tame hens, ducks and geese lay an egg a day.
//
// No rendering and no input. Units are metres; yaw 0 faces +Z, and forward is (sin yaw, 0, cos yaw).
#pragma once

#include <array>
#include <cmath>
#include <cstdint>
#include <map>
#include <string>
#include <unordered_map>
#include <vector>

#include "core/Lattice.hpp"
#include "life/Species.hpp"

namespace pb::json {
class Writer;
class Value;
}  // namespace pb::json

namespace pb::life {

inline constexpr std::uint32_t kPlayer = 0xFFFFFFFFu;  // "the player", where a creature id is expected
inline constexpr double kRegionM = 64.0;

// What an animal is doing. Saved nowhere; the renderer animates from it.
enum class Mode : std::uint8_t {
  Idle, Wander, Follow, Graze, Browse, Forage, Rest, Sleep,
  Alert, Freeze, Flee, Warn, Stalk, Chase, Charge, Attack, Retreat, Eat, Burrowed, Ambush,
  Fly,    // a bird on the wing, on its way to `dest` (or in its flock's V)
  Perch,  // a bird sitting in a tree or on a roof
  Dead
};
const char* modeName(Mode m);

struct Creature {
  std::uint32_t id = 0;
  SpeciesIndex species = 0;
  std::uint64_t home = 0;          // region key it spawned in
  std::uint32_t group = 0;         // herd or pack (0: alone)
  bool leader = false, young = false;
  DVec3 pos;                       // feet, metres
  float yaw = 0;
  float speed = 0;                 // current speed over the ground, m/s
  float scale = 1;
  float health = 1, maxHealth = 1;
  Mode mode = Mode::Idle;
  float modeTime = 0;              // seconds in this mode
  float think = 0;                 // seconds until it next decides
  float hold = 0;                  // seconds left of a calm activity (grazing, resting, ...)
  std::uint32_t target = 0;        // a creature id, kPlayer, or 0
  DVec3 goal;                      // where it's heading
  float cooldown = 0;              // until it can attack again
  float windup = -1;               // >= 0: an attack is swinging, this many seconds in
  float struck = 99;               // seconds since its last blow landed (or missed); the renderer follows through
  std::uint8_t strikes = 0;        // blows so far (a swiper alternates paws)
  float anger = 0;                 // seconds it stays after whoever hurt it
  std::uint32_t angerAt = 0;       // who hurt it
  float hunger = 0;                // 0 fed .. 1 starving (predators)
  float gait = 0;                  // walk cycle phase, radians
  float hurt = 0;                  // seconds of hurt flash left
  float stunned = 0;               // seconds left reeling from a heavy blow: it can't move or attack
  float deadTime = 0;              // seconds since it died
  float warned = 0;                // seconds since it last warned the player (for messages)
  float zig = 0;                   // zig-zag phase
  int avoid = 1;                   // which way it turns round obstacles
  std::uint64_t rng = 0;
  // Taming
  bool tame = false;               // the player's
  bool prowler = false;            // one of the night's extra enemies: it slips away by day
  bool stay = false;               // tame: told to stay at stayAt
  bool lured = false;              // wild: coming for the food in the player's hand
  int fed = 0, feedsNeeded = 0;    // wild: feeds so far, and how many it takes (0: not rolled yet)
  std::string name;                // tame: what the player calls it
  DVec3 stayAt;
  // Birds
  bool flying = false;             // in the air (pos is where it is, not the ground under it)
  bool perched = false;            // sitting in a tree or on a roof (pos is the perch)
  bool perchDest = false;          // dest is a perch
  bool swimming = false;           // afloat (pos.y is the water's surface)
  DVec3 dest;                      // where a flight ends
  float vy = 0;                    // climb rate, metres per second
  float flap = 0;                  // wingbeat phase, radians
  float glide = 0;                 // 0 flapping .. 1 gliding
  int eggs = 0;                    // tame: eggs laid and not yet collected
  double laid = -1;                // tame: when it last laid (world seconds; -1 never)
  long long crowed = -1;           // the morning (Clock::night) it last crowed
  // Livestock
  bool female = false;             // rolled at birth; a herd's leader is male (female with the matriarch trait)
  float grow = 1;                  // young: 0 newborn .. 1 grown (then it's an adult)
  float adultScale = 1;            // the size it grows to
  double milked = -1;              // tame: when it was last milked (world seconds; -1 never)
  double shornAt = -1;             // tame: when it was last shorn (-1 never)
  bool shorn = false;              // its wool is off (the model's "wool" isn't drawn)

  bool alive() const { return mode != Mode::Dead; }
};

// What the world looks like to an animal. The survival world implements it over its terrain, builds and features;
// tests use a flat field.
class Habitat {
 public:
  virtual ~Habitat() = default;
  virtual double groundY(double x, double z) const = 0;      // top of the ground, metres
  virtual bool water(double x, double z) const = 0;          // the ground there is under water
  virtual double waterY(double x, double z) const { return groundY(x, z); }  // the water's surface where water() is true
  virtual world::Biome biome(double x, double z) const = 0;
  virtual bool blocked(DVec3 lo, DVec3 hi) const = 0;        // builds, workstations, tree trunks, boulders
  // Food that stands somewhere: berry bushes (forage) and tall trees (browse). Nearest within `radius`.
  enum class Food { Bush, TallTree };
  virtual bool findFood(Food, DVec3 near, double radius, DVec3& at) const { (void)near, (void)radius, (void)at; return false; }
  // Somewhere a bird can perch, well off the ground: the top of a tree, the roof of a build. Nearest within `radius`.
  virtual bool findPerch(DVec3 near, double radius, DVec3& at) const { (void)near, (void)radius, (void)at; return false; }
};

// The player as animals see them.
struct Observer {
  DVec3 pos;
  bool present = false;           // alive and in the world
  bool sprinting = false;         // louder
  bool sneaking = false;          // quieter (crouched)
  std::string held;               // item id in their hand: animals that eat it come closer
  bool heldFood = false;          // what's in their hand is food: a seagull would steal it
};

struct Clock {
  double time = 0;                // seconds since the world began
  double daySeconds = 1440;
  float timeOfDay = 0.5f;         // 0..1, 0.5 noon
  // Sine of the sun's height now and at today's noon (survival::skyAt). When left out, worked out from the time of
  // day as if the sun stood overhead at noon on an even day.
  float sunHeight = -2;
  float sunNoon = 0;
  std::uint8_t season = 255;      // 0 spring .. 3 winter (survival::Season); 255: not known
  bool winter() const { return season == 3; }
  float sun() const;
  float noon() const { return sunNoon > 0 ? sunNoon : 1.0f; }
  bool daylight() const { return sun() > -0.08f; }  // up and about by day: from just before sunrise to just after sunset
  // Changes at noon, so an evening and the morning after are the same night.
  long long night() const { return daySeconds > 0 ? (long long)std::floor(time / daySeconds + 0.5) : 0; }
};

// A hit: for effects (blood, chips, sounds) and for hurting the player.
struct HitEvent {
  DVec3 point, dir;               // where, and which way the blow went
  float damage = 0;
  DamageType type = DamageType::Blunt;
  std::uint32_t attacker = 0, victim = 0;  // creature ids or kPlayer
  SpeciesIndex victimSpecies = kNoSpecies;  // kNoSpecies when the player was hit
  float venom = 0;                // poison the victim takes over the next seconds
  bool killed = false;
  bool blocked = false;           // the player took it on a shield
  float armour = 0;               // damage the player's armour took away
  DVec3 knock;                    // metres per second the blow throws the victim (the player: what's left after the
                                  // shield and armour); y is up
};

struct Notice {
  std::uint32_t creature = 0;
  std::string text;
  bool always = false;            // show it however far away (your animal died)
};

// What feeding an animal from your hand did.
enum class Feed : std::uint8_t {
  Nothing,    // nothing alive there
  CantTame,   // it doesn't take food from people
  WrongFood,  // it doesn't eat that
  Scared,     // it's running from you
  Angry,      // it's after you
  Fed,        // one step closer to tame
  Tamed,      // it's yours
  Healed,     // your own animal, hurt: it gets better
  Full,       // your own animal, not hurt
};
struct FeedResult {
  Feed what = Feed::Nothing;
  int fed = 0, needed = 0;
};

class Ecosystem {
 public:
  explicit Ecosystem(const SpeciesLibrary& lib);

  const SpeciesLibrary& species() const { return lib_; }
  void setSeed(std::uint64_t seed) { seed_ = seed; }
  // Forgets every animal and every kill (a new world).
  void clear();

  // Regions within this radius of the player fill with animals; ones beyond `despawnRadius` are put away.
  float spawnRadius = 112, despawnRadius = 176;
  bool autoSpawn = true;          // tests turn it off and place animals themselves
  std::size_t maxCreatures = 140;
  float carcassSeconds = 600;     // a carcass lasts this long (real seconds) unless butchered first
  float healthScale = 1;          // wild animals spawn with this much more health (difficulty)
  float enemySpawnScale = 1;      // regions hold this many times the enemies (difficulty)
  float nightEnemies = 1;         // after dark, night enemies (spiders, scorpions) come up this many times over again
  float tameLeash = 48;           // metres: a following animal further than this catches up at once
  // A safe area (round the world's spawn): enemies don't spawn in it, don't step into it, and leave you be while
  // you're inside. 0: none.
  DVec3 safeCentre{};
  float safeRadius = 0;
  bool inSafe(DVec3 p) const;

  void update(float dt, const Habitat& h, const Observer& player, const Clock& clock);

  const std::vector<Creature>& creatures() const { return creatures_; }
  const Creature* find(std::uint32_t id) const;
  Creature* findMut(std::uint32_t id);

  // Puts an animal down (tests, and spawning). Returns its id.
  std::uint32_t spawn(SpeciesIndex s, DVec3 pos, std::uint32_t group = 0, bool leader = false, bool young = false,
                      std::uint64_t home = 0);
  std::uint32_t newGroup() { return nextGroup_++; }
  void remove(std::uint32_t id);

  // The player strikes an animal. Returns false if there is nothing alive there.
  bool hit(std::uint32_t id, float damage, DamageType type, DVec3 point, DVec3 dir, const Clock& clock);
  // Stuns a living animal for `seconds` (a mace blow): it stops, and an attack it was winding up is lost.
  void stagger(std::uint32_t id, float seconds);
  // ---- Taming ----
  // Would this animal come for the food in the player's hand?
  bool lured(const Creature& c, const Observer& player) const;
  // The player feeds an animal `item` from their hand (the caller takes the item away if it ate).
  // tameScale: fewer feeds to tame (a skilled hand), 0..1 of the species' usual count.
  FeedResult feed(std::uint32_t id, const std::string& item, const Observer& player, const Clock& clock,
                  float tameScale = 1);
  // Makes it the player's at once (feed() calls this on the last feed; tests and scripted runs call it directly).
  void makeTame(std::uint32_t id, double time);
  void setStay(std::uint32_t id, bool stay);
  void rename(std::uint32_t id, const std::string& name);
  void release(std::uint32_t id);                 // wild again
  int callTame(DVec3 to, double radius);          // tame animals in range stop staying and come; returns how many
  int tameCount() const;

  // Nearest animal along a ray (dead ones too if `dead`), within maxT metres.
  bool raycast(DVec3 origin, DVec3 dir, double maxT, bool dead, std::uint32_t& id, double& t) const;

  // ---- Birds ----
  // Someone took eggs from a nest at `at`: the birds that guard nests within `radius` come for the player.
  void disturb(DVec3 at, double radius);
  // Tame birds lay an egg a day; this takes the eggs one has laid (0 if none, or not a tame bird).
  int takeEggs(std::uint32_t id);
  // Seagulls that snatched the food from the player's hand since the last call (the caller takes the item away).
  std::vector<std::uint32_t> takeThefts();
  // ---- Livestock ----
  // A tame adult female of a milking species gives milk once per `milk.days`: how many of `milk.item`
  // (0 if she can't be milked now, or it isn't a tame adult female with milk). Marks her milked at `clock.time`.
  int milk(std::uint32_t id, const Clock& clock);
  // A tame animal of a wool species gives its fleece once per `wool.days`: how many of `wool.item` (0 if shorn
  // already, or not a tame wool animal). Marks it shorn at `clock.time`.
  int shear(std::uint32_t id, const Clock& clock);
  // Whether a tame wool animal has its fleece back (false while shorn).
  static bool canShear(const Creature& c, const SpeciesDef& d) { return !d.wool.item.empty() && c.tame && !c.shorn && !c.young; }
  static bool canMilk(const Creature& c, const SpeciesDef& d, const Clock& clock) {
    return !d.milk.item.empty() && c.tame && c.female && !c.young &&
           (c.milked < 0 || clock.time - c.milked >= double(d.milk.days) * clock.daySeconds);
  }
  // The point at the middle of an animal's body.
  DVec3 center(const Creature& c) const;

  // Things that happened since the last call.
  std::vector<HitEvent> takeHits();
  std::vector<Notice> takeNotices();

  // ---- Regions and kills ----
  static std::uint64_t regionKey(std::int64_t rx, std::int64_t rz);
  static std::uint64_t regionAt(double x, double z);
  // Kills in a region that haven't been replaced yet.
  int depletion(std::uint64_t region, SpeciesIndex s, double now, double daySeconds) const;
  void recordKill(std::uint64_t region, SpeciesIndex s, double time);
  bool regionActive(std::uint64_t region) const { return active_.count(region) != 0; }

  // Saving: the kills (with times) and the tame animals; wild ones are put back by the regions.
  void write(json::Writer& w) const;
  void read(const json::Value& v, std::string& warnings);

 private:
  struct Kill {
    SpeciesIndex species;
    double time;
  };

  void spawnRegions(const Habitat& h, const Observer& player, const Clock& clock);
  void activate(std::uint64_t region, const Habitat& h, const Observer& player, const Clock& clock);
  void prowl(std::uint64_t region, const Habitat& h, const Observer& player, const Clock& clock);
  bool placeGroup(std::uint64_t region, SpeciesIndex s, int g, int n, const Habitat& h, const Observer& player,
                  const Clock& clock, std::uint64_t visit, bool prowler);
  double regionDensity(std::uint64_t region, SpeciesIndex s, const Habitat& h) const;
  void think(Creature& c, const Habitat& h, const Observer& player, const Clock& clock);
  void thinkTame(Creature& c, const Habitat& h, const Observer& player, const Clock& clock);
  void leaveGroup(Creature& c);
  void act(Creature& c, float dt, const Habitat& h, const Observer& player, const Clock& clock);
  void steer(Creature& c, float dt, const Habitat& h, DVec3 goal, float speed, bool away = false);
  bool canStand(const Creature& c, DVec3 at, double fromY, const Habitat& h, double* y = nullptr) const;
  // Birds. A flight goes to c.dest (a perch when c.perchDest); steerAir flies towards `aim` (`level`: at aim's height,
  // else cruising, then coming down over it); flyTo flies to dest and lands there.
  bool landSpot(Creature& c, const Habitat& h, DVec3 near, double radius, DVec3& at);
  void takeOff(Creature& c);
  void fleeFlight(Creature& c, const Habitat& h, DVec3 threat);
  void steerAir(Creature& c, float dt, const Habitat& h, DVec3 aim, float speed, bool level);
  void flyTo(Creature& c, float dt, const Habitat& h, float speed);
  void land(Creature& c, const Habitat& h);
  void setMode(Creature& c, Mode m);
  void alarmGroup(const Creature& c, DVec3 threat, std::uint32_t threatId, bool fight);
  void strike(Creature& c, const Observer& player, const Clock& clock);
  void damage(Creature& victim, float amount, DamageType type, DVec3 point, DVec3 dir, std::uint32_t attacker,
              const Clock& clock);
  void notice(Creature& c, const std::string& text, bool always = false);
  bool active(const SpeciesDef& d, const Clock& clock) const;
  float rand(Creature& c);
  const Creature* leaderOf(const Creature& c) const;
  int groupSize(std::uint32_t group) const;
  int groupIndex(const Creature& c) const;

  const SpeciesLibrary& lib_;
  std::uint64_t seed_ = 1;
  std::vector<Creature> creatures_;
  std::unordered_map<std::uint32_t, std::size_t> byId_;
  std::uint32_t nextId_ = 1, nextGroup_ = 1;
  std::unordered_map<std::uint64_t, int> active_;  // region -> times activated
  std::unordered_map<std::uint64_t, long long> prowled_;  // region -> the night its prowlers last came up
  std::map<std::uint64_t, std::vector<Kill>> kills_;
  mutable std::unordered_map<std::uint64_t, std::array<std::int8_t, 5>> spots_;  // region -> its spots' biomes (-1: water)
  std::vector<HitEvent> hits_;
  std::vector<Notice> notices_;
  std::vector<std::uint32_t> thefts_;
  float spawnCheck_ = 0;
  double lastTime_ = -1;  // the clock at the last update (-1 before the first)
};

}  // namespace pb::life
