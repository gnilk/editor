#!/usr/bin/env python3
# Tests for Tools/graphdiff.py as the graph view's document (hitlist #72, docs/graph-view.md): what a type, a row, an edge
# and a folder say they are (id, class), where they link, in the DOT text - and, where Graphviz is installed, that it
# survives into the SVG the editor reads.
# Run: python3 scripts/tests/test_graphdiff.py (or python3 -m unittest discover scripts/tests)
import argparse, io, os, re, shutil, subprocess, sys, unittest
import xml.etree.ElementTree as ElementTree

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "Assets", "Resources", "Tools"))
import graphdiff, structdiff

SVG = "{http://www.w3.org/2000/svg}"
XLINK = "{http://www.w3.org/1999/xlink}"


# An export with a line per thing: {type: {"file": ..., "line": n, "members": {name: (type, line)},
# "methods": {name: line}, "bases": [...]}}
def export(types):
    records = [{"kind": "export", "version": 1, "at": None}]
    for name, spec in types.items():
        file = spec.get("file", "src/Core/a.h")
        records.append({"kind": "symbol", "file": file, "symbol": "class", "name": name, "def": True,
                        "line": spec.get("line", 1)})
        for field, (written, line) in spec.get("members", {}).items():
            records.append({"kind": "symbol", "file": file, "symbol": "member", "name": f"{name}::{field}",
                            "parent": name, "type": written, "def": True, "line": line})
            records.append({"kind": "edge", "file": file, "edge": "holds", "from": name, "to": written, "own": "owns",
                            "line": line})
        for method, line in spec.get("methods", {}).items():
            records.append({"kind": "symbol", "file": file, "symbol": "method", "name": f"{name}::{method}",
                            "parent": name, "def": False, "line": line})
        for base in spec.get("bases", []):
            records.append({"kind": "edge", "file": file, "edge": "inherits", "from": name, "to": base, "line": 1})
    return records


def options(**overrides):
    a = argparse.Namespace(context=0, max=40, rows=8, max_in=6, tests=False, nested=False, methods=True, values=True,
                           no_calls=False, focus=None, view="structure")
    for key, value in overrides.items():
        setattr(a, key, value)
    return a


def dot_text(base, now, **overrides):
    picture = graphdiff.Picture(structdiff.StructDiff(export(base), export(now)), options(**overrides))
    out = io.StringIO()
    picture.write_dot(out)
    return out.getvalue()


# The image-view change, small: Document held a TextBuffer, now a BufferBase it shares with a new FileKind
BASE = {"Document": {"file": "src/Core/Document.h", "line": 10, "members": {"buffer": ("TextBuffer", 12)},
                     "methods": {"LoadData": 14}},
        "TextBuffer": {"file": "src/Core/TextBuffer.h", "line": 5, "members": {"revision": ("int", 7)}}}
NOW = {"Document": {"file": "src/Core/Document.h", "line": 11, "members": {"buffer": ("BufferBase", 13),
                                                                           "kind": ("FileKind", 15)},
                    "methods": {"Load": 17}},
       "BufferBase": {"file": "src/Core/BufferBase.h", "line": 20, "members": {"revision": ("int", 22)}},
       "TextBuffer": {"file": "src/Core/TextBuffer.h", "line": 5, "bases": ["BufferBase"]},
       "FileKind": {"file": "src/Core/Editor/FileKinds.h", "line": 30}}


