#!/usr/bin/env python3
# Structure diff (hitlist #69, the data under #73's graph diff): the types of two index exports (`goatedit --export`,
# docs/index-export.md) compared by qualified name - which types a change added, removed or changed, and how: the
# inherits / holds edges it added or removed or whose ownership it changed, the data members and methods it added or
# removed - and the free functions and the includes between folders. A move between files is not an add + remove. A
# module for graphdiff.py and typediff.py (the report); run on its own it prints the diff as JSON lines (an agent's or a
# script's input) or, with --text, short lines for a person.
# Shipped with GoatEdit (Tools/); run in the project root.
#
# Usage: structdiff.py (--goatedit <exe> | --bench <gedit-bench>) [<revision>] [--text]
#        structdiff.py --base-export <base.jsonl> --now-export <now.jsonl> [--text]
#   revision: compare from it (a branch, a tag, a hash); default the branch point - 'git merge-base HEAD <trunk>', the
#   closest of main / master / dev / develop.
#   now: the work tree as saved - the files git tracks, and the untracked ones a tracked build file names. Other untracked
#   files are left out and named: code lying around for reference would read as part of the change.
#   --head <revision>: compare to a revision instead of the work tree.
import argparse, bisect, collections, difflib, json, os, re, subprocess, sys

# Its sibling tools, however it was started ('python3 -I' leaves the script's folder out)
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from typegraph import Model, TYPE_KINDS, run_export, parse_export, same_named_types, split_same_named
import flowgraph

# How much a type's change says about the structure: an edge (a new base, a new holder, ownership) over a data member
# over a method - what a picture keeps when it has to leave something out
WEIGHT_EDGES, WEIGHT_MEMBERS, WEIGHT_METHODS = 3, 2, 1
# What the diff reads, for a person
STATES = ("added", "removed", "changed")
# How alike two names must be, once normalised (normalised_name), to be read as one member renamed - a data member of the
# same type; a method (no type to agree on) higher. Names whose normalised forms are equal always are.
RENAME_FIELD_RATIO = 0.8
RENAME_METHOD_RATIO = 0.88
RENAME_MIN_CHARS = 3
CODE_EXT = (".h", ".hpp", ".cpp", ".cc", ".c")
HEADER_EXT = (".h", ".hpp")
# Build files, all with '#' comments
BUILD_FILES = ("CMakeLists.txt", "*.cmake", "Makefile", "makefile", "GNUmakefile", "*.mk", "meson.build")
# The trunks a change may branch from; the closest branch point (fewest commits from it to HEAD) wins - a branch off
# 'dev' whose 'main' lags behind would otherwise drag in all of dev's work
TRUNKS = ("main", "master", "dev", "develop")
# In-type member rows: '+' added, '-' removed, '~' its type changed, '=' renamed; '>' / '<' moved (TypeChange.members)
SIGN_RENAMED = "="
# The types a diff counts: typegraph's and enums (an enum added to a class, a state moved into a base)
DIFF_KINDS = TYPE_KINDS | {"enum"}


class TypeChange:
    def __init__(self, name, state):
        self.name = name
        self.state = state              # 'added' | 'removed' | 'changed'
        self.file = None                # now's file (the base's for a removed type)
        self.moved_from = None          # the base's file, when it is not now's
        # (sign, text, peer): '+' / '-' / '~' (type changed) / '=' (renamed), 'cache: TextureCache' - data members
        # first; '>' moved to the type 'peer', '<' moved here from it (see Move)
        self.members = []
        self.weight = 0                 # WEIGHT_* - the largest kind of change it has

    def record(self):
        out = {"kind": "type", "name": self.name, "state": self.state, "file": self.file, "weight": self.weight}
        if self.moved_from:
            out["moved_from"] = self.moved_from
        if self.members:
            out["members"] = [sign + " " + text for sign, text, _ in self.members]
        return out


class EdgeChange:
    def __init__(self, source, target, kind, state, own_base, own_now):
        self.source, self.target, self.kind = source, target, kind
        self.state = state              # 'added' | 'removed' | 'changed' (ownership)
        self.own_base, self.own_now = own_base, own_now

    def record(self):
        out = {"kind": "edge", "edge": self.kind, "from": self.source, "to": self.target, "state": self.state}
        if self.own_base:
            out["own_base"] = self.own_base
        if self.own_now:
            out["own_now"] = self.own_now
        return out


# A member that left one type and came to another (the same name and type): pulled up into a base, pushed down into a
# derived type, or moved to a type the two aren't related through
class Move:
    def __init__(self, member, source, target, how, nested=None):
        self.member = member            # 'revision: std::atomic<uint64_t>', 'GetBufferState()', 'enum BufferState'
        self.source, self.target = source, target
        self.how = how                  # 'pulled up' | 'pushed down' | 'moved'
        self.nested = nested            # a nested type's (old, new) qualified names; None for a member

    def record(self):
        out = {"kind": "move", "member": self.member, "from": self.source, "to": self.target, "how": self.how}
        if self.nested:
            out["type_from"], out["type_to"] = self.nested
        return out


# Calls from one type's methods to another's that a change added or removed - the event flow between types (hitlist
# #105's probe, flowgraph.py)
FREE_DEPTH = 3     # free functions followed from a method when reading its calls


