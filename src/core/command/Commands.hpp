// Commands: the only way the construction changes. Each command applies all-or-nothing and returns its exact
// inverse, which gives undo and redo, and later replay and multiplayer replication. See docs/ARCHITECTURE.md, section 4.
#pragma once

#include <string>
#include <variant>
#include <vector>

#include "core/assembly/Scene.hpp"

namespace pb {

// Adds parts, in order. A part with id 0 gets the next free id (the server's job in multiplayer); a non-zero id must
// be free (redo uses this to bring back the same parts).
// With requireConnection, the parts as a group must connect to something already there (or the ground).
struct PlaceParts {
  std::vector<PartInstance> parts;
  bool requireConnection = true;
};

struct RemoveParts {
  std::vector<PartId> ids;
};

// Gives each part a colour: colors[i] for ids[i].
struct PaintParts {
  std::vector<PartId> ids;
  std::vector<ColorIndex> colors;
};

// Moves and turns existing parts to new poses (same ids). With requireConnection, the moved parts as a group must
// connect to something that isn't moving.
struct MoveParts {
  std::vector<PartInstance> to;
  bool requireConnection = true;
};

using Command = std::variant<PlaceParts, RemoveParts, PaintParts, MoveParts>;

struct ApplyResult {
  bool ok = false;
  std::string error;
  Command applied;  // the command as it was applied (with the ids it assigned)
  Command inverse;
};

// Applies a command. On failure nothing changes (including the scene's event queue).
ApplyResult execute(Scene& scene, const Command& cmd);

// Runs a transaction: commands applied together or not at all. Implemented directly on a scene (LocalExecutor) and,
// for networked play, by a client that sends the transaction to the server (net/Session).
class Executor {
 public:
  virtual ~Executor() = default;
  // On success, `cmds` becomes the commands as applied and `inverses` their inverses, in the same order.
  virtual bool submit(std::vector<Command>& cmds, std::vector<Command>& inverses, std::string* error) = 0;
};

// Runs transactions straight on a scene. Also what the server uses.
bool runTransaction(Scene& scene, std::vector<Command>& cmds, std::vector<Command>& inverses, std::string* error);

class LocalExecutor : public Executor {
 public:
  explicit LocalExecutor(Scene& s) : scene_(&s) {}
  bool submit(std::vector<Command>& cmds, std::vector<Command>& inverses, std::string* error) override {
    return runTransaction(*scene_, cmds, inverses, error);
  }

 private:
  Scene* scene_;
};

// Undo and redo over transactions.
class History {
 public:
  // Runs commands as one undoable step. If any fails, nothing changes and nothing is recorded.
  bool run(Executor& ex, std::vector<Command> cmds, std::string* error = nullptr);
  bool undo(Executor& ex, std::string* error = nullptr);
  bool redo(Executor& ex, std::string* error = nullptr);

  // Shorthands that work straight on a scene.
  bool run(Scene& scene, std::vector<Command> cmds, std::string* error = nullptr) {
    LocalExecutor ex(scene);
    return run(ex, std::move(cmds), error);
  }
  bool run(Scene& scene, Command cmd, std::string* error = nullptr) {
    std::vector<Command> v;
    v.push_back(std::move(cmd));
    return run(scene, std::move(v), error);
  }
  bool undo(Scene& scene) {
    LocalExecutor ex(scene);
    return undo(ex);
  }
  bool redo(Scene& scene) {
    LocalExecutor ex(scene);
    return redo(ex);
  }
  bool canUndo() const { return !done_.empty(); }
  bool canRedo() const { return !undone_.empty(); }
  std::size_t undoCount() const { return done_.size(); }
  std::size_t redoCount() const { return undone_.size(); }
  void clear() {
    done_.clear();
    undone_.clear();
  }

 private:
  struct Transaction {
    std::vector<Command> forward, inverse;
  };
  std::vector<Transaction> done_, undone_;
};

}  // namespace pb