class DotText(unittest.TestCase):
    def test_the_graph_names_itself(self):
        text = dot_text(BASE, NOW)
        self.assertIn('id="graphdiff"; class="goatedit-graph format-1"', text)

    # Every drawn type: one node with its id, its state as the class, its line as the link
    def test_types(self):
        text = dot_text(BASE, NOW)
        self.assertIn('id="type:Document", class="type changed", href="src/Core/Document.h#L11"', text)
        self.assertIn('id="type:BufferBase", class="type added", href="src/Core/BufferBase.h#L20"', text)
        for name in ("Document", "BufferBase", "TextBuffer", "FileKind"):
            self.assertEqual(text.count(f'id="type:{name}"'), 1, name)

    # A removed type links nowhere - its file is the base's, the work tree may not have that line
    def test_removed_type_has_no_link(self):
        text = dot_text({"Old": {"file": "src/old.h", "line": 3}, "Keep": {"members": {"o": ("Old", 2)}}},
                        {"Keep": {}})
        line = next(l for l in text.splitlines() if 'id="type:Old"' in l)
        self.assertIn('class="type removed"', line)
        self.assertNotIn("href=", line.split("label=")[0])

    # A row links to where its member is declared now; a removed one to nothing of its own
    def test_rows_link_to_their_member(self):
        text = dot_text(BASE, NOW)
        cells = dict(re.findall(r'ID="(row:Document:\d+)"[^>]*?TITLE="([^"]*)"', text))
        links = dict(re.findall(r'ID="(row:Document:\d+)"[^>]*?HREF="([^"]*)"', text))
        by_text = {title: links.get(cell) for cell, title in cells.items()}
        self.assertEqual(by_text["+ kind: FileKind"], "src/Core/Document.h#L15")
        self.assertEqual(by_text["~ buffer: TextBuffer -&gt; BufferBase"], "src/Core/Document.h#L13")
        self.assertEqual(by_text["+ Load()"], "src/Core/Document.h#L17")
        self.assertIsNone(by_text["- LoadData()"])

    # A move row links to the other type
    def test_move_row_links_to_the_other_type(self):
        text = dot_text(BASE, NOW)
        moved = re.search(r'ID="row:TextBuffer:\d+"[^>]*?TITLE="[^"]*to BufferBase: revision[^"]*"[^>]*?HREF="([^"]*)"', text)
        self.assertIsNotNone(moved, text)
        self.assertEqual(moved.group(1), "src/Core/BufferBase.h#L20")

    # The rows cut by --rows are in the '... N more' line's tooltip
    def test_cut_rows_are_in_the_tooltip(self):
        many = {"T": {"members": {f"m{i}": ("int", 10 + i) for i in range(6)}}}
        text = dot_text({"T": {}}, many, rows=3)
        more = re.search(r'TITLE="([^"]*)"[^>]*>(?:<font[^>]*>)?\.\.\. 4 more', text)
        self.assertIsNotNone(more, text)
        self.assertEqual(more.group(1).split("&#10;"), [f"+ m{i}: int" for i in range(2, 6)])

    # An edge says what it is the way it reads - an inherits edge is drawn from the base, its id is from the derived type
    def test_edges(self):
        text = dot_text(BASE, NOW)
        self.assertIn('id="edge:TextBuffer->BufferBase:inherits", class="inherits added"', text)
        self.assertIn('id="edge:Document->BufferBase:holds", class="holds added owns"', text)
        self.assertIn('id="edge:Document->TextBuffer:holds", class="holds removed owns"', text)

    def test_folders(self):
        text = dot_text(BASE, NOW)
        self.assertIn('id="folder:src/Core"; class="folder"', text)
        self.assertIn('id="folder:src/Core/Editor"; class="folder"', text)


# #113: a methods-only type gets a box when a call the change added joins it to a type drawn for its structure
HOOK_BASE = {"Helper": {"methods": {"Old": 3}}, "Api": {"methods": {"Run": 4}}, "Util": {"methods": {"Do": 5}},
             "View": {"methods": {"Draw": 6}}}
HOOK_NOW = {"Helper": {"methods": {"Old": 3, "ShowModal": 4}}, "Api": {"methods": {"Run": 4, "RunMore": 5}},
            "Util": {"methods": {"Do": 5, "DoMore": 6}}, "View": {"methods": {"Draw": 6, "Name": 7}},
            "Modal": {"members": {"rows": ("int", 2)}, "methods": {"Create": 3}}}