class CallChange:
    def __init__(self, source, target, state):
        self.source, self.target = source, target       # the caller's type, the callee's
        self.state = state                              # 'added' | 'removed'
        self.calls = []                                 # 'OnZoomAction -> ZoomAround', 'Load -> Decode (via PostMessage)'

    def record(self):
        return {"kind": "call", "from": self.source, "to": self.target, "state": self.state, "calls": self.calls}


# A member renamed - in its type ('source' == 'target'), or on the way to another (a move as well)
class Rename:
    def __init__(self, old, new, written, source, target, how):
        self.old, self.new = old, new   # 'bIsReadOnly', 'isReadOnly' ('Name()' for a method)
        self.written = written          # its type, '' for a method
        self.source, self.target = source, target
        self.how = how                  # 'renamed' | a Move's how: 'pulled up' | 'pushed down' | 'moved'

    def record(self):
        out = {"kind": "rename", "old": self.old, "new": self.new, "how": self.how, "from": self.source, "to": self.target}
        if self.written:
            out["type"] = self.written
        return out


class StructDiff:
    def __init__(self, base_records, now_records):
        # One name, a class per platform's header: a type per header (split_same_named)
        split = same_named_types(base_records, now_records)
        base_records, now_records = split_same_named(base_records, split), split_same_named(now_records, split)
        self.base, self.now = Model(base_records, DIFF_KINDS), Model(now_records, DIFF_KINDS)
        self.types = {}                 # name -> TypeChange, the touched types only
        self.edges = []                 # EdgeChange, sorted
        self.moves = []                 # Move, sorted
        self.renames = []               # Rename
        self.calls = []                 # CallChange, sorted - only once compare_calls has read the code
        self.calls_compared = False
        # type -> {method whose body the change touched: (file, line) of the body now, None for one only at the base}
        self.bodies = collections.defaultdict(dict)
        # type -> {the same methods: [(sign, line)] - '-' at the base, '+' now, a hunk at a time (#116, the row's tooltip)}
        self.body_lines = collections.defaultdict(dict)
        self.base_records, self.now_records = base_records, now_records
        self.title = ""                 # 'base 5ead2e39 (the branch point with dev) .. the work tree'
        self.base_sha = self.head_sha = ""   # the commits compared, in full; head '' for the work tree (load)
        self.left_out = []              # untracked files not read as part of the change
        self.in_build = []              # untracked files read as part of it - a tracked build file names them
        self.base_revision = None       # what was compared, when it was revisions (load) - not for two export files
        self.head_revision = None       # None: the work tree
        base_functions, now_functions = free_functions(base_records, self.base), free_functions(now_records, self.now)
        self.functions_added = sorted(now_functions - base_functions)       # qualified names
        self.functions_removed = sorted(base_functions - now_functions)
        base_includes, now_includes = folder_includes(base_records), folder_includes(now_records)
        self.includes_added = sorted(now_includes - base_includes)          # (folder, header as written)
        self.includes_removed = sorted(base_includes - now_includes)
        base_members, now_members = members_of(base_records, self.base), members_of(now_records, self.now)
        self.base_files, self.now_files = type_files(base_records), type_files(now_records)
        # A nested type that moved to another type, old name -> new (find_nested_moves): one type, not a removal and an
        # addition - its edges compared under the new name
        self.nested_moved = self.find_nested_moves(base_members, now_members)
        self.compare_edges()
        self.compare_types(base_members, now_members)
        self.add_nested_moves()
        self.find_moves()
        self.find_renames()

    # A type nested in one type at the base and in another now ('TextBuffer::BufferState' -> 'BufferBase::BufferState'):
    # the same short name and kind, the only such pair, and the two outer types linked - one derives from the other, a
    # member moved between them - or its contents the same. A nested type moved out to a namespace is not looked for.
    def find_nested_moves(self, base_members, now_members):
        def nested(model, names):
            out = collections.defaultdict(list)
            for name in names:
                outer = name.rsplit("::", 1)[0] if "::" in name else None
                if (outer is not None) and (outer in model.types):
                    out[(name.rsplit("::", 1)[1], model.types[name]["symbol"])].append((name, outer))
            return out
        removed = nested(self.base, self.base.types.keys() - self.now.types.keys())
        added = nested(self.now, self.now.types.keys() - self.base.types.keys())
        out = {}
        for key in sorted(removed.keys() & added.keys()):
            if (len(removed[key]) != 1) or (len(added[key]) != 1):
                continue
            (old, old_outer), (new, new_outer) = removed[key][0], added[key][0]
            same = contents(base_members.get(old)) == contents(now_members.get(new))
            if self.outers_linked(old_outer, new_outer, base_members, now_members) or (same and contents(now_members.get(new))):
                out[old] = new
        return out

    def outers_linked(self, a, b, base_members, now_members):
        if (a in self.bases_of(b)) or (b in self.bases_of(a)):
            return True
        left = contents(base_members.get(a)) - contents(now_members.get(a))
        came = contents(now_members.get(b)) - contents(base_members.get(b))
        return bool(left & came)

    # The nested type's name now, for a name at the base (its own nested types too)
    def name_now(self, name):
        for old, new in self.nested_moved.items():
            if (name == old) or name.startswith(old + "::"):
                return new + name[len(old):]
        return name

    def compare_edges(self):
        base = {(self.name_now(s), self.name_now(t), k): o for s, t, k, o in self.base.edges}
        now = {(s, t, k): o for s, t, k, o in self.now.edges}
        # The outer type holding its nested type, which moved with it - the same holding, said by the move
        for old, new in self.nested_moved.items():
            source, target = old.rsplit("::", 1)[0], new.rsplit("::", 1)[0]
            for kind in ("holds", "inherits"):
                was, now_key = (source, new, kind), (target, new, kind)
                if (was in base) and (now_key in now) and (was not in now) and (now_key not in base) and \
                        (base[was] == now[now_key]):
                    del base[was], now[now_key]
        for key in sorted(base.keys() | now.keys()):
            if key not in base:
                self.edges.append(EdgeChange(*key, "added", None, now[key]))
            elif key not in now:
                self.edges.append(EdgeChange(*key, "removed", base[key], None))
            elif base[key] != now[key]:
                self.edges.append(EdgeChange(*key, "changed", base[key], now[key]))

    def compare_types(self, base_members, now_members):
        moved_to = set(self.nested_moved.values())
        for name in sorted(self.now.types.keys() - self.base.types.keys() - moved_to):
            self.touch(name, "added", WEIGHT_EDGES)
        for name in sorted(self.base.types.keys() - self.now.types.keys() - self.nested_moved.keys()):
            self.touch(name, "removed", WEIGHT_EDGES)
        # A type is changed by its own edges (what it inherits / holds), not by who holds it
        both = {self.name_now(n) for n in self.base.types} & self.now.types.keys()
        for edge in self.edges:
            if edge.source in both:
                self.touch(edge.source, "changed", WEIGHT_EDGES)
        for name in sorted(self.base.types.keys() & self.now.types.keys()):
            rows, weight = member_rows(base_members.get(name), now_members.get(name))
            if rows:
                self.touch(name, "changed", weight).members = rows
        # A moved nested type, changed on the way
        for old, new in sorted(self.nested_moved.items()):
            rows, weight = member_rows(base_members.get(old), now_members.get(new))
            if rows:
                self.touch(new, "changed", weight).members = rows
        # Moved: no file that defined it at the base defines it now - a file-local type ('Fixture' in two test files) one
        # more file defines has not moved
        for name in sorted(self.base.types.keys() & self.now.types.keys()):
            if not (self.base_files[name] & self.now_files[name]):
                self.touch(name, "changed", WEIGHT_METHODS).moved_from = self.base.types[name]["file"]
        for name, change in self.types.items():
            model = self.base if change.state == "removed" else self.now
            change.file = model.types[name]["file"]
            if change.state == "added":
                change.members = [("+", text, None) for text in describe(now_members.get(name))]
            elif change.state == "removed":
                change.members = [("-", text, None) for text in describe(base_members.get(name))]

    # A moved nested type is a line in each outer type, as a moved member is
    def add_nested_moves(self):
        for old, new in sorted(self.nested_moved.items()):
            source, target = old.rsplit("::", 1)[0], new.rsplit("::", 1)[0]
            text = f"{self.now.types[new]['symbol']} {new.rsplit('::', 1)[1]}"
            how = self.move_how(source, target)
            self.moves.append(Move(text, source, target, how, (old, new)))
            self.touch(source, "changed", WEIGHT_MEMBERS).members.append((">", text, target))
            self.touch(target, "changed", WEIGHT_MEMBERS).members.append(("<", text, source))

    def move_how(self, source, target):
        return "pulled up" if target in self.bases_of(source) else "pushed down" if source in self.bases_of(target) else "moved"

    # A member removed from exactly one type and added to exactly one other is a move - its two rows say where to
    def find_moves(self):
        removed, added = collections.defaultdict(list), collections.defaultdict(list)
        for name, change in self.types.items():
            for sign, text, _ in change.members:
                if sign == "-":
                    removed[text].append(name)
                elif sign == "+":
                    added[text].append(name)
        for text in sorted(removed.keys() & added.keys()):
            if (len(removed[text]) != 1) or (len(added[text]) != 1) or (removed[text] == added[text]):
                continue
            source, target = removed[text][0], added[text][0]
            self.moves.append(Move(text, source, target, self.move_how(source, target)))
            self.types[source].members = [(">", t, target) if (s == "-") and (t == text) else (s, t, p)
                                          for s, t, p in self.types[source].members]
            self.types[target].members = [("<", t, source) if (s == "+") and (t == text) else (s, t, p)
                                          for s, t, p in self.types[target].members]

    # Members removed and added that are one member renamed: first in the same type, then between two types the change
    # already links (one derives from the other, or an exact move went between them) - nowhere else, a name alike in an
    # unrelated type is a coincidence. A pair is taken only when each is the other's single best match.
    def find_renames(self):
        for name in sorted(self.types):
            change = self.types[name]
            removed = [(name, r) for r in change.members if r[0] == "-"]
            added = [(name, r) for r in change.members if r[0] == "+"]
            for (_, old), (_, new) in pair_renames(removed, added, lambda a, b: a == b):
                self.rename_in_type(change, old, new)
        linked = {(m.source, m.target) for m in self.moves}
        removed = [(n, r) for n, c in sorted(self.types.items()) for r in c.members if r[0] == "-"]
        added = [(n, r) for n, c in sorted(self.types.items()) for r in c.members if r[0] == "+"]
        def related(a, b):
            return (a != b) and (((a, b) in linked) or (b in self.bases_of(a)) or (a in self.bases_of(b)))
        for (source, old), (target, new) in pair_renames(removed, added, related):
            self.rename_between(source, old, target, new)

    def rename_in_type(self, change, old, new):
        old_name, written, _ = parse_member(old[1])
        new_name, new_written, _ = parse_member(new[1])
        text = rename_text(old_name, written, new_name, new_written)
        change.members = [(SIGN_RENAMED, text, None) if row is old else row for row in change.members if row is not new]
        self.renames.append(Rename(old_name, new_name, new_written, change.name, change.name, "renamed"))

    def rename_between(self, source, old, target, new):
        old_name, written, _ = parse_member(old[1])
        new_name, new_written, _ = parse_member(new[1])
        how = self.move_how(source, target)
        text = rename_text(old_name, written, new_name, new_written)
        self.types[source].members = [(">", text, target) if row is old else row for row in self.types[source].members]
        self.types[target].members = [("<", text, source) if row is new else row for row in self.types[target].members]
        self.moves.append(Move(text, source, target, how))
        self.renames.append(Rename(old_name, new_name, new_written, source, target, how))

    # The calls between types in the bodies of the changed files, at the base and now - flowgraph's probe, resolved through
    # members, parameters, locals and return types; a guess by a unique name, a virtual call's fan-out to the overrides
    # and a call into the caller's own base (a call on itself) left out. A method that moved or was renamed is compared
    # under its name now. read_base / read_now: a file's text by its name in the export (None: from 'root' on disk).
    def compare_calls(self, files, read_base, read_now=None, root="."):
        renamed = self.methods_now()
        def key_now(key):
            if key in renamed:
                return renamed[key]
            owner, short = key.rsplit("::", 1)
            return f"{self.name_now(owner)}::{short}"
        base_flow = flowgraph.Flow(self.base_records, root, read_base, files)
        now_flow = flowgraph.Flow(self.now_records, root, read_now, files)
        base = self.calls_in(base_flow, key_now)
        now = self.calls_in(now_flow, lambda key: key)
        self.compare_bodies(files, base_flow, now_flow, key_now)
        groups = {}
        for state, rows in (("added", now - base), ("removed", base - now)):
            for source, caller, target, callee, via in sorted(rows):
                change = groups.setdefault((source, target, state), CallChange(source, target, state))
                change.calls.append(f"{caller} -> {callee}" + (f" ({via})" if via else ""))
        self.calls = [groups[key] for key in sorted(groups)]
        self.calls_compared = True

    # The methods of types whose body a changed line falls in - at the base (a line removed) or now (a line added) - by
    # their name now: the change in a fix that is only bodies (featurediff, #114). Free functions are left out.
    def compare_bodies(self, files, base_flow, now_flow, key_now):
        lines = {}                                      # file -> (lines changed at the base, now), 1-based, sorted
        hunks = {}                                      # file -> [(base lines, now lines)] - each a range, 1-based
        texts = {}                                      # file -> (lines at the base, now)
        for name in files:
            base_text, now_text = base_flow.read(name) or "", now_flow.read(name) or ""
            if base_text == now_text:
                continue
            base_lines, now_lines = [], []
            texts[name] = (base_text.splitlines(), now_text.splitlines())
            matcher = difflib.SequenceMatcher(None, *texts[name], autojunk=False)
            for tag, i1, i2, j1, j2 in matcher.get_opcodes():
                if tag != "equal":
                    base_lines.extend(range(i1 + 1, i2 + 1))
                    now_lines.extend(range(j1 + 1, j2 + 1))
                    hunks.setdefault(name, []).append((range(i1 + 1, i2 + 1), range(j1 + 1, j2 + 1)))
            lines[name] = (base_lines, now_lines)
        if not lines:
            return
        extents = collections.defaultdict(dict)         # (type, method) now -> {0 base / 1 now: (file, first, last)}
        for flow, which, to_now in ((base_flow, 0, key_now), (now_flow, 1, lambda key: key)):
            for function in flow.functions.values():
                if function.owner not in flow.types.types:
                    continue
                for body in function.bodies():
                    changed = lines.get(body["file"])
                    if not changed:
                        continue
                    first, last = body.get("begin", body["line"]), body["end"]
                    at = bisect.bisect_left(changed[which], first)
                    if (at < len(changed[which])) and (changed[which][at] <= last):
                        owner, short = to_now(function.key).rsplit("::", 1)
                        place = (body["file"], body["line"]) if which == 1 else None
                        if place or (short not in self.bodies[owner]):
                            self.bodies[owner][short] = place
                        extents[(owner, short)][which] = (body["file"], first, last)
                        break
        for (owner, short), sides in extents.items():
            self.body_lines[owner][short] = self.lines_in(sides, hunks, texts)

    # A method's changed lines from the hunks of its files: in one file a hunk's removed lines, then its added ones; a
    # method that moved to another file all of the base's, then all of now's
    @staticmethod
    def lines_in(sides, hunks, texts):
        def inside(which, numbers):
            file, first, last = sides[which]
            return [("-+"[which], texts[file][which][n - 1]) for n in numbers if first <= n <= last]
        files = {side[0] for side in sides.values()}
        out = []
        if len(files) == 1:
            for base_numbers, now_numbers in hunks.get(files.pop(), []):
                out += (inside(0, base_numbers) if 0 in sides else []) + (inside(1, now_numbers) if 1 in sides else [])
            return out
        for which in (0, 1):
            for hunk in hunks.get(sides[which][0], []):
                out += inside(which, hunk[which])
        return out

    # (caller's type, caller, callee's type, callee, 'via <poster>' or '') for every call between two types
    # A free function a method calls is part of what the method does: its calls count as the method's, through up to
    # FREE_DEPTH free functions, named on the way ('Execute -> ReceiveResults -> FillFrom') - logic moved out of a method
    # into a file's static helpers is no call removed (testrunner a2113c8)
    def calls_in(self, flow, key_now):
        out = set()
        for function in flow.functions.values():
            if function.owner not in flow.types.types:
                continue
            source, caller = key_now(function.key).rsplit("::", 1)
            for callee_key, how, label, path in self.reached(flow, function, [], {function.key}):
                target, called = key_now(callee_key).rsplit("::", 1)
                if (source == target) or (target in self.bases_of(source)):
                    continue
                called = " -> ".join(path + [called])
                out.add((source, caller, target, called, label if how == "deferred" else ""))
        return out

    # (callee key, how, label, free functions on the way) for the typed functions 'function' reaches
    def reached(self, flow, function, path, seen):
        for callee_key, how, label in function.calls:
            callee = flow.functions.get(callee_key)
            if (how not in ("call", "deferred")) or (callee is None) or (callee_key in seen):
                continue
            if callee.owner in flow.types.types:
                yield callee_key, how, label, path
            elif (callee.owner is None) and (how == "call") and (len(path) < FREE_DEPTH):
                yield from self.reached(flow, callee, path + [callee.short], seen | {callee_key})

    # A method's key at the base -> its key now, for the methods that moved or were renamed
    def methods_now(self):
        out = {}
        for move in self.moves:
            if move.member.endswith("()") and (" -> " not in move.member):
                out[f"{move.source}::{move.member[:-2]}"] = f"{move.target}::{move.member[:-2]}"
        for rename in self.renames:
            if rename.old.endswith("()"):
                out[f"{rename.source}::{rename.old[:-2]}"] = f"{rename.target}::{rename.new[:-2]}"
        return out

    # All the bases of a type, now (the base's for a removed type)
    def bases_of(self, name):
        model = self.model_of(name)
        bases, todo = set(), [name]
        while todo:
            for edge in model.out_edges.get(todo.pop(), []):
                if (edge[2] == "inherits") and (edge[1] not in bases):
                    bases.add(edge[1])
                    todo.append(edge[1])
        return bases

    def touch(self, name, state, weight):
        change = self.types.setdefault(name, TypeChange(name, state))
        change.weight = max(change.weight, weight)
        return change

    def records(self):
        yield {"kind": "structdiff", "version": 1, "title": self.title, "left_out": self.left_out}
        for name in sorted(self.types):
            yield self.types[name].record()
        for edge in self.edges:
            yield edge.record()
        for move in self.moves:
            yield move.record()
        for rename in self.renames:
            yield rename.record()
        for call in self.calls:
            yield call.record()
        for name in self.functions_added:
            yield {"kind": "function", "name": name, "state": "added"}
        for name in self.functions_removed:
            yield {"kind": "function", "name": name, "state": "removed"}
        for folder, header in self.includes_added:
            yield {"kind": "include", "folder": folder, "header": header, "state": "added"}
        for folder, header in self.includes_removed:
            yield {"kind": "include", "folder": folder, "header": header, "state": "removed"}

    # The model a type is drawn from: now's, the base's for a removed one
    def model_of(self, name):
        return self.now if name in self.now.types else self.base


