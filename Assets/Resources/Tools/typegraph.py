#!/usr/bin/env python3
# Type graph: the classes around one or more types - what they inherit and hold, and who inherits / holds them - as a
# Graphviz graph (hitlist #105, the first graph of agentic-features.md Graphs). Reads the index export (`goatedit
# --export`, docs/index-export.md); writes .dot, or a picture through `dot` when the output names one.
# Shipped with GoatEdit (Tools/); run in the project root.
#
# Usage: typegraph.py (--goatedit <exe> | --bench <gedit-bench> | --export <file.jsonl | ->) [--root <dir>]
#                     <type> [<type> ...] [-o out.png|out.svg|out.pdf|out.dot] [options]
#   <type>: a class / struct by name - 'TerminalView', 'gedit::TerminalView'; or a folder, 'src/Core/UI/' (every type
#   defined in it). The ones named are the focus.
#   --out N   follow what the types hold / inherit, N steps (default 2)
#   --in N    follow who holds / inherits them, N steps (default 1)
#   --max-in K  show at most K of a type's holders / derived types, the rest as '+n more' (default 8)
#   --nested    keep nested types (a struct inside a class - often small value types; default: left out)
#   --values    keep the vocabulary - small types held by value by 3+ types (Point, Rect); default: left out, named
#   --externals keep what doesn't resolve to a type in the export (std::, a library) as grey boxes
#   --no-clusters  don't group the types by folder
#
# How a type is drawn: a box per class / struct, grouped by folder; the focus filled. Bases sit above what derives
# from them (hollow triangle); a holder sits above what it holds - solid with a filled diamond: owns (by value,
# unique_ptr); dashed with a hollow diamond: shares (shared_ptr, a Ref); dotted: borrows (a raw pointer / reference) -
# usually a way back (a parent, a host), so it doesn't decide the layering.
# Names in edges are as written - resolved here as C++ would look them up from the holder's scope, then by a unique
# suffix.
import argparse, collections, json, os, re, subprocess, sys

TYPE_KINDS = {"class", "struct", "union"}
VALUE_MIN_HOLDERS = 3
OWN_STYLE = {
    "owns": 'style=solid, arrowtail=diamond',
    "shares": 'style=dashed, arrowtail=odiamond',
    "borrows": 'style=dotted, arrowtail=none',
}
PICTURE_FORMATS = {".png": "png", ".svg": "svg", ".pdf": "pdf"}
MAX_ALIAS_STEPS = 4
SMART_POINTERS = ("std::shared_ptr", "std::unique_ptr", "std::weak_ptr", "shared_ptr", "unique_ptr", "weak_ptr")


# What an alias stands for, as a type name: 'TextureCache<SDL_Texture*>' -> 'TextureCache', a smart pointer's
# argument ('std::shared_ptr<Document>' -> 'Document'); None for what is no class ('int', a function type)
def alias_target(written):
    text = written.replace("const ", "").strip().rstrip("*&").strip()
    if "<" in text:
        outer, inner = text.split("<", 1)
        if outer.strip() in SMART_POINTERS:
            return alias_target(inner.rsplit(">", 1)[0])
        text = outer.strip()
    if not text or "(" in text or " " in text:
        return None
    return text


