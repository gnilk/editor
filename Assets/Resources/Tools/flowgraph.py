#!/usr/bin/env python3
# Flow graph (a probe, hitlist #105): how a call travels between methods - the calls in each body, resolved through
# what the index export knows (members' types, return types, bases), virtual calls fanned out to the overrides, and the
# action an 'if (action == kActionX)' / 'case kActionX' guards a call with. Drawn with Graphviz, methods grouped by class.
# The question it is built for: "how does a click reach OpenPlaceAtClick?" - every path from one method to another.
#
# Usage: flowgraph.py (--goatedit <exe> | --bench <gedit-bench> | --export <file.jsonl>) --root <source root>
#                     (--from <method> [--to <method>] | --to <method>) [--depth N] [-o out.png|.svg|.dot]
#   <method>: 'TerminalView::OpenPlaceAtClick', 'OpenPlaceAtClick' (when unique), 'gedit::RootView::DispatchMouse'
#   --from A --to B   every path from A to B (at most --depth calls long, default 8)
#   --from A          what A reaches, --depth calls deep (default 3)
#   --to B            what reaches B, --depth calls back (default 3)
#   --list <word>     the methods whose name holds <word>, and quit
#
# A probe: a call is found by its name in the text, and resolved only as far as the export allows - a receiver whose
# type isn't known (an untyped local, a template) resolves when one method in the tree has the name, otherwise not at
# all (counted in the title). The edges: solid - a call; dashed - a virtual call reaching an override; dotted - a guess
# by a unique name; bold orange - deferred: the call is in a lambda handed to a poster (PostMessage, a Set*Handler, a
# thread, a timer), labelled 'via <poster>' - it runs later, so the method above it posts rather than calls. A label on
# a plain call - the action that guards it.
import argparse, collections, io, os, re, subprocess, sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import typegraph    # the export's reader and the type model (name lookup as C++ would, from a scope)

FUNCTION_KINDS = {"method", "function"}
KEYWORDS = {"if", "for", "while", "switch", "return", "sizeof", "catch", "static_cast", "dynamic_cast", "const_cast",
            "reinterpret_cast", "decltype", "alignof", "noexcept", "throw", "new", "delete", "assert", "defined",
            "static_assert", "co_return", "co_await", "typeid", "requires", "operator"}
WRAPPERS = re.compile(r"\b(?:std::)?(?:shared_ptr|unique_ptr|weak_ptr|optional|reference_wrapper)\s*<")
# A sequence container as written, its element type the group: 'std::vector<TestFunc::Ref>', 'std::list<Item *>'
SEQUENCE = r"\b(?:std::)?(?:vector|list|deque|set|unordered_set|span|array)\s*<\s*((?:[^<>;(),]|<[^<>]*>)+?)\s*(?:,[^<>]*)?>"
# A map as written, its value type the group: 'std::map<std::string, TestModule::Ref>'
MAP = r"\b(?:std::)?(?:map|unordered_map|multimap)\s*<\s*(?:[^<>;(),]|<[^<>]*>)+,\s*((?:[^<>;(),]|<[^<>]*>)+?)\s*>"
ACTION = re.compile(r"\b(?:kAction|kUIAction)::(k\w+)")
ACTION_GUARD = re.compile(r"(==|case)\s*(?:kAction|kUIAction)::(k\w+)")
GUARD_LINES = 4     # a call this many lines below 'case kActionX:' / '== kActionX' is guarded by it
DEFAULT_DEPTH = {"between": 8, "one": 3}


class Function:
    def __init__(self, owner, short, record):
        self.owner = owner              # the class's qualified name, None for a free function
        self.short = short
        self.records = [record]         # its declaration and definition(s) - overloads are one node
        self.calls = []                 # (callee key, how: 'call' | 'virtual' | 'guess', guard action or None)

    @property
    def key(self):
        return f"{self.owner}::{self.short}" if self.owner else self.short

    def bodies(self):
        return [r for r in self.records if r["def"] and (r["end"] > r["line"] or r["symbol"] == "method")]

    def return_type(self):
        for record in self.records:
            if record.get("type"):
                return record["type"]
        return None


