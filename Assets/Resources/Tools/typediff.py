#!/usr/bin/env python3
# Type-diff: what a change did to the structure of the C/C++ code, as a plain text report, architecture first - the
# inherits / holds edges (with ownership), the includes between folders, types, members (moved, renamed, retyped, added,
# removed), the calls between types in the changed files, then the functions. The report of structdiff.py's diff (two index exports compared by qualified name, so a
# move between files is not an add + remove); graphdiff.py draws the same diff. The '.ask structure' question and
# '.run structure' read it (agent-integration.md §6.4; the probe was agentic-questions.md §3.1).
# Shipped with GoatEdit (Tools/); run in the project root.
# Usage: typediff.py (--goatedit <exe> | --bench <gedit-bench>) [<revision>] [--head <revision>]
#   revision: a git revision to compare from (a branch, a tag, a hash); default the branch point - 'git merge-base HEAD
#   <trunk>', the closest of main / master / dev / develop.
#   now: the work tree as saved - the files git tracks ('git add' is enough), and the untracked ones a tracked build file
#   names (with the header next to one it names). Other untracked C/C++ files are named, not scanned: code lying around
#   for reference would read as part of the change. --head <revision>: a revision instead.
import argparse, os, subprocess, sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import structdiff

MAX_FILES_LISTED = 40
MAX_UNTRACKED_LISTED = 20
MAX_CALLS_LISTED = 6


def main():
    ap = argparse.ArgumentParser(description="What a change did to the structure of the C/C++ code, as text.")
    structdiff.add_source_arguments(ap)
    a = ap.parse_args()
    diff = structdiff.diff_from_arguments(ap, a)
    print_header(diff)
    print_report(diff)


def print_header(diff):
    files = []
    if diff.base_revision:
        files = structdiff.changed_files(diff.base_revision) if diff.head_revision is None else code_files_between(diff)
        files = sorted({*files, *diff.in_build})
    print(f"# type-diff {diff.title}, {len(files)} C/C++ files changed")
    if len(files) <= MAX_FILES_LISTED:
        for path in files:
            print(f"  {path}")
    if diff.in_build:
        print(f"of these, untracked but named in a build file - not committed with the rest until 'git add': {len(diff.in_build)}")
        for path in diff.in_build:
            print(f"  {path}")
    print_untracked(diff.left_out)


def code_files_between(diff):
    return structdiff.code_files(structdiff.git("diff", "--name-only", "--relative", "-z", diff.base_revision,
                                                diff.head_revision, "--"))


# By name; by folder when there are many
def print_untracked(files):
    if not files:
        return
    print(f"not scanned: {len(files)} untracked C/C++ files ('git add' one to have it read as part of the change)")
    rows = files
    if len(files) > MAX_UNTRACKED_LISTED:
        counts = {}
        for path in files:
            folder = os.path.dirname(path) or "."
            counts[folder] = counts.get(folder, 0) + 1
        rows = [f"{folder}/ ({count})" for folder, count in sorted(counts.items())]
    for row in rows[:MAX_UNTRACKED_LISTED]:
        print(f"  {row}")
    if len(rows) > MAX_UNTRACKED_LISTED:
        print(f"  ... and {len(rows) - MAX_UNTRACKED_LISTED} more folders")


