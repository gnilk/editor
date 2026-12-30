#!/usr/bin/env python3
# Tests for Tools/structdiff.py (hitlist #69 / #73): two small index exports made here, the diff between them.
# Run: python3 scripts/tests/test_structdiff.py (or python3 -m unittest discover scripts/tests)
import os, sys, unittest

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "Assets", "Resources", "Tools"))
import structdiff


# An export: types as {name: {"members": {field: type}, "methods": [...], "bases": [...], "file": ...,
# "kind": "enum", "values": [...]}}; a nested type's parent is the type its name is in
def export(types):
    records = [{"kind": "export", "version": 1, "at": None}]
    for name, spec in types.items():
        file = spec.get("file", "src/a.h")
        record = {"kind": "symbol", "file": file, "symbol": spec.get("kind", "class"), "name": name, "def": True, "line": 1}
        if name.rsplit("::", 1)[0] in types:
            record["parent"] = name.rsplit("::", 1)[0]
        records.append(record)
        for value in spec.get("values", []):
            records.append({"kind": "symbol", "file": file, "symbol": "enumerator", "name": f"{name}::{value}",
                            "parent": name, "def": True, "line": 2})
        for field, written in spec.get("members", {}).items():
            records.append({"kind": "symbol", "file": file, "symbol": "member", "name": f"{name}::{field}",
                            "parent": name, "type": written, "def": True, "line": 2})
        for method in spec.get("methods", []):
            records.append({"kind": "symbol", "file": file, "symbol": "method", "name": f"{name}::{method}",
                            "parent": name, "def": False, "line": 3})
        for base in spec.get("bases", []):
            records.append({"kind": "edge", "file": file, "edge": "inherits", "from": name, "to": base, "line": 1})
        for field, written in spec.get("members", {}).items():
            records.append({"kind": "edge", "file": file, "edge": "holds", "from": name, "to": written, "own": "owns",
                            "line": 2})
    return records


def diff(base, now):
    return structdiff.StructDiff(export(base), export(now))


def renames(result):
    return sorted((r.old, r.new, r.source, r.target, r.how) for r in result.renames)


class Renames(unittest.TestCase):
    def test_in_one_type(self):
        result = diff({"Buf": {"members": {"bIsReadOnly": "bool", "count": "int"}}},
                      {"Buf": {"members": {"isReadOnly": "bool", "count": "int"}}})
        self.assertEqual(renames(result), [("bIsReadOnly", "isReadOnly", "Buf", "Buf", "renamed")])
        self.assertEqual(result.types["Buf"].members, [("=", "bIsReadOnly -> isReadOnly: bool", None)])

    def test_method(self):
        result = diff({"Mon": {"methods": ["OnFSEvent"]}}, {"Mon": {"methods": ["OnFSEvents"]}})
        self.assertEqual(renames(result), [("OnFSEvent()", "OnFSEvents()", "Mon", "Mon", "renamed")])

    # Renamed on the way into a base - a move, and a rename
    def test_pulled_up(self):
        result = diff({"Text": {"members": {"bIsReadOnly": "bool", "revision": "int"}}},
                      {"Base": {"members": {"isReadOnly": "bool", "revision": "int"}},
                       "Text": {"bases": ["Base"]}})
        self.assertEqual(renames(result), [("bIsReadOnly", "isReadOnly", "Text", "Base", "pulled up")])
        moves = sorted((m.member, m.how) for m in result.moves)
        self.assertEqual(moves, [("bIsReadOnly -> isReadOnly: bool", "pulled up"), ("revision: int", "pulled up")])
        self.assertIn((">", "bIsReadOnly -> isReadOnly: bool", "Base"), result.types["Text"].members)
        self.assertIn(("<", "bIsReadOnly -> isReadOnly: bool", "Text"), result.types["Base"].members)

    # Two types nothing links (no base, no exact move between them): a name alike is a coincidence
    def test_not_between_unrelated_types(self):
        result = diff({"A": {"members": {"bIsOpen": "bool"}}, "B": {}},
                      {"A": {}, "B": {"members": {"isOpen": "bool"}}})
        self.assertEqual(renames(result), [])

    def test_not_the_same_name_with_another_type(self):
        result = diff({"Screen": {"members": {"rows": "int", "cursor": "Point"}}, "Frame": {"members": {"cursor": "Point"}}},
                      {"Screen": {"members": {"cursor": "Point"}}, "Frame": {"members": {"rows": "std::vector<Row>", "cursor": "Point"}}})
        self.assertEqual(renames(result), [])

    def test_not_another_type_unless_the_names_agree(self):
        result = diff({"C": {"members": {"count": "int"}}}, {"C": {"members": {"counter": "long"}}})
        self.assertEqual(renames(result), [])
        result = diff({"C": {"members": {"bIsOpen": "bool"}}}, {"C": {"members": {"isOpen": "int"}}})
        self.assertEqual(renames(result), [("bIsOpen", "isOpen", "C", "C", "renamed")])
        self.assertEqual(result.types["C"].members, [("=", "bIsOpen -> isOpen: int (was bool)", None)])

    # Two equally good candidates: neither is taken
    def test_not_when_ambiguous(self):
        result = diff({"C": {"members": {"width": "int"}}}, {"C": {"members": {"widths": "int", "widthh": "int"}}})
        self.assertEqual(renames(result), [])

    def test_not_names_unalike(self):
        result = diff({"C": {"members": {"left": "int"}}}, {"C": {"members": {"right": "int"}}})
        self.assertEqual(renames(result), [])
        self.assertEqual(sorted(s for s, _, _ in result.types["C"].members), ["+", "-"])