class Flow:
    # read: a file's text by its name in the export (default: from 'root' on disk - structdiff reads a revision's);
    # files: the files whose bodies are scanned for calls (default all)
    def __init__(self, records, root, read=None, files=None):
        self.types = typegraph.Model(records)
        self.root = root
        self.read = read or self.read_file
        self.functions = {}                                 # key -> Function
        self.by_short = collections.defaultdict(list)       # short name -> keys
        self.members = collections.defaultdict(dict)        # class -> member name -> type as written
        self.bases = collections.defaultdict(list)          # class -> its bases (resolved)
        self.derived = collections.defaultdict(list)
        self.unresolved = 0
        for source, target, kind, _ in self.types.edges:
            if kind == "inherits":
                self.bases[source].append(target)
                self.derived[target].append(source)
        for record in records:
            if record.get("kind") != "symbol":
                continue
            if record["symbol"] == "member" and record.get("parent") in self.types.types and record.get("type"):
                self.members[record["parent"]][record["name"].rsplit("::", 1)[-1]] = record["type"]
            elif record["symbol"] in FUNCTION_KINDS:
                self.add_function(record)
        self.texts = {}
        for function in list(self.functions.values()):
            for body in function.bodies():
                if (files is None) or (body["file"] in files):
                    self.scan_body(function, body)

    # 'gedit::TerminalView::OnMouseEvent' (in the class) and 'TerminalView::OnMouseEvent' (out of line, under 'using
    # namespace') are one method: the owner is what the qualifier resolves to
    def add_function(self, record):
        name = record["name"]
        owner, short = (name.rsplit("::", 1) if "::" in name else (None, name))
        if owner is not None:
            # two types of the name ('SDLScreen' - SDL2's and SDL3's): the one in the definition's folder; none there -
            # the name as written
            owner = owner if owner in self.types.types else (self.types.owner_of(owner, record["file"]) or owner)
        if record["symbol"] == "method" and record.get("parent") in self.types.types:
            owner = record["parent"]
        key = f"{owner}::{short}" if owner else short
        if key in self.functions:
            self.functions[key].records.append(record)
        else:
            self.functions[key] = Function(owner, short, record)
            self.by_short[short].append(key)

    # ---- the text ----

    def text_of(self, name):
        if name not in self.texts:
            raw = self.read(name)
            cleaned = clean(raw)
            assert cleaned.count("\n") == raw.count("\n"), f"clean() lost a line in {name}"
            self.texts[name] = cleaned.split("\n")
        return self.texts[name]

    def read_file(self, name):
        try:
            return open(os.path.join(self.root, name), encoding="utf-8", errors="replace").read()
        except OSError:
            return ""

    def scan_body(self, function, record):
        lines = self.text_of(record["file"])
        first, last = record["line"] - 1, record["end"]
        body = "\n".join(lines[first:last])
        if not body:
            return
        locals_ = self.local_types(body, function)
        guards = []         # (line index in the body, action)
        for match in ACTION_GUARD.finditer(body):
            guards.append((body.count("\n", 0, match.start()), match.group(2)))
        deferred = deferred_spans(body)
        for match in re.finditer(r"\b([A-Za-z_]\w*)\s*\(", body):
            short = match.group(1)
            if short in KEYWORDS or short == function.short and body.count("\n", 0, match.start()) == 0:
                continue
            line = body.count("\n", 0, match.start())
            guard = next((action for at, action in reversed(guards) if 0 <= line - at <= GUARD_LINES), None)
            # Inside a lambda handed to a poster: runs later, from wherever the poster keeps it - the edge says by whom
            poster = next((name for begin, end, name in deferred if begin <= match.start() < end), None)
            for callee, how in self.resolve_call(body, match.start(), short, function, locals_):
                if poster:
                    function.calls.append((callee, "deferred", f"via {poster}"))
                else:
                    function.calls.append((callee, how, guard))

    # 'Type name' / 'Type &name' / 'Type::Ref name' / 'auto name = <chain>' - parameters and locals whose type a
    # name in the export gives
    def local_types(self, body, function):
        found = {}
        scope = function.owner or ""
        for match in re.finditer(r"\b([A-Za-z_][\w:]*)(?:\s*<[^<>;()]*>)?(?:::Ref|::Ptr)?(?:\s+[&*]*\s*|\s*[&*]+\s*)([a-z_]\w*)\s*[=;,)({]", body):
            resolved = self.class_of(match.group(1), scope)
            if resolved:
                found[match.group(2)] = resolved
        for match in re.finditer(r"\bauto\s*[&*]*\s*([a-z_]\w*)\s*=\s*([^;]+);", body):
            text = match.group(2).strip()
            if re.fullmatch(r"[\w:.>\-\s]*(\(.*\))?", text) and not text.startswith("[") and "-" not in text.replace("->", ""):
                resolved = self.chain_type(text, len(text), function, found)
                if resolved:
                    found[match.group(1)] = resolved
        # 'for (auto &item : items)' - an element of a sequence a parameter, local or member is ('std::vector<TestFunc::Ref>
        # testFuncs'); a map's element is a pair, left out
        elements = {m.group(2): m.group(1) for m in re.finditer(SEQUENCE + r"\s*[&*]*\s*([a-z_]\w*)\s*[=;,){]", body)}
        for match in re.finditer(r"\bfor\s*\(\s*(?:const\s+)?auto\s*[&*]*\s*([a-z_]\w*)\s*:\s*([A-Za-z_]\w*)\s*(\(|\))", body):
            item, container, is_call = match.group(1), match.group(2), match.group(3) == "("
            if item in found:
                continue
            if is_call:
                written = self.returned_element(function.owner, container)
            else:
                written = elements.get(container) or self.member_element(function.owner, container)
            resolved = self.class_of(written, scope) if written else None
            if resolved:
                found[item] = resolved
        # 'for (auto &[name, module] : modules)' over a map ('std::map<std::string, TestModule::Ref>'): the value's type
        values = {m.group(2): m.group(1) for m in re.finditer(MAP + r"\s*[&*]*\s*([a-z_]\w*)\s*[=;,){]", body)}
        for match in re.finditer(r"\bfor\s*\(\s*(?:const\s+)?auto\s*&*\s*\[\s*\w+\s*,\s*([a-z_]\w*)\s*\]\s*:\s*([A-Za-z_]\w*)\s*\)", body):
            value, container = match.groups()
            written = values.get(container) or self.member_written(function.owner, container, MAP)
            resolved = self.class_of(written, scope) if (written and value not in found) else None
            if resolved:
                found[value] = resolved
        return found

    # The element type of the sequence a call returns ('for (auto &m : SelectModules(all))'): a method of the owner, else
    # a free function of the name
    def returned_element(self, owner, name):
        targets = self.method_targets(owner, name, virtual=False) if owner else []
        key = targets[0][0] if targets else (name if name in self.functions else None)
        written = self.functions[key].return_type() if key else None
        m = re.fullmatch(SEQUENCE + r"\s*", (written or "").replace("const ", "").strip().rstrip("&").strip())
        return m.group(1) if m else None

    # The element type a member sequence is written with ('std::vector<TestFunc::Ref> testFuncs' -> 'TestFunc::Ref'), a
    # map's value type with MAP
    def member_element(self, owner, name):
        return self.member_written(owner, name, SEQUENCE)

    def member_written(self, owner, name, container):
        queue, seen = [owner], set()
        while queue:
            current = queue.pop(0)
            if (current in seen) or (current is None):
                continue
            seen.add(current)
            written = self.members[current].get(name)
            if written:
                m = re.fullmatch(container + r"\s*", written.strip())
                return m.group(1) if m else None
            queue.extend(self.bases[current])
        return None

    # A type as written -> a class: wrappers, '::Ref', pointers and 'const' taken off
    def class_of(self, written, scope):
        if not written:
            return None
        text = WRAPPERS.sub("", written)
        text = re.sub(r"\bconst\b|[&*<>]|\s", "", text)
        text = re.sub(r"::(Ref|Ptr)$", "", text)
        if not text or text in ("auto", "void", "bool", "int"):
            return None
        return self.types.resolve(text, scope) if text not in self.types.types else text

    # Every class a qualifier can stand for - more than one only for an alias defined once per platform
    def classes_of(self, written, scope):
        text = re.sub(r"\bconst\b|[&*<>]|\s", "", WRAPPERS.sub("", written))
        text = re.sub(r"::(Ref|Ptr)$", "", text)
        if text in self.types.types:
            return [text]
        found = self.types.resolve_all(text, scope) if text else []
        return found or ([self.class_of(written, scope)] if self.class_of(written, scope) else [])

    # ---- resolving a call ----

    def resolve_call(self, body, at, short, function, locals_):
        before = body[:at].rstrip()
        if before.endswith("->") or before.endswith("."):
            receiver_end = len(before) - (2 if before.endswith("->") else 1)
            receiver = self.chain_type(before, receiver_end, function, locals_)
            if receiver:
                return self.method_targets(receiver, short)
            return self.guess(short)
        if before.endswith("::"):
            qualifier = re.search(r"([A-Za-z_][\w:]*)::$", before)
            if qualifier:
                # An alias per platform ('ModuleIPCTransport::WaitForData'): the call reaches each platform's method
                targets = []
                for owner in self.classes_of(qualifier.group(1), function.owner or ""):
                    targets += self.method_targets(owner, short, virtual=False)
                if targets:
                    return targets
                key = f"{qualifier.group(1)}::{short}"
                if key in self.functions:
                    return [(key, "call")]
            return self.guess(short)
        if function.owner:
            found = self.method_targets(function.owner, short)
            if found:
                return found
        if short in self.functions:
            return [(short, "call")]
        return self.guess(short)

    # The method on 'owner' or the nearest base that has it; a call through a base also reaches the overrides below
    # it (virtual or not - the export doesn't say, so every same-named method in a derived type counts)
    def method_targets(self, owner, short, virtual=True):
        found = None
        queue, seen = [owner], set()
        while queue:
            name = queue.pop(0)
            if name in seen:
                continue
            seen.add(name)
            if f"{name}::{short}" in self.functions:
                found = f"{name}::{short}"
                break
            queue.extend(self.bases[name])
        if found is None:
            return []
        targets = [(found, "call")]
        if virtual:
            for derived in self.all_derived(owner):
                key = f"{derived}::{short}"
                if key in self.functions:
                    targets.append((key, "virtual"))
        return targets

    def all_derived(self, name):
        out, queue = [], list(self.derived[name])
        while queue:
            current = queue.pop(0)
            if current not in out:
                out.append(current)
                queue.extend(self.derived[current])
        return out

    def guess(self, short):
        keys = self.by_short.get(short, [])
        if len(keys) == 1:
            return [(keys[0], "guess")]
        if keys:
            self.unresolved += 1
        return []

    # The type of the expression that ends at 'end' in 'text': 'a', 'a->b', 'X::Instance()', 'GetY()->z', 'this'
    def chain_type(self, text, end, function, locals_):
        segments = []
        i = end
        while True:
            while i > 0 and text[i - 1] in " \t\n":
                i -= 1
            is_call = False
            if i > 0 and text[i - 1] == ")":
                depth, j = 0, i - 1
                while j >= 0:
                    depth += {")": 1, "(": -1}.get(text[j], 0)
                    if depth == 0:
                        break
                    j -= 1
                i, is_call = j, True
            while i > 0 and text[i - 1] == "]":
                j = text.rfind("[", 0, i - 1)
                if j < 0:
                    return None
                i = j
            # 'GetRootViewAs<RootView>()': the call is the name before the '<', its argument kept - a 'T *' it returns is that
            template_arg = None
            if i > 0 and text[i - 1] == ">":
                j = text.rfind("<", 0, i - 1)
                if j < 0:
                    return None
                template_arg = text[j + 1:i - 1].strip()
                i = j
            m = re.search(r"([A-Za-z_]\w*)$", text[:i])
            if not m:
                return None
            segments.insert(0, (m.group(1), is_call, template_arg))
            i = m.start()
            if text[:i].endswith("->") or text[:i].endswith("."):
                i -= 2 if text[:i].endswith("->") else 1
                continue
            if text[:i].endswith("::"):
                q = re.search(r"([A-Za-z_][\w:]*)::$", text[:i])
                if q:
                    segments.insert(0, ("::" + q.group(1), False, None))
                break
            break
        return self.walk_chain(segments, function, locals_)

    def walk_chain(self, segments, function, locals_):
        scope = function.owner or ""
        current = None
        for index, (name, is_call, template_arg) in enumerate(segments):
            if index == 0:
                if name.startswith("::"):
                    current = self.class_of(name[2:], scope)
                    if current is None:
                        return None
                    continue
                if name == "this":
                    current = function.owner
                elif is_call:
                    targets = self.method_targets(function.owner, name, virtual=False) if function.owner else []
                    key = targets[0][0] if targets else (name if name in self.functions else None)
                    current = self.returned(key, template_arg, scope) if key else None
                elif name in locals_:
                    current = locals_[name]
                else:
                    current = self.member_type(function.owner, name) if function.owner else None
                    if current is None:
                        current = self.class_of(name, scope)
            elif is_call:
                targets = self.method_targets(current, name, virtual=False)
                current = self.returned(targets[0][0], template_arg, current) if targets else None
            else:
                current = self.member_type(current, name)
            if current is None:
                return None
        return current

    # What a call returns, as a class: its return type, or the template argument it was called with when the return
    # type is a bare template parameter ('T *')
    def returned(self, key, template_arg, scope):
        written = self.functions[key].return_type()
        if template_arg and written and re.fullmatch(r"\s*(const\s+)?[A-Z]\s*[&*]*\s*", written):
            return self.class_of(template_arg, scope)
        return self.class_of(written, scope)

    def member_type(self, owner, name):
        queue, seen = [owner], set()
        while queue:
            current = queue.pop(0)
            if current in seen or current is None:
                continue
            seen.add(current)
            written = self.members[current].get(name)
            if written:
                return self.class_of(written, current)
            queue.extend(self.bases[current])
        return None

    # ---- what to draw ----

    def find(self, word):
        if word in self.functions:
            return word
        matches = [k for k in self.functions if k == word or k.endswith("::" + word)]
        if len(matches) == 1:
            return matches[0]
        if not matches:
            raise SystemExit(f"flowgraph: no method '{word}' (--list {word.rsplit('::', 1)[-1]} to look)")
        raise SystemExit(f"flowgraph: '{word}' is ambiguous - " + ", ".join(sorted(matches)))

    def edges_from(self, key):
        return self.functions[key].calls if key in self.functions else []


