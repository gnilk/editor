# Open bugs / known-wrong code (cross-session tracker)

Durable list of known defects we've chosen NOT to fix in-place yet, with enough context to pick each
up cold. Referenced from CLAUDE.md ("Documentation") so it surfaces each session.

Numbers are stable (commits, docs and notes refer to them) - a fixed bug is removed, never renumbered.
**Next bug is #46.**

---

## 45. A file moved between two ignored folders shown in the tree isn't reflected (macOS)

Found 2026-12-20 (user, `screenshots/Moving_file_from_gitignore_not_tracked.png`, retcalc2 on a fb863839 build):
`mv docs/seeding/scratch_path.txt private` in a terminal tab - both folders `.gitignore`d, both expanded in the tree. The
tree still shows the file in `docs/seeding/` and not in `private/`.

**By design it should work:** since open-bugs #40 an ignored folder the tree lists (expanded, a file opened below it,
expanded in a restored session - `WorkspaceView` `FillTreeView` -> `ScanNode`) is watched: `Workspace::WatchIfIgnored`
-> `FolderMonitor::MonitorPoint::WatchIgnored`; `IsPathExcluded` lets its entries through, and on macOS a top-level
ignored folder left out at the OS level restarts the stream (`OnWatchIgnored`). Only folders never listed stay deaf.

**Not the monitor:** `test_foldermonitor_watchignored_move` (2026-12-21) - `docs/seeding/` and `/private/` ignored,
both given to `WatchIgnored`, the file renamed between them - both folders come out dirty, on macOS. So the gap is in
the workspace layer. Suspects, in order:
- `WatchIfIgnored` not reached for these folders on this run (the root's monitor not created yet when the session's
  expanded folders were listed? `HasFolderMonitor()` false -> silently nothing).
- The dirty-folder reconcile (`Workspace::ReconcileFolder` / `DoReconcileFolder`) skipping or mis-listing an
  ignored folder, or the view not rebuilt after it.
- Also in the screenshot: the files saved from the editor into those folders (`scratch_path.txt`,
  `qa_sleep_jan.txt`) are drawn undimmed while their siblings are dimmed - a node added by a save doesn't get
  `SetIgnored` (look at where a save adds the node, vs `ApplyFsEntry` / the reconcile at `Workspace.cpp` ~1024).

Next: the same move in a `test_workspace` case over a real `Workspace` with a monitor (expand both, move, flush);
else instrument `WatchIfIgnored` and the reconcile in the app.

## 44. A drag in a terminal app that reports the mouse never reaches the app (since #90)

Found 2026-12-14 (Claude Code full screen in a terminal tab: its own drag selection never shows, though it does in
Ghostty). `TerminalView::OnMouseEvent` forwards a plain left press to the app (`ForwardMouseToApp`) and returns true;
`RootView` then asks `KeepsDragAfterPress`, which looks only at the button and modifiers, says yes, and makes the
terminal the `dragView`. Every move and the release then go to `TerminalView::OnMouseDrag`, which does our selection's
edge scroll and `Extend` and forwards nothing. So the app sees a press, no motion and no release. Affects every app
that reports the mouse (Claude Code full screen, vim's mouse drag, htop). Fix: remember that the press went to the app
and either return false from `KeepsDragAfterPress` for it, or (better, so a drag outside the view still reaches the app)
forward the moves and the release from `OnMouseDrag` while that drag lasts. Test: a fake controller with mouse modes on -
press, moves, release all produce reports; a `checks.py` check with a small script that turns `?1002h` / `?1006h` on and
prints what it reads. Hitlist #95 / usability §24.

## 43. A `//` comment after a preprocessor line isn't coloured as a comment (C/C++)

Found 2026-12-11 in daily use (`screenshots/pragma_comment.png`): `#pragma GCC unroll 1       // size: an unrolled ...` -
the comment after the directive is drawn as plain text, not in the comment colour. A comment on its own line, or after
code, is fine. Cause (not yet fixed): `CPPLanguage`'s `in_preprocessor` state (and its sub-states `in_pp_macro`,
`in_include`) has no comment tokens - after `#` every word is read greedily up to white space and is `regular` until the
end of the line, so `//` and the words after it are too. It has no postfix set on purpose (a `"` or `(` in one stopped
`#pragma GCC diagnostic ignored "..."` mid-line, see the comment there). Likely fix: `//` (and `/*`) as non-whole-word
tokens in those states, pushing `in_line_comment` / `in_block_comment` - non-whole-word lists are tried before the
greedy word, so a spaced `//` is found; a `//` glued to the operand (`1//x`) would still be missed. Test: the line from the
screenshot, plus `#define X 1 /* c */`, `#include <a.h> // c`, `#ifdef X // c` - the comment's tokens are comment classes
and the next line starts clean.

