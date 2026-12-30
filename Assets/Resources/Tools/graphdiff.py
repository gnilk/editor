#!/usr/bin/env python3
# Graph diff (hitlist #73): what a change did to the type graph - the types it added, removed and changed, with the
# inherits / holds edges between them, coloured, as a Graphviz picture. The diff is structdiff.py's (two index exports
# compared by qualified name); the drawing is typegraph.py's (folders as clusters, ownership as line styles).
# The first step towards a view of the diff in the editor (#72); an operator's overview of a change, an agent's included.
# Shipped with GoatEdit (Tools/); run in the project root.
#
# Usage: graphdiff.py (--goatedit <exe> | --bench <gedit-bench>) [<revision>] [-o out.png|.svg|.pdf|.dot] [options]
#        graphdiff.py --base-export <base.jsonl> --now-export <now.jsonl> ...
#   revision: compare from it; default the branch point (as typediff.py). --head <rev>: to a revision, not the work tree.
#   --context N  also the unchanged types around the changed ones, N steps (default 0: only the ends of changed edges)
#   --max N      at most N changed types, the most telling first - an edge change, then data members, then methods
#                (default 40); the rest are named
#   --rows N     at most N member lines on a type (default 8)
#   --tests      keep the types of test files (utests/, tests/, test_*.cpp); default: left out, named
#   --vendored   keep the types of vendored code (ext/, third_party/, vendor/, external/ ...); default: left out, the
#                folder named
#   --nested     draw nested types as their own boxes; default: a line in the type around them
#   --methods    draw the types that only gained / lost methods; default: a line each above the picture, unless a
#                call the change added / removed joins one to a type drawn for its structure - where a feature plugs in (#113)
#   --values     draw the value types (held by value only, holding no other type - Point, Rect); default: named above
#   --no-calls   leave out the calls between drawn types no inherits / holds edge joins
#   --view feature  the feature picture (#114, '.run featurediff'): the types the change touched with the methods it
#                added, removed or changed the body of (~), the calls between them (also where an edge joins them), and an
#                unchanged type only where a call the change added / removed lands - a helper many types call (callers
#                >= max(10, 1.5 x the 95th percentile)) is a 'uses' line instead; unchanged inherits / holds left out; a
#                touched type no call joins to the rest is a line above the picture (unless it is all there is)
#   --focus NAME one type and its neighbourhood: the types --context steps away (default 1) over inherits / holds at
#                either revision, a member moved between them, a call between them - changed or not, nothing folded,
#                the type's own lines not cut; at most --max types, the changed first. The graph view's Enter (#72).
#
# How it reads: green = added, red with a dashed border = removed (where it was), amber = changed (its lines say how:
# + added, - removed, ~ the type changed; members that moved between types say where: up into a base, down into a derived
# type, or to another type - a blue dashed edge), pale amber = only methods changed, white = unchanged context. Edges the
# same colours; grey ones are unchanged. Line styles as typegraph.py: hollow triangle = inherits, solid + filled diamond =
# owns, dashed + hollow diamond = shares, dotted = borrows. A thin light line with an open arrow, 'calls N' (green) /
# 'calls N gone' (red): calls the change added / removed between two drawn types nothing else joins ('posts' - in a lambda handed
# to a poster); the methods are in typediff's report. A call that only moved between methods of the same two types is not
# counted, nor a pair whose only calls reach 'Instance' (a singleton, not a link). The legend names only what is drawn.
#
# As .svg it is the graph view's document (#72, docs/graph-view.md): every type, row, edge and folder carries an id and
# a class saying what it is, a type and a row link to their line ('src/Core/Document.h#L20', from the project root) and
# have a tooltip - read by GoatEdit's graph view, and by a browser (hover, click).
import argparse, collections, io, os, re, subprocess, sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import structdiff
from structdiff import SIGN_RENAMED, WEIGHT_METHODS
from typegraph import OWN_STYLE, PICTURE_FORMATS, dot_id, run_dot, write_folders

DEFAULT_MAX_TYPES = 40
DEFAULT_ROWS = 8
TEST_FOLDERS = {"utests", "tests", "test", "unittests"}
# Code kept in the tree but not the project's own - a copy of stb, a vendored library
BUILD_FILES = ("CMakeLists.txt", "Makefile", "meson.build", "BUILD", "BUILD.bazel")
VENDORED_FOLDERS = {"ext", "external", "extern", "third_party", "thirdparty", "3rdparty", "vendor", "vendored"}

# Fill, border, border style - per state of a type
NODE_STYLE = {
    "added": ("#dff3d8", "#2e7d32", "rounded,filled"),
    "removed": ("#fbe3e3", "#c62828", "rounded,filled,dashed"),
    "changed": ("#fff0c2", "#b7791f", "rounded,filled"),
    "methods": ("#fffaf0", "#d9b36c", "rounded,filled"),
    "context": ("#ffffff", "#9e9e9e", "rounded,filled"),
}
EDGE_COLOUR = {"added": "#2e7d32", "removed": "#c62828", "changed": "#b7791f"}
UNCHANGED_EDGE = {"inherits": "#8aa0c8", "holds": "#b0b0b0"}
ROW_COLOUR = {"+": "#2e7d32", "-": "#c62828", "~": "#b7791f", "=": "#b7791f", ">": "#1565c0", "<": "#1565c0"}
MOVE_COLOUR = "#1565c0"
# Calls: lighter than an edge of the same state - a link through code, not through what a type holds
CALL_COLOUR = {"added": "#7cb87f", "removed": "#e08080"}
# The graph view's document (docs/graph-view.md): the root <g>'s class names it, the format's version with it
GRAPH_CLASS = "goatedit-graph format-1"
MOVE_ARROWS = {"pulled up": ("\u2191 to", "\u2191 from"), "pushed down": ("\u2193 to", "\u2193 from"),
               "moved": ("\u2192 to", "\u2190 from")}
