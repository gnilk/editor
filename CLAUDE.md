# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## Project

**GoatEdit** — a personal text/code editor written in C++20. Runs on Linux and macOS. Renders through
an SDL backend. **SDL3 (`gedit::SDL3::*`) on every platform since 2026-12-21 (hitlist #87).** The SDL2
sources (`src/Core/Graphics/SDL2`) are **deprecated** - kept out of the default build for a few builds while SDL3 is
verified on Linux, then removed: don't add to them, a fix goes into SDL3 only. NCurses sources still exist in-tree but are **out of the build** (the stated
direction is a purpose-built modern-terminal backend, eventually able to run over SSH). Embeds a
JavaScript plugin engine (Duktape) for scripting. The primary executable target is `goatedit`.

## Build

CMake 3.28+ is required. Source deps are fetched automatically by CMake (FetchContent) on first configure — no `setup_deps.sh` needed. The SDL backend is SDL3 everywhere: the system's (`libsdl3-dev`, Homebrew), else fetched and built static (`cmake/CMakeDeps.cmake` - Windows, and Linux without the package).

```sh
# Install system deps (Linux only)
sudo apt-get install -y libyaml-cpp-dev libsdl3-dev

# Configure + build — preset form (preferred):
cmake --preset debug                          # configure into cmake-build-debug/
cmake --build --preset debug                  # build goatedit
cmake --build --preset utests                 # build the test library

# Other presets: release, asan (AddressSanitizer)
cmake --preset release && cmake --build --preset release
cmake --preset asan    && cmake --build --preset asan

# Legacy form (still works, same result as --preset debug):
cmake -B ./cmake-build-debug -DCMAKE_BUILD_TYPE=Debug
cmake --build ./cmake-build-debug --config Debug --target goatedit -j
cmake --build ./cmake-build-debug --config Debug --target utests -j
```

`GEDIT_BUILD_SDL2/SDL3` cache variables: SDL2 only with `-DGEDIT_BUILD_SDL3=OFF -DGEDIT_BUILD_SDL2=ON` (prints a deprecation warning). A build dir configured before 2026-12-21 still caches SDL2 - reconfigure it with `-DGEDIT_BUILD_SDL2=OFF -DGEDIT_BUILD_SDL3=ON`. Duktape is pre-processed and vendored in `src/ext/duktape-2.7.0` — it is not fetched.

## Running Tests

Tests use the **trun** (TestRunner v3) framework. The test target builds `utests` as a shared library;
`trun` loads and runs it. **On macOS the library is `libutests.dylib`; on Linux it's `libutests.so`** —
substitute accordingly in the commands below. The editor compiles its test cases against the **v1**
test interface (`TRUN_USE_V1` → `testinterface_v1.h`); that interface exposes per-module
`SetPreCaseCallback` / `SetPostCaseCallback` (signature `void(*)(ITesting *)`), registered from the
module entry fn (e.g. `test_keymapping`) — used to reset global singletons between cases (see
`test_keymapping` clearing `KeyMappingCache`).

**Run the whole library, in parallel** (trun v4 - the installed one): `trun ./libutests.so` runs all ~1000 cases in
about 6 s, each case forked, so one that crashes is isolated and the rest still report. `--sequential` (one process,
in order) is for reading a case's log output in order, or for a case that only fails in parallel - not the default.
**In parallel each module runs in its own fork of trun, at the same time as the others** - so a test must not depend
on another module (its state, or files it left behind), and must not share a fixed name with another module: a temp
folder (name it after the module, e.g. `goatedit_<module>_<case>`), a named event / semaphore / socket, a port. Within a
module the cases still run in order. (2026-11-19: no two modules share a temp folder name.)

**The test environment is `--unit-test`** (passed by `test_main`, `Editor::isUnitTest`): where the tests need the editor
to start differently from a launch, it goes behind that flag - today the working directory stays where trun runs (a
launch outside `$HOME` moves to `$HOME`, which broke every relative fixture in a build dir under `/tmp`). Add to it
rather than working around the editor in a test.

The `-m` (module) and `-t` (test) options both take lists and wildcards; prefix `!` discards a
test/module, and the special token `-` means "everything else". This controls execution order:
`-t case1,case2,-,!case5` runs case1+case2 first, then all others except case5; `-t parse*` runs all
cases starting with `parse`. **Test-case names drop the `test_<module>_` prefix** — e.g. the function
`test_terminalscreen_resize` is selected with `-m terminalscreen -t resize`.

**Always run trun from the build directory (`cmake-build-debug/`)** — test fixtures (`testfiles/`) are resolved relative to the working directory. Assets are not: `test_main` locates `libutests` with `dladdr` and passes `--asset-dir <libdir>/resources`, so tests never pick up an installed copy.

```sh
cd cmake-build-debug && trun ./libutests.so                         # all
cd cmake-build-debug && trun -m textbuffer ./libutests.so           # one module
cd cmake-build-debug && trun -m textbuffer -t insert ./libutests.so # one case
cd cmake-build-debug && trun -l ./libutests.so                     # list
```