def call(source, target, state, *calls):
    change = structdiff.CallChange(source, target, state)
    change.calls = list(calls)
    return change


def hook_picture(calls, **overrides):
    diff = structdiff.StructDiff(export(HOOK_BASE), export(HOOK_NOW))
    diff.calls = calls
    return graphdiff.Picture(diff, options(**{"methods": False, **overrides}))


class Hooks(unittest.TestCase):
    def test_a_call_into_a_new_type_draws_its_caller(self):
        picture = hook_picture([call("Helper", "Modal", "added", "ShowModal -> Create")])
        self.assertIn("Helper", picture.nodes)
        self.assertNotIn("Helper", picture.folded_methods)
        self.assertEqual(picture.state_of("Helper"), "methods")

    def test_a_call_out_of_a_new_type_draws_its_callee(self):
        picture = hook_picture([call("Modal", "Util", "added", "Create -> DoMore")])
        self.assertIn("Util", picture.nodes)

    # A hook unplugged: a call removed into a removed type draws its caller too
    def test_a_removed_call_into_a_removed_type(self):
        diff = structdiff.StructDiff(export({**HOOK_BASE, "Checker": {"members": {"kind": ("int", 2)}}}), export(HOOK_NOW))
        diff.calls = [call("Helper", "Checker", "removed", "Old -> Classify")]
        picture = graphdiff.Picture(diff, options(methods=False))
        self.assertIn("Helper", picture.nodes)

    # One step: joined only to a methods-only type, even a drawn one, it stays a line
    def test_one_step(self):
        picture = hook_picture([call("Helper", "Modal", "added", "ShowModal -> Create"),
                                call("Api", "Helper", "added", "RunMore -> ShowModal")])
        self.assertIn("Helper", picture.nodes)
        self.assertNotIn("Api", picture.nodes)
        self.assertIn("Api", picture.folded_methods)

    # Reaching a singleton is not a link
    def test_instance_only_is_no_link(self):
        picture = hook_picture([call("Modal", "Util", "added", "Create -> Instance")])
        self.assertNotIn("Util", picture.nodes)

    # A call that only moved between the methods of the same two types cancels against its removal
    def test_moved_calls_cancel(self):
        picture = hook_picture([call("Modal", "View", "added", "Create -> Draw"),
                                call("Modal", "View", "removed", "Old -> Draw")])
        self.assertNotIn("View", picture.nodes)
        self.assertEqual(picture.net_calls(), {})
        through = hook_picture([call("Modal", "View", "added", "Create -> Receive -> Draw"),
                                call("Modal", "View", "removed", "Old -> Draw")])
        self.assertEqual(through.net_calls(), {})
        kept = hook_picture([call("Modal", "View", "added", "Create -> Draw", "Create -> Name", "Create -> Instance"),
                             call("Modal", "View", "removed", "Old -> Draw")])
        self.assertEqual(kept.net_calls(), {("Modal", "View", "added"): ["Create -> Name"]})
        # Two call sites folded into one helper: the callee is still reached - nothing gone (testrunner e6bf399)
        folded = hook_picture([call("Modal", "View", "added", "Report -> Draw"),
                               call("Modal", "View", "removed", "Main -> Draw", "Exit -> Draw")])
        self.assertEqual(folded.net_calls(), {})

    # The calls line between them, and --methods still draws them all
    def test_calls_line_and_methods_flag(self):
        out = io.StringIO()
        picture = hook_picture([call("Helper", "Modal", "added", "ShowModal -> Create")])
        picture.write_dot(out)
        self.assertIn('id="call:Helper->Modal:added"', out.getvalue())
        everything = hook_picture([], methods=True)
        self.assertTrue({"Helper", "Api", "Util", "View"} <= everything.nodes)

    # The legend names only the kinds the picture has
    def test_legend_only_present_kinds(self):
        text = dot_text({"A": {}}, {"A": {}, "B": {}})
        legend = text[text.index("label=<"):text.index("labelloc")]
        self.assertIn(" added ", legend)
        self.assertNotIn(" changed ", legend)
        self.assertNotIn(" methods only ", legend)