class Members:
    def __init__(self):
        self.fields = {}                # name -> type as written
        self.methods = set()            # names (overloads are one - the export has no parameter lists)
        self.values = set()             # an enum's enumerators


# A type's data members and methods: the symbols declared in its body (an out-of-line definition 'A::f' is a function,
# declared in the body too)
def members_of(records, model):
    out = collections.defaultdict(Members)
    for record in records:
        if record.get("kind") != "symbol" or record.get("parent") not in model.types:
            continue
        short = record["name"].rsplit("::", 1)[-1]
        if record["symbol"] == "member":
            out[record["parent"]].fields[short] = record.get("type", "")
        elif record["symbol"] == "method":
            out[record["parent"]].methods.add(short)
        elif record["symbol"] == "enumerator":
            out[record["parent"]].values.add(short)
    return out


# The files that define each type - more than one for a file-local type two .cpp files both have
def type_files(records):
    out = collections.defaultdict(set)
    for record in records:
        if (record.get("kind") == "symbol") and (record["symbol"] in DIFF_KINDS) and record["def"]:
            out[record["name"]].add(record["file"])
    return out


# The free functions (and statics, in a namespace or none) by qualified name - not an out-of-line method definition
# ('Document::Load' in a .cpp names a method, also written without its namespace)
def free_functions(records, model):
    out = set()
    for record in records:
        if (record.get("kind") != "symbol") or (record["symbol"] != "function"):
            continue
        name = record["name"]
        qualifier = name.rsplit("::", 1)[0] if "::" in name else ""
        if qualifier and (model.owner_of(qualifier, record["file"]) is not None):
            continue
        out.add(name)
    return out


