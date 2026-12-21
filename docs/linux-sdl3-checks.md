# Linux checks on SDL3

Written 2026-12-21 when Linux moved to SDL3 (#87). Every open Linux hand check - the
[`hitlist.md`](hitlist.md) "To try in the app" boxes and the Linux lines of [`to_hand-test.md`](to_hand-test.md) - **newest
first**. Tick here; the hitlist / to_hand-test boxes get ticked from this file afterwards. When all of it is ticked, the
SDL2 backend can go (#87 step 2).

**Linux keys:** `Ctrl` = functionality, `Alt` = UI. `Alt+T` / `Alt+E` / `Alt+P` = terminal / editor / project tree,
`Ctrl+Shift+T` / `Ctrl+Shift+W` = new / close terminal tab, `Alt+1..9` = tab, `Ctrl+[` = jump back, `Esc` = quick mode.

**Build:** `cmake-build-debug` is already switched over. Another build dir configured before 12-21 still caches SDL2:
`cmake -S . -B <dir> -DGEDIT_BUILD_SDL2=OFF -DGEDIT_BUILD_SDL3=ON`. Run from the build dir: `./goatedit <project>`.

**Scratch project** for the items that need small files (Go, Python, a C build):

```sh
mkdir -p /tmp/goatcheck && cd /tmp/goatcheck && git init -q
printf 'int main() {\n    int x = \n    return 0;\n}\n' > broken.c
printf 'def f(x):\n    return 1 / x\n\nf(0)\n' > crash.py
printf 'all:\n\tcc -c broken.c -Wall\n' > Makefile
```

---

## 2026-12-21

### SDL3 on Linux - the basics (#87)

Your desktop is a **Wayland** session. Since 12-21 (evening) the editor opens on **X11 (XWayland) by default**, the route
SDL2 took - the window comes back where it was. `sdl: { video_driver: wayland }` in the user config tries native Wayland
(the compositor places the window). The checks above the evening's change ran on native Wayland.

Note, using: !, all ok,  -, partially (something is missing), +, partially, works but with quirks
In case of '-' or '+' there is sometimes a 'Note:' before the next item - in case I had noticed something


- [!] Starts: the window opens at the size / place it had (session), the app icon shows in the task bar / Alt+Tab
    Size: Ok, Placement: Not ok, Icon in task-bar (old icon - macos has a newer icon - we should use it)
- [!] Scaling: text is sharp and the size you are used to (compare with an SDL2 build if unsure); drag the window to
      another monitor if it has another scale - text keeps its size
- [!] `Alt` UI keys: `Alt+T` / `Alt+E` / `Alt+P`, `Alt+W` / `Alt+S` / `Alt+A` / `Alt+D` resize, `Alt+1..9` tabs
- [ ] `Ctrl` keys: `Ctrl+S`, `Ctrl+Z`, `Ctrl+F`, `Ctrl+E`, `Ctrl+T`; `Ctrl+Shift+T` / `W`
- [!] Clipboard both ways: copy in the editor, paste in another app; copy in a browser, `Ctrl+V` in the editor; the
      same in the terminal panel (`Ctrl+Shift+C` / `Ctrl+Shift+V`); a multi-line selection keeps its lines

- [!] Typing: `å ä ö`, `{ } [ ]` (US and Swedish layouts if you switch), a dead key (`´` then `e`); with IBus active,
      the composition doesn't put stray characters in the text


- [!] Mouse: click, drag-select, wheel scroll (smooth, not too fast/slow), splitter drags, the pointer changes over a
      splitter and text
- [!] Resize the window by dragging a corner while the terminal prints (`yes | head -100000`) - no crash, no garbage
- [!] Quit (close the window, `.q`) - exits cleanly, the session comes back the next start
- [!] `--backend sdl` from a text console / SSH (no display) still says "can't open a window (SDL3)" - scripted
      (`sdl_no_display`, passed 12-21)

### Java (#102)

Needs a JDK: `sudo apt-get install -y default-jdk` (only `java` is on this box, no `javac`).

- [ ] Open a real Java project (or a few files): classes / records / annotations / text blocks (`"""`) look right,
      nothing stops colouring mid-line
- [ ] `javac` on a file with an error in the terminal: the Messages tab lists it with its column, `F8` lands on the caret's place
- [ ] An uncaught exception from `java` (with a `Caused by`): `F8` opens the root cause's own frame
- [ ] `.ll java`, `.ll .yml` - only the matching languages
- (Maven / Gradle are not installed - skip those unless you add them)

### Confirmations on the status line (#86)

- [!] `Ctrl+S` / `.s`: "Saved 'x'" after the file info on the status line, the `*` goes; nothing in the terminal; gone after ~4 s
- [ ] `.rl`, `.fmf`, `.encoding utf-8`, `.line_endings unix`: each shows its confirmation there
- [!] An error (`.sa /no/such/dir/x.txt`): in the console and on the status line
- [!] The message disappears by itself - no key pressed, nothing else drawing

### An app's own copy (#98)

- [ ] In the user config: `ai_agent:` with `env: { TERM_PROGRAM: ghostty }`. Claude Code runs full screen in its tab;
      select a long path with its own drag, paste elsewhere: one line, whole
- [ ] The status line says "Copied from the terminal (N characters)"
- [ ] `env:` in a project's `.goatedit/config.yml` is ignored (the log says it was stripped)

### Terminal mouse + the typed line (open-bugs #44, #95, #99)

- [ ] vim with `:set mouse=a` in a tab: a drag selects in visual mode (vim gets the drag)
- [ ] A drag in vim ending outside the panel - vim sees the release (no stuck selection)
- [ ] `mouse_to_app: no` in the `ai_agent:` section: a plain drag over the agent's output selects, `Ctrl+Shift+C` copies
- [ ] Started from a terminal app: in a tab, `echo $TERM_PROGRAM` is empty; Claude Code runs in its plain mode
- [ ] A long command in a narrow panel wraps over rows - `Left` / `Right`, `Home` / `End` move the caret across them
- [ ] The mouse over the wrapped input rows: select, `Ctrl+click` a URL that wraps

### Wrapped lines, a moved file (#100 / #101, open-bugs #45)

- [ ] With wrap on (`.cfg --user set editorview.wrap word`), in a long paragraph: `Up` / `Down` go row by row through wrapped lines, `Home` / `End`,
      `Left` / `Right` cross the wrap
- [ ] An open file moved with `mv` in the terminal: its tab and the tree follow it to the new name

---

## 2026-12-11

### Go (#89)

- [ ] A Go project of your own: methods, generics, struct tags, a `` `raw` `` string over lines look right;
      Enter / Tab / Shift+Tab / `}` / `.fmb` write tabs and the columns line up with gofmt's (`gofmt -d file.go` says nothing)
- [ ] `go build ./...` with an error, `go test ./...` with a failure in a sub-package: `F8` and the Messages tab go to
      the line (the test file in its package's folder)

### What a click would open is underlined (#92)

- [ ] In the terminal: `echo https://example.com/a/very/long/path/that/wraps/$(printf 'x%.0s' {1..200})` and `make` in
      `/tmp/goatcheck` (a `broken.c:3:5:` line). Hold `Ctrl` and move over them - the URL underlined on all its rows,
      the place up to its numbers; a plain word isn't; release `Ctrl` - it goes; move to the editor with it held - it goes
- [ ] Hold `Ctrl` and move over the editor, the tree, the Messages tab - the focus doesn't move, quick mode isn't left;
      drag a splitter and release outside the window - the drag ends at the next move (not stuck)
- [ ] vim with `:set mouse=a` (and Claude Code): moving with `Ctrl` held doesn't select in the app

### The terminal and the mouse (#90)

- [ ] `Ctrl+click` a URL in the terminal - the browser opens it ('Opening ...' on the status line); the long wrapped
      one opens whole; a `file:line` still opens in the editor
- [ ] Drag over output - drawn in the selection colour; `Ctrl+Shift+C`, paste elsewhere; double-click a path, triple-click
      a line; drag above the panel's top - it scrolls back; `Ctrl+C` at the prompt still interrupts (`sleep 100`, with and
      without a selection)
- [ ] With Claude Code running in a tab: `Shift`+drag selects its text, `Ctrl+Shift+C` copies it

### Close files from the open-files list (#88)

- [ ] Several files open, `Ctrl+E`: the bottom row says `Ctrl+W : Close file`; `Ctrl+W` on a row closes it - the list
      stays, the next row is selected, the file you're editing is still shown; an edited file asks Save / Discard / Cancel

---

## 2026-12-09

### The disk-change bar (#85)

- [ ] Your project with Claude beside it: edit a file (don't save), ask the agent to rewrite it - the amber bar over the
      text at once, `[!]` in the tree; `.s!` or `.rl!` ends it
- [ ] With nothing unsaved, let it rewrite again: the slate 'Reloaded' bar for a few seconds, the lines it names are
      the ones that changed

## 2026-12-01

### No tree flicker under a build

- [ ] retcalc, Claude Code in the right panel, a build running into `cmake-build-*` - the tree doesn't flicker

---

## 2026-11-26

### A shell that ends (#82)

- [ ] `exit` in the Shell tab - the notice; Enter - a new prompt below it
- [ ] In the Claude tab: quit `claude`, then `exit` - Enter starts `claude` again
- [ ] `sleep 60 &` then `exit` - the notice comes at once (not after 60 s)

### Unbound Ctrl keys go to the shell

- [ ] At the prompt: `echo one two`, `Left` x4, `Ctrl+W` - deletes `one`; `Ctrl+U` / `Ctrl+K` / `Ctrl+Y` work
- [ ] `Ctrl+D` on an empty line does nothing (the shell stays) - also after using the keys above
- [ ] `Ctrl+T` still opens Go to symbol

---

## 2026-11-25

### The agent (#78)

These start a real `claude` (your account). Needs `main: { ai_integration: claude }` in `~/.config/goatedit/config.yml`.

- [ ] `.agent` without, then with `ai_integration: claude` - with it, the transcript folder it names exists (`ls` it)
- [ ] `.agent start`: the tab label stands out (bold, violet), the banner line under the tab row stays while Claude runs
      full screen, Claude starts in plan mode; its title doesn't rename the tab; `Ctrl+Shift+W` on it asks, then stops it;
      `.panel move` on it says it stays; restart - it isn't brought back
- [ ] `.ask why` on a line; `.agent model sonnet` with the Editor Agent running - its tab comes back with Sonnet, the
      focus stays, your own `claude` keeps its model; `.ask structure` - the consent names `sonnet`

### Landscape: the right panel (#77)

In `~/.config/goatedit/config.yml`: `main.layout: landscape` and
`panel_right: { tabs: [ { name: Claude, config: ai_agent } ] }`; a project with no session (`rm .goatedit/session.yml`).

- [ ] Claude full height on the right, the Shell at the bottom, the status line across the whole width; drag the right
      divide; `Alt+A` / `Alt+D` in the right panel move it; `Alt+T` from the editor goes to the panel used last, again
      to the other; a restart keeps both
- [ ] `main.layout: auto`: maximised starts landscape, half the screen portrait; drag the window's edge across 3:2 -
      switches once (no flicker), `claude` keeps running, its output intact
- [ ] `.layout portrait` / `.layout landscape` / `.layout auto` / `.layout` (prints it) while `claude` runs
- [ ] `.panel move` in the right panel's terminal - the tab goes to the bottom (the right panel closes with its last
      tab); again from the bottom - back; a restart keeps where it went
- [ ] `main.layout: portrait` with the same session: Claude is a bottom tab; back to landscape - on the right again

### Configured tabs, the Messages tab (#53)

- [ ] `panel.tabs` with Shell and Claude (the commented `ai_agent:` example in `Assets/Resources/config.yml`) in the user
      config, a project with no session: both tabs, `claude` running in the second; `Ctrl+Enter` on an editor line shows
      the Claude tab with the line in it; a restart - both back
- [ ] Add `- view: messages` to `panel.tabs`; `make` in `/tmp/goatcheck`: 'Messages (N)' while it runs; `Ctrl+F8` shows
      the tab; a double-click on a row goes there; `F8` moves the selection in the tab

### Build messages, step 4 (#52)

- [ ] The list (`Ctrl+F8`, the Messages tab) shows each message's code on the line under it, in its colours
- [ ] After a build, lines with an error have a red number in the gutter, a warning's orange / yellow
- [ ] `Ctrl+click` a `file:line` in the terminal - gcc's, rustc's ` --> ` (`rustc` on a broken `.rs`), a Python traceback's
      `File "crash.py", line 2` - opens there; `Ctrl+[` comes back; a plain word does nothing

---

## 2026-11-20

### Python (#11)

- [ ] A `.py` file: keywords, `def` / `class` names, strings (`f"..."`, `"""` over lines), numbers, comments,
      `@decorator` coloured; Enter after a line ending in `:` indents 4
- [ ] `python3 crash.py` in the panel - "build: 1 error"; `F8` goes to `crash.py` line 2 (not into Python's library);
      a SyntaxError too

---

## 2026-11-19

### Build messages (#52)

- [ ] `make` in `/tmp/goatcheck` (or `cmake --build cmake-build-debug` with an error): "build: N errors, M warnings" on
      the status line; `F8` opens the first at its line and column ("error 1/N"), again goes on, `Shift+F8` back;
      `Ctrl+[` comes back from each
- [ ] `Ctrl+F8`: the list (command + counts in the caption), type to filter, Enter goes there, `F8` goes on from it
- [ ] A long build (this repo, `-j`): `Ctrl+F8` while it runs lists what has come ("(running)"); an `ls` after keeps the
      list; the next build replaces it
- [ ] trun: a failing case in the panel (`trun --sequential ./libutests.so`) - each failure counted once; `F8` goes to
      the failed `TR_ASSERT` line

### A save key (#58)

- [ ] `Ctrl+S` saves the active file, the `*` goes; with the terminal or the tree focused it still saves the active file;
      another program rewrote it (`echo x >> file`) - it asks Overwrite / Reload / Cancel
- [ ] `nano` in the terminal panel: `Ctrl+S` is nano's save, not the editor's

### `.theme use` at a level (#59)

- [ ] In a project whose `.goatedit/config.yml` sets `main.theme`: `.theme use <other>` asks; Keep leaves the project's
      theme and says so; Remove takes it out of the project config and switches; `.theme list` names where it comes from

### A dot-command at the terminal prompt (#57)

- [ ] Your own shell and prompt: `.theme list` + Enter in the terminal - the command stays on its line, the list right
      below it, then ONE new prompt; no blank line, no empty prompt line

### Themes (#18, #19, #20)

- [ ] `.theme --import <a VS Code theme .json>` lands in `~/.config/goatedit/themes/`; `main.theme: <it>.theme.yml` uses it
- [ ] `.theme list`, `.theme use <one>` - editor, gutter, status line, tree, terminal and minimap change at once;
      `.theme use default theme` back; a restart keeps the choice
- [ ] `.theme use vscode-dark-2026` next to VS Code: a C++ file's keywords, strings, comments, types match;
      `ls --color` / `git diff` in the terminal read well

---

## 2026-11-18

### Drag-select in the editor (#41)

- [ ] Drag over text selects from where it was pressed (backwards too); dragging below the view scrolls; a click drops
      the selection; `Shift+click` extends it
- [ ] `Ctrl+click` still jumps (no selection); a double-click in the tree still opens

---

## Ticked on SDL2 - a glance on SDL3

Done on Linux before the switch; the backend's own drawing changed, so look once while doing the above:

- [ ] Text weight (`sdl.text_gamma` 1.2): heavier than 1.0, edges not blurred or blocky
- [ ] Italic / bold: `printf '\e[3mitalic\e[0m \e[1;3mbold italic\e[0m plain\n'` - leans right, not cut
- [ ] Font styles in a `.md` with Dark 2026: headings bold, emphasis italic, links underlined
- [ ] Wide chars: `echo '漢字 ┌─┐ → ✓'` lines up in the terminal; the caret on the right edge of a wide window
- [ ] The minimap: a changed line's mark stands clear, the viewport box is subtle
