# The index export (hitlist #74)

The structure the code index sees - symbols and edges per C/C++ file - as **JSON lines, one fact per line**. It is the
"X" of `agentic-features.md` (Status): the editor writes it, a tool (Python first) reads it and makes something (a type-diff,
a Graphviz graph), the editor shows that. Built 2026-12-24 on `feature/index-export`.

```sh
goatedit --skip-user-config --backend headless --export <file-or-folder> [--at <rev>]
gedit-bench --export [--at <rev>] <file-or-folder> ...       # release build, from cmake-build-release/
```

`--dump` takes the same arguments and prints the same structure for a person (aligned columns). The shipped tools read
`--export` (`typegraph.py`, `flowgraph.py`, `archrules.py`, `structdiff.py` - and `typediff.py` / `graphdiff.py` over it).
Both run in `StructureDump` (`src/Core/Index/`): one source collector, two printers.

## What is read

- **The work tree** (no `--at`): the C/C++ files (`.c .cpp .cc .h .hpp`) below the folder, or the one file. What
  `.gitignore` and `workspace.exclude` leave out is left out (`ExclusionRules`, the same rules as the workspace tree and
  the code index) - so build folders and fetched dependencies are not in it. Vendored sources that git tracks
  (`src/ext/`) are; a tool filters them by `file`.
- **A revision** (`--at <rev>`, anything git takes - `HEAD`, `main`, a sha, `HEAD~3`): the files git tracks below the
  folder at that revision, their text from `git show`. Untracked files and unsaved edits are not in it.

Names are relative to the folder given (a file: its own name), `/` separated, sorted. Two runs over the same text give
the same bytes, so two exports `diff` cleanly; line numbers move with edits, so a tool compares by `name`, not by line.

## The records

Every line is one JSON object with a `kind`. Fields with nothing to say are left out (marked *opt.* below).
Lines and columns are **1-based**.

**`export`** - the first line.

| field | |
|---|---|
| `version` | `1` - goes up when a field changes meaning |
| `at` | the revision as given, `null` for the work tree |

**`file`** - one per file, before its symbols and edges.

| field | |
|---|---|
| `file` | name, relative to the root |
| `lines`, `symbols`, `edges` | counts |
| `unclosed_braces`, `first_unclosed` | *opt.* braces left open at the end, and the line the outermost was opened - usually the lexer misread something (`gedit-bench --check`) |
| `stray_close_braces`, `first_stray_close` | *opt.* the same for `}` with nothing open |

**`symbol`** - in source order.

| field | |
|---|---|
| `file` | |
| `symbol` | `namespace` `class` `struct` `union` `enum` `enumerator` `function` `method` `member` `variable` `alias` `macro` |
| `name` | qualified as the scanner sees it: `gedit::Document::SearchFor`. An out-of-line definition `A::f` is a `function` named with its qualifier |
| `parent` | *opt.* the enclosing symbol's `name` in this file |
| `type` | *opt.* as written: a member's or variable's type, a function's return type, what an alias stands for |
| `def` | `true` with a body (or a data member / variable); `false` for a declaration / forward declaration |
| `line`, `col` | where the name is |
| `begin`, `end` | the definition's extent - which lines belong to it (a changed line maps to its symbol) |

**`edge`** - in source order. Names are **as written** (template arguments stripped); resolving `View` to
`gedit::View` is the reader's job, as it is the index's (`code-index.md` §5.2).

| field | |
|---|---|
| `file` | |
| `edge` | `inherits` (class -> base), `holds` (class -> a data member's type), `includes` (file -> path), `using` (file -> `std::vector` of `using std::vector;`), `using namespace` |
| `from` | *opt.* the symbol's qualified name; left out for the file itself (includes, usings) |
| `to` | the target as written |
| `own` | *opt.* `holds` only: `owns` (by value, `unique_ptr`, a container of either), `shares` (`shared_ptr`, `weak_ptr`, a `Ref` alias), `borrows` (raw pointer, reference) |
| `sys` | *opt.* `includes` only: `true` for `<...>` |
| `line` | |

Example (`class Panel : public View { std::unique_ptr<Tab> tab; };` inside `namespace app`):

```json
{"kind":"symbol","file":"src/Panel.h","symbol":"class","name":"app::Panel","parent":"app","def":true,"line":3,"col":11,"begin":3,"end":5}
{"kind":"edge","file":"src/Panel.h","edge":"holds","from":"app::Panel","to":"Tab","own":"owns","line":4}
```

## Not in it (yet)

- **Calls, references, callbacks** - code-index step 6. The class + event-flow graph (#105) needs some of it; what the
  probe misses decides how much.
- **Pure virtuals** (`= 0`) - #71 adds a flag to the scanner and here.
- **Other languages** - only the C/C++ scanner exists.

Cost: `src/` (504 files, 24k records) in 0.7 s with the release bench, ~9 s with a debug `goatedit`.