# The project headers a folder's files include ('Core/UI/View.h' from 'src/Core/Editor') - the module edges a change adds
# or removes. A header named without a folder ('a.h') is a neighbour, not an edge between folders; '<...>' is the system's.
def folder_includes(records):
    out = set()
    for record in records:
        if (record.get("kind") == "edge") and (record["edge"] == "includes") and not record.get("sys") and ("/" in record["to"]):
            out.add((os.path.dirname(record["file"]), record["to"]))
    return out


def member_rows(base, now):
    base, now = base or Members(), now or Members()
    rows, weight = [], 0
    for name in sorted(now.fields.keys() - base.fields.keys()):
        rows.append(("+", field_text(name, now.fields[name]), None))
    for name in sorted(base.fields.keys() - now.fields.keys()):
        rows.append(("-", field_text(name, base.fields[name]), None))
    for name in sorted(base.fields.keys() & now.fields.keys()):
        if base.fields[name] != now.fields[name]:
            rows.append(("~", f"{name}: {base.fields[name]} -> {now.fields[name]}", None))
    if rows:
        weight = WEIGHT_MEMBERS
    methods = [("+", f"{n}()", None) for n in sorted(now.methods - base.methods)] + \
              [("-", f"{n}()", None) for n in sorted(base.methods - now.methods)]
    if methods and not weight:
        weight = WEIGHT_METHODS
    return rows + methods, weight