class Model:
    # 'kinds': which symbols are types - a graph draws classes, a diff counts enums too
    def __init__(self, records, kinds=TYPE_KINDS):
        self.types = {}                                 # qualified name -> symbol record (the definition)
        self.by_short = collections.defaultdict(list)   # last name component -> qualified names
        self.aliases = {}                               # qualified name -> what it stands for, as written
        self.alias_alternatives = collections.defaultdict(list)    # ... every definition, as written (resolve_all)
        raw_edges = []
        for record in records:
            kind = record.get("kind")
            if (kind == "symbol") and (record["symbol"] in kinds) and record["def"]:
                # An anonymous one ('typedef struct { ... } stbi__context;' in C) has no name to draw or look up
                if record["name"] and not record["name"].endswith("::"):
                    self.types.setdefault(record["name"], record)
            elif (kind == "symbol") and (record["symbol"] == "alias") and record.get("type"):
                self.aliases.setdefault(record["name"], record["type"])
                # One per platform under '#if' ('using ModuleIPCTransport = IPCPipeWin' / '= IPCFifoUnix'): all kept
                if record["type"] not in self.alias_alternatives[record["name"]]:
                    self.alias_alternatives[record["name"]].append(record["type"])
            elif (kind == "edge") and (record["edge"] in ("inherits", "holds")):
                raw_edges.append(record)
        for name in self.types:
            self.by_short[name.rsplit("::", 1)[-1]].append(name)
        # (from, to, kind, own) - resolved, one per pair and kind; owns > shares > borrows when a type holds another twice
        rank = {"owns": 0, "shares": 1, "borrows": 2, None: 3}
        edges = {}
        self.externals = set()
        for edge in raw_edges:
            source = edge["from"]
            if source not in self.types:
                continue
            target = self.resolve(edge["to"], source)
            if target is None:
                self.externals.add((source, edge["to"], edge["edge"], edge.get("own")))
                continue
            if target == source:
                continue
            key = (source, target, edge["edge"])
            own = edge.get("own")
            if (key not in edges) or (rank[own] < rank[edges[key]]):
                edges[key] = own
        self.edges = [(s, t, k, o) for (s, t, k), o in sorted(edges.items())]
        self.out_edges = collections.defaultdict(list)
        self.in_edges = collections.defaultdict(list)
        for edge in self.edges:
            self.out_edges[edge[0]].append(edge)
            self.in_edges[edge[1]].append(edge)
        self.values = self.find_value_types()

    # The vocabulary: small types held by value all over (Point, Rect, a colour) - no base, nothing derived, held
    # only by value and by VALUE_MIN_HOLDERS types or more, holding only other value types. Drawn, they tie every
    # part of a graph to every other and say nothing about it.
    def find_value_types(self):
        candidates = set()
        for name in self.types:
            incoming = self.in_edges[name]
            if any(e[2] == "inherits" for e in incoming + self.out_edges[name]):
                continue
            if any(e[3] != "owns" for e in incoming):
                continue
            if len({e[0] for e in incoming}) >= VALUE_MIN_HOLDERS:
                candidates.add(name)
        # Holding a type that isn't a value makes a type more than vocabulary - until nothing changes
        while True:
            dropped = {n for n in candidates if any(e[1] not in candidates for e in self.out_edges[n])}
            if not dropped:
                return candidates
            candidates -= dropped

    # As written ('Tab', 'ui::Tab', 'gedit::Line') from the scope of 'source': its own nested types, then each enclosing
    # scope outwards, then a unique match by suffix anywhere. An alias ('using SDLTextureCache = TextureCache<...>')
    # stands for the type it names, looked up from the alias's scope.
    def resolve(self, written, source, depth=0):
        found = self.lookup(written, source, self.types)
        if (found is None) and (depth < MAX_ALIAS_STEPS):
            alias = self.lookup(written, source, self.aliases)
            if alias is not None:
                target = self.alias_type(self.aliases[alias])
                if target:
                    return self.resolve(target, alias.rsplit("::", 1)[0] if "::" in alias else "", depth + 1)
        if found is not None:
            return found
        if written in self.types:
            return written
        short = written.rsplit("::", 1)[-1]
        matches = [n for n in self.by_short.get(short, []) if (n == written) or n.endswith("::" + written)]
        return matches[0] if len(matches) == 1 else None

    # Every class 'written' can stand for: an alias defined once per platform resolves to each of them, anything else
    # as resolve does (an empty list when it doesn't)
    def resolve_all(self, written, source):
        if self.lookup(written, source, self.types) is None:
            alias = self.lookup(written, source, self.aliases)
            if (alias is not None) and (len(self.alias_alternatives.get(alias, [])) > 1):
                scope = alias.rsplit("::", 1)[0] if "::" in alias else ""
                found = []
                for target in filter(None, (self.alias_type(w) for w in self.alias_alternatives[alias])):
                    name = self.resolve(target, scope)
                    if name and (name not in found):
                        found.append(name)
                if found:
                    return found
        name = self.resolve(written, source)
        return [name] if name else []

    # What an alias names, as a type: a type's own name as is (a split copy, 'trun::ProcessImpl [unix]'), else alias_target
    def alias_type(self, written):
        return written if written in self.types else alias_target(written)

    # The class an out-of-line definition's qualifier names ('SDLDrawContext::DrawImagePixels' in
    # SDL3/SDLDrawContext.cpp, the namespace left to a 'using'): resolved as written, else - two classes of the name, SDL2's
    # and SDL3's - the one defined in the definition's folder
    def owner_of(self, qualifier, file):
        found = self.resolve(qualifier, "")
        if found is not None:
            return found
        short = qualifier.rsplit("::", 1)[-1]
        matches = [n for n in self.by_short.get(short, []) if (n == qualifier) or n.endswith("::" + qualifier)]
        near = [n for n in matches if os.path.dirname(self.types[n]["file"]) == os.path.dirname(file)]
        return near[0] if len(near) == 1 else None

    @staticmethod
    def lookup(written, source, table):
        scope = source
        while True:
            candidate = f"{scope}::{written}" if scope else written
            if candidate in table:
                return candidate
            if not scope:
                return None
            scope = scope.rsplit("::", 1)[0] if "::" in scope else ""

    def is_nested(self, name):
        return ("::" in name) and (name.rsplit("::", 1)[0] in self.types)

    # The types a command-line word names: a type (exact, or by a unique suffix), or a folder's types
    def find(self, word):
        if word.endswith("/") or (os.sep in word and not word.endswith((".h", ".hpp"))):
            folder = word.rstrip("/") + "/"
            folder = folder[4:] if folder.startswith("src/") and not any(r["file"].startswith("src/") for r in self.types.values()) else folder
            return sorted(n for n, r in self.types.items() if r["file"].startswith(folder) and not self.is_nested(n))
        if word in self.types:
            return [word]
        matches = [n for n in self.by_short.get(word.rsplit("::", 1)[-1], []) if (n == word) or n.endswith("::" + word)]
        if len(matches) > 1:
            raise SystemExit(f"typegraph: '{word}' is ambiguous - " + ", ".join(sorted(matches)))
        if not matches:
            raise SystemExit(f"typegraph: no class or struct '{word}' in the export")
        return matches