ROW_CHARS = 64                  # a grouped row's list of names is cut here
HEADER_TYPES = 14               # folded types named above the picture, at most
BODY_LINES = 12                 # changed lines in a '~' row's tooltip, at most (#116)
BODY_CHARS = 100                # ... each cut here
BRACES = {"{", "}", "};", "});"}


def main():
    ap = argparse.ArgumentParser(description="What a change did to the type graph, as a coloured Graphviz picture.")
    structdiff.add_source_arguments(ap)
    ap.add_argument("-o", "--output", help="out.png / .svg / .pdf (through dot) or .dot; default: .dot to stdout")
    ap.add_argument("--context", type=int, default=0)
    ap.add_argument("--max", type=int, default=DEFAULT_MAX_TYPES)
    ap.add_argument("--rows", type=int, default=DEFAULT_ROWS)
    ap.add_argument("--max-in", type=int, default=6, help="--context: at most this many holders / derived types of a type")
    ap.add_argument("--tests", action="store_true")
    ap.add_argument("--vendored", action="store_true")
    ap.add_argument("--nested", action="store_true")
    ap.add_argument("--methods", action="store_true")
    ap.add_argument("--values", action="store_true")
    ap.add_argument("--no-calls", action="store_true")
    ap.add_argument("--view", choices=("structure", "feature"), default="structure",
                    help="feature: the methods a change touched and the calls between types - for feature work (#114)")
    ap.add_argument("--focus", help="one type (qualified or its short name) and its neighbourhood")
    a = ap.parse_args()
    if a.focus and a.context <= 0:
        a.context = 1

    diff = structdiff.diff_from_arguments(ap, a)
    if a.view == "feature":
        a.callers = structdiff.callers_by_type(diff, a.root or ".")
    picture = Picture(diff, a)
    text = io.StringIO()
    picture.write_dot(text)
    write_output(text.getvalue(), a.output)
    print(f"graphdiff: {picture.summary()}", file=sys.stderr)


