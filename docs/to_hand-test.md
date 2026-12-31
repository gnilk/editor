# To hand-test

What is built but not yet tried by hand. Tick when tried; drop a section when all of it is ticked.

## 2026-12-31 - All Actions: the view's own keys first, in bold (on dev)

- [ ] Cmd+Shift+A in a graph: the graph's and image view's actions first, in bold (Graph commit alone B, Graph commits C, Image zoom in E ...), then the rest as before
- [ ] typing 'commit' there: the graph's commit actions before 'Commit line'
- [ ] in the terminal: the terminal's own first; in the text editor: nothing bold, the actions with a key first, the ones without (run by name) at the end
- [ ] the bold rows read well in the default theme and Dark 2026, selected and not

## 2026-12-30 - #119: `.ps`, what runs in the background (on dev)

- [x] `.ps` in the editor on the editor repo (or the raytracer): a root line, its monitor running with events counted, git status idle with a last answer, the code index idle with files and symbols
- [x] `cmake --build bld` while watching: `.ps` again - the monitor's 'left out' grows (bld/ is ignored), git status stays idle
- [x] `.run featurediff <base>` + `l`: `.ps` during the run says '.run featurediff <base> running for N s (live)', and lists featurediff.svg under live
- [x] the lines read well in the console width you use (nothing important cut at the right)

## 2026-12-30 - #117: commits in a featurediff graph, one at a time (on dev)

- [x] on testrunner: `.run featurediff audit-base`, then `n` in the graph: the first audit fix drawn alone; the status line says 'commit 1/31 <sha> <subject>'
- [x] `n` again and again: one commit after the other, each drawing quick enough to watch (a run each - a few seconds on testrunner)
- [x] `p` steps back; `p` at the first draws nothing; `n` past the last: the whole range again ('All of the range')
- [x] `c`: the list - 'all of them (31 commits)' first, then newest first, the one drawn selected; typing filters ('pipe'); Enter draws it, Esc closes
- [x] Backspace after a few steps walks back through them (instant - the files are there)
- [x] `.run featurediff` with no revision (the branch point) on a feature branch: `c` / `n` still find the commits since it
      (testrunner sits on dev itself: there the branch point is HEAD, the graph says 0 types and `c` says 'No commits since 021ac33' - right)
- [x] the minimap fix (12-30, `rendering_bug_1.png`): quit with a graph in front, start again, resize the window, open a text file -
      the minimap at the editor's right edge, its usual width; the text and the tree drawn as always
- [x] live (`l`) on the whole range, then `n`: the commit drawn alone doesn't flash against the whole one (another drawing); back to the whole range: live still on
- [x] on the raytracer replay (after `./raytracer-replay.sh`): `.run featurediff base`, `c` lists the 38 commits, `n` walks the build-up of the tracer
      (12-31: `n` draws from the base up to the commit - the picture grows, the status says 'up to commit 3/38'; the
      last one is the whole picture)
- [x] `b` on a commit: that commit alone (against the one before it), 'commit 3/38 alone'; `n` / `p` go on alone; `b` again: up to it;
      Backspace walks back through both kinds

## 2026-12-30 - #116: a changed body's lines in a `~` row's tooltip (on dev)

- [x] `.run featurediff <base>` on a change that edits a method body: hovering its `~ Method()` row shows '~ Method(): its body changed - N lines added, M removed', then the lines
- [x] `+` lines green, `-` lines red, the rest (the count, '... N more lines') dark; the lines start at the method's own indentation
- [x] a long line is cut with '...'; the tooltip stays inside the view at the right and bottom edges
- [x] a box with more rows than fit ('... N more'): its tooltip lists the hidden rows' names only, not their lines
- [x] (12-31 fix) move the pointer slowly over a box's rows, down and up (raytracer commit 35 alone, Options): the tooltip is
      always the row under the pointer's tip - also on the text near a row's bottom edge