# A class defined in more than one header under one name - one per platform, 'trun::ProcessImpl' in unix/process_unix.h
# and in win32/process_win32.h, picked by the build - is a type per header: split_same_named names each after its
# folder ('trun::ProcessImpl [unix]'). The names, from every record set given, so a base and a now split alike.
HEADER_SUFFIXES = (".h", ".hh", ".hpp", ".hxx")


def same_named_types(*record_sets):
    names = set()
    for records in record_sets:
        files = collections.defaultdict(set)
        for record in records:
            if (record.get("kind") == "symbol") and (record["symbol"] in TYPE_KINDS) and record["def"] \
                    and record["file"].endswith(HEADER_SUFFIXES):
                files[record["name"]].add(record["file"])
        names |= {name for name, defined in files.items() if len(defined) > 1}
    return names


# The tag a header's copy of a type gets: its folder, the folder and file when two copies share a folder
def copy_tag(file, files):
    folder = os.path.basename(os.path.dirname(file)) or "."
    if sum(1 for f in files if os.path.dirname(f) == os.path.dirname(file)) > 1:
        return f"{folder}/{os.path.splitext(os.path.basename(file))[0]}"
    return folder


# The records with each of 'names' split per header: its symbols and edges in that header renamed, an out-of-line
# method defined elsewhere given to the copy in its folder (else the copy whose header its file includes), and the plain
# name an alias for every copy - what names it from outside (a forward declaration, 'ProcessImpl *impl') reaches each
def split_same_named(records, names):
    if not names:
        return records
    copies = collections.defaultdict(dict)          # name -> {header: name of the copy}
    for record in records:
        if (record.get("kind") == "symbol") and (record["name"] in names) and (record["symbol"] in TYPE_KINDS) \
                and record["def"] and record["file"].endswith(HEADER_SUFFIXES):
            copies[record["name"]][record["file"]] = None
    for name, headers in copies.items():
        for header in headers:
            headers[header] = f"{name} [{copy_tag(header, headers)}]"
    includes = collections.defaultdict(set)         # file -> the basenames it includes
    for record in records:
        if (record.get("kind") == "edge") and (record["edge"] == "includes"):
            includes[record["file"]].add(os.path.basename(record["to"]))

    def renamed(text, file):
        for name, headers in copies.items():
            copy = headers.get(file)
            if copy and ((text == name) or text.startswith(name + "::")):
                return copy + text[len(name):]
        return text

    def owner_copy(qualifier, file):
        for name, headers in copies.items():
            if (qualifier != name) and not name.endswith("::" + qualifier):
                continue
            near = [c for h, c in headers.items() if os.path.dirname(h) == os.path.dirname(file)]
            if len(near) != 1:
                near = [c for h, c in headers.items() if os.path.basename(h) in includes[file]]
            if len(near) == 1:
                return near[0]
        return None

    out = []
    for record in records:
        kind = record.get("kind")
        if (kind == "symbol") and (record["file"] not in {h for hs in copies.values() for h in hs}) \
                and (record["symbol"] == "function") and ("::" in record["name"]):
            qualifier, short = record["name"].rsplit("::", 1)
            copy = owner_copy(qualifier, record["file"])
            if copy:
                record = dict(record, name=f"{copy}::{short}")
        elif kind == "symbol":
            changed = {k: renamed(record[k], record["file"]) for k in ("name", "parent") if record.get(k)}
            if any(changed[k] != record[k] for k in changed):
                record = dict(record, **changed)
        elif (kind == "edge") and record.get("from"):
            source = renamed(record["from"], record["file"])
            if source != record["from"]:
                record = dict(record, **{"from": source})
        out.append(record)
    for name, headers in sorted(copies.items()):
        for header, copy in sorted(headers.items()):
            out.append({"kind": "symbol", "file": header, "symbol": "alias", "name": name, "type": copy, "def": True,
                        "line": 0})
    return out


