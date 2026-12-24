# Hitlist - everything planned, in one place

**The one index of what to do next.** Each row is a pointer; the detail lives in the linked doc. Rules:
- New planned work - a design note, a "later" from a review, a bug we mean to fix - gets a row here when it is written
  down, whatever doc holds the detail.
- Bugs stay described in `open-bugs.md` (stable numbers, "open-bugs #N"); one gets a row here when it is worth fixing.
  Hitlist numbers are plain `#N` and stable too - a finished row moves to "Done" at the bottom, never renumbered.
- Done: strike it, move it to "Done", add a line in `work-log.md`.
- Parked work (explicitly deferred tails of shipped features) stays in `deferred.md`, not here.

Made 2026-11-11, cleaned up 2026-11-13. Sizes are estimates.

## To try in the app

Built and unit-tested, not yet tried by hand on that platform. **Linux on SDL3: every open Linux box here, newest first with steps, is in [`linux-sdl3-checks.md`](linux-sdl3-checks.md).** Linux = SDL3 since 2026-12-21 (#87; SDL2 before - a box ticked
for Linux earlier was SDL2) (Ctrl), Mac = SDL3 (Cmd).

**Scripted:** `python3 scripts/handtests/checks.py --exe cmake-build-debug/goatedit [check ...]` runs these in a pty on the ANSI
backend, in a sandbox HOME, and reads the screen back with its colours (`--list` names the checks, ~2.5 min for all). A box
ticked with `(scripted: <check>)` was ticked from that run, not by hand - it covers the editor, not the SDL backend's own
keys and drawing. Linux run 2026-11-17: all pass (`sdl_no_display` since the #49 fix).

- **Go** (#89 - scripted: `go` on the ANSI backend - colours, a tab after `{` + Enter saved, `.ll`, `go run` panic -> F8)
  - [ ] Linux [ ] Mac - the window: a Go project of your own - methods, generics, struct tags, a `` `raw` `` string over
    lines look right; Enter / Tab / Shift+Tab / `}` / reformat (`.fmb`) write tabs and the columns line up with gofmt's
  - [ ] Linux [ ] Mac - `go build ./...` with an error, `go test ./...` with a failure in a sub-package: F8 and the
    Messages tab go to the line (the test file in its package's folder)
- **What a click would open is underlined** (#92 - only in the SDL window; unit-tested: routing, the spans, the modifier)
  - [ ] Linux [x] Mac - the window: some output with a URL (a long one that wraps too) and `make`-style `src/a.cpp:3:5:`
    lines in the terminal; hold `Cmd` (Linux `Ctrl`) and move over them - the URL is underlined on all its rows, the place
    up to its numbers; a word that is no file isn't; let go of the key - it goes; move to the editor with it held - it goes
  - [ ] Linux [ ] Mac - holding `Cmd`/`Ctrl` and moving over the editor, the tree, the Messages tab doesn't move the focus
    nor leave quick mode; a splitter drag released outside the window ends at the next move (no stuck drag)
  - [ ] Linux [ ] Mac - in vim with `:set mouse=a` (and in Claude Code): moving with `Cmd`/`Ctrl` held doesn't select in the app
- **The terminal and the mouse** (#90 - scripted on the ANSI backend: `terminal_url` with a fake opener, `terminal_select`)
  - [ ] Linux [ ] Mac - the window: `Cmd`/`Ctrl`+click a URL in the terminal - the browser opens it ('Opening ...' on the
    status line); a URL longer than the panel (it wraps) opens whole; a `file:line` still opens in the editor
  - [ ] Linux [ ] Mac - the window: drag over some output - drawn in the selection colour; `Cmd+C` (Linux `Ctrl+Shift+C`)
    and paste it elsewhere; double click a path, triple click a line; drag above the panel's top - it scrolls back; on
    Linux `Ctrl+C` at the prompt still interrupts, with or without a selection
  - [ ] Linux [ ] Mac - with Claude Code running in a tab: `Shift`+drag selects its text, `Cmd+C` copies it
- **Close files from the open-files list** (#88 - scripted on the ANSI backend: `openfiles_close`)
  - [ ] Linux [ ] Mac - the window: several files open, `Cmd+E` / `Ctrl+E`, the status row at the bottom says `Cmd+W : Close file`
    (`Ctrl+W` on Linux); `Cmd+W` / `Ctrl+W` on a row closes that file - the list stays, the next row selected, the file you
    are editing still shown; an edited file asks Save / Discard / Cancel over the list. On the Mac: `Cmd+W` reaches the list
    (SDL / macOS don't take it)
- **Ignored folders kept current, the agent's tab not the console, the caret on the text** (open-bugs #39-#42 - `fix/ignored-folders-console`;
  1121 unit tests + every app check green on Mac and Linux 2026-12-01; the SDL window itself still by hand)
  - [x] Linux [x] Mac - a project whose `.gitignore` lists `private/`: expand `private/`, `mkdir private/domain` in the
    terminal - `domain/` shows under it at once; expand it, add `qa.md` - shows. A folder never expanded (`out/`) stays as
    it was (scripted: `ignored_folders`)
  - [x] Linux [x] Mac - the same after a restart: `private/` comes back expanded and a new folder in it still shows - this
    was broken (the start-up scan stops at an ignored folder; found by the check, fixed in `FillTreeView`) (scripted: `ignored_folders`)
  - [x] Linux [x] Mac - `.o private/later/deeper/f.md` (a folder the tree never listed) opens it under its folder, no
    `default` node (scripted: `ignored_folders`)
  - [x] Linux [x] Mac - the agent's tab (`config: ai_agent`, your own section without `output_console`): use it, go to the
    editor, `Ctrl+S` - 'Buffer saved' lands in the Shell tab, never in the agent's screen (scripted: `console_not_agent`)
  - [ ] Linux [ ] Mac - #85, the window: your project with an agent beside it - edit a file, let the agent rewrite it: the
    amber bar over the text at once, `[!]` in the tree; `.s!` or `.rl!` ends it. Then with nothing unsaved: the slate
    'Reloaded' bar for a few seconds, the lines it names are the ones that changed (scripted on the ANSI backend:
    `disk_change_bar`, Mac + Linux; the SDL colours by hand)
  - [x] Linux [x] Mac - the caret stays on the text at the right edge of a wide window: a long comment line (one token)
    and an `x+x+x+` line end on the same column (window captures: Mac before/after, Linux SDL2, 12-05); in the agent's tab on the
    right, the caret sits on the character it is at, all the way across (#39; user confirmed in daily use, 12-08)
  - [ ] Linux [ ] Mac - the window, your real project (retcalc): the same with Claude Code in the right panel, a build
    running in `cmake-build-*` doesn't make the tree flicker
- **Windows, the window** (#81, phase 1 - `feature/windows-port`, the XPS, `C:\Users\gnilk\src\github.com\editor\cmake-build-windows-debug\goatedit.exe`)
  - [x] Windows - opens at 300 % (3840x2400) sharp and at the right size, tree + highlighting + minimap, `räksmörgås.h` named
    right, clicks land, typing, `Ctrl+S` (an LF file stays LF) (2026-11-26)
  - [x] Windows - US layout: Alt+`[` / `]` cycle the panels, Alt+`{` / `}` switch the editor's tabs (2026-11-26)
  - [x] Windows - **AltGr** (§4.1, a Swedish / German layout - `Win+Space`): AltGr+7 8 9 0 `{ [ ] }`, AltGr+`+` `\`, AltGr+2 / 4
    `@ $`, AltGr+`<` `|`, AltGr+E `€`, `~` (dead key) - the character, not a Ctrl+Alt shortcut. The user codes on US layout, so
    this is for other users. 11-27: was Alt+<key> (the character dropped) - fixed (`Keyboard::IsAltGrText`), works on SE
  - [x] Windows - Alt+`{` / `}` in the workspace tree moves up / down: meant, or should it be the tabs there too? 11-27: fine as it is
  - [x] Windows - Alt+`\` does nothing (US layout) - bound to anything on Linux? 11-27: it cycles the active tab, as Opt+`\` on the
    Mac - works on US; on SE (`\` is AltGr+`+`) there is no Alt+`\`, and that is fine
  - [x] Windows - the tree was scrolled one column sideways (every row's first character gone) after a resize right at start
    11-27: not reproducible - closed
  - [x] Mac - SDL3 now scales by the display scale (5ef8d147): on paper the same on a Mac - check font size, sharpness, clicks (11-27: ok)
- **Windows, phase 2** (#81 - files and keys, 2026-11-27; the rules are unit tested, this is the app)
  - [ ] Windows - **projects outside home** (§3.2): `project_folders: [ 'C:\src' ]` under `windows:` in
    `%USERPROFILE%\.goatedit\config.yml`, then `goatedit C:\src\<a folder>` from cmd - a project (`.goatedit\` made there,
    the tree indexed, Quick Open finds its files, the session back on the next start); `cd C:\src\x` then `goatedit` stays
    there. Without the key: no project (no `.goatedit\` made) and the terminal panel says how to make it one ("... add it (or
    'C:\src') to windows.project_folders in ...\config.yml"); a start from `C:\src\x` moves to home with the same advice.
    `goatedit C:\` never a project, and no advice
  - [ ] Windows - **the clipboard** (§4.2 - no code change: SDL3 writes CRLF out, the paste drops the `\r`; the round trip is
    unit tested, `clipboard -t external_roundtrip_crlf`): whole lines from the editor paste into Notepad as lines; lines
    from Notepad paste into the editor as lines, no stray `^M`, the file's endings kept
  - [x] Windows - **no console window**: `goatedit.exe` double-clicked in Explorer opens the window only (a console may
    flash); started from cmd, cmd waits and the console stays with the editor's messages (`Platform::ReleaseOwnConsole`).
    11-27: works, the flash is fine - a WinMain (no flash, but cmd no longer waits) not worth it for now
  - [ ] Windows - a clang-cl build with an error in the terminal panel (once phase 4 has a terminal) - `F8` to the line: MSVC's
    `file(12,5): error` read (unit tested on captured output)
- **Windows, phase 3** (#81 - processes, 2026-11-29; `ProcessWindows`, the `process` / `gitstatus` / `changemarks` modules
  green on the XPS)
  - [ ] Windows - **git in the app**: open a clone (`goatedit %USERPROFILE%\src\github.com\editor`) - the tree colours the
    changed and untracked files, the branch on the status line, the gutter's change marks on an edited line; edit + save a
    file and its colour follows; `git switch` in a cmd next to it and the branch follows. **No console window** flashes
    up while git runs (`CREATE_NO_WINDOW`)
  - [ ] Windows - the editor quit while a git is running (a large repo, at once after opening) - exits at once, no
    `git.exe` left in Task Manager (the job object, `Process::StopAll`)
  - [ ] Windows - **the folder monitor** (§4.7, `ReadDirectoryChangesW`; the `foldermonitor` module green on the XPS): a
    file made / renamed / deleted in Explorer shows in the tree at once; an open file changed by another editor (Notepad)
    reloads, or says it changed if it has edits; a build in the tree (`cmake --build` into `cmake-build-*`) leaves the
    tree alone and the editor responsive
- **Build messages** (#52) - the terminal version scripted (`build_messages`: `cc` on a broken file, `F8` / `Shift+F8` / `Ctrl+F8`)
  - [ ] Linux [x] Mac - the window: `make` / `cmake --build cmake-build-debug` with an error in a file - "build: N errors, M warnings" on the status line when it ends; `F8` opens the first error at its line and column ("error 1/N"), again goes on (errors, then warnings), `Shift+F8` back; `Cmd/Ctrl+[` comes back from each
  - [ ] Linux [x] Mac - `Cmd/Ctrl+F8`: the list (the command and the counts in the caption), type to filter, Enter goes there, `F8` goes on from that one
  - [ ] Linux [x] Mac - a long build (this repo, `-j`): `Cmd/Ctrl+F8` while it still runs lists what has come so far ("(running)"); an `ls` after the build keeps the list; the next build replaces it
    - Mac 2026-11-19: `make -j` on testrunner in the panel listed 1 of its warnings - clang wraps messages to the panel's width; fixed (dev 3293995a), every warning listed now, each once though several targets compile the file
  - [ ] Linux [x] Mac - trun: a failing test run in the panel (`trun --sequential ./libutests.so`) - "build: N errors" counts each failure once; `F8` goes to the failed `TR_ASSERT` line, "error 1/N: test_x_y: <exp>" (scripted: `build_messages_trun`)
- **Build messages, step 4** (#52) - scripted: the code under a message (`messages_tab`), the gutter's colour (`python`)
  - [ ] Linux [x] Mac - the window: the list (`Cmd/Ctrl+F8`, the Messages tab) shows each message's code on the line under it, in its colours
  - [ ] Linux [x] Mac - the window: after a build, the lines with an error have their number red in the gutter, a warning's orange / yellow
  - [ ] Linux [x] Mac - the window: `Cmd+click` (Linux `Ctrl+click`) a `file:line` in the terminal - a gcc / clang error, rustc's ` --> `, a Python traceback's `File "x.py", line 5` - opens it there; `Cmd/Ctrl+[` comes back; a plain word does nothing
- **Python** (#11, #52 step 4) - scripted (`python`: colours, `if x:` + Enter indents, `python3 crash.py` -> `F8` to line 2)
  - [ ] Linux [ ] Mac - the window: a `.py` file - keywords, `def` / `class` names, strings (also `f"..."`, `"""` over
    lines), numbers, comments, `@decorator` coloured; Enter after a line ending in `:` indents 4
  - [ ] Linux [ ] Mac - the window: `python3 x.py` that raises in the panel - "build: 1 error"; `F8` goes to the program's own
    line (not a line in Python's library); a SyntaxError too
- **Terminal tabs** (#53) - scripted (`terminal_tabs`: Ctrl+Shift+T / W, Alt+1/2, the job question, a restart)
  - [x] Linux [x] Mac - the window: `Cmd+T` / `Ctrl+Shift+T` in the terminal opens a second tab (the row shows), `Cmd+W` / `Ctrl+Shift+W` closes it; `Cmd/Opt+1`, `2` / `Alt+1`, `2` and a click on a tab switch; a restart brings the tabs back, the same one shown; `make` in one tab, `ls` in the other: `F8` still has the build's errors
- **Configured tabs, an agent's tab** (#53 step 4) - scripted (`agent_tab`: `panel.tabs`, a section inheriting `terminal`, its bootstrap, a project's not run, Cmd/Ctrl+Enter to `promote_target`, kept in the session)
  - [ ] Linux [x] Mac - the window: `panel.tabs` with Shell and Claude (`ai_agent: { inherit: terminal, bootstrap: ["claude"], promote_target: yes }`, the commented example in `config.yml`) in the user config, a project with no session: both tabs, `claude` running in the second; `Cmd/Ctrl+Enter` on a line in the editor shows the Claude tab with the line in it; a restart: both back
- **Landscape: the right panel** (#77, branch `feature/layout-right-panel`) - scripted (`right_panel`: `main.layout: landscape` +
  `panel_right.tabs`, both panels at once, Alt+T between them and back to the last one, promote to the right panel, the
  home kept through a portrait run; `right_panel_live`: `.layout portrait` / `landscape` while running, the shell lives on,
  `.panel move`; `right_panel_auto`: `auto` follows a resize of the terminal both ways)
  - [ ] Linux [x] Mac - the window: `main.layout: landscape` and `panel_right: { tabs: [ { name: Claude, config: ai_agent } ] }`
    in the user config, a project with no session (or `rm .goatedit/session.yml`): the Claude tab full height on the right,
    the Shell at the bottom, the status line across the whole width; drag the right divide, `Opt/Alt+A` / `D` in the right
    panel move it; `Opt/Alt+T` from the editor goes to the panel used last, again goes to the other; a restart keeps both
  - [ ] Linux [x] Mac - `main.layout: auto`: a maximised window starts landscape, one on half the screen portrait; drag the
    window's edge across 3:2 - it switches once (no flicker near the line), `claude` keeps running, its output intact
  - [ ] Linux [x] Mac - `.layout portrait` / `.layout landscape` / `.layout auto` / `.layout` (prints it) while `claude` runs
  - [ ] Linux [x] Mac - `.panel move` in the right panel's terminal - the tab goes to the bottom (the right panel closes with
    its last tab), again from the bottom: back; a restart keeps where it went
    - Mac 2026-11-25: works (tried on the Messages tab). Esc in a running agent's tab is the agent's, so no quick mode there:
      from the editor, `Esc` + `.panel move` moves the tab shown in the panel used last
  - [ ] Linux [x] Mac - `main.layout: portrait` with the same session: Claude is a tab in the bottom panel; back to landscape:
    on the right again
- **Agent integration, the seam** (#78, branch `feature/agent-integration`) - scripted (`agent_integration`: `.agent` says none by
  default and with a project config naming claude; claude from the user config - plan mode for the question agent, the
  transcript folder; an unknown name: a notice)
  - [ ] Linux [x] Mac - the window: `.agent` with and without `main.ai_integration: claude` in the user config; with claude,
    the transcript folder it names is where Claude Code keeps this project's (`ls` it)
    - Mac 2026-11-25: tried with claude; without it is the scripted part
- **The Editor Agent's tab** (#78 step 1, branch `feature/editor-agent-tab`, `agent-integration.md` §6.2) - scripted
  (`editor_agent`: `.agent start` with a fake `claude`: its own bottom tab named Editor Agent, the banner, plan mode, the
  answer in the shell, a second start shows it, not in the session)
  - [ ] Linux [x] Mac - the window: with `main.ai_integration: claude`, `.agent start` - the tab label stands out (bold,
    violet - `tab_editor_agent` in the theme), the banner line under the tab row stays while Claude runs full screen, Claude starts in plan mode (this starts a real
    agent: your account); its title doesn't rename the tab; Cmd/Ctrl+W on it asks, then stops it; `.panel move` on it
    says it stays; restart - it isn't brought back
    - Mac 2026-11-25: all of it, `Cmd+W` with the real agent too (it stops, the tab closes). Scripted with fake agents the same
      day: an agent that ignores SIGHUP outlives its tab
- **Questions from templates** (#78 step 3, branch `feature/editor-agent-ask`, `agent-integration.md` §6.4) - scripted
  (`editor_agent_template`, `editor_agent`: the tools' output in the consent, untracked files named only, unsaved files
  said, `.agent model` starts the agent over)
  - [ ] Linux [x] Mac - the window, with the real agent (your account): `.ask why` on a line; `.agent model sonnet` with the
    Editor Agent running - its tab comes back with Sonnet, the focus stays; your own `claude` still has its own model;
    then `.ask structure` - the consent names `sonnet`
    - Mac 2026-11-25: `.agent model`, `.ask why`, `.ask structure` used for real (Sonnet, Opus)
- **Messages tab** (#53 step 5) - scripted (`messages_tab`: the count in the label, Ctrl+F8 to the tab, Down + Enter, F8 on from there, Ctrl+Shift+W closes it - not the editor's file - then Ctrl+F8 is the modal)
  - [ ] Linux [x] Mac - the window: `- view: messages` in `panel.tabs` (a project with no session), `make` with errors in a Shell tab: 'Messages (N)' while it runs; `Cmd/Ctrl+F8` shows the tab; a double-click on a row goes there; `F8` moves the selection in the tab
- **`.theme use` at a level** (#59) - scripted (`theme_project`: a project config with its own theme, Keep / Remove, `--project`)
  - [ ] Linux [x] Mac - the window: in a project whose `.goatedit/config.yml` sets `main.theme`, `.theme use <other>` asks; Keep leaves this project's theme and says so, Remove takes it out of the project config and switches; `.theme list` names where the theme comes from
- **Text weight** (#54) - `sdl.text_gamma` (default 1.2, the user's pick - VS Code's 1.5 match was too dark; 1.0 = as before)
  - [x] Linux [x] Mac - the window, Dark 2026 or Mariana: text heavier than before, edges not blurred or blocky; `.cfg --user set sdl.text_gamma 1.0` + restart = the old look; side by side with VS Code (Mac 2026-11-19: 1.5 matches VS Code, 1.2 kept as the default)
- **A shell that ends** (#82) - scripted (`shell_ended`: `exit`, killed in full screen, from readline, the Editor Agent's tab)
  - [ ] Linux [x] Mac - the window: `exit` in the Shell tab - the notice, Enter: a new prompt below it; in the Claude tab, quit
    `claude` and `exit`: Enter starts `claude` again (its bootstrap); Linux also: `sleep 60 &` then `exit` - the notice comes at once
- **Unbound Ctrl keys go to the shell** (decided 2026-11-19) - scripted: `terminalcontroller ctrl_to_shell`
  - [ ] Linux [x] Mac - the window, at the local prompt: type `echo one two`, `Left` x4, `Ctrl+W` - the shell deletes `one`; `Ctrl+U` / `Ctrl+K` / `Ctrl+Y` work; `Ctrl+D` on an empty line does nothing (the shell stays); `Ctrl+T` (Linux) still opens Go to symbol
    - Mac 2026-11-25: all but `Ctrl+D` - after the others it ended the shell (readline had the line, every key went through).
      Fixed in `b56b4f80`; Mac 2026-11-26: `Ctrl+D` on the empty line leaves the shell.
      Fixed: held back on an empty line (`terminalcontroller ctrl_d_shell_owned`, zsh + bash in a pty); to try again
- **Font styles in themes** (#55)
  - [x] Linux [x] Mac - the window: `.theme use vscode-dark-2026`, open a `.md` file - `# headings`, `**strong**` and `---` bold, `*emphasis*` italic, links underlined; C++ looks as before (no bold names); `.theme use default theme` - code plain, Markdown headings / `**strong**` bold and `*emphasis*` italic (added by hand 2026-11-19)
- **Italic in the SDL window** - a synthetic slant (no italic face; theme font styles are #55)
  - [x] Linux [x] Mac - in the terminal: `printf '\e[3mitalic\e[0m \e[1;3mbold italic\e[0m plain\n'` - the first two lean right, descenders lean left, the last letter of a run isn't cut by the next cell
- **A save key** (#58)
  - [ ] Linux [x] Mac - the window: `Cmd+S` (Mac) / `Ctrl+S` (Linux) saves the active file, the `*` goes; with the terminal or tree focused it still saves the active file; another program rewrote the file: it asks (Overwrite / Reload / Cancel) as `.s` does (scripted: `save_key`, the Linux keymaps in a pty - Mac 2026-11-19 pass)
  - [ ] Linux - `nano` in the terminal panel: `Ctrl+S` is nano's save, not the editor's (an app owns the terminal - the key goes to it)
- **Undo clears the `*`** (#39)
  - [x] Linux [x] Mac - mistype, undo: the `*` goes after a pause; type a char + backspace: same; edit, save, undo: `*` stays (scripted: `undo_star`)
    - with autosave on (default 1 s) edit, save, undo is autosaved and the `*` then goes - right; the last part holds with `autosave_timeout_ms: 0`
- **Text encodings** (#16, open-bugs #15)
  - [x] Linux [x] Mac - open a Latin-1 file: å/ä/ö right, status line `cp1252`; edit + save: `git diff` shows only the edit (scripted: `latin1`)
- **Go to line, line numbers from 1** (#42, #43)
  - [x] Linux [x] Mac - `Esc g 42 Enter` and `.g 42`: on the line the gutter shows as 42; `Ctrl+[` comes back; status `l: 42` (scripted: `goto_line`)
- **Workspace tree clicks** (#1 / #15, `CommitLine: DoubleClick` in `workspace_keymap.yml`)
  - [x] Linux [x] Mac - double-click a closed folder: opens; again: closes
  - [x] Linux [x] Mac - Enter on a folder: toggles
  - [x] Linux [x] Mac - triple-click a folder: toggles once
  - [x] Linux [x] Mac - double-click a git-ignored folder (`cmake-build-debug`): its contents show
  - [x] Linux [x] Mac - double-click a file: opens
  - [x] Linux [x] Mac - Ctrl/Cmd+click a tree row: nothing happens in the editor (`mouse:` is not inherited)
- **Go-to click** (#2 / #15, `GotoToggle: "CopyPasteModifier + Click"` in `default_keymap.yml`)
  - [x] Linux [x] Mac - Ctrl/Cmd+click a function used in another file: jumps to its definition
  - [x] Linux [x] Mac - Ctrl/Cmd+`[`: back
  - [x] Linux [x] Mac - Ctrl/Cmd+click a declaration in a header: toggles to the definition
  - [x] Linux [x] Mac - plain click: only moves the caret; Ctrl/Cmd+click on whitespace: nothing
  - [x] Linux [x] Mac - Ctrl/Cmd+double-click a name: no second jump
  - [x] Linux [x] Mac - Ctrl/Cmd+Shift+click: no jump (modifiers match exactly now)
- **YAML Enter** (#4), in a `.yml`, Enter at the end of:
  - [x] Linux [x] Mac - `run: |-` -> next line indented 2; `  - run: >+` -> 6; `run: |  # x` -> 2
  - [x] Linux [x] Mac - `---` and `version: 1.0-` -> no indent
- **Git branch in the status line** (#5)
  - [x] Linux [x] Mac - `goatedit .` in this repo: `⎇ main` at the right of the status line
  - [x] Linux [x] Mac - `git switch -c tmp` in the terminal panel: `⎇ tmp` within ~1 s, no keypress
  - [x] Linux [x] Mac - `git switch --detach`: `⎇ (<sha>)`; `git switch main`: back
  - [x] Linux [x] Mac - opened on a folder outside any repo: nothing shown
- **Languages as data** (#10) - Linux built + tests green (743), not tried in the app
  - [x] Linux [x] Mac - a `.json` file highlights as before; `.ll` lists the language files with their paths (scripted: `json_ll`)
  - [x] Linux [x] Mac - `languages: { default: { tabsize: 8 } }` in the user config reaches json and cpp (scripted: `tabsize`)
- **Theme that can't load** (open-bugs #29 fix) - Linux built + tests green (774)
  - [x] Linux [x] Mac - `main.theme: nosuch.theme.yml`: starts, stderr says "no such theme file - using default.theme.yml" (scripted: `missing_theme`)
- **Minimap contrast** (usability §7 follow-up) - Linux built + tests green (774)
  - [x] Linux [x] Mac - a changed line's mark stands clear of the text; the viewport box is subtle
- **Big folder** (`max_scan_entries`, indexer cancel) - Linux built + tests green, measured by script, not by hand
  - [x] Linux [x] Mac - `goatedit .` in a big tree (`~/src/apus`, an npm project with `node_modules` not ignored): the window answers at once (scripted: `big_folder` - 60000 files, view switches ~120 ms while scanning)
  - [x] Linux [x] Mac - folders below the fourth level open when expanded; a session file deep in the tree reopens (scripted: `big_folder`)
  - [x] Linux [x] Mac - `.q!` right after start-up: exits at once (scripted: `big_folder`)
  - Mac 2026-11-17: responsive in `~/src`, but every quit crashed - the terminal's pty reader outlived its Shell. Fixed on `fix/shell-exit-crash` (808d5fb); re-checked 2026-11-17: the three above hold, quitting is instant, no crash
- **Single-folder project** (#23) - Mac checked in a pty (`--backend ansi`), not in the SDL app
  - [x] Linux [x] Mac - `goatedit a.txt .` in a repo with a `.goatedit`: stderr says "not a single-folder launch - project settings in '<dir>/.goatedit' not used"; no session restored; a file created in the terminal shows in the tree (scripted: `single_folder`)
  - [x] Linux [x] Mac - `goatedit .`: the session restores as before, no warning (scripted: `single_folder`)
  - Mac: not seen through `goat` - it launches via `open`, stderr goes nowhere. See #50
- **Quick mode without `]` / `[`** (#29)
  - [x] Linux [x] Mac - Esc, then `]`: no view switch; `Alt/Option+]` still cycles (scripted: `quick_bracket`)
- **Stale assets** (#24) - Mac build + scratch install checked
  - [x] Linux - `scripts/install.sh --user` after a file is removed from `Assets/Resources`: gone from `~/.local/share/goatedit` (scripted: `install_stale`, sandbox HOME)
- **Terminal Ctrl+C / xterm Alt** (#45)
  - [x] Linux [x] Mac - terminal: type `echo abc`, `Ctrl+C`: the text stays, a fresh prompt below, nothing runs
  - [x] Linux - `goatedit --backend ansi` in `uxterm`: `Alt+T` / `Alt+E` switch views (no `ô` typed); Alt works in uxterm after quitting as before
- **ANSI backend when there is no display** (#46)
  - [x] Linux - over ssh (no `-X`), plain `goatedit`: the ANSI backend
  - [x] Linux - in the desktop session: a window (scripted: `desktop_window`)
  - [x] Linux - `--backend sdl` with no display: fails with a message, no crash dump (#49; scripted: `sdl_no_display`)
  - [x] Mac - `--backend sdl` over ssh localhost: a window, as asked - the user is logged in at the desktop, so `cocoa` is there. It opens behind everything (in the Dock, works when picked): macOS' cooperative activation refuses focus to an app not started by the frontmost one - the reason `goat` launches through `open`. Not ours to fix. (Started as `/Applications/goatedit.app/Contents/MacOS/goatedit --backend sdl .`; without `--backend` the same start gives the ANSI backend, correctly)
  - [x] Mac - the window quits cleanly through `SDL_QUIT` (no `exit()` any more): SIGTERM, Cmd+Q and the close button - exit 0, no crash report (scripted by hand, 2026-11-17)
  - [x] Mac - `ssh localhost`, plain `goatedit`: the ANSI backend; from Terminal.app: a window
  - Mac 2026-11-17: `goat` over ssh opened a window - `open` starts the app with launchd's environment, no `SSH_CONNECTION`. Fixed on `fix/shell-exit-crash` (5658fc0): over ssh `goat` runs the binary in the terminal; needs `install-cli` to regenerate `~/.local/bin/goat`
- **xterm Ctrl chords in the ANSI backend** (#44)
  - [x] Linux - `goatedit` in `uxterm` (TERM=xterm) over ssh: `Ctrl+/` comments the line, `Ctrl+I` reformats the block (not a Tab), `Ctrl+]` jumps forward, `Ctrl+[` comes back; Tab, Enter, Backspace, `Ctrl+C` in the terminal as before; after quitting, the shell's `Ctrl+R` / `Ctrl+A` still work
    - Linux 2026-11-17: after `--backend ansi`, `Ctrl+R` in uxterm drew its search fg == bg. The editor left its last
      colours (the status line's) set on exit and xterm's `?1049l` doesn't restore colours. Fixed: `Terminal::Close` resets
      SGR before leaving the alt screen (`test_terminal_close`); checked by replaying the exit in uxterm. The rest of the
      item checked by hand in uxterm (2026-11-17)
- **Promote to terminal** (#47) - `Cmd/Ctrl+Enter` in the editor
  - [x] Linux [x] Mac - a line, no selection: it runs in the terminal, focus stays in the editor; a selection of several lines: all run, the selection stays (send again) (scripted: `promote`)
  - [x] Linux [x] Mac - `claude` in the terminal: a selected prompt arrives as one paste and is sent; `promote_sends_enter: no` in the user config: it waits in the chat unsent (scripted: `promote_paste` - a raw-mode program with bracketed paste on stands in for claude: `\e[200~...\e[201~` then `\r`, no `\r` with the setting)
- **CMake highlighting** (#11 step 1)
  - [x] Linux [x] Mac - open `CMakeLists.txt` and a `*.cmake`: commands blue (any case), `if`/`foreach`/`function` as keywords, `PUBLIC` / `REQUIRED` / `VERSION` red (not `public`), `${VAR}` (nested too, in strings too), `$<...>`, `#[[ ]]` comments over lines, `ON`/`OFF`; `.ll` lists `cmake` with `CMakeLists.txt`; `Cmd/Ctrl+/` comments with `#` (scripted: `cmake`)
    - Linux 2026-11-17: Ctrl+/ twice turned `#set(X 1)` into `et(X 1)` - uncommenting always removed 2 chars (any one-char
      prefix: CMake, YAML). Fixed in `Document::AddLineComment` (`test_document_comment_toggle`)
- **Esc in the ANSI backend** (a lone ESC waited out the 250 ms poll; now 25 ms - 253 -> 27 ms measured in a pty)
  - [x] Linux - `goatedit` in uxterm / over ssh: Esc into quick mode and a command feel immediate; Alt+T / Alt+E still switch views
- **Shell prompt at start-up** (#51) - checked in a pty on the ANSI backend, not in the SDL app
  - [x] Linux [x] Mac - start the app: the goat banner, then the shell's prompt below it at once, no key needed (scripted: `prompt_above`, `missing_theme`; Linux SDL2 checked too)
  - [x] Linux [x] Mac - type half a command in the terminal, then `.ll` in the editor: the list lands above the line, the half-typed command stays and runs when finished (scripted: `prompt_above`)
  - [x] Linux [x] Mac - the SDL app: same start-up, a coloured `PS1` keeps its colours after the banner
- **A dot-command typed at the terminal prompt** (#57)
  - [x] Linux [x] Mac - `.theme list` at the prompt: the command stays on its prompt line, the list right below it, then the next prompt - no blank rows; `.co` after `make` + a dot-command still copies make's output (scripted: `dot_at_prompt`, bash and zsh; unit `dotcommand_output_below`, `dotcommand_keeps_output`)
  - [ ] Linux [x] Mac - the window version, your own shell and prompt (the scripted run used a test prompt in a pty): type `.theme list` + Enter in the terminal panel - `you@host dir % .theme list` stays on its line, the list right below it, then ONE new prompt; no blank line, no empty prompt line (before: the command was gone and the list sat above the prompt, `screenshots/prompt_and_theme_problem.png`)
  - [x] Linux [x] Mac - quit with bash 5 as the shell (`SHELL=/opt/homebrew/bin/bash` on the Mac): the editor exits at once (scripted: `dot_at_prompt` quits; unit `process_shellclose_output_on_hup`)
    - Linux 2026-11-19: 865/865, checks 23/23 (bash 5.2; zsh not installed there, skipped) - every check quit clean
- **Start-up notices in the terminal panel** (#50)
  - [x] Linux [x] Mac - `goatedit a.txt .` in a repo with a `.goatedit`: "goatedit: not a single-folder launch ..." in the terminal panel, the prompt below it (scripted: `single_folder`)
  - [x] Linux [x] Mac - `main.theme: nosuch.theme.yml`: "goatedit: theme nosuch.theme.yml: no such theme file ..." in the panel (scripted: `missing_theme`)
  - [x] Mac - through `goat` (started with `open`, no stderr): the same notice in the panel - the case #50 was for
- **Terminal version on macOS with the Linux keymaps** (#48) - the scripted checks pass in a pty (all 14 that run on the Mac); the terminals themselves need a hand
  - [x] Mac - Terminal.app, `goatedit --backend ansi`: `Ctrl+S` saves, `Ctrl+Z` undoes, `Ctrl+F` finds (`Ctrl+[` is `Esc` there - a legacy collision); with "Use Option as Meta key" on: `Option+T` / `Option+E` switch views
    Mac [Gnilk 2026-11-19]: CTRL+S was never bound to save - right, no keymap binds a save (only `.s` and autosave): row #58
  - [x] Mac - Ghostty (kitty protocol): the same, plus `Ctrl+/` comments, `Ctrl+Enter` promotes to the terminal, `Ctrl+[` comes back after a jump
    - Mac 2026-11-18, Ghostty: `Ctrl+<letter>` and `Alt+1..9` work; `Cmd+V` pastes (Ghostty's own paste, arrives as a bracketed paste); `Cmd+Z` does nothing - right, `Cmd` is not bound in the Linux keymaps. `Ctrl+Enter` promotes to the terminal (`Cmd+Enter` is Ghostty's full-screen); several selected lines ran in bash. Start with `goat --backend ansi .` (runs in the terminal since `fix/goat-ansi`; needs `install-cli`)
  - [x] Mac - the SDL app is unchanged: `Cmd+S`, `Cmd+Z`, `Cmd+1..9`
  - [x] Mac - several lines `Ctrl+Enter`-promoted to bash 3.2 in the terminal version: both run, no `00~` (scripted: `promote`); by hand in Ghostty with `Ctrl+Enter` too; the SDL app with `Cmd+Enter` and `SHELL=/bin/bash`: [x] (2026-11-19)
- **Usability gaps** (#41) - the terminal version scripted (`drag_select`); Mac window checked by hand 2026-11-18
  - [ ] Linux [x] Mac - drag over text selects it, from where it was pressed (backwards too); dragging below the view scrolls it; a click drops the selection; `Shift+click` extends it
  - [ ] Linux [x] Mac - `Cmd/Ctrl+click` still jumps (no selection), double-click in the tree still opens
  - [x] Mac - `Opt+Left`/`Right` move by word, `Opt+Shift+Left`/`Right` select; `Opt+[`/`]` still cycle views
  - [x] Linux - `Tab` in the project tree goes to the next view; `Ctrl+Shift+Left`/`Right` select by word; `Alt+Left`/`Right` still cycle buffers (2026-11-18, the terminal version in a pty; also `Alt+Home`/`End`, `Alt+T`/`E` unchanged)
- **Themes folder** (#18)
  - [ ] Linux [x] Mac - after installing: starts with the default theme as before; `.theme --import <a VS Code theme>` lands in `~/.config/goatedit/themes/`, `main.theme: <it>.theme.yml` uses it; a theme imported before (in `~/.config/goatedit/` itself) still loads
    - Linux 2026-11-18: `install.sh --user` (sandbox HOME) installs `Themes/`, a reinstall over a pre-#18 install removes the old root `default.theme.yml` / `colors.json`; the installed binary starts with the default theme, no warning. The import part not tried by hand yet
- **Switch themes** (#19) - the terminal version scripted (`theme_use`)
  - [ ] Linux [x] Mac - the window: `.theme list`, `.theme use <one>` - editor, gutter, status line, tree, terminal and minimap all change at once; `.theme use default theme` back; restart keeps the choice
- **Dark 2026 (from VS Code)** (#20) - the terminal version scripted (`vscode_theme`: editor background, terminal red)
  - [ ] Linux [x] Mac - the window: `.theme use vscode-dark-2026` - looks like VS Code's Dark 2026 side by side (a C++ file: keywords, strings, comments, types); the terminal's `ls --color` / `git diff` colours read well
- **Short-file scroll window** (#35, open-bugs #30)
  - [x] Linux [x] Mac - a new file, a dozen lines, PageDown, then Enter in the middle: the top line stays until the view is full (scripted: `short_scroll`)

## Next - suggested order

### Now (decided 2026-12-09): a daily-use block, then back to the agentic path

The editor became the user's daily editor (another project, an agent beside it - 12-01), and daily use found small
irritations; #77 / #78 are built. So first a short block of what daily use needs, in this order: ~~**#83**~~ (done 12-09; trailing white
space kept - a save rewrites other people's lines), ~~**#85**~~ (way A done 12-09; a file changed on disk can't be missed - most of the work
is agentic, an agent edits files under the editor; 12-09: way A, a conflict bar - **then the diff engine and view, #67 /
#68, before anything else that builds on them** (#85's merge, way C, needs them), usability §21), ~~**#88**~~ (done 12-11; close files from the open-files list), ~~**#90**~~ (done 12-11; a URL in the terminal opens on click, mouse select and copy there), ~~**#92**~~ (done 12-11; `Cmd`/`Ctrl` held: what a click would open is underlined), ~~**#89**~~ (done 12-11; Go),
**#86** (confirmations to the status line). Then **back to the agentic baseline below - #76 / #74 first** (the user wants
to get back to the agentic features). #87 (drop SDL2) and #81 part 2 (Windows: §4.8 fonts, ConPTY - part 1 merged to dev 12-11) between blocks as they fit.

### The agentic baseline (reprioritised 2026-11-21, again after the tool pattern)

**The next couple of weeks (decided 2026-11-21): 1) the UI change - #77 (layouts: a right panel for the agent tab;
`usability-round.md` §19), 2) the integrated agent - #78 (`agent-integration.md`, `project-profile.md`), 3) the tools -
#76 and the rows below.** Unaware tools and the integrated agent both. #77 later: the Mac moves between a laptop screen and
a large monitor - the same layout in both places may not be wanted (`auto` by window shape may cover it; cross that bridge
then).

What the agentic features (`agentic-features.md`: graphs, type-diff, regular diff) stand on - the analysis is its "Baseline"
section. **Exploring, through separate tools** (its "Status" section): the editor writes a readable X, a tool (Python first)
makes Z, the editor shows Z. So the order is:
1. **The export** (#74) - the X.
2. **Tools over it** - type-diff (#69), extension points (#71), a module roll-up to try modules (#33), **a class + event-flow
   graph as a Graphviz PNG (#105)** - Python, outside the editor; each moves into C++ once its shape has settled. The
   graph is the one the user wanted most (2026-12-24): a design disagreement (the click-to-open wiring, #90 / #92) would
   have been easier to follow, and the counter-argument easier to check, with the classes and the event flow drawn. Its
   test case is that wiring.
3. **The image view as the first graph view** (#7, #65, #66, #13) - a tool's Graphviz PNG, shown and refreshed; then running a
   tool from the editor (#75).
4. **The live diff** (#67, #68) - native: a tool can't see unsaved edits.
5. **Native views** (#70, #72, #73) once the explorations show what they should be.

Code index steps 5 and 7 are not on the path; step 6 (calls / refs) only for call graphs, later.

| # | Item | Where | Size | Notes |
|---|---|---|---|---|
| 77 | Portrait and landscape layouts: `main.layout: portrait \| landscape \| auto`. Portrait = today (one bottom panel, all tabs). Landscape = a full-height right panel for `panel_right`'s tabs (the agent) next to the bottom one (the build). The status line stays on the splitter. **Built on `feature/layout-right-panel` (2026-11-23/24), for review:** start-up choice incl. `auto` (wider than 3:2); `auto` follows the window while running (a 0.1 margin, switched inside the resize so nothing is squeezed); `.layout [portrait\|landscape\|auto]` for this run; `.panel move` (the shown tab to the other panel, its home with it); tabs move between panels without closing (`TabbedView::TakeTab`); a tab's home in the session; `Opt/Alt+T` toggles between the panels (from outside: the one used last); promote looks right first; `split.panel_right`. **Left:** dragging a tab between panels; the bottom panel hidden when empty; maximise height in the right panel (not looked at) | usability §19 | done, for review | user 2026-11-25: Alt+T stays the toggle for now, 3:2 and 2/5 fine; open: `.layout` not saved (use `.cfg set main.layout`) |
| 78 | Agent integration: Unaware / Integrated (the editor's own question agent in its own tab) per project, a guided setup in modals (the agent surveys, proposes a manifest of where the truth lives, the user approves), channels (IDE lock file, an MCP server, the PTY, headless), consent - setup always asks, after it the user's settings - a question agent in its own tab, a shadow repo per agent turn | `agent-integration.md`, `project-profile.md` | ? | design, exploring - open: where the meta lives (sidecar repo?), AGENTS.md vs MCP instructions. Its settings: a project profile in `.goatedit/` (trust / description / editor settings), trust approved by hash outside the folder. **Started on `feature/agent-integration` (on #77), 2026-11-24, for review:** `AgentIntegration` + `none` (default) + `claude`, `main.ai_integration` (user config only), `.agent`. Next (decided 11-24, `agent-integration.md` §6.2): the User Agent stays a plain terminal tab; the Editor Agent's own tab - locked name, marker, banner, its own lifecycle - then placement, status line, typing; code/config renames wait for the user's read. **Step 1 on `feature/editor-agent-tab` (on the seam), 11-24, for review:** `.agent start` - the Editor Agent's tab (§6.2 items 2-5). **Step 2 on `feature/editor-agent-ask` (on step 1), 11-24, for review:** `.ask <question>` all the way round (§6.3) - consent modal every time, the agent started (dontAsk, answers only, the editor's session id) behind the shown tab, the prompt pasted in once it settles (`main.ai_settle_ms`, 3 s), `q_`/`a_` pairs in `.goatedit/agent_qa/`, the answer opened, `EA:` on the status line. Not yet tried with the real `claude` (a paid call - the user's go). **Step 3 on `feature/editor-agent-ask` (on step 2), 11-24, for review:** questions from templates (`agent-integration.md` §6.4) - `.ask why` (the caret's line) / `.ask structure [git revision]`, `.ask list`; tools shipped in `Tools/` (`why.py`, `typediff.py`), templates in `Questions/` + the user's `questions/` (never a project's), `goatedit --dump` (the start of #74). `.ask structure` used for real in another project (11-24); after it (11-25): the type-diff reads tracked files only, functions last, `.agent model <name>`, unsaved files said in the consent. Both questions run for real with Sonnet and Opus (11-25, Mac); after that: `why` finds where a copied line came from, untracked files the build names are scanned, the agent keeps out of old answers. Linux open |
| 76 | Questions about code, probes first: one rough script per kind of question (why, how invoked, tested, changed), run on a real change, judged by "did it tell me something new?" - only then a feature. 3 done on the Panel refactor (type-diff, no test names it, why) | `agentic-questions.md` | ongoing | **before the rows below** - they wait for what the probes show. 2026-12-24, over the export (#74): 3.4 how is this invoked (`flowgraph.py`, #105) - yes, static; 3.5 the written rules (`archrules.py`, `scripts/architecture-rules.ini`, in CI in place of `check-ui-boundary.sh`) - yes, found open-bugs #47 (#46: the rule was too broad, reworded). Next candidates: ownership / lifetime (borrowed by one, owned by another), feature location from an action |
| 74 | A readable export of the index - the "X" every tool reads: symbols and edges per file / tree, one fact per line (JSON lines or similar), sorted so two runs diff cleanly, `--at <rev>` scans a revision's text (`git show`). `gedit-bench --dump` is the start (aligned columns for a person today). The bench should also fail with a message, not a segfault, when its assets are missing (seen with a stale build) | `index-export.md`, `agentic-features.md` Status | half a day | **built 2026-12-24 on `feature/index-export`, for review:** `goatedit --export` / `gedit-bench --export` (JSON lines, format in `index-export.md`), `--at <rev>` for it and `--dump` (git ls-tree + show), `.gitignore` / `workspace.exclude` honoured (build folders out), names relative to the root, byte-identical runs; the bench says when its assets are missing, keeps its start folder and exits 1 on a failed export (`structuredump` module, checks `editor_agent_template` / `agent_tools` still pass). `typediff.py` still reads `--dump` - moving it onto the export is its own step |
| 69 | Structure diff as data (type-diff): the changed files scanned at the base (`Scan(text)` on `git show`) and now, symbols and edges (`inherits`, `holds` + ownership, `includes`) compared by qualified name; touched types from the hunks by extents. A dot-command + `gedit-bench --typediff <rev>` so an agent can ask | `agentic-features.md` Type-diff, `code-index.md` §10.3 | a day or two | **A Python tool over #74 first**, C++ once its shape has settled. Base: the branch point (`merge-base`) - reviewing a change in progress (2026-11-21) |
| 71 | Extension points: a type with two or more derived types that someone holds (directly or in a container); the scanner records pure virtuals (`= 0`). Marked in the relationship trees and in a type-diff (added / removed) | `agentic-features.md` Graphs | half a day | a Python tool over #74 first; the `= 0` flag goes into the scanner (and the export) |
| 33 | Code index step 4: modules | `code-index.md` | days | paused 2026-11-08 until the design is thought through. On the agentic path (2026-11-21): a type-diff's "new dependency between modules" needs it. Prototype the roll-up as a Python tool over #74 first - try modules before designing step 4 in C++ |
| 7 | Image view phase 0: `BufferBase`, `TextBuffer` / `ImageBuffer` | `image-view.md` §2.4 | a day | parked 2026-11-11 |
| 65 | The view container maps mode -> view (`std::map<DocumentViewMode, ViewBase *>` replaces primary / alternate); Text and Hex move onto it. Split out of #13 - every new mode (Image, Diff, maybe Graph) needs it | `image-view.md` §2.5, `agentic-features.md` Baseline | hours | **built 2026-12-24 on `feature/view-mode-map`, for review:** `EditorViewContainer::SetView(mode, view)` + `ViewFor` (a mode with no view -> the Text view), `ApplyViewMode` a lookup; the gutter and the overview blank for any mode but Text (`!= kText`, was `== kHex`); the session's mode names one table (`DOCUMENT_VIEW_MODE_NAMES`, an unknown name reads as Text). Tests `viewcontainer` (7), check `view_modes` (Alt+H / Alt+R, the mode back after a restart) |
| 66 | Pixel drawing in `DrawContext`: `DrawImagePixels` (source crop, pixel destination, scale mode) + a texture per image (image-view §3), and filled rect / line / polygon and text at a pixel position. SDL3 only (SDL2 is deprecated, #87); ANSI no-ops, each view has a character fallback | `image-view.md` §3, `agentic-features.md` Baseline | a day+ | **built 2026-12-24 on `feature/pixel-drawing`, for review:** units are the screen's pixels from the context's top left (`Pixels.h`); `PixelExtent()` (empty = cells only - the minimap asks it, not the screen); `FillRectPixels`, `DrawLinePixels` (a quad - one screen pixel is one), `FillConvexPolygonPixels` (a fan), `DrawTextPixels` / `MeasureTextPixels`, `DrawImagePixels`; every one cut at the context's edges. One `TextureCache` per renderer (`SDLScreen`), keyed by the new `PixelImage::Id` (the address could show a freed image's pixels), LRU over `sdl.image_cache_mb`, idle ones go after `sdl.image_cache_idle_s`. Tests `pixels` (12); hand test: the minimap (`to_hand-test.md`) |
| 13 | Image view phases 1-3 | `image-view.md` | days | after 7, #65, #66. Phases 1-2 and phase 3's re-decode on change on disk are on the agentic path: the image view is the **first graph view** - a tool's Graphviz PNG, refreshed when the tool rewrites it. The rest of phase 3 is not |
| 75 | Run a tool from the editor: a dot-command runs a configured tool on the export and opens what it writes (a PNG in the image view, a text report as a document); the view refreshes when the tool rewrites it. `Process` exists. Until then: run it in the terminal, open the result by hand | `agentic-features.md` Status | half a day | after 74, #13 |
| 67 | Revisions and a line diff: a file's text at any revision (`GitBase`, today HEAD only), the files changed between two revisions / the work tree, a read-only TextBuffer from a text, and an aligning line diff (Myers / histogram) over the line hashes - the right side is the buffer, unsaved edits included | `agentic-features.md` Baseline | a day | decided 2026-11-21: both - own diff for the live buffer, `git diff` parsed for history; one hunks / aligned-rows model the Diff view reads |
| 68 | Diff view mode: side by side, gap rows where the other side added (`DiffProjection`), scrolled together, both sides coloured, changes within a line, the joining shapes between the panes (#66; ANSI: coloured bands), a hunk with a few lines around, next / previous hunk | `agentic-features.md` Regular diff | days | after 65, 66, 67. Any two revisions: HEAD vs a point X, X stepped towards HEAD to watch a section evolve; the default base deferred |
| 70 | Type-diff view: #69 as a tree - added / removed / changed, a changed type expands to its holders and derived types (step 3 queries), rows jump | `agentic-features.md` Type-diff | days | after 69 (#33 for module lines). Waits for the tool's text report, opened as a document, to show what the view should be |
| 72 | Graph view: a layered layout (pure, headless tests) of a type's or module's neighbourhood (inherits, holds, module deps), drawn with #66, zoom / pan from the image viewport (#13 phase 2), nodes jump, `\|+\|` folds out an interface's members. D11 revised: drawn first | `agentic-features.md` Graphs, Decisions | days | **Waits for the PNG version** (#13 + #75 + Graphviz) to show what we want. | decided 2026-11-21: a generated document in the editor area; the layout a library + wrapper binary (own layered layout, grid-snapped; Graphviz `dot -Tplain` optional - look at OSS first). ANSI boxes / lines second |
| 73 | Graph diff: #72 over #69's before / after, what was added / removed coloured | `agentic-features.md` Type-diff | days | after 69, 72; a Graphviz PNG with colours first |
| 105 | Event flow for the graph: the classes of a feature and how events travel between them - who calls whom, and the callbacks / delegates one class hands another (`Set*Delegate`, a `std::function` member set from a lambda, a JS / keymap binding to an action). `calls` edges are code-index step 6 (§8, the noisiest edge), so a rough version first: a Python probe over the export (#74) plus what the scanner can add cheaply (a call's name and its enclosing method; a `std::function` member as a `holds` of a delegate), drawn as a Graphviz PNG beside the `inherits` / `holds` graph, looked at outside the editor (Preview) before any view is built. Judged on the click-to-open wiring (#90 / #92): could the disagreement have been settled from it? | `agentic-features.md` Graphs, `code-index.md` §8 | a day for the probe | filed 2026-12-24 (user); after #74. What it misses decides how much of step 6 comes onto the path. **Step 1 (2026-12-24, `feature/index-export`):** `Tools/typegraph.py` - the `inherits` / `holds` graph over the export, Graphviz PNG / SVG (focus by name or folder, `--out` / `--in` steps, folders as nested clusters, borrows don't rank, vocabulary value types left out and named). Judged on #90 / #92: it shows the ownership (TerminalView > TerminalController > TerminalScreen, the screen's way back through `ITerminalHost`) but **not the wiring** - RootView, TerminalView and MouseEvent are unlinked islands; the route (RootView -> the view under the pointer -> `DispatchMouseBinding` -> the keymap -> the action) is calls and parameters. **Step 2 (2026-12-24):** `Tools/flowgraph.py`, the probe - calls found in the bodies (the export's extents + the text), resolved through `this`, members, parameters, typed / `auto` locals, return types, template calls (`GetRootViewAs<RootView>()`); a call through a base fans out to the overrides (dashed); the action guarding a call (`== kActionX`, `case kActionX`) as its label; `--from A --to B` every path, `--from` / `--to` one way, only edges that step away from / towards the focus. On #90 / #92: `--from Runloop::ProcessMouseEvent --to OpenPlaceAtClick` draws the whole route - RootView's hit-test into `TerminalView::OnMouseEvent`, out to `Editor::DispatchMouseBinding` -> `Runloop::DispatchAction`, back in through `ViewBase::HandleAction` -> `TerminalView::OnAction` -> `OpenPlaceAtClick` under `kActionOpenPlaceAtClick` - all resolved, no guesses. Limits: ~2000 calls in `src/` unresolved (untyped receivers, names not unique), the guard is the nearest within 4 lines (can be wrong), virtual = any same-named method below (the export has no `virtual` / `override`), the keymap's data step (`ActionFromMouse` reads YAML) is not drawn. **Step 3 (2026-12-24):** deferred edges (a call in a lambda handed to `PostMessage` / a `Set*Handler` / a thread / a timer, 'via <poster>'); the invocation probe on `EditorView::ReInitView` - `agentic-questions.md` §3.4, verdict yes for 'how can this be reached' and 'who posts it' |
| 106 | More agents: Codex (`codex`) and Antigravity (`agy`) as `AgentIntegration`s beside `ClaudeAgent` - an implementation each + a line in `AgentIntegrations::Create` / `Names`. Per agent find: its read-only / plan mode (the Editor Agent answers, never edits), a session id, where its transcript lives (what a question cost), whether it turns on bracketed paste (`?2004`, which `IsSettled` waits for), the model switch (`.agent model`). Then the shipped `ai_agent`-style sections for a User Agent tab (#61) | `agent-integration.md` §6, `src/Core/Agent/` | half a day each | filed 2026-12-24 (user; both installed on the Mac). Codex was planned as the second implementation (`agent-integration.md`, its status) once its read-only flags are checked. Not on the graph path - between its steps |

### Other - not on that path

Still wanted; done between the baseline steps as they come up. #53's remaining steps, #17 / #62 (bugs and a blocker) first.

| # | Item | Where | Size | Notes |
|---|---|---|---|---|
| 98 | A terminal app's own copy: OSC 52 set -> the OS pasteboard (`TerminalController` doesn't implement `OnClipboardWrite`; through `ClipBoard`, E.18), a size cap, no reads; the tab's section gets `env:` (its shell's variables, after the host terminal's are dropped) - with `mouse_to_app` (#95) explained in `config.yml` per tab and app. So Claude Code's full-screen selection copies a long path whole, as in Ghostty | usability §26 | half a day + the setting | filed 2026-12-14 (user); after open-bugs #44; built 2026-12-21 on `feature/terminal-osc52` (stacked on `feature/terminal-mouse`): `TerminalController::OnClipboardWrite` - `c` / `p` / empty, base64 (`Core/Base64.h`), 1 MiB cap, no answer - to the main thread, `ClipBoard::CopyText` (the OS pasteboard), 'Copied from the terminal' on the status line; `env:` per tab (`PtySession::SetEnvironment`, after the host variables are dropped), stripped from a project config; `config.yml` comments (Claude Code full screen: `env: { TERM_PROGRAM: ghostty }`). No full-screen switch of its own found in Claude Code's binary (`CLAUDE_CODE_DISABLE_ALTERNATE_SCREEN` exists, untried) (`terminalcontroller osc52`, `process shelltabenv`, `config project_strip_anysection`, check `terminal_app_copy`) |
| 99 | The line being typed in a terminal tab wraps: prompt + input drawn over as many bottom rows as needed (today one `DrawStringAt`, cut at the right edge, caret too, until Enter lets the shell echo it), rows recorded as wrapped so a selection joins | usability §26 | half a day | filed 2026-12-14 (user); built 2026-12-21 on `feature/terminal-mouse`: `TerminalView::LayoutInputRows` (pure), the history moves up, the rows recorded as wrapped; a line taller than the view shows its last rows (`terminalcontroller inputrows`, check `terminal_input_wrap`). Up / Down unchanged (history) |
| 100 | Up / Down move one drawn row when lines wrap: today they step text lines (`VerticalNavigationViewModel`) with `wantedColumn` a column of the text line, so Up from column 5 below a line wrapped over 3 rows lands 3 rows up. Step through `WrapProjection`'s segments, the wanted column on-screen within the row (snap to a shorter row's end), the view scrolled by rows; wrap off unchanged. In the navigation model (`VerticalNavigationCLion` / `VSCode`, `pgupdown_content_first`), from a row source `Document` builds from `WrapProjection` - the styles today differ only in Page Up / Down, Home / End live in `Document`, the VS Code style is untested. With it Home / End into the model (decided 12-18): smart Home (first non-blank <-> column 0), on a wrapped line the row's start / end first | usability §27 | a day (+ half for Home / End in the model) | filed 2026-12-18 (user, `screenshots/Cursor_Movement_WrappedLine.png`); built 2026-12-21 on `feature/navigation-rows` (`vnav row* / home / end / styles_same`, `document wrap_lineup_onerow`); Page Up / Down still step lines; Mac hand-tested 12-21 (user), Linux SDL2 unchecked |
| 101 | Left / Right cross the line break: Left at column 0 to the end of the line above, Right at the end to the start of the line below (today `Document::OnActionStepLeft` / `StepRight` clamp); through the navigation model as `OnActionWordLeft` already does; Shift selects over the break | usability §28 | an hour or two | filed 2026-12-18 (user); built 2026-12-21 on `feature/navigation-rows` with #100 (`vnav stepleftright`, `document shiftright_linebreak`); Mac hand-tested 12-21 (user), Linux SDL2 unchecked |
| 102 | Java: `java.yml` on the generic engine (languages as data, as `go.yml`) - keywords / types / literals, `@Annotations`, `"""` text blocks across lines, char literals, numbers with `_`, `L` / `f` / `d` suffixes and hex floats (`GenericNumberMatcher`, done for Go), `/** */` Javadoc as a comment; `.java` extension. Then build messages: `javac` (`File.java:12: error: msg`, no column), Maven (`[ERROR] /path/File.java:[12,5] msg`), Gradle, stack traces at the program's own frame (`at pkg.Class.method(File.java:42)`). Tried on a large real tree as Go was (no line stuck, `gedit-bench --check`). Code index: later, own row | `support-languages.md` | half a day (+ half for build messages) | filed 2026-12-20 (user); built 2026-12-21, merged to dev (38b5d3a1): `java.yml`, javac / Maven / Gradle / stack-trace build messages, Java source roots in `ResolvePath`, `.ll [text]`; checks `java` (+ `cmake` / `go` / `json_ll` now `.ll <name>`); tried on Commons Lang + Gson. Mac checked; Linux SDL2 and hand test pending (a Java developer friend of the user will try it) |
| 103 | Markdown view: a third view mode for `.md` (Text / Hex / **Markdown**) - the file drawn as read: larger headings, bold / italic, lists, code blocks tinted; read-only first, one font family. Needs several font sizes (one `SDLFont` per size today is one), dynamic line height (rows by pixel, not by cell), wrapping by measured width. **Feasibility first** (the questions in its §2) | `markdown-view.md` | feasibility: a day; the view: days | filed 2026-12-21 (user); shares #65 (mode -> view map) and #66 (pixel drawing) with the image view |
| 104 | Clearer comments in the shipped config (`Assets/Resources/config.yml`) and similar user-facing files: each key says its default, its values one per line, which platform it applies to, and what wins over it (env vars, project config) - written for a user, not as a design note. The `sdl.video_driver` block (12-21) is the model; the merge-order header was wrong (it put `~/.local/share/goatedit` under user config) | docs / usability | - | an evening | filed 2026-12-22 (user) |
| 96 | `.cfg [--user \| --project] enable [<name>]` / `disable <name>`: features turned on from ready-made snippets (`Assets/Resources/ConfigSnippets/` + the user's `snippets/`, `# desc:` / `# level:` headers, defaults commented out); no name lists them and where each is enabled; written as text in `# >>> enable:` fences (a section already there gets only its missing keys); disable asks and removes; `--project` refuses a user-only snippet (`ProjectConfigPolicy`); a test checks the commented defaults against `config.yml`. First snippet `agent-panel`; the shipped `config.yml`'s commented block becomes one line | usability §25 | a day or two | filed 2026-12-14 (user). **After open-bugs #28** (lists merged by position) |
| 97 | `.restart`: quit as `.q` (asks about unsaved, saves the session), start the same executable with the same arguments (`Platform::RelaunchSelf` - spawn and exit; the bundle's binary on macOS; `CreateProcess` on Windows); a terminal running a command is named in a question first | usability §25 | half a day | filed 2026-12-14 (user); `.cfg set` / `enable` offer it |
| 95 | A terminal tab can keep the mouse from the app: `mouse_to_app: no` in the tab's terminal section - presses, motion and the wheel never forwarded, so drag / double / triple click select even when the app (Claude Code) reports the mouse; the shipped `ai_agent:` sets it. Today `Shift`+drag is the way. Checked: Claude Code goes full screen with the mouse only when `TERM_PROGRAM=ghostty`, which the tab inherits when the editor was started from Ghostty; in Ghostty the highlight is Claude Code's own selection. Found with it: a press forwarded to the app still hands the drag to our selection (`KeepsDragAfterPress`), so the app never gets the motion or the release (a #90 bug, fix first). Also: the tab drops the host terminal's variables; which mode an app runs in is the tab's `env:` (#98) - not plain mode for Claude Code, which breaks long lines | usability §24 | an hour or two | filed 2026-12-14 (user); built 2026-12-21 on `feature/terminal-mouse` with open-bugs #44: `mouse_to_app` (default yes; commented in `ai_agent:`), the host terminal's variables dropped (`PtySession::IsHostTerminalVariable`) (`terminalcontroller mouse_keptfromapp`, `process shellenv`, checks `terminal_mouse_kept`, `terminal_app_drag`); 2026-12-23: Claude Code 2.1.357 runs full screen in the tab (no `TERM_PROGRAM`) - the wheel on the alt screen goes to the app even with `no` (it was lost; `mouse_keptfromapp_wheel`) |
| 94 | Go in the code index: Go to symbol / definition in a Go tree - a `GoStructureScanner` beside the C++ one, on the generic structure engine; the receiver gives a method its type | `support-languages.md` §6, `code-index.md` | days | after #89 (highlighting, done 12-11). The user's everyday backend language |
| 93 | The #92 underline on the ANSI backend: gansi asks for `?1003` (any-event motion) instead of `?1002`; a move with no button (SGR button code 3, today mapped to button 4) becomes `kButtonNone`; `GansiScreen` sends it as `Hover` without a modifier (deduped by cell, as SDL's `PostPointerMove`), `Move` with one; `GansiDrawContext::DrawUnderline` sets the underline attribute (SGR 4) on the cells already drawn - inverse instead only if underline reads badly somewhere. Limits: terminals never report `Cmd` (the Mac's ANSI build needs a `Ctrl` binding - `Cmd+click` can't work there today either); whether `Ctrl`+motion reaches the app depends on the host terminal (GNOME Terminal / Konsole / kitty have their own `Ctrl+click` links) - try each; no key-up, so letting go shows at the next move | `src/ext/gansi` (`Caps::EnableMouse`), `GansiScreen`, `GansiDrawContext` | an hour or two + trying terminals | **low priority** (user 2026-12-11, after #92). the terminal version matters most on Linux |
| 87 | Drop SDL2: SDL3 on Linux too - CMake fetches and builds it (static) where the system has no `libsdl3-dev` (Ubuntu 24.04; packaged from 25.04); remove `src/Core/Graphics/SDL2` and the `GEDIT_USE_SDL2` branches; CLAUDE.md, build docs, `.deb` / AppImage deps. Then hand-test Linux: keys (`Alt` UI keys), X11 scaling, clipboard, IME, the window checks | `CMakeLists.txt`, `src/Core/Graphics/` | half a day - a day | user 2026-12-05: yes - SDL2 is only there because the Linux box hasn't got SDL3 (source build is fine; the box may be upgraded). Every SDL fix is done twice today (#39); Windows is SDL3 only already. After `fix/ignored-folders-console` is merged. **Step 1 done 2026-12-21:** SDL3 is the default on Linux (system package, else fetched static - CI installs the X11 / Wayland headers for it); SDL2 kept, deprecated (CMake `DEPRECATION`, a log warning at start, `SDL2/DEPRECATED.md`). 12-21 (evening) X11 by default (`sdl.video_driver`), the app id. Linux basics on SDL3 passed 12-21 (start / place / icon, scaling, `Alt` keys, clipboard, typing, mouse, resize, quit) - `Ctrl` keys not tried. Next: the rest of the Linux window checks on SDL3 (`linux-sdl3-checks.md`, newest first; none before 2027-01 - no Linux box over Christmas), then delete `src/Core/Graphics/SDL2` and the `GEDIT_USE_SDL2` branches |
| 86 | Simple confirmations to the status line: a `StatusBar` JS module (`StatusBar.Show(msg)`, beside `Console`) over `Editor::ShowStatusMessage` (4 s, fixed); a redraw when the message runs out (today it stays until the next redraw); then sort the plugins' 98 `Console.WriteLine`s - confirmations (`Buffer saved`, `Reloaded`) to the status line, output asked for (`.theme list`, `.help`) stays in the console, errors both | `TerminalController` / `ConsoleAPIWrapper` | a day | from open-bugs #42 (fixed); user 2026-12-01: the function exists, no refactor; no special messages tab; built 2026-12-21 on `feature/status-messages`: `StatusBar.Show` (beside `Console`, the same argument join), a timer redraws when the message runs out, the message now goes after the view's info (a save no longer hides `*`); plugins sorted - confirmations (save, save as, reload, reformat, set encoding / line endings / layout, show / hide view, theme reload, nothing to copy) to the status line, queries stay in the console, errors both (checks `status_confirm`, `console_not_agent`); Linux SDL3 12-21: save, error, the message runs out - passed; `.rl` / `.fmf` / `.encoding` / `.line_endings` not tried |
| 85 | A file changed on disk, merged instead of chosen (way C, usability §21): base = the text as last loaded / saved, mine = the buffer, theirs = the disk - lines apart merge by themselves (a notice, their lines marked), only overlapping ones are a conflict, shown in the bar with take mine / take theirs | usability §21 | days | way A (the bar) built 12-09; **after #67 / #68** - the line diff and the diff view are what it stands on |
| 81 | Windows port (SDL3 only). **Part 1 merged to dev 2026-12-11** (`feature/windows-port`, closed there): phase 0 (the platform layer - `Platform`, `UserDirs`, `FolderMonitor::Create`, `PtySession`, `Process::Create`; line endings kept), phase 1 (clang-cl build, manifest, the window at 300 %, AltGr), phase 2 (paths, MSVC build messages, `windows.project_folders`, no console), phase 3 (`ProcessWindows`, git), §4.7 (the folder monitor). On the XPS at 12-11 (b4801b5d): builds, 1083 unit tests with only the 5 agent ones failing (phase 5); the window checked by hand (tree, a Go file, the disk-change bar). Found closing it: a ~35 s start on Windows - the workspace tree was built with `TreeView::AddItem`, which re-flattens all rows per item (quadratic; seconds in Windows' debug build, twice: the session's layout restore and git's first change set) - now `AddItemNoFlatten` + one `FinishAdding`; and `.gitignore` named each build folder, so `cmake-build-windows-debug/` (1800 fetched C/C++ sources) wasn't ignored - now `cmake-build-*/`. **Part 2** (`feature/windows-part2` from dev when it starts): §4.8 font fallback (DirectWrite), §4.9 crash handler, phase 4 ConPTY (the terminal panel - none on Windows yet), phase 5 the agent; quitting is slow (very slow right after a start - the user: not worth time now); the `workspace` module's `openfolder*` cases once took 12-17 s on the XPS right after a reboot (fine again later); the hand tests in "To try in the app" (Windows phases 2-3) | `windows-port.md` (on main) | part 2: 1-2 weeks | analysis 2026-11-24, decisions taken; ConPTY decided 11-26 (Microsoft's NuGet conpty.dll + OpenConsole.exe next to the exe) |
| 80 | Scrolling in modals: a `ConfirmModal` (or any modal) whose text is taller than the screen scrolls - keys and wheel, and a scroll bar or a 'more below' mark. Today the text is cut at the screen's edge; `.ask`'s consent puts Send / Cancel above the prompt (`kChoicePlacement::kAbove`) as the workaround (user, 2026-11-24) | `src/Core/UI/Modals/ConfirmModal.*`, `agent-integration.md` §6.4 | half a day | the consent shows a prompt the user can't read in full until then |
| 53 | Tabs in the lower panel (CLion style): a generic `TabbedView` in the UI toolkit first, then several terminals (one for an AI agent - the `PromoteToTerminal` target), a Messages tab (#52), a CMake / build tab | `panel-tabs.md` | days | steps 1-3 built 2026-11-19: `TabbedView`, the lower panel is one, several terminals (`Cmd+T`/`Cmd+W`, Linux `Ctrl+Shift+T`/`W`; tabs kept across a restart). step 4 built 2026-11-20 (configured tabs, the AI terminal - `panel.tabs`, `inherit:` for config sections, settings handed over, `PanelView`, `promote_target`). step 5 Messages tab built 2026-11-20 (`view: messages`). Next: a CMake / build tab, 6 close buttons (#26). Idea 2026-11-18; decisions in §6 (one container replaces "the terminal", the `SwitchToBuffer` keys (Mac `Cmd/Opt+1..9`, Linux `Alt+1..9`) per focused container, default tabs from config, tab row hidden with one tab); close buttons need #26 |
| 17 | A config list overwrites the default list by position | open-bugs #28 | half a day | idea: an immutable merge that returns a new tree; `LanguageFileSet::Merge` is the model. **Blocks #61** (a project's `panel.tabs`, a user's `bootstrap:` over a shipped one) |
| 62 | `ConfigFilePatcher` (`.cfg`) appends to / removes from a list in place, comments kept - today it writes one scalar | `ConfigFilePatcher` | half a day | **blocks #61** (`.panel add` appends to `panel.tabs`) |
| 61 | Ready-made panel tabs: sections (`claude:`, `codex:`, ... with a `label`) ship in the default config; `.panel add / del / list [--project] <section>` adds / removes `{ name, config }` in `panel.tabs` and opens / closes the tab now | usability §17 | a day | idea 2026-11-20; **after #17 and #62** |
| 56 | `--geometry WxH[+X+Y]` (X11 style) for the window version: size, and position if given - wins over the session's saved geometry. For test windows and screenshots (they open at the display's default size), and anyone who wants a fixed start | `Editor` args -> `ScreenBase::SetRequestedWindowGeometry` (the session already feeds it, `Editor.cpp` ~1226) | hours | asked 2026-11-18; not saved back into the session? (decide) |
| 60 | The minimap follows soft wrap: one minimap line per wrapped row, as VS Code draws it (today a wrapped paragraph is one long dense line - VS Code's map of a Markdown file is ~25% longer and airier, `screenshots/Minimap_Editor_vs_VSCode.png`). `OverviewMap` / `Minimap::Render` over the `WrapProjection` rows; the viewport box and clicks in rows | `Minimap`, `OverviewView`, `WrapProjection` | half a day | found 2026-11-19 |
| 63 | Build errors / warnings as marks in the minimap (`OverviewMap` gets the kinds, from `BuildMessages::LineMarks` as the gutter). Low - the Messages tab is what is used | `usability-round.md` §18 | hours | note only 2026-11-20 |
| 64 | Terminal: copy an older command's output (split from #32) - `.co` copies only the last *shell* command's, never a dot-command's (2026-11-19: a `.theme list` result could only be shared as a screenshot) | `terminal-vt.md` "Next" | ? | idea, not decided - a copy modal? |
| 12 | Languages phase 3: the user directory, `.lang_reload`, `override: yes` | `support-languages.md` | a day | user language dirs aren't read yet |
| 6 | Gansi copy fallback: `pbcopy` / `xclip` / `wl-copy` when local | open-bugs #20 notes | half a day | fits with #20 |
| 25 | `Cmd` held underlines a name a click would jump from | usability §14 | half a day | decided: only names the index resolves, an underline; needs the hover plumbing (as 26, 27) |
| 26 | Button widget in the UI toolkit | usability §16 | a day | needed by 27 |
| 27 | Close button per file in the header (`*` / `x`, CLion style) | usability §15 | half a day | after 26 |
| 8 | Key binding groups: `FunctionModifier`, `CodeNavigationModifier`, `docs/keybindings.md` | usability §11 | days | decide the `CodeNavigationModifier` key first |
| 28 | Key bindings for script commands (`ReformatLine` as a quick command) | usability §4 | ? | note, not scheduled |
| 30 | Workspace text search on `Cmd+Shift+F` | usability §3 c | days | design first |
| 14 | Languages phase 4: every language from a file; `indent.yml` / `autopairs.yml` move in | `support-languages.md` §2.2 | days | |
| 31 | The minimap in the terminal (Gansi graphics: kitty / sixel) | usability §7 step 3 | days | |
| 34 | Per-block syntax highlighting in the terminal | `syntax-blocks.md` | days | deferred |
| 36 | An "open folder" command (a dot-command and/or a key) - open a folder as the project after start-up | - | ? | no command for it yet; since #23 only `goatedit <one folder>` is a project, so this is the other way in. Design: what happens to the open files and the session |

Smaller bugs not ranked yet: open-bugs #24 (readline history extras),
#26 (`/usage` glyphs).

## Done

| # | Item | When |
|---|---|---|
| 89 | Go: `go.yml` on the generic engine - `func` / method / generic names (a new state setting, `after_name:`), `type` names, `"..."` / `` `raw` `` across lines / runes, hex floats (`0x1p-2`, in `GenericNumberMatcher`) and the `i` suffix; `gomod.yml` for `go.mod` / `go.work`. Indenting with tabs: `insert_spaces: no` was read by nothing (always spaces) - now one chokepoint, `Document::IndentText`, for Enter, `{\|}`, the dedent on a closer, Tab / Shift+Tab, reformat, block wrap; `Line::Unindent` takes one tab. Build messages: `go build` / `vet` (`file.go:12:5: msg`, no `error:`), `go test` failures (named by the case; `-v` too; `go test ./...` finds the package's folder from the import path), `panic` / `fatal error` traces at the program's own frame. Tried on Go's own tree: 8097 files, no line stuck. Known: `func() *Node {` colours `Node` as the name; a grouped `type ( )` stays plain. Go in the code index: #94 (`datalanguage aftername / go_*`, `document indent_tabs*`, `indent text`, `buildmessages go*`, check `go`) | 2026-12-11 |
| 92 | `Cmd`/`Ctrl` held over what a click in the terminal opens underlines it - a URL (on every row it is wrapped over), else a `file:line` whose file is there; only with the modifiers of the keymap's `OpenPlaceAtClick` binding. The backends (SDL2 / SDL3) send a move with no button held as `Move` + `MouseEvent::kButtonNone` while a modifier is held (else `Hover` as before), when the cell or the modifiers change; `RootView` routes it to the view under the pointer like a press, without focus or drag, and sends a new `kMouseEventKind_Leave` to the view that had it when the pointer reaches another or the modifier is let go (not to one that has left the tree - `ViewBase::ContainsView`). Found on the way: a buttonless move ends a drag whose release was lost; focus follows only a press / wheel (any move did); `ForwardMouseToApp` sent a buttonless move as *left* (a fake drag in vim / claude) - now `kNone`, which gvt drops for `?1002`; `MessagesView` copied and sorted every message on any mouse event. Drawn with a new `DrawContext::DrawUnderline` (the underline attribute's line, over the text as it is). `TextUrl::SpanAt` / `SpansAt`, `TextPlace` says where it is written (`start` / `end`). Limits: `Cmd` pressed without moving shows nothing until the pointer moves; not on the ANSI backend (`?1002`) (`layout modifier_move*`, `texturl spans / underline*`, `buildmessages textplace`) | 2026-12-11 |
| 90 | The terminal and the mouse (usability §23). Part 1: `Cmd`/`Ctrl`+click on a URL (`http://`, `https://`, `file://`) opens it in the browser - a URL the terminal wrapped over rows read whole (gvt's soft-wrap flag now kept into the scrollback, `TerminalScreen::IsAbsRowWrapped`), its end found in running text (`TextUrl`); through `Platform::OpenURLCommand` (`open` / `xdg-open` / rundll32), run with `Process`, no shell. Part 2: drag selects, double click a word (a path, a URL), triple click the line (its wrapped rows too), `Shift`+drag past an app that reports the mouse; held in absolute rows (`TerminalSelection`, pure), so output scrolling leaves it on its text; a drag past the top scrolls into the scrollback; drawn as the editor's selection overlay; `Cmd+C` copies (Linux / Windows `Ctrl+Shift+C`, `Ctrl+Shift+V` pastes - `Ctrl+C` stays the interrupt), through the OS pasteboard; typing drops it. The click tracker counts triple clicks now (1, 2, 3, then 1). Left: the underline on hover - #92; a wide character in a scrollback row shifts the columns after it by one (`terminalselection`, `texturl`, checks `terminal_url`, `terminal_select`) | 2026-12-11 |
| 88 | Close files from the open-files list (usability §22): `Cmd+W` / `Ctrl+W` closes the selected file, the list stays with its filter, the row after it selected; unsaved changes ask as `.cb` does, on top of the list; the last file closed closes it. The list's own keymap (`openfiles_keymap`, inherits `modal_keymap`) - a modal names its keymap (`ModalView::KeymapName`), told up whenever the top modal changes, so the question gets plain modal keys and the list its own back; the status row names the key from the keymap (`KeyMapping::KeyText`). Found on the way: closing a file that wasn't the edited one moved the editor to the edited one's neighbour (`Editor::CloseDocument`); and on the Mac the bundle's assets were copied only when the binary relinked - an asset-only change never reached `goatedit.app` (now mirrored on every build). Marking several to close at once: not done - only if one at a time is still slow (`openfiles closeother / closefromlist / closeunsaved`, check `openfiles_close`) | 2026-12-11 |
| 91 | `.solve` / `.=`: an expression solver in decimal, hex (`0x`, `$`, `x`) and binary (`0b`, `%`), answered as the old `solve` tool did (`21, 0x15, %0001 0101`) - a JS plugin (`Scripts/solve.js`) over a module (`modules/expsolver.js`, C's operators and precedence + `**`, 64-bit bit operators, a caret under a mistake). `require()` fixed on the way: it read `modules/` from the working directory (dead since assets moved), now `<plugin_directory>/modules/` from the system or user assets, never a project's; an id with a path refused (`jsengine solve* / require`, check `solve`; 2913 random expressions agree with C's int64) | 2026-12-11 |
| 85 | A file changed on disk can't be missed (way A, usability §21): a bar between the editor's header and its text - a conflict (unsaved edits + the file rewritten) in amber until a save or reload ends it, with `.rl!` / `.s!`; a silent reload of the shown file in slate for 4 s, with the lines that changed; `[!]` in the tree too (`DiskChangeNotice`, `DiskChangeBarView`; `reload lines` / `notice`, check `disk_change_bar`). The merge (way C) stays open as #85 | 2026-12-09 |
| 83 | Trailing white space kept: the load keeps it and a save writes untouched lines back as read - no more stray diffs in repos edited here; a line you changed loses its trailing blanks in the file, never in the buffer (an autosave mid-word keeps the space); undo / a line moved whole count as untouched; `main.trim_trailing_whitespace: edited \| all \| none`. Undo had lost a deleted line's blanks too (`Line`'s ctor trimmed) - the terminal trims its own rows now (`lineendings trailing*`, check `trailing_whitespace`) | 2026-12-09 |
| 84 | The app icon no longer reads as 'selected' in Cmd+Tab: the green frame painted out, the plate opaque, macOS corners (the goat still breaks out of it), Apple's 824-of-1024 grid with a soft shadow; `.icns`, window icon, Linux `.png` / `.svg`, Windows `.ico` - all from `Assets/Graphics/convert.sh` (usability §20) | 2026-12-09 |
| 82 | A shell that ends (`exit`, killed) says so in its panel - `[the shell ended - Enter starts a new one]`, modes a program left on reset; Enter starts one in the same tab (scrollback kept, bootstrap run, a typed line kept for the next Enter), dot-commands still run. The Editor Agent's tab: `.agent start` replaces it (`Shell::SetExitDelegate`, `TerminalController::RestartShell`; `shell_ended`, `process_shellexit`) | 2026-11-25 |
| 79 | Quit or a closed terminal tab no longer hangs for good: the pty master is close-on-exec (later shells held earlier tabs' masters), the child closes inherited fds, the foreground job gets the hangup, the reap is bounded (open-bugs #36, `fixed-bugs.md`) | 2026-11-24 |
| 32 | ~~Terminal: run `claude` inside goatedit (the gvt exit criterion)~~ - works; closed by the user | 2026-11-20 |
| 52 | ~~Build messages~~ - errors / warnings read from a build in the terminal as it runs (gcc / clang, CMake, make, trun, python, rustc / cargo, ld / lld): `F8` / `Shift+F8`, the `Cmd/Ctrl+F8` list or the Messages tab with the source line under each message, the line's number coloured in the gutter, `Cmd/Ctrl+click` a `file:line` in the terminal, `Terminal.GetMessages()` | 2026-11-20 |
| 11 | ~~Languages phase 2, step 2: Python~~ - `python.yml` (`.py .pyw .pyi`), the tokenizer's prefix rule (`@decorator`), `def` / `class` names, every string prefix, `:` indents; a lone `\` in a string no longer stops the line (also `cmake.yml`). With #52's Python matcher: `python3 x.py` in the panel, `F8` to the line that raised | 2026-11-20 |
| 54 | Text weight: `GlyphFont::CoverageCurve` (alpha = coverage^(1/gamma)) applied when a glyph page is uploaded (both SDL backends, nothing per frame); `sdl.text_gamma`, default 1.2 (1.5 matches VS Code - the user prefers lighter) | 2026-11-19 |
| 55 | Font styles in themes: `font_styles` in colors.json (bold / italic / underline / strikethrough by content key), a token takes its class's style with its colour; the importer resolves VS Code's `fontStyle` / Sublime's `font_style` on its own (never from a context rule); Dark 2026 regenerated - bold headings, italic emphasis (`theme-collection.md` §6). The SDL window draws italic as a slant (same day) | 2026-11-19 |
| 59 | `.theme use [--user \| --project] <name>` (`--user` the default): the theme follows the config that wins. `--user` in a project whose config sets its own `main.theme` asks - remove it from the project (`ConfigFilePatcher::RemoveScalar`, comments kept), keep the project's (the choice is saved for other projects, this one stays and says so), or cancel. `.theme list` says where `main.theme` comes from. With it: `.cfg --user\|--project unset <key>` | 2026-11-19 |
| 58 | A save key: `Cmd+S` (Mac window) / `Ctrl+S` (Linux, the terminal version) - a `Save` action in `default_keymap.yml`, handled globally (any view) by running the `.s` command (`PluginExecutor::Execute`), so a file changed on disk still asks. In the terminal an app (nano) still gets the key | 2026-11-19 |
| 57 | A dot-command typed at the terminal prompt reads like a shell command: the command stays on its prompt line, the output below it, then the next prompt (since #51 the output went above the prompt it was typed at, and the command was gone). `.co` still copies the shell command's output before it (`TerminalScreen::MarkOutputEnd`) | 2026-11-19 |
| - | Quit hung with bash 5 as the shell (Mac): bash writes on the hangup and exits, the reader no longer reads the pty, and macOS keeps the exiting shell until its output drains - `SIGKILL` doesn't help. `Shell::ReapChild` closes our end of the pty first | 2026-11-19 |
| 20 | Dark 2026 (from VS Code) shipped: VS Code's theme files kept as source (`Assets/ThemeSources/vscode/`, MIT, commit pinned), converted by the editor's own importer + an overlay (our name, VS Code's terminal colours) with `scripts/gen-themes.py`, the result committed; `Themes/LICENSES.md`. `--check` is the `themes_gen` check | 2026-11-18 |
| 19 | `.theme list` (yours and the shipped ones, the current one marked) and `.theme use <name>` - switches live (the open documents are highlighted again, the terminal's palette follows) and saves `main.theme` in the user config. `.theme_reload` now updates the syntax colours too | 2026-11-18 |
| 18 | Themes in a folder of their own: shipped ones in `Themes/` (the default moved there, `default.colors.json`), the user's in `~/.config/goatedit/themes/` (the importer writes there); themes imported before still load (`Theme::Locate`) | 2026-11-18 |
| 41 | Gaps from `usage.md`: word left/right on macOS (`Opt+Left`/`Right`, CLion's; `Shift` extends, both platforms); drag to select in the editor (and `Shift+click`; the terminal version too); `Tab` out of the Linux project tree; `.openfolder` unregistered (comes with #36). Found with it: Alt wasn't matched on special keys (`Opt+Left` took `NavigateLeft`) | 2026-11-18 |
| - | `Line::AttributeAt` gave the first span for any position in the last one (open-bugs #1); word left from a line's last token went to column 0. Word left/right step between span starts now | 2026-11-18 |
| 40 | User documentation: `docs/keys.md`, every binding (per keymap, both platforms), mouse binding and command, generated from the shipped keymaps and `jsplugs.yml` by `scripts/gen-keys.py` (`--check`; the `keys_doc` check) - it can't drift. `usage.md` stays the short guide, links to it. `hexview_keymap` named in `config.yml` (it fell back to the default keymap by accident) | 2026-11-18 |
| 48 | ANSI backend on macOS takes the Linux keymaps (`Ctrl` for functionality, `Alt` for the UI): a terminal never sends `Cmd`. `KeyMapping::SetConfigSection`, set by `Editor` with the backend. Also #9 (the same change). Found with it: several lines promoted to a shell that never asked for bracketed paste (macOS bash 3.2) got the brackets as text (`00~`) - now the modes the shell asked for | 2026-11-18 |
| 50 | Start-up notices (a project's settings not used, a theme or language file that can't load, a missing file argument, the old user dir, a cwd outside home) go to the terminal panel too, after the banner - stderr is lost through `goat` / a launcher (`StartupNotices`, `Editor::Notice`) | 2026-11-18 |
| 51 | Console output (the start-up banner, plugins) goes above the shell's prompt, which is drawn again below it - on the Mac bash's prompt arrived before the banner and was pushed off the panel until a key (`TerminalScreen::WriteAboveCursorLine`, gvt `EncodeRow`) | 2026-11-18 |
| 1 | Double-click (and Enter) on a folder expands or collapses it (usability §10) | 2026-11-12 |
| 2 | `Cmd+click` / `Ctrl+click` jumps as `Cmd+B` does (code-index §5.6) | 2026-11-12 |
| 3 | Checked: `GotoImplementation` starts no stray selection (usability §11) | 2026-11-12 |
| 4 | YAML: `\|-` / `>+` headers auto-indent the next line | 2026-11-12 |
| 5 | The git branch in the status line (usability §9) | 2026-11-12 |
| 10 | Languages as data, phase 1: `DataLanguage`, `json.yml`, `JSONLanguage` deleted | 2026-11-13 |
| 15 | Mouse bindings: a `mouse:` section in the keymaps (usability §13) | 2026-11-12 |
| - | Minimap contrast: marks gap, damped text, `overlay_strength` (usability §7 follow-up) | 2026-11-13 |
| - | A theme that can't load falls back to the default (open-bugs #29) | 2026-11-13 |
| - | Theme import writes author / license / copyright / source (`theme-collection.md` §3) | 2026-11-13 |
| 42 | Go to line: `.goto <line>` / `.g <line>`, quick mode `g` types `.g ` (a jump - `Cmd+[` comes back) | 2026-11-16 |
| 43 | Line numbers count from 1 in the gutter and the status line (they showed the 0-based index; `.goto`, Find and Go to symbol already counted from 1) | 2026-11-16 |
| 16 | Data loss: a Latin-1 file was cut on open and save - now detected, decoded, saved back as it was (open-bugs #15) | 2026-11-16 |
| 45 | Terminal `Ctrl+C` at the prompt abandons the line (a fresh prompt below, as a shell does; was ignored on Linux, typed `c` in the ANSI backend); gansi asks xterm for `metaSendsEscape` so Alt works in uxterm (it set the 8th bit) | 2026-11-17 |
| 11 | CMake highlighting (languages phase 2, step 1): `cmake.yml` for `CMakeLists.txt` (a language file's `filenames:` now register) and `*.cmake`. The engine gained `case_sensitive` (language and entry), `numbers: generic` (`GenericNumberMatcher`), and the `function` / `macro` / `enum_value` classes for a data file - kept by the semantic-names pass when the language's syntax gives them | 2026-11-17 |
| 47 | Promote to terminal: `Cmd/Ctrl+Enter` (`PromoteToTerminal`) sends the editor's selection - or the line, with none - to the terminal, not via the clipboard, and Enter after it (`terminal.promote_sends_enter`, default yes). An app gets a paste (bracketed when it asked) + `\r`; one line at the local prompt runs as typed; several go to readline and run. Focus stays in the editor, the selection stays | 2026-11-17 |
| 44 | xterm Ctrl chords in the ANSI backend: gansi asks for modifyOtherKeys level 2 alongside Kitty (`CSI > 4;2 m`, back to the terminal's own on close with `CSI > 4 m`) and parses `CSI 27;mod;cp ~` - `Ctrl+/`, `Ctrl+I` apart from Tab, `Ctrl+]`, `Ctrl+Shift+<letter>`. Not for Terminal.app or a dumb TERM | 2026-11-17 |
| 49 | SDL with no display fails with a message: a video driver that puts no window on a desktop (kmsdrm, offscreen, dummy - what SDL falls through to with no X/Wayland) is refused unless `SDL_VIDEODRIVER` asks for it (`Core/Graphics/WindowingVideoDriver.h`); `SDL_QUIT` (SIGTERM, window close) goes through `Runloop::StopRunLoop` and main's close instead of `SDL_Quit(); exit(0)`, which ran `~SDLFontManager` on a dead renderer (SIGSEGV). SDL2 + SDL3 | 2026-11-17 |
| 46 | No display, no window: a launch without `--backend` picks the ANSI backend when neither `DISPLAY` nor `WAYLAND_DISPLAY` is set (as before, also for a `tty` session); on macOS when logged in over ssh (`SSH_CONNECTION` / `SSH_TTY`). `--backend` and a desktop launch still win | 2026-11-17 |
| 38 | A git process still running at exit no longer posts into the destroyed Runloop queue: `Process::StopAll` at exit kills and waits (open-bugs #32) | 2026-11-17 |
| 22 | Build warnings: `-Wshadow` ours, gnklog PRIVATE; Mac + Linux clean in our code (open-bugs #19) | 2026-11-16 |
| 39 | Undo back to the loaded/saved text clears the `*` (a hash sweep after a pause, compared with a baseline) | 2026-11-16 |
| 37 | Intermittent test-run segfault: the parse thread walked `lines` while the UI thread changed them (open-bugs #31) | 2026-11-16 |
| 35 | PageDown / Cmd+End in a short file kept a short scroll window, the view scrolled early (open-bugs #30) | 2026-11-15 |
| - | Workspace tree read up front within a budget (`max_scan_entries`); quitting doesn't wait for the index's root walk | 2026-11-15 |
| 21 | The colour script reads `#rgb` / `#rgba` / `#rrggbbaa` (open-bugs #16) | 2026-11-16 |
| 23 | Only `goatedit <one folder>` is a project, other launches warn; a folder opened after a file gets a monitored root (open-bugs #21) | 2026-11-16 |
| 24 | Build and install remove an asset deleted from the repo (open-bugs #22) | 2026-11-16 |
| 29 | The legacy quick-mode view switch (Esc then `]` / `[`) removed | 2026-11-16 |