class Moves(unittest.TestCase):
    def test_exact_move_between_unrelated_types(self):
        result = diff({"Ctx": {"members": {"imageTexture": "Tex*"}}, "Cache": {}},
                      {"Ctx": {}, "Cache": {"members": {"imageTexture": "Tex*"}}})
        self.assertEqual([(m.member, m.source, m.target, m.how) for m in result.moves],
                         [("imageTexture: Tex*", "Ctx", "Cache", "moved")])
        self.assertEqual(result.renames, [])

    def test_type_moved_between_files(self):
        result = diff({"A": {"file": "src/old.h"}}, {"A": {"file": "src/new.h"}})
        self.assertEqual(result.types["A"].moved_from, "src/old.h")

    # Two files with a file-local 'Fixture' each, one file added: no move - the old file still defines one
    def test_file_local_types_are_no_move(self):
        base = export({"Fixture": {"file": "utests/test_a.cpp"}})
        now = export({"Fixture": {"file": "utests/test_new.cpp"}}) + \
              [r for r in export({"Fixture": {"file": "utests/test_a.cpp"}}) if r["kind"] != "export"]
        result = structdiff.StructDiff(base, now)
        self.assertNotIn("Fixture", result.types)


class NestedTypeMoves(unittest.TestCase):
    # The image-view change: TextBuffer's state enum, and the member holding it, pulled up into the new base - one
    # move each, no type added / removed, no edge for the holding that moved with them
    def test_pulled_up_with_its_member(self):
        result = diff({"Text": {"members": {"state": "State"}}, "Text::State": {"kind": "enum", "values": ["kEmpty"]}},
                      {"Base": {"members": {"state": "State"}}, "Base::State": {"kind": "enum", "values": ["kEmpty"]},
                       "Text": {"bases": ["Base"]}})
        self.assertEqual(sorted((m.member, m.source, m.target, m.how) for m in result.moves),
                         [("enum State", "Text", "Base", "pulled up"), ("state: State", "Text", "Base", "pulled up")])
        self.assertEqual([m.nested for m in result.moves if m.nested], [("Text::State", "Base::State")])
        self.assertEqual(sorted(n for n, c in result.types.items() if c.state != "changed"), ["Base"])
        self.assertNotIn("Text::State", result.types)
        self.assertNotIn("Base::State", result.types)
        self.assertEqual([(e.source, e.target, e.state) for e in result.edges if e.kind == "holds"], [])
        self.assertIn((">", "enum State", "Base"), result.types["Text"].members)

    # Two types nothing links: moved only when the nested type is the same inside
    def test_between_unrelated_types_only_when_alike(self):
        result = diff({"A": {}, "A::Opts": {"kind": "struct", "members": {"width": "int"}}, "B": {}},
                      {"A": {}, "B": {}, "B::Opts": {"kind": "struct", "members": {"width": "int"}}})
        self.assertEqual([(m.member, m.how) for m in result.moves], [("struct Opts", "moved")])
        result = diff({"A": {}, "A::Opts": {"kind": "struct", "members": {"width": "int"}}, "B": {}},
                      {"A": {}, "B": {}, "B::Opts": {"kind": "struct", "members": {"height": "int"}}})
        self.assertEqual(result.moves, [])
        self.assertEqual(result.types["A::Opts"].state, "removed")

    # Changed on the way: one type, its own rows under the new name
    def test_changed_on_the_way(self):
        result = diff({"Text": {}, "Text::Opts": {"kind": "struct", "members": {"width": "int"}}},
                      {"Base": {}, "Base::Opts": {"kind": "struct", "members": {"width": "int", "height": "int"}},
                       "Text": {"bases": ["Base"]}})
        self.assertEqual([(m.member, m.how) for m in result.moves], [("struct Opts", "pulled up")])
        self.assertEqual(result.types["Base::Opts"].state, "changed")
        self.assertEqual(result.types["Base::Opts"].members, [("+", "height: int", None)])

    # Two candidates: neither is taken
    def test_not_when_ambiguous(self):
        result = diff({"Text": {}, "Text::Opts": {"kind": "struct"}},
                      {"Base": {}, "Base::Opts": {"kind": "struct"}, "Text": {"bases": ["Base"]},
                       "Other": {"bases": ["Base"]}, "Other::Opts": {"kind": "struct"}})
        self.assertEqual(result.moves, [])