def read_export(a):
    if a.export:
        stream = sys.stdin if a.export == "-" else open(a.export, encoding="utf-8")
        return parse_export(stream.read().splitlines(), "typegraph")
    return run_export(a.goatedit, a.bench, a.root, None, "typegraph")


# The export of 'root' by goatedit or gedit-bench, at a git revision ('at') or of the work tree (None)
def run_export(goatedit, bench, root, at, tool):
    revision = ["--at", at] if at else []
    if goatedit:
        command, cwd = [goatedit, "--skip-user-config", "--backend", "headless", "--export", root, *revision], None
    else:
        command, cwd = [os.path.abspath(bench), "--export", *revision, os.path.abspath(root)], os.path.dirname(os.path.abspath(bench))
    run = subprocess.run(command, capture_output=True, text=True, cwd=cwd)
    if run.returncode != 0:
        raise SystemExit(f"{tool}: the export failed: {run.stderr.strip()}")
    return parse_export(run.stdout.splitlines(), tool)


def parse_export(lines, tool):
    records = [json.loads(line) for line in lines if line.startswith("{")]
    if not records or records[0].get("kind") != "export":
        raise SystemExit(f"{tool}: not an index export (no 'export' header line)")
    return records


# Breadth first from the focus: out-edges (what they hold / inherit) 'out' steps, in-edges 'in' steps. A type reached
# only inwards is not walked outwards - the neighbourhood stays about the focus.
def neighbourhood(model, focus, a):
    hidden_values = set()
    def keep(name):
        if name in focus:
            return True
        if (name in model.values) and not a.values:
            hidden_values.add(name)
            return False
        return a.nested or not model.is_nested(name)
    nodes = set(focus)
    edges = set()
    hidden_in = collections.Counter()
    frontier = set(focus)
    for _ in range(a.out):
        reached = set()
        for name in frontier:
            for edge in model.out_edges[name]:
                if keep(edge[1]):
                    edges.add(edge)
                    if edge[1] not in nodes:
                        reached.add(edge[1])
        nodes |= reached
        frontier = reached
    frontier = set(focus)
    for _ in range(getattr(a, "in")):
        reached = set()
        for name in sorted(frontier):
            incoming = [e for e in model.in_edges[name] if keep(e[0])]
            # derived types first, then owners, sharers, borrowers - the most telling kept when cut
            incoming.sort(key=lambda e: (e[2] != "inherits", e[3] or "", e[0]))
            for edge in incoming[:a.max_in]:
                edges.add(edge)
                if edge[0] not in nodes:
                    reached.add(edge[0])
            hidden_in[name] += max(0, len(incoming) - a.max_in)
        nodes |= reached
        frontier = reached
    # Edges between types already shown, so the picture doesn't hide a link it has both ends of
    for edge in model.edges:
        if (edge[0] in nodes) and (edge[1] in nodes):
            edges.add(edge)
    return nodes, sorted(edges), hidden_in, hidden_values


# The folders of the shown types as a tree: {'names': [...], 'children': {component: subtree}}
def folder_tree(model, nodes):
    tree = {"names": [], "children": {}}
    for name in sorted(nodes):
        folder = os.path.dirname(model.types[name]["file"])
        here = tree
        for component in [c for c in folder.split("/") if c]:
            here = here["children"].setdefault(component, {"names": [], "children": {}})
        here["names"].append(name)
    return tree