# #114: the feature picture - methods touched, calls, unchanged types only where a call lands
def feature_picture(base, now, calls=(), bodies=None, callers=None, **overrides):
    diff = structdiff.StructDiff(export(base), export(now))
    diff.calls = list(calls)
    for owner, methods in (bodies or {}).items():
        diff.bodies[owner] = {m: None for m in methods}
    a = options(**{"view": "feature", "methods": False, **overrides})
    a.callers = callers or {}
    return graphdiff.Picture(diff, a)


FEATURE_BASE = {"Runner": {"methods": {"Start": 3}}, "Config": {"methods": {"Get": 4}}, "Pipe": {"methods": {"Read": 5}},
                "Log": {}, "Str": {}, "View": {"methods": {"Draw": 6}}, "Base": {}}
FEATURE_NOW = {"Runner": {"methods": {"Start": 3}}, "Config": {"methods": {"Get": 4, "IsTrun": 5}},
               "Pipe": {"methods": {"Read": 5}}, "Log": {}, "Str": {}, "View": {"methods": {"Draw": 6, "Name": 7}, "bases": ["Base"]},
               "Base": {}}


class Feature(unittest.TestCase):
    # tcov Phase 3: a body calls a new method of an unchanged-structure type - both drawn, the call between them
    def test_a_body_calling_a_new_method(self):
        picture = feature_picture(FEATURE_BASE, FEATURE_NOW, [call("Runner", "Config", "added", "Start -> IsTrun")],
                                  bodies={"Runner": ["Start"]})
        self.assertTrue({"Runner", "Config"} <= picture.nodes)
        self.assertEqual(picture.state_of("Runner"), "methods")
        out = io.StringIO()
        picture.write_dot(out)
        self.assertIn("~ Start()", out.getvalue())
        self.assertIn('id="call:Runner->Config:added"', out.getvalue())
        self.assertIn("feature diff", out.getvalue())

    # #116: a '~' row's tooltip has the changed lines - indentation the method shares taken off (a lone brace the diff
    # paired elsewhere doesn't count), blank lines left out, long lines cut, at most BODY_LINES and a count of the rest
    def test_changed_lines_in_the_tooltip(self):
        picture = feature_picture(FEATURE_BASE, FEATURE_BASE, bodies={"Pipe": ["Read"]})
        lines = [("-", "        forward(buf);"), ("+", "        forward(buf, n);"), ("+", ""),
                 ("+", "        if (n > 0) {"), ("+", "            log(" + "x" * 200 + ");"), ("+", "}")]
        more = [("+", f"        step{i}();") for i in range(graphdiff.BODY_LINES)]
        picture.diff.body_lines["Pipe"] = {"Read": lines + more}
        out = io.StringIO()
        picture.write_dot(out)
        title = re.search(r'TITLE="(~ Read\(\)[^"]*)"', out.getvalue()).group(1).split("&#10;")
        added = len(lines) + len(more) - 2                      # less the removed line and the blank one
        self.assertEqual(title[0], f"~ Read(): its body changed - {added} lines added, 1 removed")
        self.assertEqual(title[1:4], ["- forward(buf);", "+ forward(buf, n);", "+ if (n &gt; 0) {"])
        self.assertTrue(title[4].startswith("+     log(xxx") and title[4].endswith("...") and len(title[4]) <= 100)
        self.assertEqual(title[5], "+ }")
        self.assertEqual(title[6], "+ step0();")
        self.assertEqual(len(title), 1 + graphdiff.BODY_LINES + 1)
        self.assertEqual(title[-1], f"... {added + 1 - graphdiff.BODY_LINES} more lines")

    # #117: the root group names the commits compared, so the view can list the ones between - only a full sha
    def test_the_commits_in_the_root_classes(self):
        picture = feature_picture(FEATURE_BASE, FEATURE_NOW)
        picture.diff.base_sha, picture.diff.head_sha = "a" * 40, ""
        out = io.StringIO()
        picture.write_dot(out)
        self.assertIn(f'class="{graphdiff.GRAPH_CLASS} base-{"a" * 40}"', out.getvalue())
        picture.diff.base_sha, picture.diff.head_sha = "a" * 40, "b" * 40
        self.assertEqual(graphdiff.graph_classes(picture.diff), f'{graphdiff.GRAPH_CLASS} base-{"a" * 40} head-{"b" * 40}')
        picture.diff.base_sha = "HEAD; rm"
        self.assertEqual(graphdiff.graph_classes(picture.diff), f'{graphdiff.GRAPH_CLASS} head-{"b" * 40}')

    # An unchanged type a new call reaches is drawn; one many types call is a 'uses' line on the caller
    def test_unchanged_callee_and_helpers(self):
        callers = {"Log": 40, "Str": 3, **{f"T{i}": 1 for i in range(30)}}
        picture = feature_picture(FEATURE_BASE, FEATURE_NOW,
                                  [call("Config", "Str", "added", "IsTrun -> Lower"), call("Config", "Log", "added", "IsTrun -> Write")],
                                  callers=callers)
        self.assertIn("Str", picture.nodes)
        self.assertEqual(picture.state_of("Str"), "context")
        self.assertNotIn("Log", picture.nodes)
        self.assertEqual(picture.uses["Config"], {"Log"})

    # A fix that is one method body: that box, even with nothing joined to it
    def test_one_body_alone_is_drawn(self):
        picture = feature_picture(FEATURE_BASE, FEATURE_BASE, bodies={"Pipe": ["Read"]})
        self.assertEqual(picture.nodes, {"Pipe"})

    # Touched but joined by no call while the picture has more: a line above it
    def test_unlinked_touched_type_is_a_line(self):
        picture = feature_picture(FEATURE_BASE, FEATURE_NOW, [call("Runner", "Config", "added", "Start -> IsTrun")],
                                  bodies={"Runner": ["Start"], "Pipe": ["Read"]})
        self.assertNotIn("Pipe", picture.nodes)
        self.assertIn("Pipe", picture.folded_methods)

    # What a type holds or derives from, unchanged, is the structure picture's
    def test_no_unchanged_structure_edges(self):
        picture = feature_picture(FEATURE_BASE, FEATURE_NOW, [call("View", "Base", "added", "Name -> Id")])
        self.assertEqual(picture.edges[1], {})