## 2026-12-28 - #85 way C: a file changed on disk is merged (on `feature/disk-merge`)

- [ ] SDL window, an agent beside you: edit a file, let the agent change other lines - their lines come in, yours stay,
      the slate 'Merged' bar for a few seconds naming their lines; the caret stays on the line you type on (lines added
      above it too); one `Cmd+Z` steps their lines back out
- [ ] the agent changes a line you changed: the amber bar names the line(s), `[!]` in the tree; `.take theirs` gives
      that line the agent's text and keeps your other edits (still unsaved); `.take mine` / `.s!` writes yours
- [ ] while in conflict the autosave doesn't write (wait past `autosave_timeout_ms`, the file is still theirs); the agent
      writes again elsewhere - merged, the bar still names the place
- [ ] a large file (sqlite3.c) edited and rewritten by a script: the merge doesn't stall typing (the bar comes, no lag)

## 2026-12-28 - #68 step 3: joining shapes, `.diff list` (on `feature/diff-view-step3`, Mac hand-tested)

- [x] `src/Core/LineDiff.cpp`, `.diff c86df83e`: between the panes each change is a shape - lines removed narrow to a
      point on the right, lines added open from a point on the left, a change of N lines into M a band; colours as the
      rows, readable in both themes; scroll with a change half out of view - its shape still meets the top edge
- [x] the cursor's row shows in both line-number columns (on a gap row too)
- [x] `.diff LIST`: the commits that changed the file, newest first, a date on the right; type part of a subject or a
      hash - it filters; Enter shows the diff against that commit; Esc closes and nothing changes

## 2026-12-28 - #68 steps 1-2: the diff view (on dev, Mac hand-tested)

- [x] a file with changes against HEAD, Alt+G: base left, now right; added / removed / changed rows tinted, the changed
      part of a line stronger - readable in the default theme and in Dark 2026
- [x] N / P (and F7 / Shift+F7) step between the changes, a third down the view; C shows the whole file and back, the
      same line under the cursor
- [x] the wheel scrolls both sides; a click puts the cursor on a row; a double-click (or Enter) opens the text there
- [x] `.diff BP` in this repo with `diff: { base_branch: dev }` in the project config: the branch's own changes;
      `.diff HEAD~3`; `.diff nosuch` says so
- [x] type in the text (Alt+R), back to the diff (Alt+G): the edit is there at once
- [x] close a file while it is in the diff view (Cmd+W, `.cb!`) - with other files open and as the last one: it stays
      closed, the next file shows in its own mode (fixed 12-28 - the user saw it come back in diff mode)
- [x] `.diff HEAD~40` from quick mode (Esc): N / P / C at once; closed and opened again: the text; a restart: the diff
      back, against HEAD~40 (fixed 12-28, the user)

## 2026-12-28 - #111: All Actions (on dev, Mac hand-tested)

- [x] Cmd+Shift+A in the editor: the list says 'All actions - text view', each row with its keys (Show open files
      Cmd+E); type 'base go' - Goto base; Enter jumps as Cmd+B would
- [x] Cmd+Shift+A in a graph (`graphdiff.svg`): 'All actions - graph view', Graph focus with Enter, Graph live with L;
      run Graph live from the list - the graph goes live
- [x] Cmd+Shift+A in the terminal: the terminal's keys (Cmd+T new terminal); Esc closes, the focus back in the terminal
- [x] Cmd+B (Go to base) with a graph in front: the status line says it needs the text view - nothing else happens
- [x] `.ea` in the terminal: the list for the editor (its keys); `.ea GotoBase` at a class's name: jumps, the focus
      stays in the terminal

## 2026-12-28 - #109: zoom and pan in the session (on dev, Mac hand-tested)