# A cluster per folder, nested as the folders are; a folder with no types of its own and one subfolder is joined to it
# ('ext/gvt/include/gvt/' is one box, not four)
# A cluster per folder, 'id="folder:src/Core/Editor"' - the graph view's name for it (docs/graph-view.md)
def write_folders(tree, label, depth, node_line, out, counter, path=""):
    path = f"{path}/{label}" if path and label else (label or path)
    while label and not tree["names"] and (len(tree["children"]) == 1):
        component, tree = next(iter(tree["children"].items()))
        label = f"{label}/{component}"
        path = f"{path}/{component}"
    indent = "  " * depth
    if label:
        counter[0] += 1
        out.write(f'{indent}subgraph cluster_{counter[0]} {{ id={dot_id("folder:" + path)}; class="folder"; '
                  f'label="{label}/"; fontsize=10; fontcolor="#666666"; style="dashed"; color="#bbbbbb";\n')
    for name in tree["names"]:
        out.write(f"{indent}  {node_line(name)}\n")
    for component, subtree in sorted(tree["children"].items()):
        write_folders(subtree, component, depth + 1, node_line, out, counter, path)
    if label:
        out.write(f"{indent}}}\n")


# The picture from DOT text through Graphviz's dot. Some graphs dot can't rank - clusters and the loose lines
# (constraint=false) with labels together: 'trouble in init_rank' (Graphviz 16). Tried again without newrank=true
# (cluster by cluster), then with the loose lines' labels as xlabels - placed after the layout, so not ranked (the
# raytracer's feature picture failed both ways before); each said so. Any other failure is the tool's error.
def run_dot(dot_text, fmt, output, tool):
    run = subprocess.run(["dot", f"-T{fmt}", "-o", output], input=dot_text, text=True, capture_output=True)
    if run.returncode == 0:
        return
    first = (run.stderr.strip().splitlines() or ["?"])[0]
    retries = []
    if "newrank=true" in dot_text:
        retries.append((dot_text.replace("newrank=true; ", ""), "ranked by cluster instead"))
    if "constraint=false" in dot_text:
        retries.append((loose_labels_as_xlabels(dot_text), "the loose lines' labels placed after the layout"))
    for text, how in retries:
        retry = subprocess.run(["dot", f"-T{fmt}", "-o", output], input=text, text=True, capture_output=True)
        if retry.returncode == 0:
            print(f"{tool}: dot couldn't rank it as a whole ({first}) - {how}", file=sys.stderr)
            return
    raise SystemExit(f"{tool}: dot failed: {run.stderr.strip()}")


# 'label="calls 1"' -> 'xlabel="calls 1"' on the lines that don't take part in the ranking (constraint=false)
def loose_labels_as_xlabels(dot_text):
    lines = []
    for line in dot_text.split("\n"):
        if "constraint=false" in line:
            line = re.sub(r'(?<![\w])label="', 'xlabel="', line)
        lines.append(line)
    return "\n".join(lines)


def dot_id(name):
    return '"' + name.replace('"', '\\"') + '"'