# A call that keeps a lambda to run later: posted to a run loop, a handler / delegate / callback set, a thread, a timer
POSTERS = re.compile(r"^(Post\w*|Defer\w*|Invoke\w*Later|Set\w*(Handler|Delegate|Callback|Listener)|On\w+|Add\w*(Handler|Listener|Callback)|"
                     r"thread|jthread|async|Start\w*Timer|\w*Timer|Subscribe\w*|RunAsync\w*)$")


# The lambdas in a body passed as an argument to a poster: (begin, end, the poster's name)
def deferred_spans(body):
    spans = []
    for match in re.finditer(r"\[[^\[\]]*\]\s*(\([^()]*(\([^()]*\)[^()]*)*\))?\s*(mutable\s*)?(->\s*[\w:<>&* ]+)?\s*\{", body):
        # the call the lambda is an argument of: the nearest '(' before it that isn't closed
        depth, i = 0, match.start() - 1
        while i >= 0:
            if body[i] == ")":
                depth += 1
            elif body[i] == "(":
                if depth == 0:
                    break
                depth -= 1
            elif body[i] in ";{}" and depth == 0:
                i = -1
                break
            i -= 1
        if i < 0:
            continue
        name = re.search(r"([A-Za-z_]\w*)\s*(<[^<>]*>)?\s*$", body[:i])
        if not name or not POSTERS.match(name.group(1)):
            continue
        depth, j = 0, match.end() - 1
        while j < len(body):
            depth += {"{": 1, "}": -1}.get(body[j], 0)
            if depth == 0:
                break
            j += 1
        spans.append((match.start(), j, name.group(1)))
    return spans