- [x] a project folder: zoom and pan in `graphdiff.svg` and in a PNG, quit (`.q`), start again - both open where they were
      left (also the one that wasn't the active file)
- [x] an image never zoomed comes back at fit; `.goatedit/session.yml` has a `picture:` entry only for the zoomed ones

## 2026-12-28 - #72 step 5: live graph (on dev, Mac hand-tested but the agent / many-files and focus items - deferred by the user to a larger project and screen)

- [x] the repo opened as a folder, `.run graphdiff fixture/image-view-base`, `l` in the graph: 'Live: ...', the status
      line says `live`
- [x] edit and save a header (add a member to a class): about a second later the graph updates where it is (zoom and pan
      kept) - the file you edit stays in front; the status line says 'graphdiff.svg updated (live)'
- [x] an agent (or `git checkout` of a few files) changing several files: one run after it settles, not one per file
- [x] a focus graph live (Enter on a box, then `l`): it stays focused as it updates
- [x] `l` again: 'Live off', a save runs nothing; close the graph with live on: later saves run nothing

## 2026-12-28 - #72 step 4: focus, a step more / less, back (on `feature/graph-view`, Mac hand-tested)

- [x] `.run graphdiff fixture/image-view-base`, the pointer on `Document`, Enter: after a couple of seconds
      `graphdiff.focus-gedit__Document.svg` opens - Document, what holds it above, what it holds below, the change's
      lines in colour (status line: 'Running ... around gedit::Document')
- [x] `]`: two steps around it (`...-2.svg`); `[`: one again; `[` at one step says so
- [x] Enter on `BufferBase` in the focus graph: a focus on BufferBase; Backspace, Backspace: back to Document's, then
      the whole graph - at once (no run), each where you left it
- [x] Enter with the pointer on no box: 'point at a box'; open `graphdiff.svg` from the tree after a restart, Enter:
      'this editor didn't run what wrote it (.run it again)'

## 2026-12-28 - #72 step 3: open, hover, detail by zoom (on dev, Mac hand-tested)

- [x] `.run graphdiff fixture/image-view-base`, at fit: each box shows only its name, readable; zoom in: the rows come back
      (the names give way to the boxes' own titles)
- [x] the pointer over a box: it, the edges at it and the boxes at their ends stay, the rest fades; the tooltip (the
      type's name and file:line) next to the pointer; over a row: the row's own tooltip; over an edge's line: what the
      edge is (`Document holds BufferBase (shares) - added`); off the drawing / onto another view: it all clears
- [x] double-click a row (`+ fileKind: FileKind` in Document): the editor opens `Document.h` on that line; Cmd+click a
      box's title: its declaration; a plain drag still pans, a single click opens nothing
- [x] a moved row (`↑ from TextBuffer: ...` in BufferBase) opens TextBuffer; `... N more` / `N methods` show the hidden
      rows in their tooltip
- [x] the terminal's Cmd+hover underline (#92) still works (the hover routing changed)

## 2026-12-28 - #72 step 2: the graph view (on dev)

- [x] `.run graphdiff fixture/image-view-base` on the repo: `graphdiff.svg` opens drawn, at fit (`GRF`, `graph · 19
      types`, the zoom on the right of the status line)
- [x] zoom: the image view's keys (in / out / fit the view / 1:1), Alt+wheel and a pinch around the pointer - the text
      stays sharp, rows fit their boxes once zoomed in a little; pan: wheel / two fingers, arrows, a left drag
- [x] run it again: it reloads where it is (same zoom and place)
- [ ] zoom / pan the graph, switch to another file (`to_hand-test.md`) and back: the graph is where you left it (an
      image too) - fixed 12-28 (436321d7) after your try: the view went back to fit on every switch
- [x] Alt+R shows the XML, an edit there (a colour in a `fill=`), Alt+I: drawn with the change; Alt+H the bytes
- [ ] an SVG that isn't a graph (an icon of your own): drawn as far as it goes, the status line says what was left out
- [x] the light theme and a dark one: the white drawing on the editor background reads fine (or say what you'd want)

## 2026-12-27 - #73 steps 6-7: nested type moves, calls between types (on dev 00668a06, Mac hand-tested)

- [x] `.run graphdiff fixture/image-view-base`: thin light-green `calls N` lines where no other line joins two types
      (`ImageView` -> `ImageViewport` / `ImageBuffer`); `TextBuffer` / `BufferBase` say `enum BufferState` moved up with
      the members; `--no-calls` is not reachable from `.run` (expected)
- [x] `.run structure fixture/image-view-base`: the two 'calls between types' sections read well (`Document -> BufferBase`
      added, `Document -> TextBuffer` removed); `enum BufferState` under members moved, not as a type added + removed
- [x] `.ask structure` on a small change of your own: the answer uses the calls (or at least isn't confused by them)

## 2026-12-27 - `.run graphdiff`, #73 step 1 (on dev, Mac hand-tested)

- [x] repo open as a folder, `.run graphdiff fixture/image-view-base`: within a couple of seconds `graphdiff.png` opens in
      the image view - the work tree against that tag, the `BufferBase` split in green / amber, `TextBuffer` / `BufferBase`
      saying what was pulled up, value types and methods-only types named in the header
- [x] `.run graphdiff` with no revision on a branch with a change: against the branch point; on a branch with no C/C++
      change, a picture that says "0 added, 0 removed, 0 changed"
- [x] `.run structure` still works (the same base rule)

## 2026-12-27 - Cmd+W closes the active file (on dev 1cf04b63; the `close_file` check covers the Linux keys on ANSI)

- [x] SDL window, Mac: Cmd+W in the editor closes the active file; with unsaved changes (autosave off, or quick) it asks
      Save / Discard / Cancel first
- [x] Cmd+W in the image view and in the hex view closes that file too
- [x] Cmd+W in a terminal tab still closes the tab (not a file); in the open-files list (Cmd+E) the selected file
- [ ] Linux SDL3: Ctrl+W in the editor closes the file; in a terminal at the prompt it deletes a word, Ctrl+Shift+W the tab

## 2026-12-27 - Go to definition on a bare call, open-bugs #48 (on dev 30cdb22a)

- [x] in `ImageView.cpp`, Go to definition on the bare `SetDocument(` (line 27): straight to `ImageView::SetDocument` -
      `EditorView` and `HexView` have one too, it used to be a list of three
- [x] on the bare `InvalidateView()` (line 185), a base's method: `ViewBase`'s, no list
- [x] on a free function (`Platform::...` written out, or a bare one): as before

## 2026-12-27 - `.run` from the caret, #107 (on dev f32f6fb6; the `run_tool` check covers it on ANSI)

- [x] repo open as a folder, caret on `InitView` in `void ImageView::InitView()`: `.run types` draws `gedit::ImageView`
      ("Running ... (type gedit::ImageView)"), `.run flow` starts at `gedit::ImageView::InitView`
- [x] caret on a blank line inside a method body: the same two
- [x] caret on a call in a body (`ZoomTo(` in `ImageView.cpp`): `.run flow` starts at the call, not the method around it
- [x] caret outside any function or type (a blank line at the top): `.run types` says "needs type - the caret gives none"
- [x] caret on the blank line between two functions (`ImageView.cpp` line 60, after `OnAction`): `.run flow` and
      `.run types` say "the caret gives none" (12-27: took `OnAction` / `ImageView` before the brace walk)

## 2026-12-27 - `.run`, #75 (on dev b78b4188; the `run_tool` check drives it on the ANSI backend)

- [x] SDL window: `.run types` with the caret on a class name (e.g. `ImageView` in a header) - "Running ..." on the
      status line, ~10 s later the picture opens in the image view; zoom / pan it
- [x] `.run types` again (same type): the open picture is replaced where it is, not a second tab (12-27: another type or a folder
      is another file - `types_<what>.png` - so another tab, by design)
- [x] `.run flow` on a method name: the call picture (12-27: a name that isn't unique fails - #107)
- [x] `.run structure`: the text report opens (`structure.txt`)
- [x] a failing run (`.run types InitView`): the tool's message in the console, not only on the status line for 4 s
- [x] `.run list` from the terminal and from quick mode (`Esc` `.run list`); `.run stop` while `types` runs: "types stopped"

## 2026-12-25 - image view phase 3, #13 (on dev a9652948)

- [x] a 17712x12000 JPEG (`img8.jpg` blown up with `sips -z 12000 17712`; the user keeps one in their test folder): status `JPEG 17712x12000 · 24 MB · shown at 1/4`, drawn (not just the
      checkerboard), zoom / pan as any other; `R` (1:1) shows it blocky - the copy is a quarter
- [ ] an open image rewritten on disk (copy another image over it): the new one shows within a moment, zoom kept; a
      different size refits / clamps
- [ ] `image: { max_load_mb: 100 }` in the user config, then that big JPEG: "Can't show this image: too large ..."

## 2026-12-25 - image view phase 2: zoom and pan, #13 (on dev a9652948)

- [x] Mac SDL3, a large photo: `E` / `Q` zoom in / out around the view's centre, the status line `200%` ...; `F` fits
      the view (`(fit)`); `R` (and `1`) 1:1 - the percentage follows each key at once
- [x] the image (and hex) view gets the gutter's and the minimap's columns - Alt+R / Alt+H / Alt+I and switching
      between a text file and an image bring them back / take them away, no stale strip drawn where they were
- [x] a small icon: opens at 100 % (not enlarged); `F` fills the view along its longer side, pixels sharp; resize the
      window - it refits
- [ ] `=` / `-` / `0` and `Option+=` / `Option+-` / `Option+0` the same
- [x] zoomed in: `W A S D` and the arrows pan; `Shift`+arrow / `PgUp` / `PgDn` a bigger step; stops at the edges
- [x] two-finger scroll pans, both directions, smoothly - and the way you expect (natural scrolling)
- [x] pinch zooms around the pointer, smoothly; `Option`+two-finger scroll zooms too
- [x] a left drag pans - the image follows the pointer
- [x] a small icon zoomed in: sharp pixels (nearest), not blurred
- [x] **in the image view, `Option+W/A/S/D` still resize, `Option+R/H/I` still switch mode, `Option+E/T/P` still
      switch view, `Option+1` still buffer 1**
- [x] elsewhere nothing changed: the text, the terminal (shell and Claude Code full screen), the tree and the Messages
      tab still scroll by the wheel / trackpad as before
- [ ] Linux SDL3: the above (Ubuntu's own SDL3 may be 3.2 - no pinch there; the rest should work)

## 2026-12-24 - image view phase 1, #13 (on dev a9652948)

- [x] Mac SDL3: open a `.png` from the tree - the image fit to the view, centred, sharp; the status line `PNG WxH · size`
      and the zoom (`NN% (fit)`)
- [x] a PNG with transparency: the checkerboard shows through, only under the image
- [x] a small image (an icon): drawn 1:1 (`100% (fit)`), not blown up, crisp on Retina
- [x] a large photo (JPEG): fits, smooth (scaled down linearly)
- [x] resize the window / the splitters: the image refits; nothing drawn outside the editor area
- [x] Alt+R on the image: "Not opened as text ..." on the status line; Alt+H / Alt+I switch hex / image
      (12-25: Hex of an image was empty - now its file's bytes, `89 50 4E 47 ...` for a PNG; arrows step a byte)
- [x] a cut / corrupt `.png`: "Can't show this image: ..." instead of a crash (12-25: a 5 %-scrambled JPEG, the user) - `Assets/testfiles/image_corrupt.png` is one
- [x] the minimap and gutter are blank for the image; switching to a text file brings them back
- [x] quit and restart with the image open: it opens as the image again
- [ ] Linux SDL3: the above

## 2026-12-24 - pixel drawing, #66 (`feature/pixel-drawing`, not merged)

The minimap is the only thing drawn through it so far (its image now goes through the screen's texture cache and is cut
at its view's edges); the other primitives have no user until the image view (#13).

- [x] Mac SDL3: the minimap looks as before - text, change marks, the box; follows edits and scrolling
- [ ] the window resized several times: the minimap redrawn each time, nothing drawn outside its column
- [ ] the window moved between a Retina and a 1x display (if at hand): the minimap sharp on both
- [ ] Linux SDL3: the above

## 2026-12-23 - the wheel in a full-screen app with `mouse_to_app: no` (on dev)

- [x] the `ai_agent:` tab (`mouse_to_app: no`), Claude Code running: the wheel scrolls its conversation; a plain drag
      still selects, Cmd+C copies
- [ ] Linux SDL3: the above

## 2026-12-21 - Java, #102 (`feature/java-language`, merged to dev 12-21)

- [ ] open a real Java project: classes / records / annotations / text blocks look right, nothing stops colouring mid-line
- [ ] `javac` with an error in the terminal: the Messages tab lists it with its column, F8 lands on the caret's place
- [ ] an uncaught exception from `java` (with a `Caused by`): F8 opens the root cause's own frame
- [ ] (if Maven / Gradle at hand) `mvn compile` / `./gradlew test` with a failure: listed once each, F8 finds the file
- [ ] `.ll java`, `.ll .yml` - only the matching languages
- [ ] Linux SDL2: the above

## 2026-12-21 - confirmations on the status line, #86 (merged to dev 12-21; ticked = passed on Linux SDL3 12-21, Mac not tried)

- [x] Cmd+S / `.s`: "Saved 'x'" after the file info on the status line, the `*` goes; nothing in the terminal; gone after ~4 s
- [ ] `.rl`, `.fmf`, `.encoding utf-8`, `.line_endings unix`: their confirmation on the status line
- [x] an error (e.g. `.sa` into a folder that doesn't exist): in the console and on the status line
- [x] SDL window: the message disappears by itself (no key pressed, nothing else drawing)

## 2026-12-21 - an app's own copy, #98 (merged to dev 12-21, not tried yet)

- [x] `ai_agent:` with `env: { TERM_PROGRAM: ghostty }` - Claude Code full screen in the tab; select a long path with its
      own drag, paste elsewhere: one line, whole (12-24: 2.1.357 is full screen with no `env:` at all, the default
      `mouse_to_app: yes` - copies whole)
- [ ] the status line says "Copied from the terminal (N characters)"
- [ ] `env:` in a project's `.goatedit/config.yml` is ignored (logged as stripped)

## 2026-12-21 - terminal mouse + typed line (merged to dev 12-21; Mac tested - vim's own selection copies only through vim: `"+y` / an OSC 52 plugin, or Shift+drag)

- [x] open-bugs #44: vim with `:set mouse=a` in a tab - drag selects in visual mode (the app gets the drag)
- [x] open-bugs #44: a drag in an app that reports the mouse, ending outside the panel - the app sees the release
- [x] #95: `mouse_to_app: no` in the `ai_agent:` section - a plain drag over the agent's output selects, Cmd+C copies
- [x] #95: editor started from Ghostty - in a tab, `echo $TERM_PROGRAM` is empty; Claude Code runs in its plain mode
- [x] #99: a long command in a narrow panel wraps over rows - Left / Right, Home / End move the caret across them
- [ ] #99: mouse over the wrapped input rows - select / Cmd+click a URL that wraps
- [ ] Linux SDL2: the above

## 2026-12-21 - on dev, Mac hand-tested

- [ ] Linux SDL2: #100 / #101 - Up / Down over wrapped lines, Home / End, Left / Right across line breaks
- [ ] Linux SDL2: open-bugs #45 - an open file moved with `mv` follows (tab + tree)
- [ ] Windows: open-bugs #45 - `FileIdentityOf` (never compiled) builds, and a moved open file follows