# What a type holds, to tell whether a nested type moved whole: its member and method rows, an enum's values
def contents(members):
    return set(describe(members)) | {f"= {v}" for v in (members.values if members else ())}


def describe(members):
    if members is None:
        return []
    return [field_text(n, t) for n, t in sorted(members.fields.items())] + [f"{n}()" for n in sorted(members.methods)]


# 'bIsReadOnly -> isReadOnly: bool', 'bIsOpen -> isOpen: int (was bool)'
def rename_text(old_name, old_written, new_name, new_written):
    text = f"{old_name} -> {new_name}" + (f": {new_written}" if new_written else "")
    if old_written != new_written:
        text += f" (was {old_written})"
    return text


# 'cache: TextureCache' -> ('cache', 'TextureCache', False); 'Draw()' -> ('Draw()', '', True)
def parse_member(text):
    if text.endswith("()"):
        return text, "", True
    name, _, written = text.partition(": ")
    return name, written, False


# The part of a name that says what it is: 'bIsReadOnly', 'm_isReadOnly', 'readOnly_' -> 'readonly'; 'kMaxZoom' ->
# 'maxzoom'; 'GetBufferState()' -> 'bufferstate'
def normalised_name(name):
    text = name[:-2] if name.endswith("()") else name
    text = text[2:] if text.startswith("m_") else text
    text = text.strip("_")
    for prefix in ("b", "k", "is", "has", "get", "Get", "Is", "Has"):
        rest = text[len(prefix):]
        if text.startswith(prefix) and rest[:1].isupper():
            text = rest
    return text.replace("_", "").lower()


