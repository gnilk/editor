#!/usr/bin/env python3
# Structure diff (hitlist #69, the data under #73's graph diff): the types of two index exports (`goatedit --export`,
# docs/index-export.md) compared by qualified name - which types a change added, removed or changed, and how: the
# inherits / holds edges it added or removed or whose ownership it changed, the data members and methods it added or
# removed. A move between files is not an add + remove. A module for graphdiff.py; run on its own it prints the diff as
# JSON lines (an agent's or a script's input) or, with --text, short lines for a person.
# Shipped with GoatEdit (Tools/); run in the project root.
#
# Usage: structdiff.py (--goatedit <exe> | --bench <gedit-bench>) [<revision>] [--text]
#        structdiff.py --base-export <base.jsonl> --now-export <now.jsonl> [--text]
#   revision: compare from it (a branch, a tag, a hash); default the branch point - 'git merge-base HEAD <trunk>', the
#   closest of main / master / dev / develop (as typediff.py).
#   now: the work tree as saved - the files git tracks, and the untracked ones a tracked build file names. Other untracked
#   files are left out and named: code lying around for reference would read as part of the change.
#   --head <revision>: compare to a revision instead of the work tree.
import argparse, collections, json, os, sys

# Its sibling tools, however it was started ('python3 -I' leaves the script's folder out)
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from typegraph import Model, run_export, parse_export
import typediff

# How much a type's change says about the structure: an edge (a new base, a new holder, ownership) over a data member
# over a method - what a picture keeps when it has to leave something out
WEIGHT_EDGES, WEIGHT_MEMBERS, WEIGHT_METHODS = 3, 2, 1
# What the diff reads, for a person
STATES = ("added", "removed", "changed")


class TypeChange:
    def __init__(self, name, state):
        self.name = name
        self.state = state              # 'added' | 'removed' | 'changed'
        self.file = None                # now's file (the base's for a removed type)
        self.moved_from = None          # the base's file, when it is not now's
        self.members = []               # (sign, text): '+' / '-' / '~', 'cache: TextureCache' - data members first
        self.weight = 0                 # WEIGHT_* - the largest kind of change it has

    def record(self):
        out = {"kind": "type", "name": self.name, "state": self.state, "file": self.file, "weight": self.weight}
        if self.moved_from:
            out["moved_from"] = self.moved_from
        if self.members:
            out["members"] = [sign + " " + text for sign, text in self.members]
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


class StructDiff:
    def __init__(self, base_records, now_records):
        self.base, self.now = Model(base_records), Model(now_records)
        self.types = {}                 # name -> TypeChange, the touched types only
        self.edges = []                 # EdgeChange, sorted
        self.title = ""                 # 'base 5ead2e39 (the branch point with dev) .. the work tree'
        self.left_out = []              # untracked files not read as part of the change
        base_members, now_members = members_of(base_records, self.base), members_of(now_records, self.now)
        self.compare_edges()
        self.compare_types(base_members, now_members)

    def compare_edges(self):
        base = {(s, t, k): o for s, t, k, o in self.base.edges}
        now = {(s, t, k): o for s, t, k, o in self.now.edges}
        for key in sorted(base.keys() | now.keys()):
            if key not in base:
                self.edges.append(EdgeChange(*key, "added", None, now[key]))
            elif key not in now:
                self.edges.append(EdgeChange(*key, "removed", base[key], None))
            elif base[key] != now[key]:
                self.edges.append(EdgeChange(*key, "changed", base[key], now[key]))

    def compare_types(self, base_members, now_members):
        for name in sorted(self.now.types.keys() - self.base.types.keys()):
            self.touch(name, "added", WEIGHT_EDGES)
        for name in sorted(self.base.types.keys() - self.now.types.keys()):
            self.touch(name, "removed", WEIGHT_EDGES)
        # A type is changed by its own edges (what it inherits / holds), not by who holds it
        for edge in self.edges:
            if edge.source in self.base.types and edge.source in self.now.types:
                self.touch(edge.source, "changed", WEIGHT_EDGES)
        for name in sorted(self.base.types.keys() & self.now.types.keys()):
            rows, weight = member_rows(base_members.get(name), now_members.get(name))
            if rows:
                self.touch(name, "changed", weight).members = rows
        for name in sorted(self.base.types.keys() & self.now.types.keys()):
            if self.base.types[name]["file"] != self.now.types[name]["file"]:
                self.touch(name, "changed", WEIGHT_METHODS).moved_from = self.base.types[name]["file"]
        for name, change in self.types.items():
            model = self.base if change.state == "removed" else self.now
            change.file = model.types[name]["file"]
            if change.state == "added":
                change.members = [("+", text) for text in describe(now_members.get(name))]
            elif change.state == "removed":
                change.members = [("-", text) for text in describe(base_members.get(name))]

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

    # The model a type is drawn from: now's, the base's for a removed one
    def model_of(self, name):
        return self.now if name in self.now.types else self.base


class Members:
    def __init__(self):
        self.fields = {}                # name -> type as written
        self.methods = set()            # names (overloads are one - the export has no parameter lists)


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
    return out


def member_rows(base, now):
    base, now = base or Members(), now or Members()
    rows, weight = [], 0
    for name in sorted(now.fields.keys() - base.fields.keys()):
        rows.append(("+", field_text(name, now.fields[name])))
    for name in sorted(base.fields.keys() - now.fields.keys()):
        rows.append(("-", field_text(name, base.fields[name])))
    for name in sorted(base.fields.keys() & now.fields.keys()):
        if base.fields[name] != now.fields[name]:
            rows.append(("~", f"{name}: {base.fields[name]} -> {now.fields[name]}"))
    if rows:
        weight = WEIGHT_MEMBERS
    methods = [("+", f"{n}()") for n in sorted(now.methods - base.methods)] + \
              [("-", f"{n}()") for n in sorted(base.methods - now.methods)]
    if methods and not weight:
        weight = WEIGHT_METHODS
    return rows + methods, weight


def describe(members):
    if members is None:
        return []
    return [field_text(n, t) for n, t in sorted(members.fields.items())] + [f"{n}()" for n in sorted(members.methods)]


def field_text(name, written):
    return f"{name}: {written}" if written else name


# The work tree's export without the untracked files no build file names (as typediff.py reads a change)
def without_stray_files(records):
    untracked = typediff.untracked_files()
    stray = set(untracked) - set(typediff.files_the_build_names(untracked))
    if not stray:
        return records, []
    return [r for r in records if r.get("file") not in stray], sorted(stray)


def load(goatedit, bench, root, revision, head):
    for rev in (revision, head):
        if rev and not typediff.is_revision(rev):
            raise SystemExit(f"structdiff: '{rev}' is not a git revision (a branch, a tag, a hash, HEAD~3)")
    base, how = (revision, None) if revision else typediff.default_base()
    base_records = run_export(goatedit, bench, root, base, "structdiff")
    now_records = run_export(goatedit, bench, root, head, "structdiff")
    left_out = []
    if not head:
        now_records, left_out = without_stray_files(now_records)
    diff = StructDiff(base_records, now_records)
    short = typediff.git("rev-parse", "--short", base).strip()
    diff.title = f"{revision or short}{f' ({how})' if how else ''} .. {head or 'the work tree'}"
    diff.left_out = left_out
    return diff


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
                for sign, text in change.members:
                    print(f"      {sign} {text}")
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
