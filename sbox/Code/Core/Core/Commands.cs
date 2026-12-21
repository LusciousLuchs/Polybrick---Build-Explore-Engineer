// src/core/command/Commands.hpp/.cpp. Commands: the only way the construction changes. Each command applies
// all-or-nothing and returns its exact inverse, which gives undo and redo, and later replay and multiplayer
// replication. See docs/ARCHITECTURE.md, section 4.
//
// std::variant<PlaceParts, RemoveParts, PaintParts, MoveParts> is the abstract class Command; a command isn't changed
// after it's made (the C++ copies them, so code here makes new ones instead of editing).
namespace PolyBrick;

public abstract class Command {}

// Adds parts, in order. A part with id 0 gets the next free id (the server's job in multiplayer); a non-zero id must
// be free (redo uses this to bring back the same parts).
// With requireConnection, the parts as a group must connect to something already there (or the ground).
public sealed class PlaceParts : Command {
	public List<PartInstance> parts = new();
	public bool requireConnection = true;
	public PlaceParts() {}
	public PlaceParts(IEnumerable<PartInstance> parts, bool requireConnection = true) { this.parts = new List<PartInstance>(parts); this.requireConnection = requireConnection; }
}

public sealed class RemoveParts : Command {
	public List<PartId> ids = new();
	public RemoveParts() {}
	public RemoveParts(IEnumerable<PartId> ids) { this.ids = new List<PartId>(ids); }
}

// Gives each part a colour: colors[i] for ids[i].
public sealed class PaintParts : Command {
	public List<PartId> ids = new();
	public List<ColorIndex> colors = new();
	public PaintParts() {}
	public PaintParts(IEnumerable<PartId> ids, IEnumerable<ColorIndex> colors) { this.ids = new List<PartId>(ids); this.colors = new List<ColorIndex>(colors); }
}

// Moves and turns existing parts to new poses (same ids). With requireConnection, the moved parts as a group must
// connect to something that isn't moving.
public sealed class MoveParts : Command {
	public List<PartInstance> to = new();
	public bool requireConnection = true;
	public MoveParts() {}
	public MoveParts(IEnumerable<PartInstance> to, bool requireConnection = true) { this.to = new List<PartInstance>(to); this.requireConnection = requireConnection; }
}

public sealed class ApplyResult {
	public bool ok = false;
	public string error = "";
	public Command applied;  // the command as it was applied (with the ids it assigned)
	public Command inverse;
}

public static partial class G {
	// Applies a command. On failure nothing changes (including the scene's event queue).
	public static ApplyResult execute(Scene scene, Command cmd) {
		int mark = scene.eventMark();
		ApplyResult r = cmd switch {
			PlaceParts c => CommandsL.applyPlace(scene, c),
			RemoveParts c => CommandsL.applyRemove(scene, c),
			PaintParts c => CommandsL.applyPaint(scene, c),
			_ => CommandsL.applyMove(scene, (MoveParts)cmd),
		};
		if (!r.ok) scene.dropEventsSince(mark);
		else if (cmd is not PlaceParts) r.applied = cmd;
		return r;
	}

	// Runs transactions straight on a scene. Also what the server uses.
	public static bool runTransaction(Scene scene, List<Command> cmds, List<Command> inverses, ref string error) {
		var applied = new List<Command>();
		inverses.Clear();
		foreach (Command c in cmds) {
			ApplyResult r = execute(scene, c);
			if (!r.ok) {
				for (int i = inverses.Count - 1; i >= 0; --i) execute(scene, inverses[i]);
				inverses.Clear();
				error = r.error;
				return false;
			}
			applied.Add(r.applied);
			inverses.Add(r.inverse);
		}
		cmds.Clear();
		cmds.AddRange(applied);
		return cmds.Count != 0;
	}
}

// Runs a transaction: commands applied together or not at all. Implemented directly on a scene (LocalExecutor) and,
// for networked play, by whatever sends the transaction to the server.
public abstract class Executor {
	// On success, `cmds` becomes the commands as applied and `inverses` their inverses, in the same order.
	public abstract bool submit(List<Command> cmds, List<Command> inverses, ref string error);
}

public sealed class LocalExecutor : Executor {
	public LocalExecutor(Scene s) { scene_ = s; }
	public override bool submit(List<Command> cmds, List<Command> inverses, ref string error) => runTransaction(scene_, cmds, inverses, ref error);
	readonly Scene scene_;
}

// Undo and redo over transactions.
public sealed class History {
	// Runs commands as one undoable step. If any fails, nothing changes and nothing is recorded.
	public bool run(Executor ex, List<Command> cmds0, ref string error) {
		var cmds = new List<Command>(cmds0);
		var t = new Transaction();
		if (cmds.Count == 0 || !ex.submit(cmds, t.inverse, ref error)) return false;
		t.forward = cmds;
		done_.Add(t);
		undone_.Clear();
		return true;
	}
	public bool undo(Executor ex, ref string error) {
		if (done_.Count == 0) return false;
		Transaction t = popBack(done_);
		var back = new List<Command>(t.inverse);
		back.Reverse();
		var unused = new List<Command>();
		if (!ex.submit(back, unused, ref error)) return false;  // someone else changed those parts; the step is dropped
		undone_.Add(t);
		return true;
	}
	public bool redo(Executor ex, ref string error) {
		if (undone_.Count == 0) return false;
		Transaction t = popBack(undone_);
		var again = new List<Command>(t.forward);
		if (!ex.submit(again, t.inverse, ref error)) return false;
		t.forward = again;
		done_.Add(t);
		return true;
	}