# The graph view's Enter (#72 step 4): one type and what is around it
FOCUS_BASE = {"Document": {"members": {"buffer": ("TextBuffer", 12)}},
              "TextBuffer": {}, "Holder": {"members": {"doc": ("Document", 3), "other": ("Far", 4)}},
              "Far": {"members": {"farther": ("Farther", 5)}}, "Farther": {}, "Alone": {}}
FOCUS_NOW = {"Document": {"members": {"buffer": ("TextBuffer", 12), "kind": ("FileKind", 13)}},
             "TextBuffer": {}, "FileKind": {}, "Holder": {"members": {"doc": ("Document", 3), "other": ("Far", 4)}},
             "Far": {"members": {"farther": ("Farther", 5)}}, "Farther": {}, "Alone": {}}


def focus_picture(base, now, focus, context=1):
    a = options(focus=focus, context=context)
    return graphdiff.Picture(structdiff.StructDiff(export(base), export(now)), a)


class Focus(unittest.TestCase):
    # One step: what Document holds (changed or not) and what holds it - not the type further out, not one unrelated
    def test_one_step_around(self):
        picture = focus_picture(FOCUS_BASE, FOCUS_NOW, "Document")
        self.assertEqual(picture.nodes, {"Document", "TextBuffer", "FileKind", "Holder"})

    def test_more_steps_reach_further(self):
        self.assertIn("Far", focus_picture(FOCUS_BASE, FOCUS_NOW, "Document", 2).nodes)
        self.assertIn("Farther", focus_picture(FOCUS_BASE, FOCUS_NOW, "Document", 3).nodes)
        self.assertNotIn("Alone", focus_picture(FOCUS_BASE, FOCUS_NOW, "Document", 3).nodes)

    # Unchanged lines that don't touch the focus aren't drawn - Holder -> Far at two steps
    def test_only_the_focus_unchanged_lines(self):
        picture = focus_picture(FOCUS_BASE, FOCUS_NOW, "Document", 2)
        _, unchanged = picture.edges
        self.assertIn(("Holder", "Document", "holds"), unchanged)
        self.assertNotIn(("Holder", "Far", "holds"), unchanged)
        out = io.StringIO()
        picture.write_dot(out)
        self.assertIn("focus: Document", out.getvalue())

    def test_names(self):
        self.assertEqual(focus_picture({"gedit::A": {}}, {"gedit::A": {}}, "A").focus, "gedit::A")
        with self.assertRaises(SystemExit) as raised:
            focus_picture({"x::A": {}, "y::A": {}}, {"x::A": {}, "y::A": {}}, "A")
        self.assertIn("more than one", str(raised.exception))
        with self.assertRaises(SystemExit):
            focus_picture(FOCUS_BASE, FOCUS_NOW, "Nope")

    # The focused type's lines aren't cut at --rows
    def test_focus_rows_not_cut(self):
        many = {"T": {"members": {f"m{i}": ("int", 10 + i) for i in range(12)}}}
        picture = focus_picture({"T": {}}, many, "T")
        rows = picture.rows(picture.diff.types["T"], "T")
        self.assertEqual(len(rows), 12)