# How alike two member rows are as one member renamed, 0 when they can't be: a data member and a method never; the same
# name never (in one type that is a '~' type change, between two a coincidence - 'rows: int' and 'rows: vector<Row>');
# data members of different types only when their normalised names are equal
def rename_score(old_text, new_text):
    old_name, old_written, old_method = parse_member(old_text)
    new_name, new_written, new_method = parse_member(new_text)
    if (old_method != new_method) or (old_name == new_name):
        return 0.0
    a, b = normalised_name(old_name), normalised_name(new_name)
    if len(a) < RENAME_MIN_CHARS or len(b) < RENAME_MIN_CHARS:
        return 0.0
    if a == b:
        return 1.0
    if not old_method and (old_written != new_written):
        return 0.0
    ratio = difflib.SequenceMatcher(None, a, b).ratio()
    return ratio if ratio >= (RENAME_METHOD_RATIO if old_method else RENAME_FIELD_RATIO) else 0.0


# Pairs (removed, added) - each (owner, row) - that are each other's single best match; 'allowed(owner, owner)' says
# which owners may pair
def pair_renames(removed, added, allowed):
    scores = {}
    for i, (old_owner, old) in enumerate(removed):
        for j, (new_owner, new) in enumerate(added):
            if allowed(old_owner, new_owner):
                score = rename_score(old[1], new[1])
                if score > 0:
                    scores[(i, j)] = score
    def single_best(candidates):
        ranked = sorted(candidates, key=lambda item: -item[1])
        if not ranked or (len(ranked) > 1 and ranked[1][1] == ranked[0][1]):
            return None
        return ranked[0][0]
    pairs = []
    for i in range(len(removed)):
        j = single_best([(key[1], v) for key, v in scores.items() if key[0] == i])
        if j is None:
            continue
        if single_best([(key[0], v) for key, v in scores.items() if key[1] == j]) == i:
            pairs.append((removed[i], added[j]))
    return pairs