# A file's classes, as the scanner would export them: {class: {"members": {name: type}, "bases": [...],
# "bodies": {method: [body lines]}, "methods": [declared only], "returns": {method: type}}} - and its text, each method's body on its own lines
def code(file, classes):
    records, lines = [{"kind": "export", "version": 1, "at": None}], []
    for name, spec in classes.items():
        lines.append(f"class {name} {{")
        records.append({"kind": "symbol", "file": file, "symbol": "class", "name": name, "def": True,
                        "line": len(lines), "end": len(lines)})
        for field, written in spec.get("members", {}).items():
            records.append({"kind": "symbol", "file": file, "symbol": "member", "name": f"{name}::{field}",
                            "parent": name, "type": written, "def": True, "line": len(lines), "end": len(lines)})
            records.append({"kind": "edge", "file": file, "edge": "holds", "from": name, "to": written.rstrip("*"),
                            "own": "borrows", "line": len(lines)})
        for base in spec.get("bases", []):
            records.append({"kind": "edge", "file": file, "edge": "inherits", "from": name, "to": base, "line": 1})
        for method in spec.get("methods", []):
            records.append({"kind": "symbol", "file": file, "symbol": "method", "name": f"{name}::{method}",
                            "parent": name, "type": spec.get("returns", {}).get(method, "void"), "def": False,
                            "line": len(lines), "end": len(lines)})
        for method, body in spec.get("bodies", {}).items():
            lines.append(f"    void {method}() {{")
            first = len(lines)
            lines.extend("        " + line for line in body)
            lines.append("    }")
            records.append({"kind": "symbol", "file": file, "symbol": "method", "name": f"{name}::{method}",
                            "parent": name, "type": "void", "def": True, "line": first, "end": len(lines)})
        lines.append("};")
    return records, "\n".join(lines) + "\n"