Test source files live in `utests/`. Each `test_<module>.cpp` corresponds to one module; `test_main.cpp` initializes the editor singleton for all tests. Test functions are `extern "C"` (or `DLL_EXPORT`) and discovered by exported symbol name — adding a new case is just a new function (+ a forward declaration where the file uses one).

The whole library is expected green (1005 cases on 2026-11-19); the old "verified-green set" module list is gone - a
module left off it (`changemarks`) had gone stale unnoticed.

**Terminal library tests** are a separate trun lib, `gvttests` (`src/ext/gvt`, built on demand):
`cmake --build cmake-build-debug --target gvttests && cd cmake-build-debug && trun ./libgvttests.so`.
Its `oracle` module compares against libvterm and is only built when libvterm is installed (`libvterm-dev` /
`brew install libvterm pkg-config`). Plan: `docs/terminal-vt.md`.

**Benchmarks are not trun cases** - trun links the ASan runtime (see below), which makes every
allocation expensive and skews throughput numbers ~5x. Lexer throughput (code index step 0) is the
release-only executable `gedit-bench` (`utests/bench/codeindex_bench.cpp`): `cmake --preset release &&
cmake --build cmake-build-release --target gedit-bench`, then from `cmake-build-release/`:
`./gedit-bench [file-or-dir ...]` (default `../src`). `./gedit-bench --dump <file-or-dir>` prints what the
C/C++ structure pass (`src/Core/Index/CPPStructureScanner`, code index step 1) finds per file - symbols
(nested, with extents) and edges (inherits / holds+ownership / includes) - the way to judge it on real code.
`./gedit-bench --export [--at <rev>] <file-or-dir>` (and `goatedit --export`) is the same as JSON lines, one fact per line -
the index export tools read (hitlist #74, `docs/index-export.md`); `--at` reads a git revision, the work tree honours `.gitignore`.
`./gedit-bench --index <dir>` indexes a tree and times Go to symbol queries. `./gedit-bench --ignored <dir>` lists
`ExclusionRules`' verdict per path, to hold against `git check-ignore --no-index --stdin`.
`./gedit-bench --edges <name> <root>` asks the relationship queries (bases, derived, holds, held by) from the outside.
`./gedit-bench --chains <dir>` runs Go to definition on every `.` / `->` in a tree (locals included, as the editor reads them) and counts what the types on symbols narrow.
`./gedit-bench --recolour <file> <root>` times a large open file: parse, recolour, the walk after a pause in typing.
`./gedit-bench --check <file-or-dir>` lists files whose braces don't balance at the end (usually a lexer
misread); `./gedit-bench --braces <file>` prints the lexer's brace depth per line to find the line.

`test_timer`/`test_timer_exit` are pre/post module hooks (intentionally empty). The logger (gnklog) is tested in its own repo - the editor has no logger tests.

## Architecture

### Namespace
All code lives in the `gedit` namespace.

### Entry Point
`main.cpp` — selects and initializes the rendering backend, then calls `Editor::Instance().Initialize()` and `Editor::Instance().OpenScreen()`.

### Core Singleton: `Editor` (`src/Core/Editor.h`)
The application singleton. Owns the `Workspace`, active `Document`, `JSPluginEngine`, `Theme`, `KeyMapping`, and `Runloop`. The `Runloop` drives the message pump and dispatches `KeyPressAction` events.

### Data Model
- **`TextBuffer`** (`src/Core/TextBuffer.h`) — file content as a vector of `Line` objects. Handles async background tokenization/parsing.
- **`Line`** (`src/Core/Line.h`) — single line of text stored as `std::u32string` with syntax token attributes.
- **`Document`** (`src/Core/Document.h`) — pairs a `TextBuffer` with cursor position, undo history, and language. (Formerly `EditorModel`.)
- **`Workspace`** (`src/Core/Workspace.h`) — collection of open `Document`s.

### View Hierarchy (`src/Core/UI/Views/` generic + `src/Core/Editor/Views/` editor-specific)
Split into a generic UI toolkit and editor-specific code (see `docs/ui-refactor.md`) —
`src/Core/Views/` and `src/Core/Controllers/` no longer exist. Views form a tree rooted at `RootView`
(`src/Core/UI/Views/`). Generic layout containers: `VStackView`, `HStackView`, `VSplitView`,
`HSplitView` (`src/Core/UI/Views/`). All inherit from `ViewBase` (`src/Core/UI/Views/`) which handles
keypresses via `KeypressAndActionHandler`. Editor-specific concrete views (`src/Core/Editor/Views/`):
- `EditorView` — renders text buffer contents
- `GutterView` — line numbers
- `TerminalView` — embedded shell terminal (uses `forkpty`)
- `WorkspaceView` — file browser panel
- `HexView` — read-only hex projection of a document
- `MessagesView` — the last build's errors / warnings as a lower-panel tab (`view: messages`)