def field_text(name, written):
    return f"{name}: {written}" if written else name


def git(*args):
    return subprocess.run(["git", *args], capture_output=True, text=True, check=True).stdout


def is_revision(rev):
    run = subprocess.run(["git", "rev-parse", "--verify", "--quiet", f"{rev}^{{commit}}"], capture_output=True)
    return run.returncode == 0


# The branch point: 'git merge-base HEAD <trunk>' of the closest trunk - and how to say it
def default_base():
    best = None
    for trunk in TRUNKS:
        if not is_revision(trunk):
            continue
        base = git("merge-base", "HEAD", trunk).strip()
        distance = int(git("rev-list", "--count", f"{base}..HEAD").strip())
        if (best is None) or (distance < best[0]):
            best = (distance, base, trunk)
    if best is None:
        raise SystemExit(f"structdiff: none of {', '.join(TRUNKS)} is a branch here - name a base revision")
    return best[1], f"the branch point with {best[2]}"


# The C/C++ files changed since 'base' - as 'git ls-files' has them, from this folder (a project root inside a larger
# repository)
def changed_files(base):
    return code_files(git("diff", "--name-only", "--relative", "-z", base, "--"))


def untracked_files():
    return code_files(git("ls-files", "--others", "--exclude-standard", "-z"))


# From a '-z' listing: names with anything but ASCII come as they are, not quoted
def code_files(listing):
    return sorted({f for f in listing.split("\0") if f.endswith(CODE_EXT)})


# The untracked files that are part of the build: a tracked build file names them - by their path from the project root
# or from its own folder, not in a comment - or they are the header next to one it names
def files_the_build_names(untracked):
    named = set()
    for build in git("ls-files", "-z", "--", *[f":(glob)**/{name}" for name in BUILD_FILES]).split("\0"):
        if not build or not os.path.isfile(build):
            continue
        lines = open(build, encoding="utf-8", errors="replace").read().splitlines()
        words = set(re.split(r"[\s\"'();:]+", "\n".join(line.split("#", 1)[0] for line in lines)))
        # '${CMAKE_CURRENT_SOURCE_DIR}/a.cpp', '$(SRC)/a.cpp', './a.cpp' - what follows is the path
        paths = {re.sub(r"^(\$\{\w+\}|\$|\w*\)|\.)?/", "", word) for word in words}
        folder = os.path.dirname(build)
        for path in untracked:
            # A bare name is one in the build file's own folder, never the root's
            is_from_root = "/" in path and path in paths
            if is_from_root or os.path.relpath(path, folder or ".") in paths:
                named.add(path)
    stems = {os.path.splitext(path)[0] for path in named}
    named.update(path for path in untracked if path.endswith(HEADER_EXT) and os.path.splitext(path)[0] in stems)
    return sorted(named)


# The work tree's export without the untracked files no build file names: code lying around for reference would read
# as part of the change. Returns (records, left out, untracked but read)
def without_stray_files(records):
    untracked = untracked_files()
    in_build = files_the_build_names(untracked)
    stray = set(untracked) - set(in_build)
    if not stray:
        return records, [], in_build
    return [r for r in records if r.get("file") not in stray], sorted(stray), in_build


# How many other types call each type, over the whole tree as it is now (the work tree, or the --head revision): what a
# helper is - featurediff folds the types many call into a 'uses' line (#114)
def callers_by_type(diff, root="."):
    read = None
    if diff.head_revision:
        files = sorted({r["file"] for r in diff.now_records if r.get("file")})
        texts = revision_texts(diff.head_revision, {f: os.path.join(root, f) if root != "." else f for f in files})
        read = texts.get
    flow = flowgraph.Flow(diff.now_records, root, read)
    callers = collections.defaultdict(set)
    for function in flow.functions.values():
        for callee_key, how, _ in function.calls:
            callee = flow.functions.get(callee_key)
            if callee and callee.owner and function.owner and (how in ("call", "deferred")) and (callee.owner != function.owner):
                callers[callee.owner].add(function.owner)
    return {name: len(owners) for name, owners in callers.items()}