def calls(base, now):
    (base_records, base_text), (now_records, now_text) = code("a.h", base), code("a.h", now)
    result = structdiff.StructDiff(base_records, now_records)
    result.compare_calls({"a.h"}, {"a.h": base_text}.get, {"a.h": now_text}.get)
    return sorted((c.source, c.target, c.state, tuple(c.calls)) for c in result.calls)


class Calls(unittest.TestCase):
    # The image-view change: Document's buffer became a BufferBase - its calls go there now
    def test_calls_to_another_type(self):
        result = calls({"TextBuffer": {"methods": ["Load"]},
                        "Document": {"members": {"buffer": "TextBuffer*"}, "bodies": {"LoadData": ["buffer->Load();"]}}},
                       {"BufferBase": {"methods": ["Load"]}, "TextBuffer": {"bases": ["BufferBase"], "methods": ["Load"]},
                        "Document": {"members": {"buffer": "BufferBase*"}, "bodies": {"LoadData": ["buffer->Load();"]}}})
        self.assertEqual(result, [("Document", "BufferBase", "added", ("LoadData -> Load",)),
                                  ("Document", "TextBuffer", "removed", ("LoadData -> Load",))])

    # A method pulled up into a base is called under its name there: no call added or removed
    def test_method_moved_is_no_new_call(self):
        result = calls({"Text": {"methods": ["Revision"]},
                        "Doc": {"members": {"text": "Text*"}, "bodies": {"Check": ["text->Revision();"]}}},
                       {"Base": {"methods": ["Revision"]}, "Text": {"bases": ["Base"]},
                        "Doc": {"members": {"text": "Text*"}, "bodies": {"Check": ["text->Revision();"]}}})
        self.assertEqual(result, [])

    # The same call made now and in a lambda handed to a poster: two calls, one 'via PostMessage'
    def test_deferred_beside_a_plain_call(self):
        result = calls({"Model": {"methods": ["Update"]}, "View": {"members": {"model": "Model*"}}},
                       {"Model": {"methods": ["Update"]},
                        "View": {"members": {"model": "Model*"},
                                 "bodies": {"OnKey": ["model->Update();", "PostMessage([this]() {", "    model->Update();",
                                                      "});"]}}})
        self.assertEqual(result, [("View", "Model", "added", ("OnKey -> Update", "OnKey -> Update (via PostMessage)"))])

    # 'for (auto &f : funcs)' over a member sequence: the element's type is known (testrunner b5d0391 - a guess at the
    # base and a call now was drawn as a call added)
    def test_range_for_over_a_member(self):
        result = calls({"Func": {"methods": ["Run"]}, "Module": {"members": {"funcs": "std::vector<Func::Ref>"}}},
                       {"Func": {"methods": ["Run"]},
                        "Module": {"members": {"funcs": "std::vector<Func::Ref>"},
                                   "bodies": {"Execute": ["for (auto &f : funcs) {", "    f->Run();", "}"]}}})
        self.assertEqual(result, [("Module", "Func", "added", ("Execute -> Run",))])

    # The same loop over a map's values ('auto &[name, f]') and over a call's sequence: nothing added or removed
    def test_loop_forms_are_the_same_calls(self):
        func = {"methods": ["Run"]}
        result = calls({"Func": func,
                        "Module": {"members": {"funcs": "std::map<std::string, Func::Ref>"},
                                   "bodies": {"Execute": ["for (auto &[name, f] : funcs) {", "    f->Run();", "}"]}}},
                       {"Func": func,
                        "Module": {"members": {"funcs": "std::map<std::string, Func::Ref>"},
                                   "methods": ["Selected"], "returns": {"Selected": "std::vector<Func::Ref>"},
                                   "bodies": {"Execute": ["for (auto &f : Selected()) {", "    f->Run();", "}"]}}})
        self.assertEqual(result, [])

    # A call into the caller's own base is a call on itself
    def test_not_into_its_own_base(self):
        result = calls({"Base": {"methods": ["Reset"]}, "Text": {"bases": ["Base"], "bodies": {"Load": ["x();"]}}},
                       {"Base": {"methods": ["Reset"]}, "Text": {"bases": ["Base"], "bodies": {"Load": ["Reset();"]}}})
        self.assertEqual(result, [])