	// The C++ default arguments (a null error pointer) and shorthands that work straight on a scene.
	public bool run(Executor ex, List<Command> cmds) { string e = null; return run(ex, cmds, ref e); }
	public bool undo(Executor ex) { string e = null; return undo(ex, ref e); }
	public bool redo(Executor ex) { string e = null; return redo(ex, ref e); }
	public bool run(Scene scene, List<Command> cmds, ref string error) => run(new LocalExecutor(scene), cmds, ref error);
	public bool run(Scene scene, List<Command> cmds) { string e = null; return run(scene, cmds, ref e); }
	public bool run(Scene scene, Command cmd, ref string error) => run(scene, new List<Command> { cmd }, ref error);
	public bool run(Scene scene, Command cmd) { string e = null; return run(scene, cmd, ref e); }
	public bool undo(Scene scene) => undo(new LocalExecutor(scene));
	public bool redo(Scene scene) => redo(new LocalExecutor(scene));
	public bool canUndo() => done_.Count != 0;
	public bool canRedo() => undone_.Count != 0;
	public int undoCount() => done_.Count;
	public int redoCount() => undone_.Count;
	public void clear() {
		done_.Clear();
		undone_.Clear();
	}

	sealed class Transaction {
		public List<Command> forward = new(), inverse = new();
	}
	readonly List<Transaction> done_ = new(), undone_ = new();
}

static class CommandsL {
	// True if any part in `group` connects to the ground or to a part outside the group.
	static bool connectsOutside(Scene s, List<PartId> group) {
		var @in = new HashSet<PartId>(group);
		foreach (PartId id in group)
			foreach (Connection c in s.connectionsOf(id)) {
				PartId other = c.a == id ? c.b : c.a;
				if (other == kGround || !@in.Contains(other)) return true;
			}
		return false;
	}

	// Adds parts in order without requiring connections; on a collision removes what it added and reports why.
	static bool addAll(Scene s, List<PartInstance> parts, ref string error) {
		var loose = new PlacementOptions { requireConnection = false };
		for (int i = 0; i < parts.Count; ++i) {
			string why = "";
			if (!s.addPart(parts[i], loose, ref why)) {
				for (int j = i; j-- > 0;) s.removePart(parts[j].id);
				error = "can't place " + s.library().part(parts[i].def).name + ": " + why;
				return false;
			}
		}
		return true;
	}

	public static ApplyResult applyPlace(Scene s, PlaceParts c) {
		var r = new ApplyResult();
		if (c.parts.Count == 0) {
			r.error = "nothing to place";
			return r;
		}
		var done = new PlaceParts(c.parts, c.requireConnection);
		for (int i = 0; i < done.parts.Count; ++i)
			if (done.parts[i].id == kGround) { PartInstance p = done.parts[i]; p.id = s.allocateId(); done.parts[i] = p; }
		if (!addAll(s, done.parts, ref r.error)) return r;
		var ids = new List<PartId>();
		foreach (PartInstance p in done.parts) ids.Add(p.id);
		if (c.requireConnection && !connectsOutside(s, ids)) {
			for (int i = ids.Count - 1; i >= 0; --i) s.removePart(ids[i]);
			r.error = "not connected to anything";
			return r;
		}
		r.ok = true;
		r.applied = done;
		r.inverse = new RemoveParts(ids);
		return r;
	}

	public static ApplyResult applyRemove(Scene s, RemoveParts c) {
		var r = new ApplyResult();
		foreach (PartId id in c.ids)
			if (!s.has(id) || c.ids.Count(x => x == id) != 1) {
				r.error = "part " + id + " doesn't exist or is listed twice";
				return r;
			}
		var back = new PlaceParts { requireConnection = false };  // putting parts back exactly as they were
		foreach (PartId id in c.ids) {
			PartInstance p = default;
			s.removePart(id, ref p);
			back.parts.Add(p);
		}
		r.ok = true;
		r.inverse = back;
		return r;
	}

	public static ApplyResult applyPaint(Scene s, PaintParts c) {
		var r = new ApplyResult();
		if (c.ids.Count != c.colors.Count) {
			r.error = "one colour per part";
			return r;
		}
		var back = new PaintParts();
		for (int i = 0; i < c.ids.Count; ++i) {
			PartInstance? p = s.find(c.ids[i]);
			if (p == null || c.colors[i] >= s.library().colorCount()) {
				r.error = "unknown part or colour";
				return r;
			}
			back.ids.Add(p.Value.id);
			back.colors.Add(p.Value.color);
		}
		for (int i = 0; i < c.ids.Count; ++i) s.setColor(c.ids[i], c.colors[i]);
		r.ok = true;
		r.inverse = back;
		return r;
	}

	public static ApplyResult applyMove(Scene s, MoveParts c) {
		var r = new ApplyResult();
		var old = new List<PartInstance>();
		var ids = new List<PartId>();
		foreach (PartInstance p in c.to) {
			PartInstance? cur = s.find(p.id);
			if (cur == null || cur.Value.def != p.def) {
				r.error = "part " + p.id + " doesn't exist";
				return r;
			}
			old.Add(cur.Value);
			ids.Add(p.id);
		}
		foreach (PartId id in ids) s.removePart(id);
		string why = "";
		if (!addAll(s, c.to, ref why)) {
			addAll(s, old, ref why);  // put them back where they were
			r.error = why;
			return r;
		}
		if (c.requireConnection && !connectsOutside(s, ids)) {
			foreach (PartId id in ids) s.removePart(id);
			addAll(s, old, ref why);
			r.error = "not connected to anything";
			return r;
		}
		r.ok = true;
		r.inverse = new MoveParts(old, false);
		return r;
	}
}