def load(goatedit, bench, root, revision, head):
    for rev in (revision, head):
        if rev and not is_revision(rev):
            raise SystemExit(f"'{rev}' is not a git revision (a branch, a tag, a hash, HEAD~3) - the structure is compared "
                             f"since that revision; without one, since the branch point")
    base, how = (revision, None) if revision else default_base()
    base_records = run_export(goatedit, bench, root, base, "structdiff")
    now_records = run_export(goatedit, bench, root, head, "structdiff")
    left_out, in_build = [], []
    if not head:
        now_records, left_out, in_build = without_stray_files(now_records)
    diff = StructDiff(base_records, now_records)
    diff.base_revision, diff.head_revision = base, head
    diff.in_build = in_build
    # The calls: only a changed file's bodies can call differently
    files = changed_files(base) + in_build if not head else \
        code_files(git("diff", "--name-only", "--relative", "-z", base, head, "--"))
    from_root = {os.path.relpath(f, root): f for f in files}
    base_texts = revision_texts(base, from_root)
    head_texts = revision_texts(head, from_root) if head else None
    diff.compare_calls(set(from_root), base_texts.get, head_texts.get if head_texts is not None else None, root)
    short = git("rev-parse", "--short", base).strip()
    # The commits compared, in full - the picture names them so the editor can list the ones between (#117)
    diff.base_sha = git("rev-parse", "--verify", f"{base}^{{commit}}").strip()
    diff.head_sha = git("rev-parse", "--verify", f"{head}^{{commit}}").strip() if head else ""
    diff.title = f"{revision or short}{f' ({how})' if how else ''} .. {head or 'the work tree'}"
    diff.left_out = left_out
    return diff


# The texts of files at a revision, in one 'git cat-file --batch': {name in the export: text}, '' for one not there
def revision_texts(revision, from_root):
    names = sorted(from_root)
    request = "".join(f"{revision}:./{from_root[n]}\n" for n in names).encode()
    out = subprocess.run(["git", "cat-file", "--batch"], input=request, capture_output=True, check=True).stdout
    texts, at = {}, 0
    for name in names:
        end = out.index(b"\n", at)
        header = out[at:end].split()
        at = end + 1
        if (len(header) == 3) and (header[1] == b"blob"):
            size = int(header[2])
            texts[name] = out[at:at + size].decode("utf-8", errors="replace")
            at += size + 1
        else:
            texts[name] = ""
    return texts


def print_text(diff):
    counts = collections.Counter(c.state for c in diff.types.values())
    print(f"# structure diff {diff.title}: " + ", ".join(f"{counts[s]} {s}" for s in STATES))
    if diff.left_out:
        print(f"left out: {len(diff.left_out)} untracked files no build file names ('git add' one to read it)")
    for state in STATES:
        changes = sorted((c for c in diff.types.values() if c.state == state), key=lambda c: (-c.weight, c.name))
        if changes:
            print(f"\n## types {state} ({len(changes)})")
        for change in changes:
            moved = f" (moved from {change.moved_from})" if change.moved_from else ""
            print(f"  {change.name}  {change.file}{moved}")
            if state == "changed":
                for sign, text, peer in change.members:
                    if sign not in "<>":
                        print(f"      {sign} {text}")
    if diff.moves:
        print(f"\n## members moved ({len(diff.moves)})")
    for move in diff.moves:
        print(f"  {move.member}  {move.source} -> {move.target} ({move.how})")
    if diff.renames:
        print(f"\n## members renamed ({len(diff.renames)})")
    for rename in diff.renames:
        where = rename.source if rename.how == "renamed" else f"{rename.source} -> {rename.target}, {rename.how}"
        print(f"  {rename.old} -> {rename.new}  ({where})")
    for state in STATES:
        edges = [e for e in diff.edges if e.state == state]
        if edges:
            print(f"\n## edges {state} ({len(edges)})")
        for edge in edges:
            own = f" {edge.own_base} -> {edge.own_now}" if state == "changed" else f" ({edge.own_now or edge.own_base})" if (edge.own_now or edge.own_base) else ""
            print(f"  {edge.source} {edge.kind} {edge.target}{own}")


def add_source_arguments(ap):
    ap.add_argument("--goatedit", help="goatedit executable - runs its --export")
    ap.add_argument("--bench", help="gedit-bench executable - runs its --export")
    ap.add_argument("--root", default=".", help="what --goatedit / --bench export (default: the current folder)")
    ap.add_argument("--base-export", help="the base side, an export already written")
    ap.add_argument("--now-export", help="the new side, an export already written")
    ap.add_argument("--head", help="compare to this revision instead of the work tree")
    ap.add_argument("revision", nargs="?", help="compare from it; default the branch point")


def diff_from_arguments(ap, a):
    if a.base_export or a.now_export:
        if not (a.base_export and a.now_export):
            ap.error("--base-export needs --now-export")
        read = lambda path: parse_export(open(path, encoding="utf-8").read().splitlines(), "structdiff")
        diff = StructDiff(read(a.base_export), read(a.now_export))
        diff.title = f"{a.base_export} .. {a.now_export}"
        return diff
    if not (a.goatedit or a.bench):
        ap.error("--goatedit, --bench or --base-export / --now-export")
    return load(a.goatedit, a.bench, a.root, a.revision, a.head)


def main():
    ap = argparse.ArgumentParser(description="The types a change added, removed or changed, from two index exports.")
    add_source_arguments(ap)
    ap.add_argument("--text", action="store_true", help="short lines for a person instead of JSON lines")
    a = ap.parse_args()
    diff = diff_from_arguments(ap, a)
    if a.text:
        print_text(diff)
    else:
        for record in diff.records():
            print(json.dumps(record, separators=(",", ":")))


if __name__ == "__main__":
    try:
        main()
    except FileNotFoundError as error:
        raise SystemExit(f"structdiff: {error}")