Modals live apart from the views, in their own `Modals/` directories, so a new view is not modelled on
one: `ModalView` (overlay base - own window, deferred close, parented via `SetOverlayParent`, not a
subview) plus the generic `ConfirmModal`, `QueryListModal`, `ListSelectionModal`, `TreeSelectionModal`
in `src/Core/UI/Modals/`; editor-specific `FindModal` in `src/Core/Editor/Modals/`. The modal stack is
hosted by `RootView`. A view may show a modal (`PanelView` asks with a `ConfirmModal`), but no view derives from one -
`scripts/architecture-rules.ini` checks it (`views-are-not-modals`).

Real app layout (`main.cpp`): `RootView > HSplitViewStatus[ upper = VSplitView[ workspace | VStack>HStack>editor ], lower = PanelView[ terminal, ... ] ]` - the lower panel holds terminals in tabs (`PanelView`, a `TabbedView` from `src/Core/UI/Views/` - which owns the tab views, `docs/panel-tabs.md`; tabs from the session, else `panel.tabs`), registered as the `glbTerminalView` top view; its tab row shows only with two or more tabs. "The terminal" in app code is `PanelView::ActiveTerminal()`. **Landscape** (`main.layout`, hitlist #77): the upper part becomes `VSplitView[ VSplitView[workspace | editor] | right PanelView ]` for the tabs whose home is `right` (`panel_right.tabs`), top view `glbTerminalRightView`; `PanelLayout` plans which tab goes where, `PanelHost` owns both panels and switches the layout while running (`.layout`, `auto` from `RootView`'s resize hook - before the tree is laid out - and `.panel move`; tab views are handed over with `TabbedView::TakeTab`, never closed). Views can change parent: `AddView` takes a view from its old parent, the splits release the child they replace. The status line is drawn ON the HSplit splitter row (`HSplitViewStatus::DrawSplitter` at `GetSplitRow() == splitterPos`).

### Controllers (`src/Core/UI/Controllers/` generic + `src/Core/Editor/Controllers/` editor-specific)
Controllers hold input-handling logic decoupled from views:
- `EditController` — text editing actions (`src/Core/Editor/Controllers/`)
- `TerminalController` — terminal/command mode (`src/Core/Editor/Controllers/`)
- `QuickCommandController` — vi-like quick command overlay (`src/Core/Editor/Controllers/`)
- `BaseController` — generic base (`src/Core/UI/Controllers/`)

### Actions & Key Mapping
`kAction` enum (`src/Core/Action.h`) defines editor-owned actions; the shared nav/view-management
subset (`PageUp/Down`, line motion, buffer start/end, view resize/cycle, etc.) lives in a separate
toolkit-owned `kUIAction` enum (`src/Core/UI/Input/UIAction.h`). `EditorAction`/`ActionItem` carry
**both** a `kAction action` and a `kUIAction uiAction` field side by side; a resolved binding sets
exactly one, the other stays at its default `kActionNone`. `KeyMapping` (`src/Core/KeyMapping.h`) maps
key presses → actions (resolving the action name against whichever enum's table it belongs to), loaded
from config YAML. `KeypressAndActionHandler` is a mixin that views/controllers inherit to declare which
actions they handle. Keymaps support `inherit: <parent>` (resolved inside `KeyMapping`, multi-level,
see below).

### Rendering Backends (`src/Core/Graphics/SDL2/`, `src/Core/Graphics/SDL3/`)
Each backend implements `ScreenBase`, `NativeWindow`, and `DrawContext` interfaces. SDL3 is the backend; SDL2 is deprecated (`SDL2/DEPRECATED.md`). NCurses sources exist but are out of the build. `SDLFontManager` uses stb_truetype (`ext/stbttf.h`) for TTF rendering. The editor renders into a character grid: `SDLScreen::ComputeScalingFactors` derives `rows`/`cols` from pixel size and font metrics; views lay out in character cells.

### Language / Syntax Highlighting (`src/Core/Language/`)
`LanguageBase` is the interface. `LangLineTokenizer` uses a stack-based tokenizer configured per-language. Two hooks beyond push/pop: `kPushStateAtEOL` (a header that opens a construct only when it ends the line) and indent-scoped states (`State::SetIndentScoped`, ended at the start of the first non-blank line indented no deeper than the pusher - YAML block scalars; the pop runs before the depth stamp, in both `ParseLine` and `TokenizeText`). Concrete languages: `CPPLanguage`, `MakeBuildLang`, `MarkdownLanguage`, `YAMLLanguage`, `DefaultLanguage`. **Languages as data** (`src/Core/Language/Data/`, `docs/support-languages.md`): `Assets/Resources/Languages/*.yml` (`json.yml` replaced `JSONLanguage`), `inherit: <name>` resolved by `LanguageFileSet` (a list replaces the parent's, `key+:` appends - never `YAMLMerge`), built into the same tokenizer calls by `DataLanguage`; registered in `Editor::RegisterDataLanguages`. Language selection is driven by file extension.

### Plugin / Scripting (`src/Core/JSEngine/`)
Embeds Duktape 2.7.0 (`src/ext/duktape-2.7.0/`). `JSPluginEngine` loads `.js` files from the `resources/Plugins/` directory. JS API wrappers live in `src/Core/JSEngine/Modules/` and expose `DocumentAPI`, `EditorAPI`, `ThemeAPI`, `ViewAPI`, etc. Plugin JS source lives in `src/Plugins/`.

### Configuration (`src/Core/Config/`)
What a project root leaves out has one owner, `ExclusionRules` (`src/Core/FileSystem/`), held by the `ProjectRoot`
and shared with the scanner, monitor and code index: `workspace.exclude` is hard (never touched), `.gitignore` is
soft (dimmed in the tree, a frontier until expanded, skipped by index and monitor). YAML-based config loaded by `Config` singleton. `ConfigNode` provides typed access. `Theme` loads `.theme.yml` files (`Theme::Locate`: user `themes/`, user dir, system `Themes/`, system root); `.theme list` / `.theme use` switch live. Themes made from other editors' (Dark 2026 from VS Code) are generated, never hand-edited: sources in `Assets/ThemeSources/`, our changes in its `overlays/`, `python3 scripts/gen-themes.py --exe <goatedit>` (the `themes_gen` check fails until it is run). Runtime defaults are in `Assets/Resources/config.yml`. System assets are found **relative to the executable**, exactly one directory (`InstallPaths`: `--asset-dir`, `<exedir>/resources`, `<exedir>/../SharedSupport`, `<exedir>/../share/goatedit`, then `$XDG_DATA_DIRS/goatedit`) - never the cwd; see `docs/install-layout.md` (also `scripts/install.sh --user|--system|--uninstall`). A **user config** is merged at startup (`$XDG_CONFIG_HOME/goatedit` = `~/.config/goatedit` on both platforms, preferred/written; legacy `~/.goatedit` still read, with a log warning; `~/.local/share/goatedit` is NOT a user dir - it's the per-user install's system assets), then a **project config** `<root>/.goatedit/config.yml` (root resolved up front by `Editor::ResolveProjectDir`; keys that run commands/code — shell/init/bootstrap in any section, bootstrap scripts, plugin dir, logfile — are stripped by `ProjectConfigPolicy`). A config section can `inherit: <section>` - `ConfigNode::ResolveSection` folds the chain in (leaf wins, maps merge by key, lists are the leaf's); a view is handed its section resolved and never looks one up by name (the terminal: `TerminalController::SetSettings`, from `PanelView` / `panel.tabs`). `--skip-user-config` skips both. `.cfg` (`ConfigAPI`) reads/writes the user/project files; writes go through `ConfigFilePatcher` (in-place text edit, comments preserved, NO yaml-cpp round-trip - yaml-cpp drops all comments). Logger sink is `logsink: filesink` → `~/.local/state/goatedit/goatedit.log` (Linux; macOS `~/Library/Logs/GoatEdit`) (only bootstrap lines reliably land there; SDL/runtime debug logs are flaky — prefer stderr instrumentation or ASan over the logfile when debugging).

### Terminal Emulation (`src/ext/gvt` + `src/Core/TerminalScreen.{h,cpp}`; plan and status `docs/terminal-vt.md`)
The emulation is the standalone **gvt** library (`gnilk::vt`): `Parser` (Williams state machine, streaming - split reads are fine) -> `Terminal` (grid, cursor, pending wrap, scroll region, SGR, alt screen, wide chars, replies) -> `ITerminalHost` callbacks. Tested on its own (`gvttests`, against libvterm). `TerminalScreen` owns a `gvt::Terminal` and keeps the EDITOR's parts: scrollback (fed by `OnRowScrolledOut`), where the last command's output starts, abs-row spine, persistence, and a resolved-colour row cache (`GetRow`; inverse/hidden applied, a wide char's right half is `width 0`, `ch 0`). `TerminalController` is the host: `WriteToPty` (DA/DSR/... replies), `OnSemanticPrompt` (OSC 133;C marks where output starts). The shell runs in a `PtySession` (`src/Core/PtySession.h`, the platform's from `Create()`: `unix/UnixPty` - forkpty; Windows: ConPTY, later). The pty is read on a **separate thread** (`UnixPty::ConsumePty`) that feeds `TerminalScreen` under `TerminalController::screenLock` — **every path that touches the screen (including `Resize`) must hold that lock.** `UnixPty` installs **no signal handlers**: the shell's end is the pty read failing (`EIO`). A shell that ended by itself is told to the controller (`SetExitDelegate`, pty thread): the panel says so and Enter starts a new one (#82) - ask `IsShellEnded` before handing anything to it. A `SIGCHLD` handler fires for *any* child of the editor (`git status` via `Process`) and once stopped the reader on Linux - commands still ran, nothing was shown (`test_process_shellsurvives`).

### Agent integration (`src/Core/Agent/`, hitlist #78, `docs/agent-integration.md`)
`AgentIntegration` is what the editor needs from an AI agent (command lines, transcript folder, a prompt naming its answer
file) - plain data, it runs nothing. `NoAgent` (`none`, the default) answers "nothing"; `ClaudeAgent` (`claude`).
`main.ai_integration` picks one, from the user config only (`ProjectConfigPolicy` strips it: a folder never switches on an
agent - calls cost money). `Editor::GetAgent()` is never null. A new agent: an implementation + a line in
`AgentIntegrations::Create` / `Names`. The **Editor Agent** (the question agent, `.agent start`) is a bottom-panel tab the
editor makes itself (`PanelView::AddEditorAgent`, view kind `editor_agent`): fixed name, a marked label (`tab_editor_agent`),
a banner line above it (`TabbedView::SetTabInfoLine` - outside the terminal, which the agent clears), never saved / moved / the output console. The **User Agent** is a plain terminal tab (`config: ai_agent`) the
editor knows nothing about. **`.ask`** (§6.3): `AgentAsk` (`src/Core/Editor/`, owned by `Editor`) drives one question at
a time - consent modal, starts the agent if needed, pastes the prompt once the tab has settled (`TerminalController::IsSettled`:
`?2004` on + quiet for `main.ai_settle_ms`, and never while the tab has focus), opens the answer; the question itself is plain
data (`AgentQuestion`, a state machine fed `Signals` - tested without a pty). Files: `.goatedit/agent_qa/q_<id>.md` /
`a_<id>.md` (+ what it cost, from the transcript). **Templates** (§6.4): `.ask <name> [args]` runs a template's tools first (`EA: gathering`), their output fills its prompt -
`AgentQuestionTemplate` (`src/Core/Agent/`), Markdown + front matter in `Assets/Resources/Questions/` and the user's
`questions/` (never a project's - they run commands); tools in `Assets/Resources/Tools/` (`why.py`, `typediff.py`) and
the user's `tools/`. `goatedit --dump <file-or-folder>` is the structure scan a tool calls (`StructureDump`). Its checks use a fake `claude`; the real one only through
`checks.py --real-agent real_agent_ask` - automated questions are capped at 25/hour (a ledger), never in the unit tests.

### Platform-Specific
- **The platform layer** (`docs/windows-port.md` §2): headers name no platform, each platform's `.cpp` defines them and CMake
  picks it - `Platform.h` (env, thread names, local time, the exe's path, `FindExecutable`, `WriteFileAtomic`; `unix/PlatformUnix.cpp`),
  `UserDirs` (home, user config / state / log dirs - a pure function of (platform, env), every table tested on any OS),
  `FolderMonitor::Create`, `PtySession::Create`, `Process::Create`, `SystemFonts`. An `#if` only where macOS alone differs, inside the unix file.
- Linux: `src/Core/Linux/LinuxFolderMonitor.cpp`
- macOS: `src/Core/macOS/MacOSFolderMonitor.cpp`, `MacOSSystemFonts.cpp`
- Unix shared: `src/Core/unix/UnixPty.cpp` (the `PtySession`: pty/shell spawning; reads via `amaster` only, pty slave IS the child stdio so `isatty()` is true and auto-colors work)

## Key Conventions

- All types use a `Ref = std::shared_ptr<T>` alias defined inside the class.
- `Logger` from `ext/gnklog` is used throughout; include `"logger.h"`.
- String literals for unicode content use `U"..."` (`char32_t`); `UnicodeHelper` handles conversions.
- `fmt` (fmtlib) is the string formatting library.
- Platform macros: `GEDIT_LINUX`, `GEDIT_MACOS`, `GEDIT_USE_SDL3`, `GEDIT_USE_SDL2`.

## Key bindings

**`Cmd`/`Ctrl` is functionality, `Option`/`Alt` is UI control** (views, sizing, panels, toggles): `CopyPasteModifier`
and `UINavigationModifier` in the keymaps. Decide which one an action is, then pick the modifier from that. macOS owns
many `Cmd+<letter>` combos (`Cmd+H` hides the app), so check before binding. A view's own action goes in that view's
keymap (`workspace_keymap.yml`), not `default_keymap.yml`; a child keymap wins on first match. After changing a binding
or a command, `python3 scripts/gen-keys.py` regenerates `docs/keys.md` (the `keys_doc` check fails until it is).

## Coding Standards

### General
- Always use curly braces for all control flow, even single-line bodies
- C++17/20 standard throughout
- RAII everywhere, no raw owning pointers
- Code reads top-to-bottom: a caller should appear before its callee in the source; entry point first
- Declarations ordered public → protected → private; each visibility its own block
- Types first, functions second, variables last — don't mix functions and variables in the same scope

### Formatting
- 4-space indentation, no tabs; K&R braces (opening brace on the same line); one blank line between methods

### Naming
- PascalCase for classes/structs and methods: `GraphicsDevice`, `InitDevice()`
- UPPER_SNAKE_CASE for constants: `MAX_BUFFER_SIZE`
- camelCase for variables; never an `m_` member prefix; convey intent (`bool isSomething`)
- **Renaming a type renames its references too.** When a type is renamed (e.g. `EditorModel` →
  `Document`), sweep the variables/members/params that hold it so the *name* tracks the type:
  `Document::Ref document; document->XYZ()` — never leave `Document::Ref model; model->XYZ()`. A
  stale variable name reading against its new type is a code smell and looks odd at every use site.

### C++ Specifics
- Prefer `nullptr` over `NULL`; `auto` only when the type is obvious; mark single-arg ctors `explicit`; prefer range-based for

### Test infrastructure / conventions
- **Test fixtures**: `Assets/testfiles/` (contains `ConvertUTF.cpp` — mixed tabs+spaces, a good
  tab-render fixture). Copied to `cmake-build-debug/testfiles/` (NOT `EDITOR_ASSET_DIR` — dev-only,
  not redistributable). `utests` depends on the `testfiles` copy target.
- **Tests assert the SAFETY PROPERTY, not magic numbers** where possible (e.g. "splitter stays in
  `(0, contentExtent)` and both views keep positive extent"; "scrollback stays empty when content
  still fits").
- **Reproduce-before-fix discipline:** for a non-obvious bug, first write a *discriminating* unit test
  that FAILS on the current code (proving the mechanism), then fix and watch it pass.

## Documentation

Docs live under `docs/`. Three are *active references* — check them before touching related code:
- **`open-bugs.md`** — known-wrong code intentionally left unfixed, with cold-start context (read it
  before touching caret/goto-line code or the tokenizer).
- **`hitlist.md`** — the ONE index of planned work, open bugs worth fixing included. New planned work (a design
  note, a "later", a bug to fix) gets a row there when it is written down, wherever the detail lives.
- **`work-log.md`** — short index of completed efforts with the load-bearing decisions; each entry links to its
  deep-dive doc (`ui-refactor.md`, `support-markdown.md`, `session-cache.md`, `cmake-cleanup.md`) for full detail.

---

## Established patterns (reuse these)

- **A lower layer NEVER depends on a higher-level app service — invert via glue + plain
  data/callbacks.** The Graphics backend (`ScreenBase` / `SDL2`+`SDL3` `SDLScreen`) sits **below**
  app-level singletons like `SessionManager`, `Editor`, `Config`. The low layer exposes *plain-data*
  hooks (`SetRequestedWindowGeometry(x,y,w,h)`, a `WindowGeometryChangedHandler` callback of plain
  ints, `GetPrimaryDisplayBounds()` — a genuine graphics concern), and a **glue function in the layer
  that owns initialisation** (`Editor::WireScreenGeometry`, called in `SetupSDL2`/`SetupSDL3` before
  `Open()`) bridges the two — it reads the session, feeds data in, and registers the write-back
  callback. Data flows OUT of the low layer through the callback; nothing app-level flows in. Logic
  that *legitimately* needs a low-layer resource (geometry default + clamp need the display bounds)
  stays in the low layer — that's not an app dependency. Same rule lets the autosave debounce live in
  `SessionManager` with an **injected** `autoSaveHandler` (set by `Editor`) instead of a
  `SessionManager → Editor` dependency. **Smell test: if a `Core/Graphics/*` file `#include`s
  `Core/Session/*` (or `Editor.h`), you've inverted a layer.**
- **Model stays logical, the VIEW translates at draw.** Cursor columns are CHAR INDICES everywhere in
  the model/`Selection` (copy/delete depend on it); anything drawn in screen space (caret, overlays,
  status col) converts via `Line::CharToVisualColumn(x, tabSize)` at render time. Don't push visual
  columns into the model.
- **One model flag, the view picks the render path.** `TerminalScreen` carries a single `isAltScreen`
  flag; `TerminalView::DrawViewContents` branches on it (full-grid vs shell history+input). The model
  never grows two code paths.
- **Two orthogonal flags, not a nested state machine (TerminalController).** `screen.IsAltScreen()`
  (a *model* flag, flipped by ANSI alt-screen escapes) and `doesShellOwnLineEditing` (a *controller*
  flag, set on Tab/ShellCompletion) are independent. `HandleKeyPress` checks them in priority order:
  (1) alt-screen → forward raw to pty, (2) shell-owns-line → forward raw + Ctrl-C escape hatch,
  (3) local edit. Both forward paths share `ForwardKeyPressToShell`.
- **`splitterPos` is the AUTHORITY; child extents are DERIVED from it — never the reverse.** On a
  window resize a child view gets independently relaid-out to fill its parent; adopting that child's
  live size as the new `splitterPos` misreads it as a deliberate splitter drag and ratchets the divider
  into an edge. `*SplitView::ReInitView` keeps `splitterPos`, clamped into the new content area, and
  skips the transient height/width-0 pass during the resize traversal.
- **Clamp/guard at the single chokepoint.** `*SplitView::SetSplitterPos` is the one place all resize
  paths funnel through → clamp there once (`ClampSplitterPos`, `[kMinViewExtent(5), extent-5]`).
- **Split-view action routing:** stack views (`H/VStackView`) delegate all four resize actions up; each
  splitter handles ONE axis and must delegate the OTHER axis up its layout-handler chain (guarded →
  top-level is a no-op). A resize action's effect lives at the nearest enclosing splitter of the
  matching axis, not at the view that received the keystroke.
- **Terminal content is cursor-anchored.** In shell mode the live content is grid rows `[0..cursor.y]`;
  rows below the cursor are blank padding the view never shows. Anything that preserves content across
  a resize must anchor to the cursor (`contentRows = min(gridRows, cursor.y+1)`), not blindly keep the
  bottom N rows.
- **A threaded model's dimension fields must track its buffer.** The old `TerminalScreen` emptied its grid on a
  0x0 resize while the pty thread kept writing - a heap UAF. The cure in the gvt design: the grid is never
  emptied (min 1x1; a degenerate size is ignored), so there is no state where size and buffer disagree.
- **VT parsing/emulation lives in gvt, not the editor.** A terminal behaviour fix goes into `src/ext/gvt` with a
  `gvttests` case (and, where libvterm differs on purpose, a `kScreenDivergences` entry with the reason).
  `TerminalScreen` is never 0x0 underneath: a degenerate `Resize` is ignored and only `Cols()/Rows()` report 0.
- **JS API layer pattern:** to expose a new C++ capability to JS, add the method to `EditorAPI` (or the
  relevant `*API`), mirror it in the `*APIWrapper` (wrapping in the `Wrapper::Ref` type), register it in
  `RegisterModule` via `dukglue_register_method`, and update the `.js` script. `NewDocument` /
  `LoadDocument` are the canonical templates.
- **Keymap loading has ONE owner: `KeyMappingCache` (singleton).** Both `Editor::GetKeyMapping` (a thin
  delegate — Editor doesn't own a keymap map) and inheritance resolution go through it, so each named
  keymap is built **exactly once** and shared by `Ref`. `GetOrLoad(name)` loads
  (`KeyMapping::LoadKeymapConfig`, the single asset-load point, OS-specific `linux`/`macos` lookup),
  builds, resolves the `inherit` chain *through itself*, caches, returns. Cycle-guarded by an
  `inProgress` set. `Clear()` exists for reload / test isolation. KeyMapping has **no** dependency on
  Editor (the cache depends only on KeyMapping + the asset loader).
- **Keymap inheritance: append the resolved parent, don't re-walk.** `KeyMapping::Initialize` parses the
  keymap's own bindings first (so first-match ⇒ child overrides parent), then `ResolveInheritance` takes
  a `ParentResolver` (injected by the cache). With it, the parent is already FULLY resolved (its own
  chain folded in, built once), so we just append the parent's `actionItems` — no chain walk, no
  re-parse. `ActionItem` is immutable post-build, so sharing the `Ref`s across keymaps is safe. The old
  iterative `LoadKeymapConfig`-per-ancestor walk is kept as the **no-resolver fallback** so memory-built
  keymaps (`Initialize(cfgNode)` with no cache — the `FromString` tests) stay hermetic. A keymap is
  valid with **no `actions` of its own** as long as it has `inherit:` (pure-inheritance child, e.g.
  `Linux/workspace_keymap.yml` is just `{ inherit: default_keymap }`). The members are just
  `isInitialized` + `actionItems` — match-time modifier masks live baked into `actionItems`.
- **Clicks that stand for an action are keymap bindings too** (`mouse:` section, `KeyMapping::ActionFromMouse`). A view
  handles the press itself first, then calls `Editor::DispatchMouseBinding(<its keymap>, event)` - it never runs the
  action itself. `mouse:` is per keymap file, not inherited.

## Debugging / verification recipes

- **Architecture rules (`scripts/architecture-rules.ini`):** the layering rules written down here, as data, checked
  over the index export by `Assets/Resources/Tools/archrules.py` - in CI (blocking), and before handing a change over:
  `python3 Assets/Resources/Tools/archrules.py --bench cmake-build-release/gedit-bench --rules scripts/architecture-rules.ini`.
  A new written rule gets a section there; a known break names its open-bugs entry (`known:`) and is reported, not failed.
- **Scripted app checks (`scripts/handtests/checks.py`):** the hitlist's 'To try in the app' items, driven in a pty on
  the ANSI backend (`goatpty.py`: keys in, screen + colours out) in a sandbox HOME - never the user's config or session.
  `python3 scripts/handtests/checks.py --exe cmake-build-debug/goatedit [check ...]`, `--list` for names. Prefer adding a
  check there over a hand step; the SDL backend's own keys and drawing still need the GUI.
- **GUI verification (SDL3 build, real `:0` display):** launch `goatedit` from `cmake-build-debug` with
  `DISPLAY=:0` (the window is X11 by default - `sdl.video_driver`, `Core/Graphics/WindowingVideoDriver.h`; a native
  Wayland window (`video_driver: wayland`) can't be seen by xdotool / xprop / xwd - the `desktop_window` check runs both;
  Budgie exports `SDL_VIDEODRIVER=wayland` to every app, the setting decides over it), record the PID, find the window with `xdotool search --pid <PID>`. **VERIFY THE WINDOW
  IS YOURS BEFORE SENDING ANY INPUT** — `xdotool search --pid` is unreliable and can return another
  app's window. Confirm with `xprop -id <WID> _NET_WM_PID` (must equal your launched PID) and
  `xdotool getwindowname <WID>` (should be `gedit`) before any `key`/`type`. **Check the screen isn't locked
  first** - a locked desktop still reports your window as active (`getactivewindow`), but the keys go to the lock
  screen's password box: `loginctl show-session $(loginctl | awk '/seat0/{print $1; exit}') -p LockedHint` must say
  `no` (KDE also: `qdbus org.freedesktop.ScreenSaver /ScreenSaver GetActive` = `false`), and a capture must show the
  editor, not the lock screen. If locked, stop and tell the user - don't type. Drive with
  `xdotool windowsize <WID> W H` (resize) or `xdotool key --clearmodifiers <keys>`. Capture with
  `xwd -id <WID> -out f.xwd` then `ffmpeg -i f.xwd f.png`. **Kill ONLY your launched PID** — the user
  often has other goatedit/CLion windows open. Key actions: `Alt+s`/`Alt+w` height, `Alt+d`/`Alt+a`
  width, `Alt+e` focus editor (`Assets/Resources/Linux/default_keymap.yml`, `UINavigation == Alt`).
  NOTE: programmatic `windowsize` triggers the same SDL resize events as a mouse corner-drag, but to
  reproduce a *continuous* drag, send many small incremental `windowsize` steps (both axes for a
  corner). Some bugs only show when the pty/terminal is actively producing output during the resize, so
  launch with a folder (`./goatedit .`) so the terminal bootstrap/banner is live.
- **`trun` itself links the ASan runtime (macOS).** `libutests` is NOT ASan-built, but libc++ container
  annotations from trun's instantiations mix with the uninstrumented ones in `libutests` - growing a
  `std::vector<std::string>` with `insert` and reading it back reported a **false-positive
  `container-overflow`** (crash) in `ConfigFilePatcher`. Confirm with
  `ASAN_OPTIONS=detect_container_overflow=0`; fix by not growing the container (build output in one pass).
- **AddressSanitizer is the right tool for heap corruption.** There is an untracked `cmake-build-asan/`
  build configured with `-fsanitize=address -fno-omit-frame-pointer` (SDL2, ccache). Rebuild target
  `goatedit`, run with
  `ASAN_OPTIONS="abort_on_error=0:halt_on_error=1:detect_leaks=0:log_path=/tmp/goat_asan"`, reproduce,
  then read `/tmp/goat_asan.<pid>`. ASan reports the exact free + write stacks; far better than chasing
  a malloc-time abort.
- **ASan for the unit tests (Linux):** the `asan` preset instruments only `goatedit` (`GEDIT_SANITIZE` is on that
  target), not `libutests`. Configure a separate build dir with a global `CMAKE_CXX_FLAGS=-fsanitize=address`, run
  `trun -D` (no `RTLD_DEEPBIND`) with `LD_PRELOAD=libasan.so.8`, and `ASAN_OPTIONS=symbolize=0` - the in-process
  symbolizer stalls past the exit, which cut reports short; symbolize afterwards with `addr2line`.
- **`.ps` first (hitlist #119):** when something in the background seems not to happen (a folder not in the tree, a graph not
  updating, git marks stale), `.ps` in the editor says per root what the folder monitor heard / left out / lost and when it
  last flushed, whether git status is in flight, the index's progress and the tool run - `HealthReport`; a subsystem
  that can go quiet gets a field in its `Status` record rather than a one-off trace.
- **Instrument-to-confirm:** before fixing a non-obvious bug, add a temporary `fprintf(stderr, ...)`
  diagnostic, do an incremental build, reproduce, read the trajectory, then REMOVE it.
- **macOS keyboard / dead-key shortcuts (SDL3):** on macOS+SDL3 with text input active, *composing*
  `Option+<letter>` combos (which combos compose is **keyboard-layout dependent**) are eaten by Cocoa
  dead-key composition and arrive **only** as `SDL_EVENT_TEXT_INPUT` — **no `SDL_EVENT_KEY_DOWN`** — so
  any UI shortcut bound to them (Alt == `UINavigationModifier`) silently never fires. Fix is
  `SDL_SetHint(SDL_HINT_MAC_OPTION_AS_ALT, "only_left")` before `SDL_Init` (`SDL3/SDLScreen.cpp`): left
  Option → clean Alt (shortcuts work, no composition), right Option untouched (AltGr `[ ] { }`/accents
  still type). The hint is **SDL3-only** — SDL2 has no equivalent, but SDL2 delivers the KEY_DOWN anyway
  so shortcuts work there (minor stray accent char). To diagnose: re-enable the commented `[KBD]` trace
  in `SDL3/SDLKeyboardDriver::ProcessEvent` (raw event → synthesized `KeyPress`) and the `[DISP]` trace
  in `Runloop::DispatchToHandler` (key/mods → action), run `./goatedit 2>trace.txt`, press the keys, and
  compare a working combo (KEY_DOWN present) vs a failing one (only TEXT_INPUT).

## E.18 KEY LESSON

GUI copy/paste does NOT use the internal clipboard item. It round-trips through the **OS pasteboard as
an external item** (`PasteFromClipboard → UpdateClipboardData → CopyFromExternal`). So any clipboard fix
must be unit-tested over THAT round-trip (`test_clipboard_external_roundtrip_*`), not just
`PasteToBuffer` — a fix that only touches the internal item passes its tests while the GUI still
misbehaves. Serialization has one home: `ClipBoard::ClipBoardItem::AsText()`, used by both SDL2/SDL3
`OnUpdate` hooks.