def bodies(base, now):
    (base_records, base_text), (now_records, now_text) = code("a.h", base), code("a.h", now)
    result = structdiff.StructDiff(base_records, now_records)
    result.compare_calls({"a.h"}, {"a.h": base_text}.get, {"a.h": now_text}.get)
    return {owner: dict(methods) for owner, methods in result.bodies.items()}


# featurediff (#114): the methods a change touched the body of - a fix that is only bodies
class Bodies(unittest.TestCase):
    def test_a_line_changed_in_a_body(self):
        result = bodies({"Pipe": {"bodies": {"Read": ["n = read();", "forward(buf);"], "Close": ["close();"]}}},
                        {"Pipe": {"bodies": {"Read": ["n = read();", "forward(buf, n);"], "Close": ["close();"]}}})
        self.assertEqual(list(result), ["Pipe"])
        self.assertEqual(list(result["Pipe"]), ["Read"])
        self.assertEqual(result["Pipe"]["Read"][0], "a.h")

    # A line only removed counts too - it is found in the base's body
    def test_a_line_removed(self):
        result = bodies({"Pipe": {"bodies": {"Read": ["n = read();", "log(n);"]}}},
                        {"Pipe": {"bodies": {"Read": ["n = read();"]}}})
        self.assertEqual(list(result.get("Pipe", {})), ["Read"])

    def test_nothing_changed(self):
        same = {"Pipe": {"bodies": {"Read": ["n = read();"]}}}
        self.assertEqual(bodies(same, same), {})

    # #116: the lines themselves, per method, for the '~' row's tooltip - removed before added, a hunk at a time, only
    # the lines inside that method's body
    def test_the_changed_lines(self):
        base = {"Pipe": {"bodies": {"Read": ["n = read();", "forward(buf);"], "Close": ["close();"]}}}
        now = {"Pipe": {"bodies": {"Read": ["n = read();", "forward(buf, n);", "log(n);"], "Close": ["shut();"]}}}
        (base_records, base_text), (now_records, now_text) = code("a.h", base), code("a.h", now)
        result = structdiff.StructDiff(base_records, now_records)
        result.compare_calls({"a.h"}, {"a.h": base_text}.get, {"a.h": now_text}.get)
        read = [(sign, text.strip()) for sign, text in result.body_lines["Pipe"]["Read"]]
        self.assertEqual(read, [("-", "forward(buf);"), ("+", "forward(buf, n);"), ("+", "log(n);")])
        close = [(sign, text.strip()) for sign, text in result.body_lines["Pipe"]["Close"]]
        self.assertEqual(close, [("-", "close();"), ("+", "shut();")])