# A real graph (this repo's work tree against fixture/image-view-base, 2026-12-28) that Graphviz 16 can't rank with
# newrank=true ('trouble in init_rank') - the picture is still made, ranked without it
@unittest.skipUnless(shutil.which("dot"), "Graphviz not installed")
class DotFallback(unittest.TestCase):
    def test_init_rank_still_draws(self):
        import tempfile
        path = os.path.join(os.path.dirname(os.path.abspath(__file__)), "fixtures", "init_rank.dot")
        with open(path) as source:
            dot_source = source.read()
        with tempfile.TemporaryDirectory() as folder:
            output = os.path.join(folder, "g.svg")
            graphdiff.write_output(dot_source, output)
            with open(output) as written:
                svg = written.read()
            # Graphviz writes the '-' as '&#45;'
            self.assertIn('class="graph goatedit&#45;graph', svg)
            self.assertIn('<g id="type:', svg)


@unittest.skipUnless(shutil.which("dot"), "Graphviz not installed")
class Svg(unittest.TestCase):
    def setUp(self):
        run = subprocess.run(["dot", "-Tsvg"], input=dot_text(BASE, NOW), text=True, capture_output=True, check=True)
        self.root = ElementTree.fromstring(run.stdout)

    def groups(self):
        return {g.get("id"): g for g in self.root.iter(f"{SVG}g") if g.get("id")}

    def test_the_root_group_is_the_graph(self):
        graph = self.root.find(f"{SVG}g")
        self.assertEqual(graph.get("id"), "graphdiff")
        self.assertIn("goatedit-graph", graph.get("class").split())

    def test_ids_are_unique(self):
        ids = [g.get("id") for g in self.root.iter(f"{SVG}g") if g.get("id")]
        self.assertEqual(len(ids), len(set(ids)))

    # A type: a group with its class, a link; each row a group 'a_row:..' holding its link and a rectangle to hit
    def test_types_and_rows_survive(self):
        groups = self.groups()
        document = groups["type:Document"]
        self.assertEqual(document.get("class").split()[:3], ["node", "type", "changed"])
        rows = [g for id, g in groups.items() if id.startswith("a_row:Document:")]
        self.assertGreaterEqual(len(rows), 4)
        for row in rows:
            anchor = row.find(f"{SVG}a")
            self.assertIsNotNone(anchor.get(f"{XLINK}title"))
            self.assertIsNotNone(anchor.find(f"{SVG}polygon"), "a row cell draws its rectangle")
        titles = {g.find(f"{SVG}a").get(f"{XLINK}title"): g.find(f"{SVG}a").get(f"{XLINK}href") for g in rows}
        self.assertEqual(titles["+ Load()"], "src/Core/Document.h#L17")

    def test_edges_and_folders_survive(self):
        groups = self.groups()
        self.assertIn("inherits", groups["edge:TextBuffer->BufferBase:inherits"].get("class").split())
        self.assertIn("folder", groups["folder:src/Core"].get("class").split())