def write_dot(model, focus, nodes, edges, hidden_in, hidden_values, a, out):
    title = ", ".join(n.rsplit("::", 1)[-1] for n in sorted(focus)) if len(focus) <= 4 else f"{len(focus)} types"
    if hidden_values:
        shown = sorted(n.rsplit("::", 1)[-1] for n in hidden_values)
        title += "\\nvalue types left out (--values): " + ", ".join(shown[:12]) + (" ..." if len(shown) > 12 else "")
    out.write("digraph typegraph {\n")
    out.write(f'  label="{title}"; labelloc=t; fontname="Helvetica"; fontsize=13;\n')
    out.write('  rankdir=TB; newrank=true; nodesep=0.3; ranksep=0.5;\n')
    out.write('  node [shape=box, style="rounded", fontname="Helvetica", fontsize=11];\n')
    out.write('  edge [fontname="Helvetica", fontsize=9, dir=back];\n')

    def node_line(name):
        record = model.types[name]
        short = name.rsplit("::", 1)[-1]
        if model.is_nested(name):
            short = name.rsplit("::", 2)[-2] + "::" + short
        style = 'style="rounded,filled", fillcolor="#ffe9a8", penwidth=2' if name in focus else ""
        tooltip = f'{record["file"]}:{record["line"]}'
        return f'{dot_id(name)} [label="{short}", tooltip="{tooltip}", {style}];'

    if a.no_clusters:
        for name in sorted(nodes):
            out.write(f"  {node_line(name)}\n")
    else:
        write_folders(folder_tree(model, nodes), "", 1, node_line, out, [0])

    # dot ranks an edge's tail above its head: a base is written as the tail (above its derived types, the hollow
    # triangle at the base's end), a holder as the tail (above what it holds, the diamond at the holder's end)
    for source, target, kind, own in edges:
        if kind == "inherits":
            out.write(f'  {dot_id(target)} -> {dot_id(source)} [dir=back, arrowtail=onormal, color="#3060c0"];\n')
        else:
            # A borrow is mostly a way back (a parent, a host, a listener): drawn, but it doesn't rank
            loose = ", constraint=false" if own == "borrows" else ""
            out.write(f'  {dot_id(source)} -> {dot_id(target)} [dir=both, arrowhead=vee, {OWN_STYLE.get(own, "")}{loose}];\n')
    for name, count in sorted(hidden_in.items()):
        if count:
            more = dot_id(f"more:{name}")
            out.write(f'  {more} [label="+{count} more", shape=plaintext, fontcolor="#888888"];\n')
            out.write(f'  {more} -> {dot_id(name)} [style=dotted, color="#aaaaaa", dir=forward, arrowhead=none];\n')
    if a.externals:
        for source, written, kind, own in sorted(model.externals):
            if source in nodes:
                ext = dot_id(f"ext:{written}")
                out.write(f'  {ext} [label="{written}", shape=box, style="dashed", fontcolor="#888888", color="#bbbbbb"];\n')
                if kind == "inherits":
                    out.write(f'  {ext} -> {dot_id(source)} [dir=back, arrowtail=onormal, color="#9ab"];\n')
                else:
                    out.write(f'  {dot_id(source)} -> {ext} [dir=both, arrowhead=vee, color="#aaaaaa", {OWN_STYLE.get(own, "")}];\n')
    out.write("}\n")


def main():
    ap = argparse.ArgumentParser(description="The classes around a type, as a Graphviz graph (inherits / holds).")
    source = ap.add_mutually_exclusive_group(required=True)
    source.add_argument("--goatedit", help="goatedit executable - runs its --export")
    source.add_argument("--bench", help="gedit-bench executable - runs its --export")
    source.add_argument("--export", help="an export already written (JSON lines), '-' for stdin")
    ap.add_argument("--root", default=".", help="what --goatedit / --bench export (default: the current folder)")
    ap.add_argument("types", nargs="+", help="class / struct names, or folders ending in '/'")
    ap.add_argument("-o", "--output", help="out.png / .svg / .pdf (through dot) or .dot; default: .dot to stdout")
    ap.add_argument("--out", type=int, default=2)
    ap.add_argument("--in", type=int, default=1)
    ap.add_argument("--max-in", type=int, default=8)
    ap.add_argument("--nested", action="store_true")
    ap.add_argument("--values", action="store_true")
    ap.add_argument("--externals", action="store_true")
    ap.add_argument("--no-clusters", action="store_true")
    a = ap.parse_args()

    model = Model(read_export(a))
    focus = set()
    for word in a.types:
        focus.update(model.find(word))
    nodes, edges, hidden_in, hidden_values = neighbourhood(model, focus, a)

    if not a.output or a.output.endswith(".dot"):
        out = open(a.output, "w") if a.output else sys.stdout
        write_dot(model, focus, nodes, edges, hidden_in, hidden_values, a, out)
        if a.output:
            out.close()
    else:
        fmt = PICTURE_FORMATS.get(os.path.splitext(a.output)[1].lower())
        if fmt is None:
            raise SystemExit(f"typegraph: '{a.output}' - write .png, .svg, .pdf or .dot")
        import io
        text = io.StringIO()
        write_dot(model, focus, nodes, edges, hidden_in, hidden_values, a, text)
        run_dot(text.getvalue(), fmt, a.output, "typegraph")
    print(f"typegraph: {len(nodes)} types, {len(edges)} edges", file=sys.stderr)


if __name__ == "__main__":
    try:
        main()
    except FileNotFoundError as error:
        raise SystemExit(f"typegraph: {error}")