# Logic moved out of a method into a file's static helper (testrunner a2113c8): the helper's calls are the method's -
# the call into the decoder only moved, the frame buffer's are new
class CallsThroughFreeFunctions(unittest.TestCase):
    def test_moved_into_a_helper(self):
        header = [{"kind": "export", "version": 1, "at": None},
                  {"kind": "symbol", "file": "a.cpp", "symbol": "class", "name": "Decoder", "def": True, "line": 1, "end": 1},
                  {"kind": "symbol", "file": "a.cpp", "symbol": "method", "name": "Decoder::Process", "parent": "Decoder",
                   "type": "bool", "def": False, "line": 1, "end": 1},
                  {"kind": "symbol", "file": "a.cpp", "symbol": "class", "name": "Buffer", "def": True, "line": 2, "end": 2},
                  {"kind": "symbol", "file": "a.cpp", "symbol": "method", "name": "Buffer::Fill", "parent": "Buffer",
                   "type": "void", "def": False, "line": 2, "end": 2},
                  {"kind": "symbol", "file": "a.cpp", "symbol": "class", "name": "Exec", "def": True, "line": 3, "end": 3}]
        base_text = "class Decoder;\nclass Buffer;\nclass Exec;\nvoid Exec::Run() {\n    Decoder d;\n    d.Process();\n}\n"
        base = header + [{"kind": "symbol", "file": "a.cpp", "symbol": "function", "name": "Exec::Run", "type": "void",
                          "def": True, "line": 4, "end": 7}]
        now_text = ("class Decoder;\nclass Buffer;\nclass Exec;\nstatic void Receive(Buffer &b) {\n    b.Fill();\n"
                    "    Decoder d;\n    d.Process();\n}\nvoid Exec::Run() {\n    Buffer b;\n    Receive(b);\n}\n")
        now = header + [{"kind": "symbol", "file": "a.cpp", "symbol": "function", "name": "Receive", "type": "void",
                         "def": True, "line": 4, "end": 8},
                        {"kind": "symbol", "file": "a.cpp", "symbol": "function", "name": "Exec::Run", "type": "void",
                         "def": True, "line": 9, "end": 12}]
        result = structdiff.StructDiff(base, now)
        result.compare_calls({"a.cpp"}, {"a.cpp": base_text}.get, {"a.cpp": now_text}.get)
        calls = sorted((c.source, c.target, c.state, tuple(c.calls)) for c in result.calls)
        self.assertIn(("Exec", "Buffer", "added", ("Run -> Receive -> Fill",)), calls)
        self.assertIn(("Exec", "Decoder", "added", ("Run -> Receive -> Process",)), calls)
        self.assertIn(("Exec", "Decoder", "removed", ("Run -> Process",)), calls)


# An alias defined once per platform (the scanner reads a whole-line 'using' in the skipped arm too): every type
class PlatformAlias(unittest.TestCase):
    def test_resolve_all(self):
        records = [{"kind": "export", "version": 1, "at": None}]
        for name in ("PipeWin", "FifoUnix", "Other"):
            records.append({"kind": "symbol", "file": "a.h", "symbol": "class", "name": name, "def": True, "line": 1})
        for target in ("PipeWin", "FifoUnix"):
            records.append({"kind": "symbol", "file": "a.cpp", "symbol": "alias", "name": "Transport", "type": target,
                            "def": True, "line": 2})
        records.append({"kind": "symbol", "file": "a.cpp", "symbol": "alias", "name": "One", "type": "Other",
                        "def": True, "line": 3})
        model = structdiff.Model(records)
        self.assertEqual(model.resolve_all("Transport", ""), ["PipeWin", "FifoUnix"])
        self.assertEqual(model.resolve_all("One", ""), ["Other"])
        self.assertEqual(model.resolve_all("Nothing", ""), [])