# Vendored code (a copy of stb in src/ext/stb/) is left out, its folder named; a library under ext/ with a build file of
# its own (the editor's src/ext/gvt) is the project's code. And a C 'typedef struct { ... } name;' the scanner exports
# without a name draws nothing (the raytracer's stb_image.h: Graphviz refused an empty title).
class VendoredAndAnonymous(unittest.TestCase):
    def setUp(self):
        import tempfile
        self.root = tempfile.mkdtemp(prefix="test_graphdiff_vendored_")
        os.makedirs(os.path.join(self.root, "src/ext/own"))
        open(os.path.join(self.root, "src/ext/own/CMakeLists.txt"), "w").close()

    def tearDown(self):
        shutil.rmtree(self.root, ignore_errors=True)

    def picture(self, **overrides):
        now = {"Scene": {"file": "src/Core/Scene.h"}, "stbi_context": {"file": "src/ext/stb/stb_image.h"},
               "stbi_png": {"file": "src/ext/stb/stb_image.h"}, "Grid": {"file": "src/ext/own/Grid.h"}}
        records = export(now) + [{"kind": "symbol", "file": "src/ext/stb/stb_image.h", "symbol": "struct", "name": "",
                                  "def": True, "line": 9}]
        picture = graphdiff.Picture(structdiff.StructDiff(export({}), records), options(root=self.root, **overrides))
        out = io.StringIO()
        picture.write_dot(out)
        return picture, out.getvalue()

    def test_vendored_left_out_named(self):
        picture, text = self.picture()
        self.assertEqual(sorted(picture.nodes), ["Grid", "Scene"])
        self.assertEqual(picture.left_out["vendored (--vendored)"], ["src/ext/stb/ (2 types)"])
        self.assertNotIn("<b></b>", text)

    def test_vendored_kept_when_asked(self):
        picture, _ = self.picture(vendored=True)
        self.assertEqual(sorted(picture.nodes), ["Grid", "Scene", "stbi_context", "stbi_png"])


# dot can't rank some graphs with labelled loose lines (testrunner, the raytracer: 'trouble in init_rank'): the last
# retry turns only those lines' labels into xlabels - the ranked lines and the boxes keep theirs
class LooseLabels(unittest.TestCase):
    def test_only_loose_lines(self):
        import typegraph
        text = ('  "A" [label=<<b>A</b>>];\n'
                '  "A" -> "B" [label="calls 1", constraint=false];\n'
                '  "B" -> "C" [label="holds"];\n'
                '  "C" -> "A" [xlabel="x", labeltooltip="t", constraint=false];\n')
        out = typegraph.loose_labels_as_xlabels(text).split("\n")
        self.assertEqual(out[0], '  "A" [label=<<b>A</b>>];')
        self.assertIn('xlabel="calls 1"', out[1])
        self.assertIn('[label="holds"]', out[2])
        self.assertEqual(out[3], '  "C" -> "A" [xlabel="x", labeltooltip="t", constraint=false];')


if __name__ == "__main__":
    unittest.main()
