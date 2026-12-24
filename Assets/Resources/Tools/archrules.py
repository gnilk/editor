#!/usr/bin/env python3
# Architecture rules: the layering a project has written down, checked against the index export (docs/index-export.md)
# - what a folder may include, which types it may hold or derive from, which folders are frozen. A probe
# (agentic-questions.md §3.5): "does the code still follow the rules we wrote down?", for a person before a review and
# for an agent before it hands a change over.
# Shipped with GoatEdit (Tools/); run in the project root.
#
# Usage: archrules.py (--goatedit <exe> | --bench <gedit-bench> | --export <file.jsonl>) [--root <dir>]
#                     --rules <file> [rule ...]
#   rule: run only these (by name); default all. Exit 1 when a rule is broken.
#
# The rules file is INI, a section per rule:
#
#   [views-host-no-modals]
#   why:         CLAUDE.md - the modal stack is hosted by RootView, the only file under Views/ that may include Modals/
#   files:       src/Core/UI/Views/**  src/Core/Editor/Views/**
#   except:      src/Core/UI/Views/RootView.*
#   not-include: **/Modals/**
#   not-use:     src/Core/Editor/**
#   frozen-since: <git revision>
#
#   files        which files the rule is about (globs, '**' any folders, '*' within one name)
#   except       files left out of it
#   not-include  an '#include' that resolves to a file matching one of these, or whose text as written matches one
#   not-use      a type the files' classes hold or derive from, defined in a file matching one of these - what a grep
#                of the includes can't see: a type reached through another header
#   frozen-since nothing below 'files' may change after this revision (a deprecated folder)
import argparse, configparser, os, posixpath, re, subprocess, sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import typegraph


def glob_regex(pattern):
    out, i = "", 0
    while i < len(pattern):
        if pattern.startswith("**/", i):
            out += "(?:.*/)?"
            i += 3
        elif pattern.startswith("**", i):
            out += ".*"
            i += 2
        elif pattern[i] == "*":
            out += "[^/]*"
            i += 1
        elif pattern[i] == "?":
            out += "[^/]"
            i += 1
        else:
            out += re.escape(pattern[i])
            i += 1
    return re.compile(out + "$")


class Globs:
    def __init__(self, text):
        self.patterns = text.split() if text else []
        self.regexes = [glob_regex(p) for p in self.patterns]

    def match(self, path):
        return next((p for p, r in zip(self.patterns, self.regexes) if r.match(path)), None)

    def __bool__(self):
        return bool(self.patterns)


class Project:
    def __init__(self, records, root):
        self.root = root
        self.files = sorted({r["file"] for r in records if r.get("kind") == "file"})
        self.file_set = set(self.files)
        self.by_name = {}
        for name in self.files:
            self.by_name.setdefault(posixpath.basename(name), []).append(name)
        self.includes = [r for r in records if r.get("kind") == "edge" and r["edge"] == "includes"]
        self.uses = [r for r in records if r.get("kind") == "edge" and r["edge"] in ("inherits", "holds")]
        self.types = typegraph.Model(records)

    # An include as written -> a file of the project, or None (a system / library header): next to the includer, from
    # the root or 'src/', else by a unique tail ('Core/Editor.h' -> 'src/Core/Editor.h')
    def resolve_include(self, includer, written):
        if written.startswith("<"):
            return None
        for candidate in (posixpath.join(posixpath.dirname(includer), written), written, "src/" + written):
            candidate = posixpath.normpath(candidate)
            if candidate in self.file_set:
                return candidate
        tails = [f for f in self.by_name.get(posixpath.basename(written), []) if f.endswith("/" + written)]
        return tails[0] if len(tails) == 1 else None


def check(project, name, rule):
    files, excepted = Globs(rule.get("files")), Globs(rule.get("except"))
    in_scope = lambda path: files.match(path) and not excepted.match(path)
    found = []
    not_include = Globs(rule.get("not-include"))
    if not_include:
        for edge in project.includes:
            if edge.get("sys") or not in_scope(edge["file"]):
                continue
            target = project.resolve_include(edge["file"], edge["to"])
            hit = (target and not_include.match(target)) or not_include.match(edge["to"])
            if hit:
                found.append((edge["file"], edge["line"], f'includes "{edge["to"]}"' + (f" ({target})" if target and target != edge["to"] else "")
                              + f"  - matches {hit}"))
    not_use = Globs(rule.get("not-use"))
    if not_use:
        for edge in project.uses:
            if not in_scope(edge["file"]) or edge["from"] not in project.types.types:
                continue
            target = project.types.resolve(edge["to"], edge["from"])
            if target is None:
                continue
            where = project.types.types[target]["file"]
            hit = not_use.match(where)
            if hit:
                how = edge["edge"] + (f'({edge["own"]})' if edge.get("own") else "")
                found.append((edge["file"], edge["line"], f'{short(edge["from"])} {how} {short(target)} ({where})  - matches {hit}'))
    frozen = rule.get("frozen-since")
    if frozen:
        changed = subprocess.run(["git", "-C", project.root, "diff", "--name-only", frozen, "--", "."],
                                 capture_output=True, text=True)
        if changed.returncode != 0:
            found.append(("", 0, f"frozen-since {frozen}: git failed - {changed.stderr.strip()}"))
        else:
            for path in changed.stdout.split():
                if in_scope(path):
                    found.append((path, 0, f"changed since {frozen} (frozen)"))
    return found


def short(name):
    return name.rsplit("::", 1)[-1] if "::" in name else name


def main():
    ap = argparse.ArgumentParser(description="Check the written architecture rules against the index export.")
    source = ap.add_mutually_exclusive_group(required=True)
    source.add_argument("--goatedit")
    source.add_argument("--bench")
    source.add_argument("--export")
    ap.add_argument("--root", default=".")
    ap.add_argument("--rules", required=True)
    ap.add_argument("names", nargs="*")
    a = ap.parse_args()

    rules = configparser.ConfigParser(interpolation=None, delimiters=(":",))
    if not rules.read(a.rules):
        raise SystemExit(f"archrules: can't read '{a.rules}'")
    unknown = [n for n in a.names if n not in rules.sections()]
    if unknown:
        raise SystemExit(f"archrules: no rule {', '.join(unknown)} in {a.rules}")
    project = Project(typegraph.read_export(argparse.Namespace(export=a.export, goatedit=a.goatedit, bench=a.bench, root=a.root)), a.root)

    broken = 0
    for name in rules.sections():
        if a.names and name not in a.names:
            continue
        found = check(project, name, rules[name])
        status = "ok" if not found else f"{len(found)} broken"
        print(f"[{name}] {status} - {rules[name].get('why', '').strip()}")
        for path, line, what in sorted(found):
            print(f"  {path}:{line}  {what}" if line else f"  {path}  {what}")
        broken += len(found)
    print(f"archrules: {broken} broken" if broken else "archrules: all rules hold", file=sys.stderr)
    sys.exit(1 if broken else 0)


if __name__ == "__main__":
    main()
