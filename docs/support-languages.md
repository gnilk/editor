# Languages as data - a generic syntax engine, then CMake and Python

Status: phase 1 built and merged (2026-11-13: `DataLanguage`, `LanguageFileSet`, `json.yml`); phase 2 step 1 - CMake - built
2026-11-17 (`cmake.yml`, case folding, generic numbers, `filenames:`); step 2 - Python - built 2026-11-20 (`python.yml`, the
prefix rule); step 3 - Go - built 2026-12-11 (`go.yml`, `gomod.yml`, `after_name:`, hex floats, tab indentation); step 4 -
Java - built 2026-12-21 (`java.yml`, nothing new in the engine); phases 3-4 planned (hitlist #12, #14).

More languages - CMake and Python first - and a way to add one **without recompiling**. A language is one file
(`python.yml`): its name, the extensions it claims, who wrote it and when, and the definitions the tokenizer needs. The
aim is that such a file covers most of what a "keywords, comments, strings, numbers" language needs - the 80% - and the
languages that need more stay in C++.

---

## 1. What exists

**`LangLineTokenizer` is already driven by data - it's just written in C++.** A language's `Initialize()` builds
named **states**, and each state holds:
- **identifier lists:** a token class plus a list of tokens, either whole-word (keywords) or not (operators);
- a **postfix set:** what ends a word;
- **actions per token:** push a state, pop, or push at the end of the line;
- an **EOL action:** e.g. a line comment pops at the end of the line;
- a **regular class:** everything in an `in_string` state is a string;
- optionally, a number matcher and indent scoping.

`JSONLanguage::Initialize` is nothing but such calls - 30 lines that a data file says as well. `MakeBuildLang` is
almost the same.

**What needs code** (so stays C++):
- `CPPLanguage`: its number matcher, the structure scanner, semantic highlighting.
- `MarkdownLanguage` and `YAMLLanguage`: line-anchored post-passes (`OnPostProcessParsedLine`). YAML also has
  `blockScalarScopeIndent` and `GetContinuationColumn`.

**Around a language:**
- `Editor::RegisterLanguage(".json|.js", language)` maps extensions.
- `config.yml` `languages.<name>` holds tab size and similar settings.
- `indent.yml` and `autopairs.yml` hold sections per language, keyed by the same name (`ConfigFromNodeName`).

**Token classes have names** (`LangToken.cpp`: `keyword`, `operator`, `string`, `number`, `line_comment`,
`commented_text`, `preprocessor`, ...). The themes use the same names, so a language file uses the theme's vocabulary.

## 2. The language file

YAML, because yaml-cpp is in, the editor highlights it, and the asset files are YAML already. One file per language.

```yaml
# Assets/Resources/Languages/python.yml
language:
  name: python                  # the identifier: config.yml 'languages.python', indent.yml, '.sl python'
  display: Python
  extensions: [".py", ".pyw"]
  filenames: []                 # exact names, e.g. CMake's 'CMakeLists.txt'
  author: gnilk
  date: 2026-11-11
  version: 1                    # of this file
  line_comment: "#"             # for CommentLine (Cmd+/)
  engine: data                  # 'data': the tokenizer below; 'builtin': a C++ language (2.2)
  inherit: default              # the parent file by name (2.2): everything not set here comes from it
  tabsize: 4                    # the language's convention; config.yml 'languages.python.tabsize' still wins

tokenizer:
  start: main
  states:
    main:
      postfix: "( ) [ ] { } : , . = + - * / % < > ! ~ & | ^ @ # \" '"
      tokens:
        - class: keyword
          whole_word: yes
          words: "def class return if elif else for while in not and or is import from as with try except
                  finally raise pass break continue lambda yield global nonlocal assert del async await"
        - class: known_type
          whole_word: yes
          words: "None True False self cls int str float bool list dict set tuple bytes object"
        - class: operator
          words: "** // == != <= >= -> := += -= *= /= ( ) [ ] { } : , . = + - * / % < > @"
        - { class: line_comment, words: "#", push: in_comment }
        - { class: string, words: '"""', push: in_tq_dq_string }    # one state per quote style, spelt out
        - { class: string, words: "'''", push: in_tq_sq_string }
        - { class: string, words: "\"", push: in_dq_string }
        - { class: string, words: "'", push: in_sq_string }
      numbers: generic           # decimal, hex/octal/binary, float, '_' separators, 'j' suffix
    in_comment:
      regular: commented_text
      eol: pop
    in_dq_string:
      regular: string
      tokens:
        - { class: string, words: "\\\\ \\\"" }               # escapes - before the closing quote
        - { class: string, words: "\"", pop: yes }
    # ... in_sq_string, in_tq_dq_string ('"""' ... '"""', across lines), in_tq_sq_string

indent:                          # what indent.yml holds today; left out, it comes from the parent (2.2)
  indent_after: [":"]
  reindent: no                   # indentation is the syntax, as YAML

# no 'autopairs:' - the parent's pairs apply
```

**Rules the loader enforces, so a file can't trip the known traps:**
- **Longest first:** identifier lists match in order, not longest-first (a known tokenizer trap: `"` before `"""`
  would never let `"""` match). The loader sorts every list longest-first, so the order in the file doesn't matter.
- **Names are checked:** every `class:` must be a known token-class name, and every `push:` must name a state. A bad
  file is rejected as a whole, with `file:line` and the reason (yaml-cpp gives the mark), on the console and in the log.
  A rejected file never half-loads.
- **Each quote style is its own state, spelt out** (decided): `"`, `'`, `"""` and `'''` each push their own state,
  which only its own closer pops. A `"` inside `"""..."""` is then just text. No shorthand: it's four short entries,
  and the file reads as what it does.

### 2.1 Language settings

Switches for the whole language, under `language:` beside the metadata:

| Setting | Default | For |
|---|---|---|
| `case_sensitive` | `yes` | `no`: CMake, SQL, Pascal, Fortran - every whole-word list compares folded |
| `identifier_chars` | letters, digits, `_` | adds characters a word may contain: `$` (PHP/JS variables), `-` (CSS, Lisp), `?`/`!` (Ruby) |
| `escape_char` | `\` | the escape character inside strings: an escaped quote doesn't close the string |
| `nested_comments` | `no` | `yes`: Rust, Swift - `/* /* */ */` counts its depth (a tokenizer addition) |
| `insert_spaces` | `yes` | `no`: indent with tabs - Enter, `{|}`, a typed closer, Tab / Shift+Tab, reformat (Go's gofmt; read since 2026-12-11, `LanguageBase::IsIndentWithTabs`) |

More are added when a language needs them, not ahead of time.

### 2.2 A language file is self-contained (decided 2026-11-11)

**Everything about a language is in its file:** the metadata, the settings, the tokenizer, the indent rules and the
autopairs. No other asset has to know about it.

**Inheritance (decided 2026-11-13, replaces `use_default`):** a file names its parent with `inherit: <name>`, by
language name as keymaps do, and everything it doesn't set comes from the parent.
- **The default is a language file of its own:** `Languages/default.yml` holds the generic indent rules, the generic
  pairs and the default `tabsize` / `indent` / `insert_spaces`. It has no extensions and no tokenizer.
- **More than one level:** a family can share a middle file - `cpp.yml`, `js.yml`, `java.yml` inherit `c_style.yml`,
  which inherits `default`. A brace style (K&R or Allman) is then changed in one place for the whole family.
- **Inherit, not include:** the child's own keys win and the parent fills the gaps. An include would splice text in,
  and which copy wins would depend on where it sits.
- **How a value merges:** a scalar or a map key from the child wins. A **list replaces the parent's list whole**;
  adding to the parent's list takes an explicit form (`<key>+:`, e.g. `pairs+: [...]` - the form is a phase-1 detail).
  This is the language loader's own resolver, not `YAMLMerge`, which merges lists by position (open-bugs #28).
- **Loaded once:** each file is resolved once (its chain folded in) and shared, with a cycle guard - as
  `KeyMappingCache` does for keymaps. A file without `inherit:` is a root (`default.yml` itself).

**Where a setting comes from (decided 2026-11-13):** the language file holds the language's conventions (YAML's
`tabsize: 2`); `config.yml` overrides them. From weakest to strongest:
1. `default.yml`;
2. `config.yml` `languages.default`, laid over `default.yml` itself - so a global `tabsize: 8` reaches every
   language without a convention of its own, and doesn't flatten YAML's 2 (corrected 2026-11-13: "fills what the
   chain left unset" never applied, since `default.yml` sets `tabsize`);
3. each middle file, then the language's own file;
4. `config.yml` `languages.<name>` - user, then project - always wins.

**Built-in languages get a file too:** `cpp.yml`, `markdown.yml`, `yaml.yml` with `engine: builtin`.
- The file gives the metadata, the extensions, the settings, the indent rules and the autopairs.
- The C++ class gives the tokenizer and its hooks; a built-in file has no `tokenizer:` section.
- `engine: builtin` names the class through a small registry in C++ (`"cpp" -> CPPLanguage::Create`). That registry
  is the only hard-coded list left.

**Consequences:**
- `Editor::RegisterLanguage(".cpp|.h|.c|.hpp", ...)` goes: every language is registered from its file, and the
  extensions live in data.
- `indent.yml` and `autopairs.yml` dissolve into the language files: the `generic` sections into `default.yml`,
  the rest into each language's file (`yaml`'s `reindent: no` moves into `yaml.yml`).
- `config.yml`'s `languages:` keeps only the user's overrides: a user's `languages.python.tabsize` still wins over
  the file's `tabsize`.

This is a step of its own (phase 4), after data languages work, so the move doesn't hold them up.

### 2.3 What will fit, realistically

| Fits well | Partly | Not with this engine |
|---|---|---|
| **Formal, regular syntax:** Go, Java, C#, Kotlin, Swift, Rust (minus the next column), Lua, SQL, CMake, TOML/INI, Dockerfile, shell without heredocs | **Python:** f-string `{...}` parts colour as string. **Rust:** a lifetime `'a` vs a char `'a'` needs a look-ahead. **JavaScript/TypeScript:** a regex literal `/x/` vs division needs the previous token; template literals nest `${...}`. **Shell:** heredocs, `$(...)` nesting | **PHP** inside HTML (two languages in one file). **Markdown, YAML structure** (line-anchored - they stay C++). Anything needing a real grammar |

"Partly" means usable highlighting with known wrong spots, written down in the file's header. That's better than
none, and a language can move to C++ (or get a named hook) when the wrong spots hurt.

## 3. The engine - `DataLanguage`

- **`DataLanguage : LanguageBase`.** `Initialize()` walks the parsed definition and makes exactly the
  `GetOrAddState` / `SetIdentifiers` / `GetOrAddAction` / `SetEOLAction` calls a C++ language makes. So there is no
  second tokenizer: same speed, same incremental region reparse, the same open-bugs notes apply.
- **The parse is separate from the build:** `LanguageDefinition` (plain data, from YAML) and `DataLanguage`
  (definition -> tokenizer). The parse is testable from a string, without the asset loader, as `IndentCache`'s
  `LoadFromString` is.
- **Indent and autopairs:** a file's resolved `indent:` / `autopairs:` sections (its chain folded in) are handed to
  `IndentCache` / the autopair config under the language's name, as if they were in `indent.yml`. Until phase 4 a
  section in `indent.yml` / `autopairs.yml` itself wins, so nothing changes for the built-in languages.
- **Registration:** at startup `Editor` loads every `*.yml` in the language directories (section 4) and calls
  `RegisterLanguage` for its extensions and file names.
  - **A built-in C++ language wins** over a data file that claims the same extension, unless the file says
    `override: yes`.
  - A user's file (section 4) wins over a system one of the same `name`.
- **`.ll`** (list languages) shows the metadata: name, extensions, version, author, and where it was loaded from.

## 4. Where language files live

As every asset, with the same layering as config:
1. **System:** `Assets/Resources/Languages/` (installed next to the other assets).
2. **User:** `~/.config/goatedit/languages/`. This is the first target (decided 2026-11-11).
3. **Project, later:** `<root>/.goatedit/languages/`, scanned when the project opens, after the user's - lazily, as
   the rest of a project is. A language file is data only and runs nothing, so unlike the command-running config keys,
   `ProjectConfigPolicy` has no reason to strip it. Not in the first phases.

**Reload:** `.lang_reload` (short `.lr`) re-reads the files and reparses the open documents, so a language can be
written in the editor and tried at once. That is the extensibility the idea is about.

## 5. What the engine needs beyond today's tokenizer

Small additions, each with a C++ language that already benefits or a data language that needs it:

| Addition | For | Notes |
|---|---|---|
| Lists sorted longest-first (at load) | every data file | the loader does it; no tokenizer change |
| **Case-insensitive** whole-word lists | CMake (`add_executable` = `ADD_EXECUTABLE`), SQL | a flag on the list; compare folded |
| A **generic number matcher** | Python, CMake, most languages | decimal, `0x`/`0o`/`0b`, float/exponent, `_` separators, a suffix set from the file. `CPPNumberMatcher` stays C++'s |
| A **prefix rule:** a token that takes the word glued to it | Python decorators `@name`, shell `$VAR`, CMake `${...}` is a push instead | `{ class: macro_identifier, prefix: "@" }` |
| `push_at_eol`, indent-scoped states | already there (YAML) | exposed as `push_at_eol:` and `indent_scoped: yes` (plain indent rule) |
| **`after_name: pop \| <state>`** on a state (2026-12-11) | Go's `func (r *T) Name(`, `type Name` | the first regular word (on no list) takes the state's `regular` class, then the state pops or switches to `<state>`; a word with an action of its own moves the state itself |

**Out of scope for data, on purpose:**
- regular expressions - the tokenizer's speed and its line-at-a-time model;
- post-passes and line-anchored rules (Markdown headings, YAML keys);
- semantic highlighting and the code index;
- heredocs (shell's `<<EOF` needs the terminator remembered);
- the YAML-specific scope function.

A language that needs one of those is a C++ language - or, later, a data file plus a small named hook ("post-pass:
markdown_headings"). That bridge isn't planned.

## 6. The first data languages

**CMake (`cmake.yml`):** `CMakeLists.txt` and `*.cmake`.
- Commands are case-insensitive, so they need the case-insensitive lists. Two lists:
  - `function`: the built-in commands (`add_executable`, `target_link_libraries`, `set`, `if`, `foreach`, ...);
  - `keyword`: the arguments that are keywords (`PUBLIC`, `PRIVATE`, `INTERFACE`, `REQUIRED`, `VERSION`, ...).
- `#` comments, and `#[[ ... ]]` bracket comments across lines.
- `"strings"`, with `${VAR}` inside them as a push (`macro_identifier`), and `$<...>` generator expressions likewise.
- `indent_after: ["("]`.

**Python (`python.yml`):** as sketched in section 2.
- Triple-quoted strings across lines.
- `f"..."` colours as a string, and its `{...}` parts don't (accepted for v1).
- Decorators through the prefix rule.
- `indent_after: [":"]`, `reindent: no`.

**Go (`go.yml`, hitlist #89 - user 2026-12-09: their everyday backend language; a test of the generic engine on a
language it wasn't built from):** `.go`, plus `go.mod` / `go.sum` (`filenames:`, a small file of their own or plain text).
- Keywords (`func`, `go`, `defer`, `chan`, `select`, `range`, `map`, `interface`, `struct`, `type`, ...), the predeclared
  types (`int`..`uint64`, `rune`, `byte`, `error`, `any`, `comparable`) and builtins (`make`, `new`, `len`, `append`,
  `panic`, `recover`, ...), constants `true` / `false` / `nil` / `iota`.
- Strings: `"interpreted"` with escapes; `` `raw` `` across lines with no escapes at all (struct tags are these); runes
  `'x'` / `'
'` / `'é'`.
- Numbers: the generic matcher - `0x` / `0o` / `0b`, `_` separators, hex floats, the `i` imaginary suffix.
- Comments `//` and `/* */` across lines.
- Names: `func Name(`, the method form `func (r *Recv) Name(` - the receiver in parentheses first is the test; `type Name
  struct|interface`; generics `[T any]` / `[K comparable, V any]` must not read as an index.
- Indenting: tabs (gofmt), `indent_after: ["{", "(" ]`; `reindent` as C's.
- Build output: `go build` / `go vet` / `go test` print `path/file.go:12:5: message` - check #52's matchers take it (the
  gcc form, no `error:` word); a `panic` trace (`goroutine 1 [running]:` then `	/path/file.go:42 +0x1d`) is a second matcher,
  as Python's traceback was.
- Later, its own row: Go in the code index (Go to symbol / definition) - a `GoStructureScanner` beside the C++ one, on
  the generic structure engine (`code-index.md`).

*How it fits (decided 2026-12-09): extend the generic engine, no Go parser.* Everything above is data except two
additions to the engine - each a setting any language file can choose, like `numbers:` / `prefix:` / `indent_scoped`:
1. **`after_name: <state> | pop`** on a state: the first regular word takes the state's `regular` class, then the state
   switches (or pops). Today a state only moves on a listed token, never on "the name has been seen". Go's methods need
   it - `func (r *Recv) Name(`: `func` pushes `in_func`; a `(` before the name pushes `in_receiver` (pops at `)`); the
   name gets `function` and `after_name` moves on to a state that ends at `(` / `[`. Likewise `type Name struct|=|int`.
   Python's `def` / `class` can use it too (today they lean on '(' / ':' popping); later `struct X` / `enum X`.
   Hours, with tests (a method, a plain func, `func(` anonymous, a generic `Map[T any](`).
2. **Hex floats in `GenericNumberMatcher`:** `0x1.8p3` / `0x1p-2` - a hex fraction and a `p` exponent. C, Java and Go have
   them; for a language without, `0x1p3` isn't valid code anyway, so no switch. An hour.
Then `go.yml`. Build output: `file.go:12:5:` most likely already matches the gcc form (check); a `panic` trace is a C++
matcher in `BuildOutputParser` like Python's traceback - matchers in language files would be its own, larger change, not
worth it at two.

*Built 2026-12-11 (hitlist #89)* - see §7 step 3.

**And JSON, ported to a data file as the proof:** `json.yml` must tokenize every fixture exactly as `JSONLanguage` does.
Once it does, `JSONLanguage.cpp` can go - the first C++ language replaced by data (done 2026-11-13). `MakeBuildLang` is next, but its
post-pass prints build errors, which is a hook, not data; keep it until that's decided.

## 7. Phases

**Phase 1 - the engine.** Done 2026-11-13, tried in the app (Mac) and built + tested on Linux: `src/Core/Language/Data/`
(`LanguageFileSet`, `LanguageDefinition`, `DataLanguage`), `Assets/Resources/Languages/{default,json}.yml`,
`test_datalanguage`. The append form is `<key>+:`. `JSONLanguage.cpp` and its equality test were deleted
once `json.yml` had been tried in the app.
- `LanguageDefinition` (parse, validate, longest-first, errors with `file:line`) and `DataLanguage` (build the
  tokenizer).
- `inherit:` with its merge rules and a cache (2.2), and `default.yml` - `json.yml` inherits it from the start.
- The system directory and registration.
- `json.yml` equal to `JSONLanguage` on the fixtures.
- `.ll` showing the metadata.

**Phase 2 - CMake and Python.**
- The tokenizer additions they need: case-insensitive lists, the generic number matcher, the prefix rule.
- `cmake.yml` and `python.yml`.
- Their `indent:` / `autopairs:` sections.

Step 1, CMake, done 2026-11-17:
- `case_sensitive: no` on `language:` folds every whole-word list (ASCII, compared without a copy); an entry may say
  `case_sensitive: yes|no` itself - CMake's commands fold, its argument keywords (`PUBLIC`) don't. The entries of one
  class in a state must agree, as with `whole_word`.
- `numbers: generic` or `{ matcher: generic, suffixes: "j J" }` on a state (`GenericNumberMatcher`): `_` separators,
  `0x`/`0o`/`0b`, fraction, exponent, one suffix; a number glued to a word (`64bit`) is no number.
- `filenames:` register (`Editor::GetLanguageForFile`: the exact name first, then the extension) - `CMakeLists.txt`.
- A data file may use `function`, `macro` and `enum_value`. Those are the code index's semantic classes, so the
  names pass (`TextBuffer::ApplySemanticNames`) used to turn them back into `regular`: a language now records the
  classes its own tokenizer gives (`LanguageBase::IsSyntaxSemanticClass`), and the pass leaves those alone.
- `cmake.yml`: control flow `keyword`, commands `function`, argument keywords / `if()` operators / sub-commands
  `known_type`, `ON`/`OFF`/... `enum_value`, `${...}` (nested, in strings) `macro_identifier`, `$<...>`
  `preprocessor`, `#[[ ]]` and `[[ ]]` across lines. Not yet: unquoted `CMAKE_*` variables (a prefix rule could).

Step 2, Python, done 2026-11-20 (`feature/python-language`):
- **The prefix rule:** `{ class: macro_identifier, prefix: "@" }` - `prefix:` in place of `words:`; the token takes the
  name glued to it: letters, digits, `_`, any non-ASCII character, and a `.` between two of them (`@app.route`, not the
  `.` after `@c.`). With no name after it the prefix doesn't match, so `a @ b` is the operator. A prefix can't push or
  pop (its token is never the same string) and isn't `whole_word`; the entries of one class in a state are all prefixes
  or none, as with `whole_word`. In the tokenizer it is `IdentifierList::isPrefix`, matched in the longest-first pass.
- `user_type` is a class a data file may use (as `function` - the code index's class, given by the syntax here).
- `python.yml`: `.py .pyw .pyi`. Keywords; `def` / `class` push a one-word state that colours the name `function` /
  `user_type` and pops at `(` or `:`; built-in types and `self` / `cls` `known_type`; `None` / `True` / `False`
  `enum_value`; built-in functions (`print`, `len`, `range`, `input`, ...) `function`; numbers with `j`; the four quote
  styles with every string prefix (`f`, `r`, `b`, `u`, `t` and pairs, any case) as part of the opening token. `"..."`
  and `'...'` end with their line, closed or not - a missing quote doesn't colour the rest of the file. `indent:`
  `[":", "(", "[", "{"]`, `reindent: no`. Not coloured: an f-string's `{...}`; the soft keywords `match` / `case` /
  `type` (they are names too often - `re.match`).
- **Found:** a word-ender that is no token stops the rest of the line (`GetNextToken` returns an empty token: "stuck").
  In a string state `\` ends a word for the escapes, so `r'\d'` or CMake's `"a\nb"` left the line unparsed after the
  `\`. The fix is in the data - a lone `\` is a token too (`python.yml`, `cmake.yml`); the rule for a file: every
  `postfix` character a state can meet alone needs a token.

Step 3, Go, done 2026-12-11 (hitlist #89):
- **`after_name:`** (§5) in the tokenizer: `State::afterNameAction`, run in `ParseLineWithCurrentState` - so the index fast
  path (`TokenizeText`) and the highlighter agree.
- **Hex floats** in `GenericNumberMatcher`: `0x1.8p3`, `0x1p-2`, `0x.8p1` - the `p` exponent makes one; without it the `.`
  isn't the number's.
- `go.yml`: `func` pushes `in_func` (`regular: function`, `after_name: pop`) - a name ends it; a `(` first pushes
  `in_params` (a receiver, or a literal's parameters; nested for a func-typed parameter, across lines), `{` ends a literal,
  `,` `)` `;` `]` `=` end a func type. `type` pushes `in_type` (`user_type`). Strings: `"..."` ends with its line, `` `raw` ``
  has no escapes and spans lines, runes are `char`. `insert_spaces: no`, the backtick pair added (`pairs+:`).
  `gomod.yml`: `go.mod` / `go.work`.
- **Tab indentation (`insert_spaces: no`)** - read by nothing before: the editor always indented with spaces. Now one
  chokepoint, `Document::IndentText(columns)` (`IndentEngine::IndentText`): the math stays in columns, the whitespace is
  tabs then spaces. Enter, `{|}`, the electric dedent (now compared in columns - with tabs it returned early),
  reformat (its comment shift too), block wrap, Tab / Shift+Tab (a tab before the cursor is one level), indenting a
  selection; `Line::Unindent` takes one leading tab, not `tabSize` of them.
- Tried on Go's own tree (8097 files, 2.7M lines): no line where the tokenizer stops early, braces balance in all but two
  files - both the compiler's syntax-error tests.
- Known wrong spots (in the file's header): a func literal returning a named type colours the type as the name
  (`func() *Node {`) - no look-ahead; the names in a grouped `type ( ... )` stay plain.

Step 4, Java, done 2026-12-21 (hitlist #102) - `java.yml` alone, the engine as Go left it:
- `class` / `interface` / `enum` / `record` and `new` / `extends` / `implements` / `throws` / `permits` push `in_type`
  (`regular: user_type`, `after_name: pop`): the first name is a type. Any operator or brace ends it without one -
  `Foo.class)`, `types = { Object.class }`, `record = 1`. A primitive stays `known_type` (`new int[3]`); a comment before
  the name is skipped.
- Annotations through the prefix rule (`@Override`, `@org.junit.Test`, `macro_identifier`). `"""text blocks"""` span lines
  (a single `"` inside is text, `\"` doesn't close); `"..."` ends with its line; chars are `char`. Numbers: the generic
  matcher with `LlFfDd` suffixes (`0xFFL`, `2.5f`, `1_000`, `0b1010`, hex floats). `/** Javadoc */` is a block comment.
- Tried on Apache Commons Lang (666 files, 225k lines) and Gson (271 files, 60k lines): no line where the tokenizer stops
  early, braces balance everywhere, no file ends inside a string or comment. The first run found `Object.class }` (an
  annotation's value) stopping its line - `in_type` had no `}`; now every operator and brace ends it. Neither tree has a
  text block - the unit tests have them.
- Known wrong spots (in the file's header): a method's name isn't coloured - Java has no keyword before a declaration;
  only the first type of `implements A, B` is a type; a variable named `record` / `permits` colours the next word.
- Not here: the code index (Go to symbol in Java) - its own row when wanted, as #94 is Go's.

**Phase 3 - extensible without recompiling.**
- The user directory (the project directory later).
- `.lang_reload` / `.lr`.
- `override: yes`.
- A short "writing a language file" section in this doc, with the format reference.

**Phase 4 - every language from a file (2.2).**
- `cpp.yml`, `markdown.yml` and `yaml.yml` with `engine: builtin`, and the builtin registry.
- Middle files where a family shares settings (`c_style.yml`).
- `indent.yml` / `autopairs.yml` sections and the extension lists in `Editor` move into the files.
- `config.yml`'s `languages:` keeps only overrides.

## 8. Tests

**`datalang` (new module):**
- **The parser:** a minimal file loads.
- **The validation:**
  - an unknown class, an unknown `push:` state, and a missing `name` are each rejected with the line;
  - a rejected file registers nothing.
- **Longest-first:** a file listing `"` before `"""` still matches `"""`.
- **The JSON port:** `json.yml` and `JSONLanguage` give identical attributes on every line of the JSON fixtures. This
  test proves the engine adds nothing of its own.
- **Python:**
  - a triple-quoted string spans lines and ends at its own closer, not at a `"` inside it;
  - a decorator is `macro_identifier`;
  - `0x_FF`, `1_000.5e-3` and `3j` are numbers;
  - `# comment` after code.
- **CMake:**
  - `ADD_EXECUTABLE` and `add_executable` are both `function`;
  - `${VAR}` inside a string is its own class;
  - `#[[ ... ]]` spans lines.
- **Registration:**
  - a data file's extensions map to it;
  - a built-in wins without `override: yes`;
  - a user file wins over a system file of the same name.

**`indent`:** a data file's `indent:` section is used, and `indent.yml` wins over it.

**The bench:** `gedit-bench` lexer throughput on Python and CMake trees is in the C++ languages' range. A data language
is the same tokenizer, so a slowdown means the definition built something wrong.

## 9. Open for review

1. ~~The default's home?~~ Decided 2026-11-13: `Languages/default.yml`, reached by `inherit: default` (2.2); the
   language file holds its conventions and `config.yml` overrides them. Still open, small: the form for adding to a
   parent's list (`<key>+:` proposed).
2. ~~`push: by_token`?~~ Decided: each quote style is spelt out as its own state.
3. ~~Where indent/autopairs live?~~ Decided: in the language file, with `use_default` (2.2).
4. ~~Retiring `JSONLanguage.cpp`?~~ Decided: yes, once `json.yml` is equal on the fixtures.
5. ~~Project-level language files?~~ Decided: user-level first; project-level later, scanned lazily when a project
   opens.
6. ~~The file's layout?~~ Accepted as a first try (2026-11-11).