class Picture:
    def __init__(self, diff, a):
        self.diff, self.a = diff, a
        self.left_out = collections.defaultdict(list)  # why -> short names
        self.nested_rows = collections.defaultdict(list)   # outer type -> (sign, 'struct Extents', None)
        self.folded_values = []                         # changed value types, named above the picture
        self.folded_methods = []                        # types whose methods only changed, a line each above it
        self.move_how = {(m.source, m.target): m.how for m in diff.moves}
        self.member_places = None                       # (type, member) -> (file, line), now - member_place
        self.net_calls_cache = None                     # net_calls
        self.is_feature = getattr(a, "view", "structure") == "feature"
        self.body_types = set()                         # feature: types drawn for a method body touched, nothing else
        self.uses = collections.defaultdict(set)        # feature: drawn type -> helper types its new calls reach
        if self.is_feature:
            a.methods = True
        self.focus = self.resolve_focus(a.focus) if getattr(a, "focus", None) else None
        if self.focus:
            self.nodes = self.neighbourhood(self.focus, a.context)
            self.changes = sorted(n for n in self.nodes if n in diff.types)
            # A changed nested type is a line in the drawn type around it, as without a focus
            for change in diff.types.values():
                outer = None if a.nested else self.outer_type(change.name)
                if outer in self.nodes:
                    self.nested_rows[outer].append(self.nested_row(change))
            self.edges = self.pick_edges()
        else:
            self.changes = self.pick_changes()
            self.nodes = set(self.changes)
            if self.is_feature:
                self.add_feature_types()
            self.edges = self.pick_edges()

    # The changed types the picture shows, the most telling first, up to --max
    def pick_changes(self):
        chosen = []
        vendored = collections.Counter()
        for change in sorted(self.diff.types.values(), key=lambda c: (-c.weight, c.name)):
            if not self.a.tests and is_test_file(change.file):
                self.left_out["test types (--tests)"].append(short_name(change.name))
            elif self.is_vendored_file(change.file):
                vendored[vendored_folder(change.file)] += 1
            elif not self.a.nested and self.outer_type(change.name):
                self.nested_rows[self.outer_type(change.name)].append(self.nested_row(change))
            elif not self.a.values and self.is_value_type(change.name):
                self.folded_values.append(change.name)
            elif not self.a.methods and (change.state == "changed") and (change.weight <= WEIGHT_METHODS) \
                    and not change.moved_from:
                self.folded_methods.append(change.name)
            elif len(chosen) >= self.a.max:
                self.left_out[f"over --max {self.a.max}"].append(short_name(change.name))
            else:
                chosen.append(change.name)
        for folder, count in sorted(vendored.items()):
            self.left_out["vendored (--vendored)"].append(f"{folder}/ ({count} type{'s' if count != 1 else ''})")
        self.promote_hooks(chosen)
        # A nested type whose outer one is unchanged: the outer one comes in, to carry the line
        for outer in self.nested_rows:
            if outer not in self.diff.types and not self.is_hidden_file(self.diff.model_of(outer).types[outer]["file"]):
                chosen.append(outer)
        return chosen

    # The feature picture (#114): besides the changed types, the types a method body was touched in, and the unchanged
    # types a call the change added or removed reaches or comes from - a helper many types call (callers_by_type) is a
    # 'uses' line on its caller instead of a box
    def add_feature_types(self):
        for owner in sorted(self.diff.bodies):
            name = self.lift(owner)
            if (name in self.nodes) or self.is_test_type(name):
                continue
            if len(self.nodes) >= self.a.max:
                self.left_out[f"over --max {self.a.max}"].append(short_name(name))
                continue
            self.nodes.add(name)
            self.changes.append(name)
            if name not in self.diff.types:
                self.body_types.add(name)
        hubs = self.helper_types()
        for (source, target, state) in sorted(self.net_calls()):
            if (source in self.nodes) == (target in self.nodes):
                continue
            outside = target if source in self.nodes else source
            if self.is_test_type(outside):
                continue
            if (outside == target) and (outside in hubs):
                self.uses[source].add(target)
            elif len(self.nodes) < self.a.max:
                self.nodes.add(outside)
            else:
                self.left_out[f"over --max {self.a.max}"].append(short_name(outside))
        # A type whose methods only changed and that no call joins to another drawn type is a line above the picture -
        # what came along with the feature (a refactor), not the feature (#111: six views gaining KeymapName())
        linked = set()
        for (source, target, _) in self.net_calls():
            if (source in self.nodes) and (target in self.nodes):
                linked.update((source, target))
        # ... unless that leaves nothing changed to draw: a fix that is one method body is that box (trun's ConsumePipes)
        unlinked = [n for n in sorted(self.nodes) if (self.state_of(n) == "methods") and (n not in linked) and (n != self.focus)]
        if any(self.state_of(n) != "context" for n in self.nodes - set(unlinked)):
            for name in unlinked:
                self.nodes.discard(name)
                self.changes.remove(name)
                self.folded_methods.append(name)

    # Types called from at least max(10, 1.5 x the 95th percentile) other types - singletons, string helpers
    def helper_types(self):
        callers = getattr(self.a, "callers", None) or {}
        if not callers:
            return set()
        counts = sorted(callers.values(), reverse=True)
        limit = max(10, 1.5 * counts[len(counts) // 20])
        return {name for name, count in callers.items() if count >= limit}

    # A test type or a vendored one, unless asked for
    def is_test_type(self, name):
        model = self.diff.now if name in self.diff.now.types else self.diff.base
        record = model.types.get(name)
        return (record is not None) and self.is_hidden_file(record["file"])

    def is_hidden_file(self, path):
        return (not self.a.tests and is_test_file(path)) or self.is_vendored_file(path)

    # In a vendored folder ('src/ext/stb/'), unless the library there has a build file of its own: one developed in
    # place (the editor's src/ext/gvt, with its CMakeLists.txt and tests) is the project's own code
    def is_vendored_file(self, path):
        if getattr(self.a, "vendored", False) or not (VENDORED_FOLDERS & set(path.split("/")[:-1])):
            return False
        folder = os.path.join(getattr(self.a, "root", None) or ".", vendored_folder(path))
        return not any(os.path.isfile(os.path.join(folder, name)) for name in BUILD_FILES)

    # A type whose only change is methods is drawn when a call the change added or removed joins it to a type drawn for
    # its structure (added, removed, changed) - the place a feature is plugged in (#113: ActionHelper::ShowAllActions creating
    # AllActionsModal). One step: a methods-only type joined only to another methods-only one stays a line.
    def promote_hooks(self, chosen):
        if self.a.methods:
            return
        drawn = {name for name in chosen if self.diff.types[name].state in ("added", "removed")
                 or self.diff.types[name].weight > WEIGHT_METHODS}
        joined = collections.defaultdict(set)
        # A call removed counts too: a hook unplugged (tcov's BreakpointManager losing its call into the removed
        # SymbolTypeChecker) is as telling as one plugged in
        for (source, target, state) in self.net_calls():
            joined[source].add(target)
            joined[target].add(source)
        for name in list(self.folded_methods):
            if not (joined[name] & drawn):
                continue
            if len(chosen) >= self.a.max:
                self.left_out[f"over --max {self.a.max}"].append(short_name(name))
            else:
                chosen.append(name)
            self.folded_methods.remove(name)

    # The calls the change added / removed between two types, as drawn (nested ones lifted): (source, target, state) ->
    # ['Caller -> Callee', ...]. A callee reached both before and after (from another method, or more / fewer times)
    # cancels - the link is the same; a call to 'Instance' - a singleton reached, not a link - is never counted.
    def net_calls(self):
        if self.net_calls_cache is not None:
            return self.net_calls_cache
        texts = collections.defaultdict(list)
        for call in self.diff.calls:
            source, target = self.lift(call.source), self.lift(call.target)
            if source != target:
                texts[(source, target, call.state)].extend(call.calls)
        out = {}
        for (source, target, state), rows in texts.items():
            # By the callee, not by count: two call sites folded into one helper (testrunner e6bf399, ExecuteMain /
            # ExecuteMainExit -> ReportGlobalResult -> AddResult) still reach the same method - nothing gone
            other = {callee_of(text) for text in texts.get((source, target, OTHER_STATE[state]), [])}
            kept = [text for text in rows if (callee_of(text) not in other) and (callee_of(text) != "Instance")]
            if kept:
                out[(source, target, state)] = kept
        self.net_calls_cache = out
        return out

    # 'struct Extents' - a line in the type around it; the nested type's name, for the line's link
    def nested_row(self, change):
        sign = {"added": "+", "removed": "-", "changed": "~"}[change.state]
        kind = self.diff.model_of(change.name).types[change.name]["symbol"]
        return sign, f"{kind} {change.name.rsplit('::', 1)[-1]}", change.name

    # The type '--focus' names: a qualified name at either revision, else the one type whose short name it is
    def resolve_focus(self, name):
        known = set(self.diff.now.types) | set(self.diff.base.types)
        if name in known:
            return self.lift(name)
        matches = sorted({self.lift(t) for t in known if t.rsplit("::", 1)[-1] == name or t.endswith("::" + name)})
        if len(matches) == 1:
            return matches[0]
        if not matches:
            raise SystemExit(f"graphdiff: --focus '{name}' - no such type")
        raise SystemExit(f"graphdiff: --focus '{name}' - more than one: {', '.join(matches[:8])}")

    # The focus and what is 'steps' away: inherits / holds at either revision, a member moved, a call - each step's
    # types joined, the changed ones first when there are more than --max; test and value types only as the focus
    def neighbourhood(self, focus, steps):
        links = collections.defaultdict(set)
        for model in (self.diff.now, self.diff.base):
            for source, target, _, _ in model.edges:
                source, target = self.lift(source), self.lift(target)
                if source != target:
                    links[source].add(target)
                    links[target].add(source)
        for pair in [(m.source, m.target) for m in self.diff.moves] + [(c.source, c.target) for c in self.diff.calls]:
            source, target = self.lift(pair[0]), self.lift(pair[1])
            if source != target:
                links[source].add(target)
                links[target].add(source)
        nodes, frontier = {focus}, {focus}
        for _ in range(steps):
            reached = {n for name in frontier for n in links[name] if n not in nodes and self.is_context_type(n)}
            nodes |= reached
            frontier = reached
        if len(nodes) > self.a.max:
            ranked = sorted(nodes - {focus}, key=lambda n: (n not in self.diff.types, n))
            kept = set(ranked[:self.a.max - 1])
            for name in ranked[self.a.max - 1:]:
                self.left_out[f"over --max {self.a.max}"].append(short_name(name))
            nodes = kept | {focus}
        return nodes

    # Vocabulary: held, and only by value, inheriting nothing and nothing deriving from it, holding no other type - a
    # point, a rect, a small record. typegraph's rule (held by 3+) as well, for the unchanged ones.
    def is_value_type(self, name):
        model = self.diff.model_of(name)
        if name in model.values:
            return True
        incoming, outgoing = model.in_edges.get(name, []), model.out_edges.get(name, [])
        if not incoming or outgoing:
            return False
        return all((e[2] == "holds") and (e[3] == "owns") for e in incoming)

    # The changed edges with both ends drawn (an unchanged end comes in as context), the unchanged ones between drawn
    # types, and --context steps of unchanged neighbours
    def pick_edges(self):
        changed = {}
        for edge in self.diff.edges:
            source, target = self.lift(edge.source), self.lift(edge.target)
            if (source is None) or (target is None) or (source == target):
                continue
            if source not in self.nodes:
                continue
            if self.focus and target not in self.nodes:
                continue
            if not self.is_shown_type(target) or (self.is_hidden_value(target) and not self.focus):
                continue
            self.nodes.add(target)
            changed[(source, target, edge.kind)] = edge
        for _ in range(0 if self.focus else self.a.context):
            self.grow_context()
        unchanged = {}
        # The feature picture is about calls: what a type holds or derives from, unchanged, is the structure picture's
        if self.is_feature and not self.focus:
            return changed, unchanged
        for model in (self.diff.now, self.diff.base):
            for source, target, kind, own in model.edges:
                source, target = self.lift(source), self.lift(target)
                key = (source, target, kind)
                if (source in self.nodes) and (target in self.nodes) and (source != target) and key not in changed:
                    # A focus draws the unchanged lines at it only - the change's own lines everywhere
                    if self.focus and self.focus not in (source, target):
                        continue
                    if (model is self.diff.now) or (key not in unchanged and source not in self.diff.now.types):
                        unchanged.setdefault(key, own)
        return changed, unchanged

    def grow_context(self):
        model = self.diff.now
        reached = set()
        for name in sorted(self.nodes):
            for edge in model.out_edges.get(name, []):
                target = self.lift(edge[1])
                if self.is_context_type(target):
                    reached.add(target)
            incoming = [e for e in model.in_edges.get(name, []) if self.is_context_type(self.lift(e[0]))]
            incoming.sort(key=lambda e: (e[2] != "inherits", e[3] or "", e[0]))
            reached.update(self.lift(e[0]) for e in incoming[:self.a.max_in])
        self.nodes |= reached

    def is_hidden_value(self, name):
        return (not self.a.values) and ((name in self.folded_values) or (name in self.diff.now.values))

    def is_context_type(self, name):
        return (name is not None) and self.is_shown_type(name) and (name not in self.diff.now.values)

    def is_shown_type(self, name):
        model = self.diff.model_of(name)
        return (name in model.types) and not self.is_hidden_file(model.types[name]["file"])

    # A nested type stands for its outermost type when nested types aren't drawn
    def lift(self, name):
        if self.a.nested:
            return name
        outer = self.outer_type(name)
        return outer if outer else name

    def outer_type(self, name):
        model = self.diff.model_of(name)
        outer = None
        while "::" in name:
            name = name.rsplit("::", 1)[0]
            if (name in model.types) or (name in self.diff.base.types):
                outer = name
        return outer

    def summary(self):
        counts = collections.Counter(self.state_of(n) for n in self.nodes)
        return ", ".join(f"{counts[s]} {s}" for s in ("added", "removed", "changed", "methods", "context") if counts[s]) + \
               f"; {len(self.edges[0])} changed edges, {len(self.edges[1])} unchanged; folded: " \
               f"{len(self.folded_values)} value types, {len([n for n in self.folded_methods if n not in self.nodes])} methods only"

    def state_of(self, name):
        change = self.diff.types.get(name)
        if name in self.body_types:
            return "methods"
        if change is None:
            return "context"
        if (change.state == "changed") and (change.weight <= WEIGHT_METHODS) and not self.nested_rows.get(name):
            return "methods"
        return change.state

    def write_dot(self, out):
        changed, unchanged = self.edges
        out.write("digraph graphdiff {\n")
        out.write(f'  id="graphdiff"; class="{graph_classes(self.diff)}";\n')
        out.write(f"  label=<{self.title_html()}>; labelloc=t; labeljust=l; fontname=\"Helvetica\";\n")
        out.write('  rankdir=TB; newrank=true; nodesep=0.3; ranksep=0.55;\n')
        out.write('  node [shape=box, fontname="Helvetica", fontsize=11, margin="0.12,0.06"];\n')
        out.write('  edge [fontname="Helvetica", fontsize=9];\n')
        write_folders(self.folder_tree(), "", 1, self.node_line, out, [0])
        for (source, target, kind), own in sorted(unchanged.items(), key=lambda item: item[0]):
            write_edge(out, source, target, kind, own, "unchanged", UNCHANGED_EDGE[kind], 1, "")
        for (source, target, kind), edge in sorted(changed.items(), key=lambda item: item[0]):
            own = edge.own_now or edge.own_base
            label = f"was {edge.own_base}" if edge.state == "changed" else ""
            write_edge(out, source, target, kind, own, edge.state, EDGE_COLOUR[edge.state], 2, label)
        # Members moved between types no inherits edge joins: the move is the only line between them
        moved = collections.Counter((m.source, m.target) for m in self.diff.moves if m.how == "moved")
        for (source, target), count in sorted(moved.items()):
            source, target = self.lift(source), self.lift(target)
            if (source in self.nodes) and (target in self.nodes) and (source != target):
                names = [m.member for m in self.diff.moves if (m.how == "moved") and
                         (self.lift(m.source), self.lift(m.target)) == (source, target)]
                tooltip = f"moved {short_name(source)} -> {short_name(target)}:\\n" + "\\n".join(sorted(names))
                out.write(f'  {dot_id(source)} -> {dot_id(target)} [id={dot_id(f"move:{source}->{target}")}, '
                          f'class="move", tooltip={dot_id(tooltip)}, style=dashed, color="{MOVE_COLOUR}", '
                          f'fontcolor="{MOVE_COLOUR}", label="{count} moved", constraint=false];\n')
        if not self.a.no_calls:
            self.write_calls(out, changed, unchanged)
        out.write("}\n")

    # Calls added / removed between two drawn types no edge joins: the event flow where the type graph shows no link
    def write_calls(self, out, changed, unchanged):
        joined = {frozenset((s, t)) for s, t, _ in list(changed) + list(unchanged)}
        joined |= {frozenset((self.lift(m.source), self.lift(m.target))) for m in self.diff.moves}
        counts = collections.defaultdict(lambda: [0, 0])     # (source, target, state) -> [calls, posts]
        texts = collections.defaultdict(list)                # (source, target, state) -> 'Load -> Load', for the tooltip
        for (source, target, state), rows in self.net_calls().items():
            if (source not in self.nodes) or (target not in self.nodes):
                continue
            if (frozenset((source, target)) in joined) and not self.is_feature:
                continue
            if self.focus and self.focus not in (source, target):
                continue
            for text in rows:
                counts[(source, target, state)][1 if text.endswith(")") and "(via " in text else 0] += 1
                texts[(source, target, state)].append(text)
        for (source, target, state), (calls, posts) in sorted(counts.items()):
            words = [f"calls {calls}"] * bool(calls) + [f"posts {posts}"] * bool(posts)
            label = ", ".join(words) if state == "added" else ", ".join(words) + " gone"
            colour = CALL_COLOUR[state]
            tooltip = f"{short_name(source)} -> {short_name(target)}, {label}:\\n" + "\\n".join(texts[(source, target, state)])
            out.write(f'  {dot_id(source)} -> {dot_id(target)} [id={dot_id(f"call:{source}->{target}:{state}")}, '
                      f'class="call {state}", tooltip={dot_id(tooltip)}, arrowhead=open, penwidth=1, color="{colour}", '
                      f'fontcolor="{colour}", fontsize=8, label="{label}", constraint=false];\n')

    def folder_tree(self):
        tree = {"names": [], "children": {}}
        for name in sorted(self.nodes):
            folder = os.path.dirname(self.diff.model_of(name).types[name]["file"])
            here = tree
            for component in [c for c in folder.split("/") if c]:
                here = here["children"].setdefault(component, {"names": [], "children": {}})
            here["names"].append(name)
        return tree

    # A type: 'id="type:gedit::Document"', class 'type <state>', its line as the link - a removed type has none, its
    # file is the base's
    def node_line(self, name):
        state = self.state_of(name)
        fill, border, style = NODE_STYLE[state]
        record = self.diff.model_of(name).types[name]
        place = self.type_place(name)
        tooltip = f'{name}\\n{record["file"]}:{record["line"]}' + ("" if place else " (removed - where it was)")
        href = f", href={dot_id(link(place))}" if place else ""
        return (f'{dot_id(name)} [id={dot_id("type:" + name)}, class="type {state}"{href}, tooltip={dot_id(tooltip)}, '
                f'label=<{self.node_html(name, state)}>, style="{style}", '
                f'fillcolor="{fill}", color="{border}", penwidth={2 if state != "context" else 1}];')

    # The title and the rows are cells with an id ('title:<type>', 'row:<type>:<n>' - Graphviz writes them 'a_<id>'),
    # a tooltip (the whole line) and, where there is one, a link; a cell's colour is the box's, so the cell is drawn - its
    # rectangle is what the graph view hits
    def node_html(self, name, state):
        change = self.diff.types.get(name)
        fill = NODE_STYLE[state][0]
        title = html(short_name(name))
        moved = change.moved_from if change else None
        colour = "#616161" if state == "context" else "#000000"
        cells = [f'<tr><td align="center"{cell_attributes(f"title:{name}", fill, name, self.type_place(name))}>'
                 f'<font color="{colour}"><b>{title}</b></font></td></tr>']
        if moved:
            cells.append(f'<tr><td align="center"><font point-size="9" color="#777777">moved from {html(moved)}</font></td></tr>')
        for index, row in enumerate(self.rows(change, name)):
            colour = ROW_COLOUR.get(row.sign, "#777777")
            cells.append(f'<tr><td align="left"{cell_attributes(f"row:{name}:{index}", fill, row.tooltip, row.place)}>'
                         f'<font point-size="9" color="{colour}">{html(row.text)}</font></td></tr>')
        return '<table border="0" cellborder="0" cellspacing="0" cellpadding="1">' + "".join(cells) + "</table>"

    # Where a type is now: (file, line); None for a removed one
    def type_place(self, name):
        record = self.diff.now.types.get(name)
        return (record["file"], record["line"]) if record else None

    # Where a member is declared now - in its type's body; the type's place when the export has no line for it
    def member_place(self, owner, member):
        if self.member_places is None:
            self.member_places = {}
            for record in self.diff.now_records:
                if (record.get("kind") == "symbol") and (record.get("symbol") in ("member", "method")) and record.get("parent"):
                    key = (record["parent"], record["name"].rsplit("::", 1)[-1])
                    place = (record["file"], record["line"])
                    self.member_places[key] = min(place, self.member_places.get(key, place))
        return self.member_places.get((owner, member)) or self.type_place(owner)

    # A type's lines (Row): nested types, data members, then methods - for an added / removed type its data members and a
    # count of its methods (all of them say nothing about the change). A line links to what it names - a removed one
    # to nothing.
    def rows(self, change, name):
        rows = [Row(sign, f"{sign} {text}", self.type_place(nested) if sign != "-" else None)
                for sign, text, nested in self.nested_rows.get(name, [])]
        if change is not None:
            rows += self.move_rows(change)
            plain = [r for r in change.members if r[0] not in "<>"]
            members = [self.member_row(name, sign, text) for sign, text, _ in plain if not text.endswith("()")]
            methods = [self.member_row(name, sign, text) for sign, text, _ in plain if text.endswith("()")]
            if change.state in ("added", "removed") and not self.is_feature:
                rows += members
                if methods:
                    rows.append(Row("", f"{len(methods)} methods", None, "\n".join(r.text for r in methods)))
            else:
                rows += members + methods
        if self.is_feature:
            rows += self.feature_rows(change, name)
        limit = max(self.a.rows, 200) if (name == self.focus) else self.a.rows
        if len(rows) > limit:
            kept = limit - 1
            hidden = rows[kept:]
            rows = rows[:kept] + [Row("", f"... {len(hidden)} more", None, "\n".join(r.tooltip.split("\n")[0] for r in hidden))]
        return rows

    # '~ ConsumePipes()' for a method whose body the change touched (not one added or removed - its own row says that),
    # then 'uses Config, UnicodeHelper' for the helpers its new calls reach
    def feature_rows(self, change, name):
        listed = {text for _, text, _ in change.members} if change is not None else set()
        bodies = self.diff.bodies.get(name, {})
        changed = self.diff.body_lines.get(name, {})
        rows = [Row("~", f"~ {method}()", bodies[method] or self.member_place(name, method),
                    body_tooltip(method, changed.get(method, [])))
                for method in sorted(bodies) if f"{method}()" not in listed]
        if self.uses.get(name):
            helpers = sorted(short_name(t) for t in self.uses[name])
            rows.append(Row("", "uses " + cut_list(helpers, ROW_CHARS - 5), None, "uses " + ", ".join(helpers)))
        return rows

    # '+ cache: TextureCache', '= bIsReadOnly -> isReadOnly: bool' - linked to the member's line now
    def member_row(self, owner, sign, text):
        shown = text if sign == SIGN_RENAMED else f"{sign} {text}"
        if sign == "-":
            return Row(sign, shown, None)
        if sign == SIGN_RENAMED:
            text = text.split(" -> ", 1)[1]
        member = text.split(":", 1)[0]
        return Row(sign, shown, self.member_place(owner, member[:-2] if member.endswith("()") else member))

    # The members that moved, one line per other type: '↑ to BufferBase: bufferState, revision, GetBufferState() ...',
    # linked to the other type
    def move_rows(self, change):
        by_peer = collections.defaultdict(list)
        for sign, text, peer in change.members:
            if sign in "<>":
                by_peer[(sign, peer)].append(text.split(":", 1)[0])
        rows = []
        for (sign, peer), names in sorted(by_peer.items(), key=lambda item: (item[0][0] != ">", item[0][1])):
            pair = (change.name, peer) if sign == ">" else (peer, change.name)
            arrows = MOVE_ARROWS[self.move_how.get(pair, "moved")]
            head = f"{arrows[0] if sign == '>' else arrows[1]} {short_name(peer)}: "
            rows.append(Row(sign, head + cut_list(names, ROW_CHARS - len(head)), self.type_place(peer),
                            head + ", ".join(names)))
        return rows

    def title_html(self):
        diff = self.diff
        counts = collections.Counter(c.state for c in diff.types.values())
        lines = [f'<b>{"feature" if self.is_feature else "structure"} diff</b>  {html(diff.title)}',
                 f'{counts["added"]} types added, {counts["removed"]} removed, {counts["changed"]} changed']
        if self.focus:
            steps = self.a.context
            lines.append(f'<b>focus: {html(short_name(self.focus))}</b>, {steps} step{"s" if steps != 1 else ""} around it')
        for why, names in sorted(self.left_out.items()):
            shown = ", ".join(sorted(names)[:10]) + (" ..." if len(names) > 10 else "")
            lines.append(f'<font color="#777777">left out, {html(why)}: {html(shown)}</font>')
        values = [n for n in self.folded_values if n not in self.nodes]
        if values:
            named = [f'<font color="{ROW_COLOUR[self.sign_of(n)]}">{self.sign_of(n)} {html(short_name(n))}</font>{self.holders_of(n)}'
                     for n in values[:HEADER_TYPES]]
            more = f" ... {len(values) - HEADER_TYPES} more" if len(values) > HEADER_TYPES else ""
            lines.append('<font color="#555555">value types (--values draws them): </font>' + ", ".join(named) + more)
        methods = [n for n in self.folded_methods if n not in self.nodes]
        if methods:
            lines.append(f'<font color="#555555">{"touched, no call joins them to the rest:" if self.is_feature else "only methods changed (--methods draws them):"}</font>')
            for name in methods[:HEADER_TYPES]:
                change = self.diff.types.get(name)
                rows = [f"{s} {t}" for s, t, _ in change.members if s in "+-"] if change else []
                rows += [f"~ {m}()" for m in sorted(self.diff.bodies.get(name, ())) if f"+ {m}()" not in rows]
                lines.append(f'<font point-size="10">    <b>{html(short_name(name))}</b>  '
                             f'<font color="#555555">{html(cut_list(rows, 110))}</font></font>')
            if len(methods) > HEADER_TYPES:
                lines.append(f'<font point-size="10" color="#555555">    ... {len(methods) - HEADER_TYPES} more</font>')
        if diff.left_out:
            lines.append(f'<font color="#777777">not read: {len(diff.left_out)} untracked files no build file names</font>')
        # Only the kinds the picture has - a legend naming 'changed' with nothing amber implies changes (#113)
        present = {self.state_of(name) for name in self.nodes}
        legend = "".join(f'<td bgcolor="{NODE_STYLE[s][0]}" border="1" color="{NODE_STYLE[s][1]}"> {label} </td><td> </td>'
                         for s, label in (("added", "added"), ("removed", "removed"), ("changed", "changed"),
                                          ("methods", "methods changed" if self.is_feature else "methods only"),
                                          ("context", "unchanged")) if s in present)
        rows = "".join(f'<tr><td align="left" colspan="10">{line}</td></tr>' for line in lines)
        if legend:
            rows += f'<tr><td align="left"><table border="0" cellspacing="0" cellpadding="2"><tr>{legend}</tr></table></td></tr>'
        return f'<table border="0" cellborder="0" cellspacing="2">{rows}</table>'


    def sign_of(self, name):
        return {"added": "+", "removed": "-", "changed": "~"}[self.diff.types[name].state]

    # ' (in Document, FileKinds)' - who holds a value type, now
    def holders_of(self, name):
        model = self.diff.model_of(name)
        holders = sorted({short_name(self.lift(e[0])) for e in model.in_edges.get(name, [])} - {short_name(name)})
        if not holders:
            return ""
        return f'<font color="#777777"> (in {html(cut_list(holders, 48))})</font>'


# dot ranks an edge's tail above its head: a base is the tail (above what derives from it), a holder the tail (above
# what it holds) - as typegraph.py draws them
# 'id="edge:A->B:holds"', class '<kind> <state> [<ownership>]' - the way the edge reads, whichever way it is drawn
def write_edge(out, source, target, kind, own, state, colour, width, label):
    text = f', label="{label}", fontcolor="{colour}"' if label else ""
    tooltip = f"{short_name(source)} {kind} {short_name(target)}" + (f" ({own})" if own else "") + \
              ("" if state == "unchanged" else f" - {state}") + (f", {label}" if label else "")
    meta = (f'id={dot_id(f"edge:{source}->{target}:{kind}")}, class="{kind} {state}' + (f" {own}" if own else "") +
            f'", tooltip={dot_id(tooltip)}')
    if kind == "inherits":
        out.write(f'  {dot_id(target)} -> {dot_id(source)} [{meta}, dir=back, arrowtail=onormal, color="{colour}", penwidth={width}{text}];\n')
    else:
        loose = ", constraint=false" if own == "borrows" else ""
        out.write(f'  {dot_id(source)} -> {dot_id(target)} [{meta}, dir=both, arrowhead=vee, {OWN_STYLE.get(own, "")}, '
                  f'color="{colour}", penwidth={width}{loose}{text}];\n')


# The root group's classes: a goatedit graph, and the commits it compares - 'base-<sha>' and 'head-<sha>' (none for the
# work tree); the graph view lists the commits between them and has one drawn alone (#117)
def graph_classes(diff):
    classes = [GRAPH_CLASS]
    for name, sha in (("base", diff.base_sha), ("head", diff.head_sha)):
        if re.fullmatch(r"[0-9a-f]{40}", sha or ""):
            classes.append(f"{name}-{sha}")
    return " ".join(classes)


# A '~ Method()' row's tooltip: what changed in the body, then the lines - '-' at the base, '+' now - without the
# indentation they share, blank ones left out, BODY_LINES of them (#116: a change whose point is in a body shows
# without opening the file)
def body_tooltip(method, lines):
    added = sum(1 for sign, text in lines if sign == "+" and text.strip())
    removed = sum(1 for sign, text in lines if sign == "-" and text.strip())
    counts = [f"{n} {what}" for n, what in ((added, "added"), (removed, "removed")) if n]
    if counts:
        n, what = counts[0].split(" ", 1)
        counts[0] = f"{n} line{'s' if n != '1' else ''} {what}"         # '3 lines added, 1 removed
    out = [f"~ {method}(): its body changed" + (" - " + ", ".join(counts) if counts else "")]
    shown = [(sign, text.expandtabs(4).rstrip()) for sign, text in lines if text.strip()]
    # a lone brace is left out of the indent: the diff can pair a body's closing '}' with another one (testrunner 1c0ba20)
    indent = min((len(text) - len(text.lstrip()) for _, text in shown if text.strip() not in BRACES), default=0)
    for sign, text in shown[:BODY_LINES]:
        line = f"{sign} {text[min(indent, len(text) - len(text.lstrip())):]}"
        out.append(line if len(line) <= BODY_CHARS else line[:BODY_CHARS - 3] + "...")
    if len(shown) > BODY_LINES:
        out.append(f"... {len(shown) - BODY_LINES} more lines")
    return "\n".join(out)


# A line in a type's box: the text drawn, its link (file, line) or None, the whole line for its tooltip
class Row(collections.namedtuple("Row", "sign text place tooltip")):
    def __new__(cls, sign, text, place, tooltip=None):
        return super().__new__(cls, sign, text, place, text if tooltip is None else tooltip)


# 'src/Core/Document.h#L20' - from the project root, as a browser reads it too
def link(place):
    return f"{place[0]}#L{place[1]}"


# A label cell's id, colour, tooltip and link - Graphviz writes an id only for a cell with a link or a tooltip
def cell_attributes(cell_id, fill, tooltip, place):
    out = f' ID="{html(cell_id)}" BGCOLOR="{fill}" TITLE="{html(tooltip).replace(chr(10), "&#10;")}"'
    return out + (f' HREF="{html(link(place))}"' if place else "")


# 'a, b, c ... +4' - as many as fit in 'width' characters
def cut_list(names, width):
    shown = []
    for name in names:
        if shown and (len(", ".join(shown + [name])) > width):
            return ", ".join(shown) + f" ... +{len(names) - len(shown)}"
        shown.append(name)
    return ", ".join(shown)


def is_test_file(path):
    parts = path.split("/")
    return bool(TEST_FOLDERS & set(parts[:-1])) or parts[-1].startswith("test_")


# The folder up to and with the vendored one's child: 'src/ext/stb/stb_image.h' -> 'src/ext/stb'
def vendored_folder(path):
    parts = path.split("/")[:-1]
    for i, part in enumerate(parts):
        if part in VENDORED_FOLDERS:
            return "/".join(parts[:i + 2])
    return "/".join(parts)


OTHER_STATE = {"added": "removed", "removed": "added"}


# 'Load -> Decode (via PostMessage)' -> 'Decode', 'Execute -> ReceiveResults -> FillFrom' -> 'FillFrom'
def callee_of(text):
    return text.split(" (", 1)[0].rsplit(" -> ", 1)[-1]


def short_name(name):
    return name.rsplit("::", 1)[-1] if not name.startswith("gedit::") else name[len("gedit::"):]


def html(text):
    return text.replace("&", "&amp;").replace("<", "&lt;").replace(">", "&gt;").replace('"', "&quot;")


def write_output(dot_text, output):
    if not output or output.endswith(".dot"):
        if output:
            with open(output, "w") as out:
                out.write(dot_text)
        else:
            sys.stdout.write(dot_text)
        return
    fmt = PICTURE_FORMATS.get(os.path.splitext(output)[1].lower())
    if fmt is None:
        raise SystemExit(f"graphdiff: '{output}' - write .png, .svg, .pdf or .dot")
    run_dot(dot_text, fmt, output, "graphdiff")


if __name__ == "__main__":
    try:
        main()
    except FileNotFoundError as error:
        raise SystemExit(f"graphdiff: {error}")