# One class name, a header per platform (testrunner 2654db4: trun::ProcessImpl in unix/ and win32/): a type per header,
# each out-of-line method the copy in its folder's, the plain name standing for both
class SameNamePerPlatform(unittest.TestCase):
    def records(self):
        records = [{"kind": "export", "version": 1, "at": None},
                   {"kind": "symbol", "file": "src/o.h", "symbol": "class", "name": "trun::Owner", "def": True, "line": 1}]
        for folder in ("unix", "win32"):
            records += [{"kind": "symbol", "file": f"src/{folder}/p.h", "symbol": "class", "name": "trun::Proc",
                         "def": True, "line": 1},
                        {"kind": "symbol", "file": f"src/{folder}/p.h", "symbol": "method", "name": "trun::Proc::Run",
                         "parent": "trun::Proc", "def": False, "line": 2},
                        {"kind": "symbol", "file": f"src/{folder}/p.cpp", "symbol": "function", "name": "Proc::Run",
                         "def": True, "line": 1, "begin": 1, "end": 3}]
        return records

    def test_a_body_changed_on_one_platform(self):
        text = "void Proc::Run() {\n    wait(0);\n}\n"
        base = {"src/unix/p.cpp": text, "src/win32/p.cpp": text}
        now = dict(base, **{"src/win32/p.cpp": text.replace("wait(0)", "wait(10)")})
        result = structdiff.StructDiff(self.records(), self.records())
        result.compare_calls(set(base), base.get, now.get)
        self.assertEqual({owner: dict(methods) for owner, methods in result.bodies.items()},
                         {"trun::Proc [win32]": {"Run": ("src/win32/p.cpp", 1)}})

    def test_both_copies_and_the_plain_name(self):
        result = structdiff.StructDiff(self.records(), self.records())
        self.assertEqual(sorted(result.now.types), ["trun::Owner", "trun::Proc [unix]", "trun::Proc [win32]"])
        self.assertEqual(result.now.resolve_all("Proc", "trun::Owner"), ["trun::Proc [unix]", "trun::Proc [win32]"])

    # One header per name is no split - a file-local class two .cpp files both have neither
    def test_one_header_no_split(self):
        records = self.records()[:5]
        self.assertEqual(structdiff.same_named_types(records), set())


class FunctionsAndIncludes(unittest.TestCase):
    # A free function by its qualified name; an out-of-line method definition ('Doc::Load', the namespace left out in
    # the .cpp) is no free function
    def test_free_functions(self):
        base = export({"gedit::Doc": {}})
        now = export({"gedit::Doc": {}}) + [
            {"kind": "symbol", "file": "src/a.cpp", "symbol": "function", "name": "gedit::Helper", "def": True, "line": 9},
            {"kind": "symbol", "file": "src/a.cpp", "symbol": "function", "name": "Doc::Load", "def": True, "line": 10}]
        result = structdiff.StructDiff(base, now)
        self.assertEqual(result.functions_added, ["gedit::Helper"])
        self.assertEqual(result.functions_removed, [])

    # Two classes of one name (SDL2's and SDL3's): an out-of-line definition is a method of the one in its folder
    def test_out_of_line_method_of_the_class_in_its_folder(self):
        types = {"gedit::SDL2::Ctx": {"file": "src/SDL2/Ctx.h"}, "gedit::SDL3::Ctx": {"file": "src/SDL3/Ctx.h"}}
        now = export(types) + [
            {"kind": "symbol", "file": "src/SDL3/Ctx.cpp", "symbol": "function", "name": "Ctx::Draw", "def": True, "line": 9},
            {"kind": "symbol", "file": "src/Other/x.cpp", "symbol": "function", "name": "Ctx::Stray", "def": True, "line": 9}]
        result = structdiff.StructDiff(export(types), now)
        self.assertEqual(result.functions_added, ["Ctx::Stray"])

    # A folder's includes of project headers named with a folder - not '<...>', not a neighbour 'a.h'
    def test_folder_includes(self):
        def include(file, to, sys=False):
            record = {"kind": "edge", "file": file, "edge": "includes", "to": to, "line": 1}
            if sys:
                record["sys"] = True
            return record
        base = export({}) + [include("src/Views/v.cpp", "Core/Model.h")]
        now = export({}) + [include("src/Views/v.cpp", "Core/Modals/Find.h"), include("src/Views/v.cpp", "sys/types.h", True),
                            include("src/Views/v.cpp", "v.h"), include("main.cpp", "Core/Editor.h")]
        result = structdiff.StructDiff(base, now)
        self.assertEqual(result.includes_added, [("", "Core/Editor.h"), ("src/Views", "Core/Modals/Find.h")])
        self.assertEqual(result.includes_removed, [("src/Views", "Core/Model.h")])


if __name__ == "__main__":
    unittest.main()
