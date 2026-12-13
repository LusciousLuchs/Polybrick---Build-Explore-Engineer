// Commands: the only way the construction changes. Each command applies all-or-nothing and returns its exact
// inverse, which gives undo and redo, and later replay and multiplayer replication. See docs/ARCHITECTURE.md, section 4.
#pragma once

#include <string>
#include <variant>
#include <vector>

#include "core/assembly/Scene.hpp"

namespace pb {

// Adds parts, in order, with the ids they carry (from Scene::allocateId).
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
  Command inverse;
};

// Applies a command. On failure nothing changes (including the scene's event queue).
ApplyResult execute(Scene& scene, const Command& cmd);

// Undo and redo over transactions of commands.
class History {
 public:
  // Runs commands as one undoable step. If any fails, the ones before it are undone and nothing is recorded.
  bool run(Scene& scene, std::vector<Command> cmds, std::string* error = nullptr);
  bool run(Scene& scene, Command cmd, std::string* error = nullptr) {
    std::vector<Command> v;
    v.push_back(std::move(cmd));
    return run(scene, std::move(v), error);
  }
  bool undo(Scene& scene);
  bool redo(Scene& scene);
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