# Comments and string / char literals blanked to spaces - line breaks kept, so a line number stays a line number
def clean(text):
    out = []
    i, n = 0, len(text)
    while i < n:
        c = text[i]
        if text.startswith("//", i):
            j = text.find("\n", i)
            j = n if j < 0 else j
            out.append(" " * (j - i))
            i = j
        elif text.startswith("/*", i):
            j = text.find("*/", i + 2)
            j = n if j < 0 else j + 2
            out.append(re.sub(r"[^\n]", " ", text[i:j]))
            i = j
        elif c in "\"'" and not (c == "'" and i > 0 and text[i - 1].isdigit() and i + 1 < n and text[i + 1].isalnum()):
            # a literal ('1'000' is a digit separator, not one); one left open ends at the line's end, never past it
            j = i + 1
            while j < n and text[j] != c and text[j] != "\n":
                j += 2 if text[j] == "\\" else 1
            j = min(j, n)
            closed = (j < n) and (text[j] == c)
            end = j + (1 if closed else 0)
            out.append(re.sub(r"[^\n]", " ", text[i:end]))
            i = end
        else:
            out.append(c)
            i += 1
    return "".join(out)


def select(flow, a):
    edges = set()
    if a.source and a.target:
        source, target = flow.find(a.source), flow.find(a.target)
        depth = a.depth or DEFAULT_DEPTH["between"]
        forward = reach(flow, source, depth, forward=True)
        backward = reach(flow, target, depth, forward=False)
        nodes = {k for k in forward if k in backward and forward[k] + backward[k] <= depth}
        if target not in nodes:
            nodes = set()
        # Only edges that lead away from the source and towards the target - a cycle among the overrides of a virtual
        # method (every OnAction may forward to every other) would otherwise mesh the picture
        for key in nodes:
            for callee, how, guard in flow.edges_from(key):
                if (callee in nodes) and (forward[key] < forward[callee]) and (backward[callee] < backward[key]):
                    edges.add((key, callee, how, guard))
        return {source, target}, nodes | {source, target}, edges
    start = flow.find(a.source or a.target)
    depth = a.depth or DEFAULT_DEPTH["one"]
    found = reach(flow, start, depth, forward=bool(a.source))
    for key in found:
        for callee, how, guard in flow.edges_from(key):
            # away from the start ('--from'), towards it ('--to') - one step at a time
            if (callee in found) and ((found[callee] == found[key] + 1) if a.source else (found[callee] == found[key] - 1)):
                edges.add((key, callee, how, guard))
    return {start}, set(found), edges