# The sections, the architecture first; a line ends with the name it is about (scripts/explore/tests_mention.py reads the
# 'types added' and 'functions / methods added' sections by their last word)
def print_report(diff):
    rows = member_rows(diff)
    types_added = [c for c in diff.types.values() if c.state == "added"]
    types_removed = [c for c in diff.types.values() if c.state == "removed"]
    methods_added = [r for r in rows if r[0] == "+" and r[2]]
    methods_removed = [r for r in rows if r[0] == "-" and r[2]]
    fields_added = [r for r in rows if r[0] == "+" and not r[2]]
    fields_removed = [r for r in rows if r[0] == "-" and not r[2]]
    print(f"types +{len(types_added)} -{len(types_removed)}, "
          f"functions +{len(methods_added) + len(diff.functions_added)} -{len(methods_removed) + len(diff.functions_removed)}, "
          f"members +{len(fields_added)} -{len(fields_removed)}")
    section("inherits / holds added", [edge_line(e) for e in diff.edges if e.state == "added"])
    section("inherits / holds removed", [edge_line(e) for e in diff.edges if e.state == "removed"])
    section("ownership changed", [f"{e.source} {e.kind} {e.target} ({e.own_base} -> {e.own_now})"
                                  for e in diff.edges if e.state == "changed"])
    section("folder includes added (project headers)", [f"{folder or '.'} -> {header}" for folder, header in diff.includes_added])
    section("folder includes removed (project headers)", [f"{folder or '.'} -> {header}" for folder, header in diff.includes_removed])
    section("types added", [type_line(diff, c) for c in types_added])
    section("types removed", [type_line(diff, c) for c in types_removed])
    section("types moved to another file", [f"{c.moved_from} -> {c.file}  {c.name}" for c in diff.types.values() if c.moved_from])
    section("members moved between types", [f"{m.how:11} {m.source} -> {m.target}: {m.member}" for m in diff.moves])
    section("members renamed", [f"{r.source}::{r.old} -> {r.new}" for r in diff.renames if r.how == "renamed"])
    section("members whose type changed", [f"{owner}::{text}" for sign, owner, _, text in rows if sign == "~"])
    section("members added", [f"member   {owner}::{name}" for _, owner, _, name in fields_added])
    section("members removed", [f"member   {owner}::{name}" for _, owner, _, name in fields_removed])
    if diff.calls_compared:
        section("calls between types added (in the changed files)", call_lines(diff, "added"))
        section("calls between types removed (in the changed files)", call_lines(diff, "removed"))
    # Last: the longest lists and the least telling - a long output is cut at its end
    section("functions / methods added", [f"method   {owner}::{name}" for _, owner, _, name in methods_added] +
                                         [f"function {name}" for name in diff.functions_added])
    section("functions / methods removed", [f"method   {owner}::{name}" for _, owner, _, name in methods_removed] +
                                           [f"function {name}" for name in diff.functions_removed])


# Every type's member rows as (sign, owner, is a method, name - or the whole text for a '~' row); moves and renames
# have their own sections
def member_rows(diff):
    out = []
    for name, change in sorted(diff.types.items()):
        for sign, text, _ in change.members:
            if sign in ("+", "-"):
                member, _, is_method = structdiff.parse_member(text)
                out.append((sign, name, is_method, member[:-2] if is_method else member))
            elif sign == "~":
                out.append((sign, name, False, text))
    return out


# 'gedit::Document -> gedit::BufferBase: Close -> Close, LoadData -> Load ... +2' - a line per pair of types
def call_lines(diff, state):
    out = []
    for call in diff.calls:
        if call.state == state:
            shown = ", ".join(call.calls[:MAX_CALLS_LISTED])
            more = f" ... +{len(call.calls) - MAX_CALLS_LISTED}" if len(call.calls) > MAX_CALLS_LISTED else ""
            out.append(f"{call.source} -> {call.target}: {shown}{more}")
    return out


def edge_line(edge):
    own = edge.own_now or edge.own_base
    return f"{edge.source} {edge.kind} {edge.target}" + (f" ({own})" if own else "")


def type_line(diff, change):
    kind = diff.model_of(change.name).types[change.name]["symbol"]
    return f"{kind:8} {change.name}"


def section(title, rows):
    print(f"\n## {title} ({len(rows)})")
    for row in sorted(rows):
        print("  " + row)


if __name__ == "__main__":
    try:
        main()
    except subprocess.CalledProcessError as error:
        # git's own words, not a traceback - the editor shows the first line of stderr
        raise SystemExit(f"git {' '.join(error.cmd[1:])}: {(error.stderr or '').strip() or f'exit {error.returncode}'}")
    except FileNotFoundError as error:
        raise SystemExit(f"typediff: {error}")