## 34. Intermittent: a full trun run hangs (0% CPU), once at `modal_confirmhotkey`

**Seen:** 2026-11-18, macOS, twice in ~10 runs of the verified-green set - both times the first run right after a
`goatedit` rebuild. Once the output was lost (piped); once the last line was `=== RUN _test_modal_confirmhotkey`. The
process sat idle (0% CPU) - a wait or a lock, not a loop. `-m modal` alone x5 and the whole set x8 since: no hang. Linux:
not seen (it runs under a timeout now).

**Next time:** don't kill it first - `sample <trun pid> 3` (macOS) / `gdb -p <pid> -batch -ex "thread apply all bt"`
(Linux) for the waiting stack, and note the last `=== RUN` line. Not tied to a change: it happened on `fix/attribute-at`
before the Alt-matching change on `feature/usability-gaps`.

**Maybe (2026-11-19):** a hang of the same look (0% CPU) was found and fixed in `Shell::ReapChild` - a shell that
exits with output queued on the pty waited for it to drain while the only reader was waiting for the shell. If a
sample shows `ShlConsume` in `ReapChild` / `wait4` (and a `TerminalController` or `Shell` test), that was it.

---

## 33. Test order: after the `document` module, three `jsengine` reformat tests fail

**Repro (2026-11-16, on `main` too):** `trun -m document,jsengine --sequential ./libutests.dylib` - `jsengine_fmfilecmd`
(`test_jsengine.cpp:800`, `LineOf(doc, 1) == "    a();"`), `jsengine_fmblockcmd` (:827) and `jsengine_fmyaml` (:846,
`!doc->IsReindentable()`) fail. `jsengine` alone and the full green set (which runs `jsengine` before `document`) pass.
A `document` case leaves global state behind (a language's indent/reformat setting, or the Config) that the reformat
commands read. Not looked into further; the fix is probably a post-case reset in `test_document` or `test_jsengine`.

---

## 20. The terminal version on macOS gets the Cmd keymaps - and the terminal takes the keys first

**Where:** `KeyMapping::LoadKeymapConfig` (`src/Core/KeyMapping.cpp`) picks the keymap files by operating system: the
`macos:` / `linux:` sections of `Assets/Resources/config.yml`. Not by backend. So the ANSI/terminal version (Gansi) on
macOS runs the same `macOS/*_keymap.yml` as the SDL window, with `CopyPasteModifier: KeyCode_Cmd`.

**What's wrong:** in a terminal, `Cmd` belongs to the terminal program first. Gansi turns on the kitty keyboard protocol
(`gansi/src/Capabilities.cpp` - kitty, Ghostty) and decodes Super as `Cmd` (`GansiKeyboardDriver`), so a `Cmd` key the
terminal doesn't bind does arrive. But Ghostty binds many of ours by default (check with `ghostty +list-keybinds
--default`):
- `Cmd+1..9` - its tabs (our `SwitchToBuffer`)
- `Cmd+T` - a new tab (our Go to symbol)
- `Cmd+[` / `Cmd+]` - the previous / next split (our navigation stack, back / forward)
- `Cmd+C` / `Cmd+V` - its copy and paste

The `Option` alternatives (`Option+1..9`, every `UINavigationModifier` key) don't arrive either unless Ghostty has
`macos-option-as-alt` set: by default Option composes characters (`¡™£`), as SDL3 did before its `only_left` hint.

**Found:** 2026-11-09, running the terminal version in a Ghostty tab: `Cmd+1..9` never reached the editor.

**Status 2026-11-18 - the keymap half is fixed (hitlist #48 / #9):** `Editor` sets `KeyMapping::SetConfigSection("linux")`
when it starts the ANSI backend on macOS (the first bullet of the fix direction below - plain data, `KeyMapping` knows no
backend). All keymaps, no config override yet. Still open: `Option` as `Alt` (the terminal's setting - Terminal.app "Use
Option as Meta key", Ghostty `macos-option-as-alt`), the open questions below, and the legacy Ctrl collisions without
the kitty protocol / modifyOtherKeys (Terminal.app).

**Fix direction (to design):**
- **The terminal version takes the Linux keymaps on macOS too:** `Ctrl` for functionality, `Alt` for the UI - what
  terminals are built around. The section becomes a choice made at startup: `Editor` (the glue that picks the backend)
  tells the keymap cache which section to read, so `KeyMapping` stays free of backends (the layering rule in
  `CLAUDE.md`, as for the screen geometry).
- **With the kitty protocol** `Ctrl+[` and `Esc`, `Ctrl+I` and `Tab` arrive apart, so the Linux keymaps work in Ghostty.
  Without it (Apple Terminal, tmux) the legacy collisions remain - as on Linux today.
- **`Option` as `Alt`** can't be fixed from our side: document it, or say so once at startup when Gansi finds Ghostty
  (`TERM_PROGRAM`) - `macos-option-as-alt = left` matches what SDL3 does.

**Open questions:** all keymaps or only `default`; whether config can override the choice (`keymap_section:`); and the
related Linux one - the terminal keymap inherits the default one, so `Ctrl+B`, `Ctrl+[` and `Ctrl+]` go to the editor
even in a full-screen program in the embedded terminal (`Ctrl+[` is `Esc` to vim; `docs/code-index.md` §11.9). Both are
"which keys are the editor's in a terminal", and may want one answer.

**Research notes (2026-11-11) - how terminal editors do copy and paste.** Most of them treat paste and copy as two
separate problems:
- **Paste needs no key of the editor's own.** The terminal pastes with its own `Cmd+V` (`Ctrl+Shift+V` on Linux) and sends
  the text as one bracketed-paste block. Neovim, Helix, micro and Kakoune all rely on this. Gansi does it already: a
  `PasteEvent` is loaded into the clipboard and posted as `PasteFromClipboard` (`GansiScreen.cpp`, `DispatchEvent`).
- **Copy: the editor pushes the text out itself.**
  - **OSC 52** sets the system clipboard, and works over SSH. Ghostty, kitty, WezTerm and Alacritty support it,
    iTerm2 only when it's turned on, and Apple Terminal not at all.
  - **Locally,** Neovim and Helix try `pbcopy` / `xclip` / `wl-copy` first and use OSC 52 when those are missing.
  - Gansi sends OSC 52 every time the editor's clipboard changes (`SetOnUpdateCallback` in `GansiScreen::Open`). It has no
    local fallback, so copy goes nowhere in Apple Terminal.
- **The copy key:**
  - Neovim and Kakoune use their own keys (`"+y`, `y`); `Ctrl+C` is never copy.
  - Helix uses `Space y` / `Space p`.
  - **micro** uses plain `Ctrl+C` / `Ctrl+X` / `Ctrl+V`, as a GUI editor does. In raw mode `ISIG` is off, so `Ctrl+C`
    reaches the program as a key (0x03), not an interrupt. micro is the closest precedent for us.
  - nano uses `Alt+6` copy, `Ctrl+K` cut, `Ctrl+U` paste.
- **The terminal's own `Cmd+C`** copies what's *on screen*, not the editor's selection. When the editor captures the mouse,
  a terminal selection needs `Option`/`Shift`-drag. That is why the editors have a copy key of their own.
- **For us:** micro's way (`Ctrl+C/X/V` - the Linux keymap) fits with what Gansi already does: `Ctrl+C` -> OSC 52;
  `Ctrl+V` or the terminal's `Cmd+V` -> paste. That leaves two gaps:
  - Apple Terminal: no OSC 52, so it needs a `pbcopy` fallback when local.
  - The embedded terminal view: `Ctrl+C` there must stay the shell's interrupt. The terminal keymap already keeps that
    apart.

---

## 28. A user or project config list overwrites the default list by position

A list in `~/.config/goatedit/config.yml` (or `<root>/.goatedit/config.yml`) neither replaces the default list nor
adds to it: element `i` overwrites the default's element `i`, and the rest of the default stays. With the shipped
`workspace.exclude: [".git", ".github", ".idea"]`, a user config of `workspace: { exclude: ["build"] }` gives
`["build", ".github", ".idea"]` - `.git` is no longer excluded, and nothing says so. The same goes for
`font_fallback`, `bootstrap_scripts` and any list added later (languages as data: pairs, indent triggers).

**Why:** `YAMLMerge::MergeSequences` (`src/Core/Config/YAMLMerge.cpp`) merges by index. It was written for scalars
and maps; lists were never thought through. Every user/project merge goes through it (`Config::TryMergeUserConfig`,
`TryMergeProjectConfig` -> `ConfigNode::MergeNode`).

**Fix direction:** a list from a later layer **replaces** the earlier list whole - what a user who writes a list
expects - with an explicit form for adding to it (to decide: e.g. a `<key>+:` key, or a `{ append: [...] }` map).
Filed rather than fixed straight away: changing it changes what existing user configs mean, so check the users'
and the shipped project configs for lists first. Test: merge a short list over a longer default and assert the
result equals the short list (fails today), plus the append form. Languages as data (`support-languages.md` §9)
does its own inheritance with these rules and doesn't use `YAMLMerge`.

**Blocks hitlist #96** (`.cfg enable`, usability §25): a snippet that adds to a list with a default would overwrite
its first element - fix #28 first.

---

## 24. A command finished in readline after Tab can go into the history with the shell's extras

**Where:** `TerminalController::ForwardActionToShell` (shell-owned commit) records the mirror from
`SyncInputLineFromGrid`, which reads the prompt's row from the prompt end to the last non-blank cell.

**What's wrong:** what the shell draws after the cursor - zsh's `RPROMPT`, a zsh-autosuggestions suggestion - is
read as part of the line, so `vim apa.cpp` can be recorded as `vim apa.cpp        12:30`. A line that wrapped, or a
prompt redrawn with other text (a clock) under a completion list, leaves the mirror stale, so the history gets an
older version of the line. (A prompt redrawn unchanged - Tab Tab - is followed: `IsPromptRow` re-anchors.) The shell itself runs its own line, so only the history (Up) is wrong.

**Already handled for dot-commands (#17, 2026-11-11):** `CommitShellOwnedDotCommand` takes the mirror only up to the
cursor, and only while `isLineMirrorValid` (cursor on the prompt's row, row not full); otherwise the shell gets
its own line. **Fix direction:** record the same text the dot-command check uses (up to the cursor), and skip the
history entry when the mirror isn't valid rather than recording a stale one. Limits shared with the dot-command
path: Enter with the cursor mid-line drops the text after it; vi-mode readline may not clear the line with
`Ctrl+E Ctrl+U`; an Enter handled before the shell's echo of the last keys arrives reads the line without them
(not seen in practice - zsh echoes within the same pass; a dot-command then falls back to the shell).

---

## 26. Claude Code's `/usage` screen doesn't render in the embedded terminal - missing glyphs?

**Where:** the SDL draw path - the embedded terminal's text drawing (`GlyphFont`, the `terminal`/`sdl` `font_fallback`
list in `config.yml`, or how the SDL `DrawContext` draws a terminal cell). **Not the emulation:** the same screen
renders correctly in the ANSI backend (`--backend ansi`), which runs the same gvt `Terminal` and only hands the cells
on to the host terminal - whose own font has the glyphs.

**What's wrong:** running Claude Code in the editor's terminal (macOS/SDL3), the `/usage` screen does not render.
Other Claude Code screens (`/context`, the normal prompt) do. Suspected: `/usage` draws its bars with characters the
theme font and the fallbacks don't have (Block Elements U+2580-259F - partial blocks `▏▎▍▌▋▊▉`, shades `░▒▓` - or
similar), so they come out missing. Glyphs are still the lead suspect but unverified - other SDL-only causes to
rule out: wide-char/width-0 cells, or a colour/attribute (truecolour bg, inverse) the SDL path draws differently.

**How to pin it down:** capture what `/usage` writes (run `claude` under a pty logger - `script -q /tmp/usage.log
claude`, open `/usage`, quit) and list the non-ASCII code points in it; for each, check whether `GlyphFont` finds a
glyph (font, then each fallback). If they're all there, look at what `TerminalScreen::GetRow` hands the SDL view for
those cells (width, colours) - the gvt side is cleared by the ANSI backend.

**Found:** 2026-11-11 by the user, while working in Claude Code in the editor's terminal.
2026-11-11: the user checked `--backend ansi` - `/usage` renders correctly there, so gvt is cleared.
2026-11-11, **glyphs ruled out:** a pty capture of `/usage` uses only `· … ↓ █ ▌ ▔ ▝ ◐ ❯` (bars are `█`). Andale Mono
has `· … ↓ █ ▌`; Menlo (first macOS fallback, `.ttc` opened at index 0) has all nine. (JetBrains Mono lacks `◐`.)
The stream also sets mouse tracking (`?1000/1002/1003/1006h`) - not forwarded to the pty by either backend, so not
it - and wraps each frame in synchronized output (`?2026`, ~9 frames), plus 24-bit SGR fg/bg. Next: see what the
SDL failure actually looks like (blank? stale frame? partial?) - replaying the capture with `cat` in the editor's
terminal should reproduce it without Claude Code.
2026-11-11, **`/context` is glyphs:** its usage grid (`⛀ ⛁ ⛶ ⛝`, U+26C0/26C1/26F6/26DD) is blank in SDL
(`screenshots/claude_context-rendering-sdl3.png`). No configured font has them; on this Mac only `STIXTwoMath.otf`
does (CLion finds it through the system's own fallback). Fix: [`system-font-fallback.md`](system-font-fallback.md).
`/usage` itself is still unexplained.
2026-11-11: system font fallback merged; `/context` draws in the app. Open: whether `/usage` still fails.

---