# Breadth first: key -> how many calls from the start
def reach(flow, start, depth, forward):
    callers = None
    if not forward:
        callers = collections.defaultdict(set)
        for key, function in flow.functions.items():
            for callee, _, _ in function.calls:
                callers[callee].add(key)
    found = {start: 0}
    frontier = [start]
    for step in range(1, depth + 1):
        reached = []
        for key in frontier:
            nexts = [c for c, _, _ in flow.edges_from(key)] if forward else callers[key]
            for other in nexts:
                if other not in found:
                    found[other] = step
                    reached.append(other)
        frontier = reached
    return found


def write_dot(flow, focus, nodes, edges, a, out):
    q = lambda s: '"' + s.replace('"', '\\"') + '"'
    title = " -> ".join(x for x in (a.source, a.target) if x) or ""
    if not a.target:
        title += f" (what it reaches, {a.depth or DEFAULT_DEPTH['one']} deep)"
    elif not a.source:
        title += f" (what reaches it, {a.depth or DEFAULT_DEPTH['one']} back)"
    if not edges:
        title += "\\nno path found"
    title += f"\\n{flow.unresolved} calls in the tree not resolved (receiver type unknown, name not unique)"
    out.write("digraph flowgraph {\n")
    out.write(f'  label="{title}"; labelloc=t; fontname="Helvetica"; fontsize=13;\n')
    out.write('  rankdir=LR; nodesep=0.25; ranksep=0.6; compound=true;\n')
    out.write('  node [shape=box, style="rounded", fontname="Helvetica", fontsize=11];\n')
    out.write('  edge [fontname="Helvetica", fontsize=9, color="#333333"];\n')
    by_owner = collections.defaultdict(list)
    for key in sorted(nodes):
        by_owner[flow.functions[key].owner if key in flow.functions else None].append(key)
    for index, (owner, keys) in enumerate(sorted(by_owner.items(), key=lambda kv: kv[0] or "")):
        if owner:
            file = flow.types.types.get(owner, {}).get("file", "?")
            out.write(f'  subgraph cluster_{index} {{ label="{owner.rsplit("::", 1)[-1]}"; tooltip="{file}"; '
                      f'fontsize=11; style="rounded"; color="#8899bb"; fontcolor="#334466";\n')
        for key in keys:
            function = flow.functions[key]
            where = function.bodies()[0] if function.bodies() else function.records[0]
            style = ', style="rounded,filled", fillcolor="#ffe9a8", penwidth=2' if key in focus else ""
            out.write(f'    {q(key)} [label="{function.short}", tooltip="{where["file"]}:{where["line"]}"{style}];\n')
        if owner:
            out.write("  }\n")
    for source, target, how, guard in sorted(edges, key=lambda e: (e[0], e[1], e[2], e[3] or "")):
        attrs = {"call": "", "virtual": ', style=dashed, color="#3060c0"', "guess": ', style=dotted, color="#999999"',
                 "deferred": ', style="bold,dashed", color="#c05000", penwidth=1.5'}[how]
        label = f', label="{guard}", fontcolor="#a04000"' if guard else ""
        out.write(f"  {q(source)} -> {q(target)} [{attrs.lstrip(', ')}{label}];\n".replace("[, ", "["))
    out.write("}\n")


def main():
    ap = argparse.ArgumentParser(description="How calls travel between methods - a probe (hitlist #105).")
    source = ap.add_mutually_exclusive_group(required=True)
    source.add_argument("--goatedit")
    source.add_argument("--bench")
    source.add_argument("--export")
    ap.add_argument("--root", default=".", help="the source root the export's names are relative to")
    ap.add_argument("--from", dest="source")
    ap.add_argument("--to", dest="target")
    ap.add_argument("--depth", type=int)
    ap.add_argument("--list")
    ap.add_argument("-o", "--output")
    a = ap.parse_args()

    records = typegraph.read_export(argparse.Namespace(export=a.export, goatedit=a.goatedit, bench=a.bench, root=a.root))
    flow = Flow(records, a.root)
    if a.list:
        for key in sorted(k for k in flow.functions if a.list.lower() in k.lower()):
            print(key)
        return
    if not (a.source or a.target):
        ap.error("--from and / or --to")
    focus, nodes, edges = select(flow, a)
    text = io.StringIO()
    write_dot(flow, focus, nodes, edges, a, text)
    if not a.output or a.output.endswith(".dot"):
        (open(a.output, "w") if a.output else sys.stdout).write(text.getvalue())
    else:
        fmt = typegraph.PICTURE_FORMATS.get(os.path.splitext(a.output)[1].lower())
        if fmt is None:
            raise SystemExit(f"flowgraph: '{a.output}' - write .png, .svg, .pdf or .dot")
        run = subprocess.run(["dot", f"-T{fmt}", "-o", a.output], input=text.getvalue(), text=True, capture_output=True)
        if run.returncode != 0:
            raise SystemExit(f"flowgraph: dot failed: {run.stderr.strip()}")
    print(f"flowgraph: {len(nodes)} methods, {len(edges)} calls", file=sys.stderr)


if __name__ == "__main__":
    main()
