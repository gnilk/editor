# Usability round - open files, splitters, workspace search

Status: **Planned 2026-11-08.** The code index is paused before its step 4 (`code-index.md`); this round comes first.
Order: the change set in the tree (§0), reloading files changed on disk (§0b), changed lines in the gutter (§0c), open
files list (§1), dragging splitters (§2), workspace search (§3), quick commands: close all and `!` (§5), headless drawing that can be checked (§5b), glyphs beyond
code point 255 on SDL (§6). The note on key bindings for script commands (§4) is recorded, not scheduled; the
overview - a minimap on SDL, then the terminal (§7) - is planned, not scheduled.
**Next:** §3, workspace search - everything before it in this round is built (§0, §0b, §0c, §1, §2, §5, §5b, §6).

## 0. The change set in the workspace tree

**Why:** working with an agent, the question is often "what has it touched?". The files in the current change set, what
`git status` lists, stand out in the workspace tree: in a colour of their own, with a letter at the right edge of the row
saying what kind of change it is.

**Where the answer comes from: `git status`, not the folder monitor.** The monitor says a file was written, not that it
differs from the last commit: a file changed and changed back is not in the change set, and a commit or a `git add` changes
it without touching the working tree. So git is asked, and the monitor only says when to ask.

**The call** (`GitStatus`): `git -C <root> rev-parse --show-toplevel --absolute-git-dir`, then `git --no-optional-locks -C
<root> status --porcelain=v1 -z --untracked-files=normal -- .`, in the background - the editor never waits for git.
- **Stable:** porcelain v1 is documented as stable across git versions and not changed by user configuration; `-z` gives
  names unquoted. What configuration could still change is given explicitly (untracked files).
- **`--no-optional-locks`:** a background status doesn't take the index lock while an agent runs git in the terminal, and
  doesn't rewrite `.git/index` - which the check below would see, and run status again, for ever.
- **`-- .`:** only what is under the workspace root. Paths still come from the top level, which may be above the root.
- **The git directory** comes from git: in a worktree or a submodule `.git` is a file pointing elsewhere.
- About 13 ms on this repository.

**When it runs** (`RepoMonitor`, one per project root):

| Trigger | Catches |
|---|---|
| The folder opens | The first state |
| The folder monitor reports dirty folders | Files written by anyone: an agent, the terminal, another editor, our own saves |
| `.git/index`, `.git/HEAD` or `.git/logs/HEAD` changes, checked by modification time every `check_interval_ms` (1 s) on a thread of its own - no process | commit, add, reset, checkout, switch, stash, merge: the change set changes, the working tree may not. `.git` is excluded, so the folder monitor never sees these. |

Nothing runs while nothing changes. One query runs at a time; asks meanwhile make one more after it. The change set is
built on git's thread and posted to the main thread only when it differs from the last.

**Found on the way - startup messages were dropped:** `Runloop::DefaultLoop` cleared both message queues when it started, so
anything another thread posted during startup was lost - here the first status, which arrives before the loop runs, so the
tree stayed plain until the folder monitor's first change. The clear is gone; what was posted runs on the first pass. The
two queues stay: they keep a message posted while one is processed from running in the same pass.

**No git, or not a repository:** one `rev-parse`, then nothing; nothing is marked. A repository whose status fails keeps
what is shown.

**Config (decided 2026-11-08):** `repomonitor.enabled` switches it, apart from the folder monitor: some don't want an
application looking around their disk without saying so. Both default to `yes`. With the folder monitor off, files
changed outside the editor without git (an agent writing them) aren't seen until the next git operation - said in the
`config.yml` comment rather than polled for.

**What is marked:**

| State (porcelain) | Letter | Theme key |
|---|---|---|
| Modified, staged or not (`M`, `T`) | `C` changed | `tree_modified` |
| Untracked (`??`). Git lists an untracked folder, not its files: what is inside it counts as untracked. | `N` new | `tree_untracked` |
| Added (`A`), copied (`C`) | `A` added | `tree_added` |
| Renamed (`R`, under the new name) | `R` | `tree_added` |
| Deleted (`D`) | `D`, and the row struck through | `tree_deleted` |
| Conflicted (`U`, `AA`, `DD`) | `!` | `tree_conflicted` |
| A folder holding any of these | no letter: the colour of the heaviest change below it - a collapsed tree still shows where the changes are | |

**The letter is at the right edge of the row** (decided 2026-11-08). First a `*`, then a letter in front of the name in a
column every file row kept, so names wouldn't move - but that column made the tree read thick at every level, and a 4-wide
indent to make room was worse. At the right edge the tree stays as it was, and the letters line up in one column. More
markers can join it as they come; a real gutter for the tree is possible later. Not git's letters: `M` / `??` / `U` read
worse, and `U` is "unmerged" in git but "untracked" elsewhere. `N` and `A` stay apart - created, and staged, are
different steps. `TreeView` has it as a generic option, a markers delegate asked when the tree is flattened; a name that
would run into the markers is cut with `...`. The other trees have none.

The theme importer maps VS Code's `gitDecoration.*Foreground` colours onto the keys. A theme without them shows the letter
alone.

**Looked up when a row is drawn, not stored on the nodes** (revised 2026-11-08, was: node metadata). A `ChangeSet` maps the
snapshot onto the paths the nodes have (the root as the workspace has it, whatever symlinks lie between) and is replaced as
a whole. Node metadata would go stale: a folder expanded later, or a reconcile that rebuilds its children, would show its
files unmarked until the next status. A lookup is a hash probe per visible row.

**Deleted files** are the one case that needs nodes: they aren't on disk, so nothing else puts them in the tree. Applying a
change set adds a node for each where its folder is in the tree and read (a folder not read yet shows the change on
itself). A reconcile keeps them. They go when the change set stops listing them - committed, or restored - unless the file
is back on disk or open. Nothing tracks commits as such: the next status no longer lists the file.

**Layering:** `Process` (`src/Core/`, generic, with the platform part in `ProcessUnix`, `src/Core/unix/`, as `FolderMonitor`
has its per-platform classes; `Process::Create` is defined by the platform's source, so a Windows port adds a file and the
base names no platform). Async by default on its own thread, stdout / stderr / exit as callbacks there, `WaitFor()`,
`Kill()`, a working directory and the exit code; it knows nothing of `Runloop`. Modelled on testrunner's `procspawn`, written
anew. Git is built on it by composition: `GitStatus` runs `Process`es, `ChangeSet` is plain data, `RepoMonitor` asks and
posts (`src/Core/Git/`). The workspace holds a monitor per root and draws nothing; the view asks `Workspace::ChangeOf`.

**Later:** for an agent's work on a branch: the change set against a base (`git diff --name-status main...`), not only
against the last commit. That set is also what the code index's §10.3 "what did this change do to the structure?" would
scan.

**Tests:** `process` (exit codes, output, large output, working directory, kill, async callbacks, stdin, a pipe held by a
grandchild) and `gitstatus` (the parser on fixed output, every XY code, real temp repositories, a root below the top level,
the change set's lookups and roll-up, the monitor seeing a commit through the git directory, and the workspace: marks, the
deleted node kept by a reconcile and gone after the commit).

## 0b. Reloading a file changed on disk

**Today:** nothing reloads. An open file that something else rewrites - an agent, `git checkout`, a formatter in the
terminal - keeps its old text in the editor, and a save writes the old text back over the new. Working with an agent this is
the common case, not the rare one. Nobody wrote it; it is a missing piece, not a bug.

**What is there already:** the folder monitor reports the folders that changed (on the main thread, `ProjectRoot::FlushDirty`),
the workspace knows the open documents and their paths, a buffer knows whether it has unsaved edits (`kBuffer_Changed`), and
a deleted file is already handled (kept, struck through, `IsMissingOnDisk`).

**Behaviour** (as VS Code and most editors do it):
- **No unsaved edits: reload, silently.** The cursor stays on its line (clamped), the view keeps its top line. The code index
  and the semantic colouring follow through the buffer's parse, as for any edit.
- **Unsaved edits: never touch the buffer.** Mark it in the header (`[!]`, next to `*` and `[D]`) and say so in the status
  line. The choice is the user's: reload and lose the edits (a quick command, `.reload`), or save, which overwrites the file
  on disk - asked first (`ConfirmModal`), since that drops what the other program wrote.
- **Our own saves don't reload.** Each document keeps the size and modification time of the file as it last loaded or saved
  it; only a file that differs from that is reloaded. That also skips a folder event for a sibling file.
- **Not the active file only:** every open document in a dirty folder is checked; a background tab reloads too.

**Built (2026-11-08):**
- **The stamp:** each document keeps the size and modification time of its file from its last load, from a save that
  wrote, and from a reload. A save of an unedited buffer writes nothing and keeps the stamp - else a file rewritten
  meanwhile would be taken as ours and never reload.
- **The check:** on the folder monitor's flush, every open document in a dirty folder (all of them on lost events) whose
  file differs from its stamp. `Workspace::CheckOpenDocumentsOnDisk`, also for a later check on window focus.
- **The reload replaces only what differs** (`Document::ReloadFromDisk`): the lines the same at the start and at the end
  stay - the same `Line`s, colours and all - and the middle goes through `ReplaceLineRange`, which re-parses that region
  only. Lines are read as a load reads them (`TextBuffer::ReadLines`, shared with `Load`), so like is compared with like.
- **Undo:** the reload is one undo step (decided 2026-11-08): what another program wrote can be stepped back, as VS Code
  does.
- **Unsaved edits:** kept, `[!]` in the header, a status line message.
- **The autosave** checks the file before it writes: autosave is on by default, 2 s after the last key, so without the
  check it would write over an agent's rewrite within seconds - before the folder monitor had even said so. It marks the
  document instead.
- **A bug found on the way:** every scanned node starts with its "path changed" flag set (it is meant for save-as), and
  only a save cleared it, so the first save of any file force-wrote the buffer, edited or not - over a file an agent had
  rewritten meanwhile. A load now clears it: a document read from that path is in step with it.

**Built (2026-11-09), with §5's `!`:** `.reload` / `.rl` takes the file - at once when unedited, asking first (Reload /
Cancel) when it would drop edits; the reload is one undo step, so they can be stepped back to. `.s` over a file another
program rewrote (`[!]`, or rewritten since and not yet noticed) asks: Overwrite / Reload / Cancel. `.rl!` and `.s!` don't
ask. `DocumentAPI` gained `IsChangedOnDisk()` and `Reload()`. There is no native save action - saving is `.s` and the
autosave, which already refuses.

**Still to do:** a check on window focus. Large files are read on the main thread, like a normal open.

**Tests:** `reload` - clean reload, unchanged lines kept as they were, undo, lines only added / only removed / everything /
emptied, cursor on a shorter file, unsaved edits kept and the file untouched, our own save, a save of an unedited buffer,
the autosave refusing, another folder's flush. Three mutations (no autosave check, a stamp on every save, a reload of every
line) each fail one test.

## 0c. Changed lines in the gutter

**Why:** the change set (§0) says which files an agent touched; the next level is which lines, in the file you have open.
The gutter - where the line numbers are - marks each line that differs from the last commit, so the change can be read
in place instead of in a diff.

**What is marked**, against `HEAD` as the change set is:

| Change | Mark | Theme key |
|---|---|---|
| Added line | a bar | `gutter_added` |
| Changed line | a bar | `gutter_modified` |
| Lines removed here | a low mark on the line after them (on the last line, when the end was removed) | `gutter_deleted` |

The mark goes in the gutter's free column, between the number and the active line's `*` (`    12│ *`), so nothing
moves. A coloured `│` (U+2502): the default font (Andale Mono) has it, not the thinner `▎` (U+258E). The SDL backends
draw it since §6. The importer maps VS Code's `editorGutter.addedBackground` / `modifiedBackground` / `deletedBackground` onto the
keys. A file git doesn't track yet (`N` in the tree) is all added; a file outside a repository has no marks.

**Against the buffer, not the file:** the marks follow what you type, unsaved edits included - the question is "what
differs from the commit", and the answer shouldn't wait for a save. So the comparison is the buffer's lines against the
file as it is in `HEAD`, done in the editor:
- **The base:** `git show HEAD:<path>` through `Process`, once per open file, kept until `HEAD` moves - which the
  repository monitor already notices (`.git/HEAD`, `.git/logs/HEAD`, §0). Read in the background; the marks come when
  it is there.
- **The diff:** a line diff (Myers, `O(ND)`: cheap when the differences are few, which is the common case) of the base
  against the buffer's lines - plain, in `src/Core`, tested on strings. Run off the main thread after a pause in typing,
  as the structure pass is (`TextBuffer`'s pause), and after a reload (§0b) or a change of the base. Not per keystroke.
- **The result:** per document, plain data - for each line added / changed / nothing, and where lines were removed. The
  gutter only draws it.

**Layering:** `GitStatus`'s neighbour in `src/Core/Git/` asks git for the base (composition, on `Process`); the diff knows
nothing of git; the document holds the result; `GutterView` draws it. Nothing in the gutter runs git.

**Later:**
- **Next / previous change** (`F7`-like, key open): the result is the list to step through.
- **The base:** against the index (what is staged) or a branch's base (`main...`, as §0's later), switchable.
- **For an agent:** "which lines did this change touch" per file - the same data, asked from outside (code index §10.3).
- **Hover or a key on a mark:** the base's lines that were there (the `+/- 5 lines` pop-up of the relationship view).

**Built (2026-11-09):**
- **Hashes, not text:** a line's hash is kept on the `Line` (`ContentHashLocked`), cleared when its text changes. After a
  pause in typing the buffer hands its line hashes to the document - one walk over the lines per pause, as the
  structure pass makes, hashing only the edited lines; no text is copied. The base is hashed the same way
  (`Line::HashOf`), from git's text split as a load splits a file (`TextBuffer::SplitLines`, next to `ReadLines`).
- **The pause hook** is the buffer's, for any language (`TextBuffer::SetLineHashesHandler`): after every parse, at
  the parse thread's idle tick, or at once without a parse thread. `RequestLineHashes()` asks again when a new base
  arrives. The document listens only while it has a base, so a file outside a repository costs nothing.
- **`LineDiff`** (`src/Core/`): Myers on the hashes, after the common start and end are taken off; past 2000
  differences the middle is marked changed. A run of removed and added lines between equal ones: as many changed as
  both sides have, the rest added, more removed leaves a mark on the line after (`kRemovedAbove`; the last line's
  `kRemovedBelow` when the end went).
- **`GitBase`** (`src/Core/Git/`): `git show HEAD:./<name>` from the file's folder. Failing that, `git status` of the
  file: untracked or staged as added - all added (a repository with no commit too); renamed - the old name's text;
  ignored, no repository - no marks. Binary - no marks.
- **The glue** (`Editor::RefreshChangeBase`): on open, and after every applied change set (a commit, a checkout - the
  workspace's `SetChangeSetAppliedHandler`), for every open document; git, the split and the hashes off the main
  thread, the document set on it. A checkout that leaves the change set as it was changes the files, so the reload
  re-diffs - against the old base until the next change set. Switched with `repomonitor`.
- **Drawn:** column 6, between the number and the `*`. `│` for added and changed; `‾` (U+203E) for removed above
  and `_` for removed below the last line - Andale Mono has neither the eighth blocks (U+2581, U+2594) nor `▸`. A
  line's own change wins over a removal next to it. Colours `gutter_added` / `gutter_modified` / `gutter_deleted`,
  falling back to the tree's; the importer takes VS Code's `editorGutter.*Background`, then `gitDecoration.*`.

**Tests:** `linediff` (same, added, removed, changed, moved, empty either side, 100 000 lines with two changes, the
limit, and a sweep over every insert/remove at every place), `changemarks` (the base from temporary repositories:
committed, new, staged, no commit yet, ignored, outside, binary, renamed; the split; a document's marks following
unsaved edits, all added, cleared; and the gutter drawn into the headless grid - the mark per row, added and changed
apart from each other and from the numbers), `themeimport` (the gutter keys). Not drawing the marks fails the drawn
test.

**Planned tests (as designed):** the diff on strings (only added, only removed, changed, moved blocks, an empty base, an empty buffer, a large
file with one change - the `O(ND)` case), the marks for each, the base from a temp repository, and the marks following an
unsaved edit.

## 1. Open files - the header overflows, `Cmd+E` lists them

**Today:** `EditorHeaderView` draws every open file's name in a row and never checks the width, so names past the right
edge are cut off, including the active one.

**Change:**
- **Stop at the edge** and end the row with `...`.
- **Keep the active file in sight:** if it would fall past the cut, the row starts later so that it is shown.
- **The list:** `Cmd+E`, `Ctrl+E` on Linux (functionality, see `CLAUDE.md`, Key bindings; JetBrains uses it for recent
  files). A modal lists the open files with the markers the header has (`*` changed, `R` read-only, `[D]` gone from disk),
  the active one selected; Enter switches. `ListSelectionModal` is most of the way there.
- **Clicking `...`** opens the same list.

**Not `Cmd+L`:** that is `ReformatLine` (native, `Document::OnActionReformatLine`). See §4.

**Built (2026-11-08):**
- **The header** (`EditorHeaderView::LayoutEntries`, plain and tested apart from drawing): the entries that fit, joined by
  ` | `; a cut end shows `...` and a separator. The row starts later when the active file would fall past the edge, so it
  is always shown - a file too wide on its own is shown anyway, and the screen cuts it. Each `...` is clickable and opens
  the list.
- **The list** (`OpenFilesModal`) is a `QueryListModal`, not `ListSelectionModal` (unused, older): typing filters by name
  (the code index's `MatchName`: prefix, word starts, subsequence - best first, ties in the header's order), the folder
  relative to its root sits dimmed on the right, Enter switches and goes to the editor view - from the terminal or the tree
  too. Nothing typed: the active file is selected (`QueryListModal::OnInitialRow`, a new hook).
- **One set of markers:** `Workspace::StatusMarkers` (`*`, `R`, `[!]`, `[D]`) for the header and the list.
- **The key:** `ShowOpenFiles`, `Cmd+E` / `Ctrl+E`. On Linux, `Ctrl+E` in the terminal view is the editor's, not the
  shell's end of line - as `Ctrl+T` and `Ctrl+B` already are there.

**Found while testing - the tree jumped to its top:** switching the active document re-lays out every view
(`Editor::SetActiveDocument` -> `RootView::Initialize()`), and `TreeView::ReInitView` set its top row to 0 while keeping
the selection - so opening a file from the tree, switching from the header or `Cmd+E`, or a resize left the tree at its
first row and the selected file off screen. A re-layout now keeps the scroll position, moved only as far as needed to keep
the selection in sight (`TreeView::FitViewToHeight`).

**Tests:** `openfiles` - the header layout (all fit, cut at the end, at the start, at both, one too wide, and a sweep over
widths, rows and active files: the active one is always shown and what is drawn fits), the filter, the folder shown.

## 2. Dragging the splitters with the mouse

**Today:** splitters move with `Option+W/A/S/D` (`Option+M` maximises the height). The SDL backends send press, release and
the wheel, but no moves; `kMouseEventKind_Move` is only filled in by the Gansi screen. Each mouse event is hit-tested on its
own.

**Change:**
- **Moves while a button is held,** from both SDL backends (keep them in step).
- **Mouse capture in `RootView::DispatchMouse`:** a press that a view takes for a drag captures the mouse; moves and the
  release go to that view until the release, wherever the pointer is. Focus-follows-click stays out of a drag. Generic, in
  the UI layer, so drag-select can use it later (`done/mouse-support.md` P4).
- **The splitters:** a press on the divider row (`HSplitView`) or column (`VSplitView`) is not covered by either child, so
  the hit lands on the split view itself today. On a move it calls `SetSplitterPos`, which already clamps and saves the
  position to the session. `HSplitViewStatus` draws the status line on its divider row, so the status line is the handle.
- **Feedback:** none needed at first; the views follow the pointer. A cursor shape change is a later nicety (built, below).

**Tests:** capture routing on a view tree without a screen (press captures, moves outside still arrive, release ends it,
no focus change mid-drag), and a splitter moved by a press and moves stays clamped.

**Built (2026-11-08):**
- **The drag, in the UI layer, for any backend:** `ViewBase::OnMouseDragStart` / `OnMouseDrag`. On a press,
  `RootView::DispatchMouse` asks the views from the outside in, before focus and before the view under the pointer; the
  one that takes it gets every move and the release, wherever the pointer goes. A press with no release before it (let go
  outside the window) ends the drag and is a new press.
- **The terminal splitter** (`HSplitView`, so `HSplitViewStatus`): its divider row - the status line - with the left
  button. **The workspace splitter** (`VSplitView`) has no column of its own: the divide is the left panel's last column,
  which the drag takes before the tree sees the press. Both follow the pointer through `SetSplitterPos`, which clamps and
  saves the position.
- **The workspace divide is drawn:** a dimmed `|` (`gutter_foreground`) down the left panel's last column, drawn by the
  `VSplitView` after its panels (`DoDraw`) so they don't paint over it. No column is spent: that cell was the air gap
  right of the change letters already. The column right of the line - the gutter's padding - is a handle too: one cell is
  easy to miss. Tried before a plain colour change, the other way (2026-11-08). Not a `VSplitViewStatus`: a column that
  carries nothing costs space on an SSH terminal, and the change letters belong to the tree's rows.
- **`|`, not `│`:** the SDL font atlas holds code points 32-255 only (`stbttf.h`), so `│` (U+2502) drew nothing - the cell
  was filled, the glyph skipped. The ASCII `|` draws on every backend, as a dashed line on SDL (it doesn't fill the cell's
  height). `│` came back with §6 (2026-11-09). A `DrawVRule` next to `DrawHRule` (a 1-pixel line on SDL) was the other way; not taken
  - the glyph is the general fix.
- **The backends:** SDL3 and SDL2 send a move while a button is held, and only when the pointer enters another character
  cell - SDL reports every pixel, and each move lays the views out again. Gansi needed nothing: it already asks the
  terminal for motion while a button is held (mode 1002) and turns it into moves.
- **SDL2 on macOS:** `cmake -B cmake-build-sdl2 -G Ninja -DCMAKE_BUILD_TYPE=Debug -DGEDIT_BUILD_SDL3=OFF
  -DGEDIT_BUILD_SDL2=ON`, with Homebrew's `sdl2` - which is `sdl2-compat`, the SDL2 API on SDL3: it checks our SDL2 code,
  not the Linux SDL2 itself.

**Tests:** `layout` - a drag of the terminal splitter (past the bottom and outside the view: clamped; the panels see
nothing; after the release a move is nobody's), of the workspace splitter over its panel (the divider follows, the next
column is the panel's, another button isn't a drag), and no focus change or quick-command leave, a lost release.

**The pointer's shape (built 2026-11-09):** over a divider the pointer is a resize arrow, over text an I-beam, elsewhere
the arrow - and a drag keeps its shape wherever the pointer goes.
- **The views decide, the backend draws:** `ViewBase::PointerShapeAt(x, y)` (none: no opinion) and `DragPointerShape()`;
  `RootView::PointerShapeUnder` asks from the outside in, as a press for a drag is asked, so a divider beats the panel
  under it. The splitters share `IsOnDivider` between the shape and the drag. `EditorView` and `TerminalView` say text.
  `ScreenBase::SetPointerShape(kPointerShape)` is plain data (`Core/UI/Graphics/PointerShape.h`).
- **A hover:** `MouseEvent::kMouseEventKind_Hover`, a move with no button held, sent by the SDL backends only when the
  pointer reaches another cell. `RootView` takes it for the shape alone: no view sees it, nothing is laid out. After a
  press or a release the shape is asked again (a drag starts or ends there). Only a change reaches the screen.
- **SDL:** system cursors, made the first time each is shown, freed on close. SDL3 `DEFAULT` / `TEXT` / `EW_RESIZE` /
  `NS_RESIZE`; SDL2 `ARROW` / `IBEAM` / `SIZEWE` / `SIZENS`. Gansi: no pointer (it doesn't ask the terminal for hover
  motion); `SetPointerShape` does nothing there.
- **Stale until the next move:** a splitter moved by a key leaves the shape as it was until the pointer moves a cell.
- **Tests:** `layout` - `pointer_shape` (a divider over a panel, the status row, text, a drag over text and its release)
  and `pointer_hover` (a hover reaches no view and moves nothing; only changes reach the screen).

## 3. Workspace search - three kinds

All three are wanted. Each is its own piece, smallest first.

| | What | Key | From |
|---|---|---|---|
| a | Type in the workspace tree to jump to the next matching name | letters, in the tree | The tree's own nodes |
| b | Open a file by part of its name from anywhere | `Cmd+P` | All the workspace's files, exclusions applied |
| c | Plain text search across the workspace, results in a list | `Cmd+Shift+F` | The files, read in the background |

- **a)** Letters typed in the workspace view build a short prefix (reset after a pause), and the selection moves to the next
  visible match. Whether it should also filter the tree is open.
  **Built 2026-11-09:** `Core/UI/TypeToFind` (plain, `test_typetofind`) in the generic `TreeView::FindByTyping`, so any
  tree has it; `WorkspaceView::HandleKeyPress` gives it the letters no binding took (not with Ctrl/Cmd). Jump only, no
  filter. Case doesn't count; visible rows only; wraps. While the prefix grows the row it is on counts ("do" stays on
  `docs/`); one letter goes to the next match, and one letter repeated steps through them unless a name starts with the
  repeat - Finder's rules. A tree action (an arrow) or a pause (`workspaceview.type_to_find_pause_ms`, 1000) starts a new
  name.
- **b)** Not the code index: that holds only the files a structure scanner reads (C/C++). The list comes from the
  workspace's tree, with `ExclusionRules` applied. Ranked like Go to symbol (`CodeIndex::MatchName`: prefix, word starts,
  subsequence), closeness to the active file next.
  **Built 2026-11-09:** `QuickOpenModal` (`Cmd+P` / `Ctrl+P`; next/previous search hit moved to `Cmd+G` /
  `Cmd+Shift+G`, Ctrl on Linux). Not the workspace tree either - it is scanned lazily, folder by folder, so it doesn't
  hold the files below a closed folder. `Core/FileSystem/FileFinder` walks the project roots (the code index's: not the
  startup folder's root, not one holding the home directory) off the UI thread with each root's `ExclusionRules` - an
  ignored folder isn't entered, symlinked folders aren't followed, 200k files at most. Each `Cmd+P` walks again; the
  modal lists the last walk's files at once and takes the new list when it is in (a redraw, then `Requery`). Ties after
  the match: open files, then the active file's folder, then the shorter path. A query with a `/` matches the path
  below the root (`core/doc`). Opening goes on the navigation stack (`JumpBack` returns); an open file keeps its cursor.
- **c)** The code index's D1: "after the symbol index", which has shipped. Search runs off the UI thread, results arrive as
  they are found, each row a file, a line and the line's text in colour (as the relationship view does). Needs more design
  before it starts: literal or regex, case, limits, what a big tree costs.

## 4. Note - key bindings for script commands (not scheduled)

The script commands (`src/Plugins/jsplugs.yml`, run from quick command mode as `.name` or the short form) can't be bound to a
key today; keymaps only know the native `kAction` / `kUIAction` names. Allowing a key binding for a script command would let
rarely used native actions move to quick commands, while anyone who uses one often can still bind it to a key:
- `ReformatLine` and `ReformatBlock` (now `Cmd+L` / `Cmd+I`) could become `.fm_line` and `.fm_file` (names open). They need
  a reformat call in the JS API (`DocumentAPI`) first.
- A binding could name the command, say `Command: "fm_line"`, next to the action names, resolved when the key fires.

## 5. Quick commands - close all, and `!` to skip the question

**Close all:** `.closeall`, short `.ca`, a script command next to `.cb` (`closeactive.js`). Closes every open document.
With unsaved edits in any of them it asks as `.q` does - Save all (then close), Discard (close, the edits are dropped),
Cancel - listing the documents. `.ca!` closes them all at once, dropping the edits.

**`!` - do it, don't ask** (vi's `:q!`): one convention for every command that asks before it drops something.
- **Today:** `.cb` and `.q` already ask, and already take `!` to skip it - but only as a separate argument (`.cb !`). The
  executor (`PluginExecutor::ParseAndExecuteWithCmdPrefix`) takes the first word as the command's name, so `.cb!` looks for
  a command called `cb!` and finds none.
- **Change:** the executor takes a `!` at the end of the command's name off and passes it as the first argument, `!`. So
  `.cb!`, `.q!`, `.ca!` work, `.cb !` keeps working, and no script changes: they already look for a `!` argument. A command
  that has no question to skip ignores it.
- **The commands it fits:** `.q!` exit, `.cb!` close the buffer, `.ca!` close all - dropping unsaved edits; and from §0b:
  `.reload` asks before it drops the edits of a `[!]` document and `.reload!` doesn't, `.s` asks before it writes over a
  file changed on disk and `.s!` doesn't.
- **Help:** `.h` lists the commands; one that takes `!` says so (a `force:` line in `jsplugs.yml` with what `!` skips).

**Built (2026-11-09) - the `!`:** `PluginExecutor::SplitCommandLine` takes a `!` off the end of the name and passes it
as the first argument; empty words are dropped, and an empty command line no longer indexes an empty list. `.cb!`,
`.q!`, `.rl!`, `.s!` work; the scripts were unchanged except `.s`, which now has a question to skip. The `force:` line
for `.h` wasn't added: the descriptions say what `!` does, as `.cb`'s and `.q`'s already did.

**Built (2026-11-09) - close all:** `.closeall` / `.ca` (`closeall.js`), as `.q` asks: Save all / Discard / Cancel,
listing the edited ones; a failed save closes nothing. `EditorAPI::CloseAllDocuments()` closes them all (a never-saved
one leaves the tree, as with `.cb`).

**Tests:** `jsengine` - `bangsuffix` (`.cb!` / `.cb !` / `.cb`, an argument ending in `!` left alone, a name that is only
`!`, empty lines), `reloadcmd` (unedited: no question; edited: Cancel keeps, Reload drops; `.rl!` through the command
line), `savecmd` (untouched: saved; rewritten: Cancel writes nothing, Overwrite, Reload takes theirs; `.s!`). An
`IsChangedOnDisk` that is always false fails `savecmd`; an executor that keeps the `!` on the name fails `reloadcmd`.
`closeallcmd` (an edited and an unedited document: Cancel keeps both, Discard closes both and writes nothing, Save
all writes then closes; `.ca!`; nothing edited: no question).

## 5b. Headless drawing that can be checked

**Why:** the headless backend (`--backend headless`, what every `trun` case runs on) drops every draw call:
`HLScreen` hands out windows over the base `DrawContext`, whose virtuals are empty. Layout maths can be tested, but not
what ends up on screen - the workspace divide in its column, a header cut with `...`, a change letter at the right edge, a
modal's frame. Those were checked by eye, with a screenshot or a `fprintf` added and removed again; nothing stayed behind
as a test.

**The grid is already there:** the Gansi backend composites every window into one cell grid (`gnilk::ansi::Terminal`'s
back buffer: per cell a code point, fg, bg, attributes), with the real window offsets and clipping, and only then turns it
into ANSI. `test_gansibackend` drives it over a `MockTerminalIO` and asserts on cells. That is the analytical renderer; it
was only used to test itself.

**Change:**
- **Headless draws into a Gansi grid.** `HLScreen` becomes a `GansiScreen` over a terminal IO that keeps nothing it is
  sent (`HeadlessTerminalIO`: a fixed size, no input, writes dropped - no ANSI piling up over a test run). Same size as
  before (100 x 100 cells), so the existing tests see the same layout. Without the ANSI backend in the build
  (`GEDIT_BUILD_ANSI=OFF`) headless stays the old no-op screen.
- **Read back as text:** `HLScreen::Dump(rect)` gives the grid's characters, one line per row - for a test to compare a
  region against, and to look at a layout without a display. `HLScreen::CellAt(x, y)` for the colour and attributes.
  A test reaches it through `HLScreen::FromRuntime()` (null when the headless screen isn't the grid one).
- **Assert on the grid, not on a log of draw calls:** a call log breaks when the drawing order or batching changes while
  the screen stays the same; the grid is the result. Tests assert the property ("the divide is in the left panel's last
  column, after a drag too"), not a whole-screen snapshot.

**Where it stops:** cells, not pixels. How SDL draws a glyph (the dashed `|`), font metrics, whether a code point
rasterises: those stay with the font code's own tests (§6, without a screen) and a screenshot. A view that draws through
SDL-only calls with no cell equivalent shows nothing in the grid.

**Built (2026-11-09):**
- **`HLScreen`** (`src/Core/Graphics/Headless/HLScreen.h`) is a `GansiScreen` over `HeadlessTerminalIO`, 100 x 100 cells,
  with `Dump()`, `Dump(rect)`, `CellAt(x, y)`, `ClearGrid()` and `FromRuntime()`. The no-op screen stays behind
  `#ifndef GEDIT_USE_ANSI`. The whole verified-green set passes on it unchanged, `gansibackend` included (619 cases).
- **A view draws only with a window:** a bare `ViewBase` has none (`window` is null, and `DoDraw` dereferences it), so
  a test's panels make their own - `FilledView` in `test_layout` fills its window with `.`, which also shows that the
  divide is drawn over the panel, not under it.
- **Headless now opens a Gansi screen,** so `GansiScreen::Open` sets the clipboard's update callback (OSC 52 into the
  dropped output). Tests that watch the clipboard set their own callback, as before.

**Tests:** `layout` - `draw_vsplit`: the workspace divide is a `|` on every row of the left panel's last column, over
the panel and nowhere else, and follows a drag; the row read back with `Dump`. Not drawing the divide fails it. More views
move over as they are touched (the tree's change letters next).
`openfiles` - `drawn`: real open documents in the editor's workspace, the header drawn at widths 20-90 with each file
active - the active name is drawn whole and underlined, nothing past the header's width, `...` exactly when a name is left
out. Not underlining the active name fails it; so does a row that never starts later.

**Found by the drawn header test:** when the active name doesn't fit with `... | ` on both sides (a narrow editor, a long
name), `LayoutEntries` shows it anyway and the screen cuts it - so the active name is the part cut off. The layout test
allowed it ("too wide alone"); drawn, it reads as a bug. **Fixed (2026-11-09):** the `...` before it goes - when the
active one is left alone and has no room for a `... | ` in front, `LayoutEntries` clears `isCutBefore`, so the row
starts `[Files] <name>` and the screen cuts the name's end, not its start. The `...` after it still opens the list.
The drawn test now checks those widths too (the name starts right after `[Files] `); without the fix it and the layout
tests fail.

## 6. Glyphs beyond code point 255 on SDL

Status: **built 2026-11-09.**

**Today:** both SDL backends (`SDL2/ext/stbttf.h`, `SDL3/ext/stbttf.h` - two copies, already drifted apart) pack code points
32-255 into one texture when the font opens, and skip anything else when drawing: `│`, `▎`, `→`, box drawing, accented
letters past Latin-1, all draw as an empty cell. Gansi has no such limit - the terminal draws the text.

**Change - a page table, filled on demand:** split a code point into a page (`cp >> 8`) and a slot (`cp & 0xff`).
- **The lookup** is two array indexes, `pages[cp >> 8]->glyphs[cp & 0xff]` - no hashing, no search. The only extra test
  over today's `cp < 256` is whether the page exists: a null pointer, the one branch, and it is the miss.
- **A miss builds the whole page,** 256 code points in one `stbtt_PackFontRange` into its own texture - the code the font
  already runs for page 0, with another start. Pages are few in practice (Latin, box drawing `0x25xx`, arrows `0x21xx`,
  maybe CJK), so a page per texture keeps it simple; the draw switches texture between pages, cheap at our character counts.
- **Page 0** is built when the font opens, as today; nothing changes for ASCII text.
- **The table:** 4352 page pointers for all of Unicode (`0x110000 >> 8`), about 34 KB per font, or a smaller table grown
  on demand. A page that has been tried is never built again.
- **Not in the font:** `stbtt_FindGlyphIndex` gives 0. Mark that slot missing when the page is built and draw nothing (or
  a placeholder box), so a missing glyph costs a lookup, not a retry. Andale Mono lacks `▎` - this is where a **fallback
  font** would come in (Menlo on macOS, DejaVu Sans Mono on Linux): build the missing slots of a page from the next font.
  Later; the page table is the place for it.
- **The grid stays monospaced:** a glyph is drawn into its cell, advance or not. Wide glyphs (CJK, emoji over two cells)
  are a separate question.

**One copy:** the page table, the missing marks and the build-on-miss know nothing of SDL - only uploading a page's bitmap
to a texture and drawing from it differ between SDL2 and SDL3. Move the font code into one shared place with those two
as the backend's part, instead of fixing it twice.

**Tests:** without a screen - the page and slot of a code point; a lookup in page 0; a miss builds the page once; a code
point the font lacks is marked missing, not retried - against the shipped `Assets/Resources/Andale Mono.ttf` (has `│`,
lacks `▎`).

**Built (2026-11-09):**
- **`GlyphFont`** (`src/Core/Graphics/GlyphFont.{h,cpp}`, in the core sources - no SDL): the page table (4352 slots),
  a page built on a miss with `stbtt_PackFontRanges` over only the code points the font has - `stbtt_FindGlyphIndex`
  first, since stb would otherwise pack the font's "no glyph" box for a missing one. A page tried once stays, empty or
  not. The bitmap starts at 128 px and doubles up to 4096. Page 0 is built when the font opens.
- **One cell per character:** the old code advanced the pen by each drawn glyph and skipped anything past 255 without
  advancing - so a `│` also pulled the rest of the line one cell left. Now every character advances by the cell (a
  space's advance), drawn or missing. Same as before for a monospaced font.
- **The checked bytes:** stb_truetype reads without bounds checks, so junk bytes crashed it. `GlyphFont` first checks
  the sfnt tag and that the table directory fits; the tables themselves are trusted.
- **The backend part** is `SDLFont` per backend (`SDL2/`, `SDL3/`): a texture per page, uploaded the first time a
  glyph of it is drawn, colour-modded at draw. `SDLFontManager` owns it; closing the screen releases the textures
  before `SDL_Quit`. Both `ext/stbttf.h` copies are gone.
- **The `const char *` path** draws ASCII only, as before - a byte past 127 is a piece of UTF-8 - but each byte takes
  its cell, as the background fill already did.
- **The workspace divide** is `│` again.

**Tests:** `glyphfont` - page and slot, page 0 at open, a page built once, a missing glyph and an empty page not
retried, glyph rectangles inside their bitmap and with ink, every glyph one cell wide, junk bytes refused. Not covered:
the texture upload and the draw - SDL, needs a window (a look at the running app).

## 7. The overview - the whole file at the editor's right edge

Status: **outlined 2026-11-09, planned the same day**, not scheduled. Not built. SDL first, the terminal after.

**Why:** the change marks (§0c) say which lines differ, but only for the lines on screen. In a file of 1500 lines
(`Document.cpp`) the question is "where are the changes in this file?", and the answer means paging through it. VS Code
answers it with the minimap: the whole file drawn small down the right edge, a line one or two pixels high, with a
translucent box over the part the editor shows - the changes, the search hits and where you are, all at a glance.

**Two parts, the second on the first:**

| | What | Where it draws |
|---|---|---|
| a | **The overview ruler**: one column the height of the editor, the whole file mapped onto it. Marks only - the change marks, the search hits, the active line - and the visible part shaded. | Any backend: cells. |
| b | **The minimap**: the file's text drawn small - a pixel per character, coloured as the highlighter coloured it, whitespace left out - under the same marks and the same shaded part. | SDL only: pixels. |

(a) answers the question that started this and works on any backend. (b) adds the shape of the code - where the long
functions are, the comment blocks - and needs a pixel path the cell grid doesn't have.

**Build order** (planned 2026-11-09):

1. **The model, no drawing:** the mapping, the marks per row, the visible box, click and drag -> line. Plain, tested on
   strings (below). **Built 2026-11-09:** `Core/OverviewMap` (`test_overviewmap`). A row shows the heaviest mark:
   active line > search hit > removed > modified > added. A click and a drag are one path - `GrabOffset` (inside the
   box: where it was taken; outside: its middle, so the view centres) then `TopLineFor`. For the minimap the rows are
   pixel rows, but `MouseEvent` carries whole cells - step 2 needs the pointer's position within the cell (SDL has it)
   or a click lands to the nearest ~20 px.
2. **The minimap on SDL3 and SDL2:** `MinimapImage`, `DrawImage`, the texture, the marks strip, the box. Bug #18
   (glyphs drawn at 1x on Retina) is fixed: `SDLFont` rasterises at the screen's density and draws in logical
   units - the minimap's texture wants the same (pixels at density, a destination rect in logical units).
   **Built 2026-11-09** (`OverviewView`, `Core/Minimap`, `PixelImage`, `DrawContext::DrawImage`,
   `ScreenBase::CellSizeInPixels` / `PixelDensity`). Where it went other than planned:
   - **The image is the overview's rows, not the file's lines.** A texture a line a row would be 250k rows for
     `sqlite3.c` (past any texture limit); `Minimap::Render` blends a row's lines itself (a column's colour the
     average of its characters, its strength the share of the row's lines that have one) into an image the size of
     the column in screen pixels - drawn 1:1, nothing scaled.
   - **One image, composed by the view:** the text, the marks strip (left, two logical px) and the box blended in
     (`minimap_viewport`). Three layers, each redone only on a change: the text on a buffer revision
     (`TextBuffer::Revision` - an edit, a parse, a recolour), waiting 4x its last build cost before the next (a
     huge file doesn't rebuild at every key); the frame when the text, a mark or the box moved; the texture on
     the frame's revision. So `DrawImage` is the only pixel primitive - what Gansi will implement too.
   - **The caret rides along.** "The cursor doesn't move" can't hold: `cursor.position.y` is screen-relative and
     the caret is always on screen (the wheel moves it too). `Document::ScrollViewTo` moves the view and the active
     line together - the caret keeps its screen row and its wanted column, as a page jump does.
   - **Sub-cell mouse:** `MouseEvent::subCellX/Y` (SDL fills them). The SDL backends now send every pixel of a
     drag; `RootView` drops a move within the same cell unless the drag view says `IsSubCellDrag()` - the
     splitters see what they saw before.
   - **Placed in the editor's `HStackView`** after the container (as the gutter is, `kFixed`), not inside the
     container; it draws nothing in hex mode, as the gutter. Not added at all without pixels (until the ruler).
   - Config: `minimap.enabled` / `width` (cells, 10) / `max_pixels_per_line` (2, logical). Theme:
     `ui.minimap_viewport`; the importer maps `minimapSlider.background` (VS Code), a faint foreground otherwise.
   - **Marks are 3 logical px wide and at least 2 high** (`OverviewMap::Thicken`, centred, heaviest wins): at one
     screen row a line, a change in `Document.cpp` was a single pixel - too thin to see.
3. **The terminal (Gansi), explored after (c):** the minimap where the terminal can draw pixels, the ruler (a) where it
   can't - decided once, at startup. (a) is small once 1 exists; it is the fallback, not a step of its own.

### The mapping (both)

- **The whole file fits the height** (VS Code's `minimap.size: fit`): a line is `h = viewHeight / numLines` pixels (or
  rows), at most 2 px - a short file doesn't stretch, it stays at the top. 1500 lines in a 900 px editor: 0.6 px a
  line, so several lines share a pixel row; a row shows the heaviest mark of its lines (removed > changed > added), as
  a folder in the tree shows the heaviest change below it. No scrolling of the overview itself - the point is all of it
  at once.
- **The visible part**: the box from the view's top line to its bottom line, in the same mapping - translucent over
  the minimap, a shaded background in the ruler. At least one row high, so a huge file still shows where you are.
- **Plain and tested apart from drawing**: line -> row, row -> line, the box for a view, the marks per row. Soft-wrapped
  lines (`WrapRow`) count as one line - the overview is of the file, not the screen.

### The mouse

- **Click**: the editor scrolls so the line under the pointer is centred. **Drag** the box: the view follows -
  `OnMouseDragStart` / `OnMouseDrag` from §2, so it keeps the pointer outside the column too.
- The cursor doesn't move: it is a look, not a jump. (VS Code moves neither.)

### (a) The ruler, in cells

- **Where:** a column at the editor's right edge, inside the `EditorViewContainer` next to the text (and not drawn over
  the hex view). One column - two with a gap; `overview.width`.
- **Two slots per cell:** `▀` (U+2580, Andale Mono has it) with the upper half's colour as foreground and the lower
  half's as background gives each cell two marks, so 40 rows show 80 slots. The visible part is the background of its
  slots in `overview_viewport`.
- **What is marked**, one colour per slot, heaviest wins: removed / changed / added (§0c's colours), a search hit
  (`search`), the active line (`caret`). Later: diagnostics, the code index's "where is this symbol used".
- **The drawn test** (§5b): a document with marks, the ruler drawn into the headless grid - the slot of each changed line
  carries its colour, the visible part is shaded and moves with the view. The whole of (a) is checkable without a
  window.

### (b) The minimap, in pixels

- **Where:** the same place, wider (`minimap.width`, in cells: 10 cells of 10 px hold 100 characters at a pixel each).
  The ruler's marks become a strip at its left edge, as VS Code puts them.
- **From the lines' colours, not from the text:** a row of the minimap is the line's attribute spans
  (`Line::Attributes()`, what the highlighter left) turned into runs of pixels - no lexing, no copy of the text. Tabs
  expand as the view does (`CharToVisualColumn`). Kept per line, rebuilt for the lines a parse touched: the same
  region the highlighter re-parses, as the structure pass and the change marks do; a full parse or a recolour
  rebuilds them all.
- **The image** is plain data in Core (`MinimapImage`: a width, and per row runs of `(x, length, colour)`), built and
  tested without SDL. The backends draw it: a texture they update for the changed rows only, scaled into the column
  when the file is taller than the minimap (several lines to a pixel row - the scaling blends them, which is what fit
  mode looks like).
- **The drawing primitive:** the cell-based `DrawContext` has nothing for pixels. A new `DrawImage(rect, image)` - the
  rect in cells, the image in its own pixels - that SDL implements and the other backends leave empty; the view checks
  whether the backend draws pixels (a `ScreenBase` capability) and shows the ruler instead when it doesn't. Nothing in
  `Core/Graphics` knows a `Document` (the layering rule in `CLAUDE.md`).
- **The box over it:** a translucent fill (`minimap_viewport`, with alpha), one draw.
- **Checked by:** the image built from lines on strings (a known line's runs, tabs, a recolour), the mapping (a), and a
  look at the running app for the texture - as §6 left it.

### (c) The terminal (Gansi) - after SDL

Planned 2026-11-09, to explore once (b) runs on SDL. In the terminal, pixels are the terminal program's to give, not
the pty's (the pty only carries bytes) - so the editor has to ask it, at startup, and pick the overview from the answer.

- **Today Gansi only reads the environment** (`TERM`, `TERM_PROGRAM`, `COLORTERM` in `gansi/src/Capabilities.cpp`).
  That can't decide this: `TERM_PROGRAM` doesn't cross SSH, and no variable says "draws images".
- **The probe:** one write at startup - kitty's graphics query (`ESC _G i=31,s=1,v=1,a=q,t=d,f=24;AAAA ESC \`), then
  `CSI c` (DA1), which every terminal answers, so there is no timeout to wait for. A `_G i=31;OK` before the DA1 reply:
  kitty graphics. A `4` among DA1's parameters: sixel. `CSI 16 t`: a cell's size in pixels (also in the window size's
  `ws_xpixel`/`ws_ypixel` on many terminals; SSH carries those). Optional: `CSI >0q` (XTVERSION), the terminal's name,
  which does cross SSH. Gansi's input parser has to learn these replies - APC (`ESC _ ... ST`) isn't parsed today, so a
  kitty reply would most likely turn into key presses - and hand them to the probe, not to the key handler.
- **The result** is a Gansi capability (`graphics`: none / kitty / sixel, and the cell's pixel size), read by the
  screen's pixel capability from (b). `overview.kind: minimap` without it falls back to the ruler - the same check SDL
  answers with "yes", so nothing in the views knows about terminals.
- **Kitty graphics** (kitty, Ghostty, WezTerm, Konsole in part) is the one to build: an image lives on its own layer, by
  id, so the cell grid's diff never writes over it. The box is a second, translucent image, moved by placing it again
  (a few bytes, with a pixel offset within the cell). Transmit compressed (`o=z`) - a minimap is mostly background -
  and only on the pause after typing, not per key; a changed band could be sent alone (the protocol's frame edit - to
  check). The protocol lives in Gansi (`Terminal` places, updates and removes an image); `GansiDrawContext::DrawImage`
  hands it the image.
- **Sixel** (foot, WezTerm, xterm, iTerm2, Windows Terminal): pixels in the cells - text drawn there erases them, the
  whole image goes again on any change, no alpha. Only if a terminal in use needs it.
- **Cells as pixels** (`▀`, quadrants, sextants U+1FB00, octants U+1CD00 - two colours a cell): a minimap without a
  graphics protocol, checkable in the headless grid. A middle ground between the ruler and pixels; an option, not
  planned.
- **tmux** answers DA1 itself and blocks kitty graphics unless `allow-passthrough` is on - the probe sees no graphics
  and the ruler is shown, which is right.
- **Headless:** `HLScreen` records the images placed (rect, size) so a test checks where the minimap went, and draws the
  ruler into the grid as the fallback.

### Config and theme

`overview.enabled`, `overview.kind` (`ruler` / `minimap`, `minimap` falls back to the ruler without pixels),
`overview.width`, `minimap.max_pixels_per_line` (2). Theme: `overview_viewport`, `minimap_viewport`; the marks reuse
`gutter_added` / `gutter_modified` / `gutter_deleted`, `search`, `caret`. The importer: VS Code's
`minimapSlider.background`, `editorOverviewRuler.*`, `minimapGutter.*`.

### Open

- Ruler and minimap side by side (VS Code has both), or one or the other - one, by `overview.kind`, to start.
- The terminal view and the tree: a ruler for the terminal's scrollback is the same mapping; not now.
- A hover on the minimap showing the lines there (VS Code doesn't; Sublime doesn't either) - no.

### Follow-up (2026-11-13) - the change marks are hard to see

Seen in the app (`screenshots/editor_minimap_hardtosee_changedlines.png` against `screenshots/vscode_minimap.png`): the
marks strip at the minimap's left edge melts into the text next to it. VS Code's theme has more contrast, but the main
difference is the **air gap** between the marks and the text - VS Code's looks at least three times ours.

- **A wider gap.** Today `kStripGap` (`OverviewView.cpp`) is 1 character = 1 logical pixel, next to a 3 px strip
  (`kStripWidth`). Make it about 4 logical pixels - wider than the strip itself - and a config key
  (`minimap.marks_gap`) so it can be tuned by eye. The text moves right by the difference (it's 100 characters at 10
  cells, so 3 fewer columns).
- **Damped text colours.** `Minimap::RenderRow` lays each column's colour over the background as strongly as the share
  of the row's lines that have a character there - at full strength for an ordinary line. Multiply that by a damping
  factor (`minimap.text_strength`; measured on `screenshots/goatedit_vscode_side_by_side.png`, same theme: VS Code
  draws its minimap text at about 0.3-0.4 of the full colour over the background, ours at 1.0 - so start near 0.4) so the text reads as texture and the marks, drawn at full strength,
  and the viewport box stand out. The marks keep their colours (`gutter_*`, opaque).
- **Built (2026-11-13, merged):** `minimap.marks_gap: 4` (logical pixels, was 1) and
  `minimap.text_strength: 0.4` (`Minimap::Style::textStrength`, 1.0 = the old look) in `config.yml`. Plus
  `minimap.overlay_strength: 0.5`, which scales the theme's `minimap_viewport` alpha - an imported VS Code theme carries
  the slider's hover colour (0.52), too strong for a box that is always drawn; the default theme's went 0.15 -> 0.3 to
  keep its look. Accepted by eye against `screenshots/goat_vscode_side_by_side_minimap.png`.
- **Checked by:** `minimap` - a full-strength line comes out between the background and its colour, by the factor;
  `overviewmap`/the view - the text starts after the strip plus the gap. And a look at the running app against the
  VS Code screenshot.

## 8. Select all is missing

Filed 2026-11-11 (found while trying YAML reformat). The editor has no notion of select all: no action in `kAction`,
nothing in `Document`, and `Cmd+A` is not bound in any keymap - on SDL it does nothing. With no way to select the whole
file, `ReformatBlock` (`Cmd+I`) can't be run over a file either, short of selecting it line by line.

**The ANSI backend makes it worse:** a terminal keeps most `Cmd` combinations for itself, so `Cmd+A` selects the
terminal's own text instead of reaching the editor (`Cmd+I` likely never arrives either - Terminal.app opens its
Inspector). Gansi only sees `Cmd` when the terminal reports it as `Super`. A select all for Gansi needs a binding a
terminal passes through. Open bug #20 is the general case (the terminal takes `Cmd` keys first).

Open: the action (`SelectAll` - editor-owned `kAction`, it's functionality), its key per backend, and whether reformat
over a whole file should also become a quick command (§4's `.fm_file`). Related: open bug #27 (selecting line by line
can't take in the last line).

### Plan (2026-11-11) - select all, `.fm_file`, `.fm_block`

**What the JS API has today:** a `Document` (`DocumentAPI`, wrapping a workspace node) can save, reload, report whether it is
modified, and give its name. It has no access to the content (no lines to read or write, no line iterator) and no
selection. `TextBufferAPI` only has a name, a file name and the language.

**Why that doesn't block this:** reformat doesn't happen in JS. It is `Document::ReindentLineRange` (C++, the indent
engine, one undo item), and `OnActionReformatBlock` already knows the selection and the enclosing `{ }` block. The quick
commands only need to *ask* for a reformat, so two thin methods do it. Content access from JS (lines, an iterator,
the selection as data) is a larger API that nothing here needs; it waits for a script that does.

**A. `SelectAll` (native action)**
- `kAction::kActionSelectAll` ("SelectAll" in `KeyMapping.cpp`); `Document::OnActionSelectAll`: selection from `(0,0)`
  to the end of the last line `(len(last), n-1)`, caret at that end. An empty buffer selects nothing.
- Keys: `CopyPasteModifier + 'a'` in both `default_keymap.yml` (`Cmd+A` macOS, `Ctrl+A` Linux - neither is bound now).
  The terminal version on macOS stays behind #20 (`Cmd+A` is the terminal's), and `.fm_file` is the way around it there.
- Check: copy after select all gives the whole buffer, through the external round-trip (E.18); `ReformatBlock` after it
  takes the last line (its `end.x == 0` rule doesn't fire, since the end is past the last character).

**B. `DocumentAPI::Reformat*` (C++ -> JS)**, following the API pattern (`DocumentAPI` -> `DocumentAPIWrapper` ->
`RegisterModule`):
- `ReformatFile()` -> `ReindentLineRange(0, n-1)`.
- `ReformatBlock()` -> the same path as `Cmd+I`: the selection, or else the enclosing block, or else the line. The body
  of `OnActionReformatBlock` moves to a public `Document::ReformatSelectionOrBlock()`, which both the action and the
  API call, so the two can't drift apart.
- Both return `false` when there is nothing to do: no document, no language, or a language with `reindent: no` (YAML).
  That needs an `IsReindentable()` that the scripts can ask through the document, so they can say why.

**C. The scripts** (`jsplugs.yml`, like `reload.js`)
- `.fm_file` / short `.fmf` -> `Editor.GetActiveDocument().ReformatFile()`.
- `.fm_block` / short `.fmb` -> `ReformatBlock()`: the selection when there is one, as `Cmd+I`. (Quick mode doesn't cancel
  the selection. A test confirms it.)
- `.fm_line` is not added. `.fm_block` with no selection and no enclosing block already reformats the line, and
  `Cmd+L` stays.
- When reformat is off (YAML) they print `Reformat is off for 'yaml'` and don't edit anything.

**D. Bug #27, in the same branch** (it's the other half of "select some lines and reformat"): `Shift+Down` on the last
line moves the caret to the end of that line, and `Shift+Up` on the first line moves it to the start. Write the repro
test first.

**Tests** (`document` and `jsengine`):
- `selectall`: copy after it is the whole buffer; it on an empty buffer; it then `ReformatBlock` takes the last line.
- `fmfile` / `fmblock` through the command line: a misindented C++ buffer comes out reindented, and one undo brings it
  back; `.fm_block` with a selection only touches those lines; YAML leaves it byte-identical and prints the note.
- #27: the line-down selection covers the last line.

The mutation checks: a `ReformatFile` that stops at `n-2`, or a select all that ends at column 0 of the last line, fails
these tests.

**Branch:** `feat/select-all-reformat-cmds`, A -> B/C -> D, one commit each. About a day's work at most; no new design
questions left.

**Decided:** both the long and the short names (`.fmf` / `.fmb`); `Ctrl+A` on Linux is select all.

**Built (2026-11-11), branch `feat/select-all-reformat-cmds`:**
- **Select all:** `SelectAll` (`Cmd+A` / `Ctrl+A`); `Document::SelectAll`, handled in `OnAction` before `DispatchAction`
  (which cancels the selection after a handled action).
- **Bug #27:** `Down` on the last line moves the caret to that line's end, with or without `Shift`, mirroring `Up` on the
  first line (which already went to its start).
- **Reformat for scripts:** `Document::ReformatFile` / `ReformatSelectionOrBlock` (`Cmd+I` now calls the latter) /
  `IsReindentable`. `DocumentAPI` exposes them as `ReformatFile`, `ReformatBlock`, `IsReformatEnabled` and
  `GetLanguage`.
- **Commands:** `.fm_file` / `.fmf` (`reformatfile.js`) and `.fm_block` / `.fmb` (`reformatblock.js`).
- **Tests:**
  - `document`: `selectall`, `selectall_empty`, `selectall_reformat`, `selectdown_lastline` (it failed before the fix),
    `selectup_firstline`.
  - `jsengine`: `fmfilecmd`, `fmblockcmd`, `fmyaml`.
- **Mutation check:** a `ReformatFile` that stops one line short fails `fmfilecmd`.
- **Not yet tried in the app:** select all with `Cmd+A` on SDL3. On the terminal version on macOS it stays behind #20, and
  `.fmf` works there.

## 9. The git branch in the status line

Filed 2026-11-11. When the opened folder (`goatedit .`) is in a git repository, the status line
(`HSplitViewStatus::DrawSplitter`) shows the branch that is checked out: `⎇ main`. Just the branch - no ahead/behind
(not now). Outside a repository, or when git isn't installed, nothing is shown.

**What exists:**
- `RepoMonitor` (`src/Core/Git/`) keeps each project root's change set current. It already re-queries when a git
  operation touches `.git/index`, `.git/HEAD` or `.git/logs/HEAD`, so a `git switch` in the terminal already reaches
  it - no new watcher is needed.
- `GitStatus::Snapshot` knows `gitDir`, which is worktree-aware.

**Where the branch comes from:** add `--branch` to the status query that already runs
(`git status --porcelain=v1 -z --branch`). The first record is then `## main...origin/main`, `## HEAD (no branch)`
when detached, or `## No commits yet on main` in a new repository. `GitStatus::Parse` takes the `##` record off before
the file changes and keeps only the name.
- **Why not read `<gitDir>/HEAD`:** it would be cheaper, but git interprets it better than we would. With the newer
  reftable ref storage, `HEAD` holds a placeholder (`ref: refs/heads/.invalid`) and the real branch is elsewhere.
  `--branch` costs no extra process.

**Model:**
- `Snapshot` gets a `branch`: the name, or the short SHA when detached.
- `ChangeSet` carries it, so the status line reads one place.
- **A catch:** `RepoMonitor` only posts a new change set when `IsSameAs` says it differs. A switch between two branches
  with the same working-tree state changes nothing there, so `IsSameAs` must compare the branch too. A test pins this.

**Whose branch:** the opened folder's - the one the editor was started on (`goatedit .`). That is the repository being
worked in, and the branch doesn't change as documents are switched.
- A folder inside a repository (`goatedit src/`) shows the enclosing repository's branch: git finds the top level.
- Loose files (the default root, opened without a folder) don't matter: with no opened folder, nothing is shown.
- **Not handled, on purpose:**
  - more than one opened folder (each would have its own `RepoMonitor` and branch) - the first one wins;
  - repositories nested inside the folder (a submodule shows the outer branch).

**How it shows:**
- In the status line's right part, before the view's own info: `⎇ main`.
- When detached: `⎇ (a1b2c3d)`.
- Very long names are cut in the middle (`feature/very-…-thing`).
- `⎇` (U+2387) is in few monospace fonts; the system font fallback finds it on SDL. Gansi depends on the terminal's
  font.

**Built (2026-11-12):** as above. `GitStatus::ParseBranch` reads the `##` record into `Snapshot::branch`
(`GitStatus::Branch {name, isDetached}`); detached runs one more process, `git rev-parse --short HEAD`, only then.
`ChangeSet::GetBranch` carries it and `IsSameAs` compares it. `Workspace::GetOpenedFolderBranch` picks the first opened
folder (not the default root); `HSplitViewStatus::BranchLabel` formats it (cut to 32 chars in the middle) and
`DrawSplitter` puts it before the view's right part. A change set applied triggers a UI redraw so a `git switch` shows
without a keypress. Tests (`gitstatus`): `parse_branch`, `branch` (unborn, named, detached, none), `changeset_branch`,
`monitor_branch` (a switch with the same tree reaches the monitor), `workspace_branch`, `branchlabel`. Seen in the SDL2
app: `⎇ main` renders through the font fallback.

**Tests:**
- `gitstatus`:
  - the `##` record parsed into the branch, including detached, no commits yet, and a branch with no upstream;
  - the file changes after the `##` record are unchanged;
  - `IsSameAs` is false for two change sets that differ only in branch.
- `workspace`: the opened folder's root gives the branch; no opened folder, no branch.

## 10. Double-click on a folder in the workspace tree expands or collapses it

Filed 2026-11-11. A double-click on a file opens it. A double-click on a folder does nothing today; it should toggle
the folder: expand it when it's collapsed, collapse it when it's expanded.

**Today:**
- `WorkspaceView::OnMousePressedEvent` selects the row on every press, and on `clicks >= 2` calls `OpenSelectedItem`.
- `OpenSelectedItem` is the one open path for both Enter and double-click. It returns early on a folder ("You
  selected a directory!").
- Expanding and collapsing exist only as the arrow keys (`TreeView::OnAction`: Left -> `Collapse`, Right -> `Expand`).
  `Expand` also fires the lazy fetch of a folder's children (FS-6), so a double-click takes the same path and needs
  nothing new for unscanned folders.

**Change:**
- `TreeView::ToggleExpanded()` (expanded -> `Collapse`, else `Expand`), next to the two.
- In `OpenSelectedItem`, a folder toggles instead of returning. Since Enter shares that path, **Enter on a folder
  toggles too** - most file trees do that, and it keeps "one open path, two triggers".
- **Triple-click:** SDL counts on (`clicks` 3, 4, ...), and each press arrives as its own event. With `>= 2`, a
  triple-click toggles twice and ends where it started. Open/toggle on `clicks == 2` only.
- The expand/collapse state is already kept in the session (`BuildExpandCollapseCache`), so a toggled folder stays as
  it was left.

**Tests (`treeview` / `session`):**
- a double-click on a collapsed folder expands it, and a second double-click collapses it;
- on an unscanned folder, the double-click fetches the children (the lazy path);
- Enter does the same;
- a press with `clicks == 3` doesn't toggle again;
- a double-click on a file still opens it.

**Built (2026-11-12):**
- `TreeView::ToggleExpanded` (through `Expand`, so an unfetched folder fetches its children as the arrow key does).
- `WorkspaceView::OpenSelectedItem` toggles a folder instead of returning - Enter on a folder toggles too.
- `OnMousePressedEvent` opens/toggles on `clicks == 2` only. (Since §13: `CommitLine: DoubleClick` in
  `workspace_keymap.yml`'s `mouse:` section, which matches exactly 2.)
- **Tests:**
  - `session`: `workspaceview_dblclick_folder`, `workspaceview_dblclick_unscanned` (a git-ignored folder),
    `workspaceview_enter_folder`, `workspaceview_tripleclick` - all four failed before the change -, and
    `workspaceview_dblclick_file` (passed before and after).
  - `treeview`: `toggleexpanded`.
- **Mutation check:** `clicks >= 2` fails `workspaceview_tripleclick`.
- **Tried in the app:** SDL3 (Mac) 2026-11-12, SDL2 (Linux) 2026-11-15 - all working.

## 11. Revisit the key bindings - modifiers by purpose

Filed 2026-11-11. The named modifiers are meant to group bindings by purpose, so a whole group can be rebound in one
place. `UINavigationModifier` does that for the views and panels. But `CopyPasteModifier` has grown into "anything on
`Cmd`":
- editing: copy, paste, cut, undo, comment, reformat, select all;
- finding and opening: find, quick open, open files;
- code navigation: go to symbol, the go-to family, back and forward.

Code navigation is also split between `Cmd+<key>` (`Cmd+B`, `Cmd+T`, `Cmd+[`) and `Cmd+Shift+<key>` (implementation,
base, type, relationships). It should be one group under one modifier, as UI navigation is.

**How modifiers work today** (`KeyMapping.cpp`):
- **The set of names is fixed:** `strToModifierMap` has `Selection`, `CopyPaste` and `UINavigation` (each also with
  the `...Modifier` suffix). `ValidateModifiers` rejects any other name in a keymap's `modifiers:` section.
- **Each name stands for one key:** the value must pass `Keyboard::IsNameModifierMask` - `KeyCode_Cmd`, not
  `KeyCode_Cmd + KeyCode_Shift`. **So a modifier can't be a combination today.**
- **A named modifier also tags the binding** with a `kActionModifier`, and only `Selection` means anything at run time
  (`Document::OnAction` starts a selection on it). `CopyPaste` and `UINavigation` are tags only.
- **Only an optional modifier tags a binding, and only on a special key** (corrected 2026-11-12; this said "the last
  named modifier wins"). In `ParseKeyPressCombinationString` the tag comes from an `@` modifier present in that
  permutation, and the ASCII branch never sets it. So `CopyPasteModifier + SelectionModifier + 'b'` (`GotoImplementation`)
  is **not** tagged and starts no selection; nor do `GotoBase`, `GotoType`, `ShowRelationships`, `PrevSearchResult`.
  `Shift+Down` (`@SelectionModifier`) is. **Checked** (hitlist #3): `keymapping` `shiftedletter_untagged` and
  `document` `gotoimpl_noselection` resolve the real keys through the platform keymap; tagging the way this note
  assumed (required modifiers too, letters too) makes both fail - the document then starts a selection. Keep that
  rule when modifiers become combinations below.

**Proposal:**
- **Modifiers can be combinations:** a value like `KeyCode_Cmd + KeyCode_Shift` parses into one mask
  (`ModifierMaskFromString` over the `+` parts). The `@` optional form keeps working: it permutes the whole mask.
- **The groups:**

| Modifier | Purpose | macOS | Linux |
|---|---|---|---|
| `SelectionModifier` | extends a selection | `Shift` | `Shift` |
| `FunctionModifier` | editing and the editor's functions: copy/paste/cut, undo, find, select all, comment, reformat, quick open, open files | `Cmd` | `Ctrl` |
| `CodeNavigationModifier` | code navigation: go to symbol, go to (toggle, implementation, base, type), relationships, back/forward | to decide (below) | to decide |
| `UINavigationModifier` | views, panels, sizes, view modes, buffers | `Option` | `Alt` |

- **`FunctionModifier` replaces `CopyPasteModifier`.** The old name stays as an alias, so a user's own keymap keeps
  working (and logs that it is deprecated).
- **CLAUDE.md's rule** ("`Cmd`/`Ctrl` is functionality, `Option`/`Alt` is UI control") gets the third group.

**`CodeNavigationModifier` - the choice:**
- **`Cmd+Shift` / `Ctrl+Shift`:** every go-to moves to `Shift`, and the letters stay readable (`B` toggle, `I`
  implementation, `U` base, `Y` type, `T` symbol, `R` relationships, `[` / `]` back and forward). The cost: `Cmd+B`,
  which is in the fingers (and is CLion's), becomes `Cmd+Shift+B`.
- **`Ctrl+Option` on macOS / `Ctrl+Alt` on Linux:** free of the OS's own `Cmd` combinations. But `Ctrl+Alt+<letter>` is
  taken by some Linux desktops, and on Linux it's two of the same keys the other groups use.
- **Keep `Cmd` (= `FunctionModifier`) for the go-to family and only regroup the names:** the least churn, but no
  separate rebinding.
- Before deciding: list what macOS, GNOME/KDE and Ghostty take in each candidate combination (open bug #20 has
  Ghostty's).

**Also in this pass:**
- **An inventory** - one table of every binding: action, group, key per OS. It lives in `docs/keybindings.md` and is
  the input to `.h` / help. Today the only list is the keymap files.
- **The terminal version** (bug #20) chooses its own section; the groups make that a matter of four modifier values,
  not every binding.
- **A test (`keymapping`):** a combined modifier value parses into one mask; an unknown modifier name is still
  rejected; the `CopyPasteModifier` alias resolves; a binding keeps the `Selection` tag only through an `@SelectionModifier`
  (as today - `shiftedletter_untagged` guards it).

## 12. More languages - CMake, Python, and languages as data files

Filed 2026-11-11. A design of its own: [`support-languages.md`](support-languages.md). In short:
- a generic engine (`DataLanguage`) builds the existing tokenizer from a YAML file per language - its name,
  extensions, author, date, then states, tokens, comments, strings and numbers;
- languages can be added without recompiling (system, user and project directories, plus `.lang_reload`);
- CMake and Python are the first data languages, and JSON is ported to data to prove the engine.

## 13. Mouse bindings in the keymaps

Filed 2026-11-12 (while building `Cmd+click`, code-index §5.6). What a click does is nowhere in a file today: the tree's
double-click (§10), the go-to click and the terminal view's modifiers are written into the views. Only the go-to click's
modifier comes from the keymap (`KeyMapping::ModifierMask`), and the click -> `GotoToggle` part is still code.

**Change:** a `mouse:` section in the keymap files, next to `actions:` - not a separate `mousebindings.yml`:

```yaml
# macOS/default_keymap.yml (the Linux file is the same - CopyPasteModifier is Ctrl there)
mouse:
  GotoToggle: CopyPasteModifier + Click
# workspace_keymap.yml
mouse:
  CommitLine: DoubleClick        # open a file, toggle a folder
```

**Why in the keymaps:**
- the named modifiers (`CopyPasteModifier`) already resolve per OS - no second table to keep in step;
- the `Linux/` / `macOS/` split, `inherit:` and the per-view keymaps (`KeyMappingCache`) come for free: the tree's
  double-click goes in `workspace_keymap.yml` as its keys do;
- a binding turns into the same `EditorAction` a key does, so a jump lands on the navigation stack as `Cmd+B`'s does.

**Scope:** only clicks that stand for an action - a modifier plus `Click`, `DoubleClick`. Selecting, dragging, the wheel
and the terminal's mouse pass-through stay in code: they are gestures, not actions.

**Then:** `EditorView::IsGoToClick` and the `clicks == 2` in `WorkspaceView::OnMousePressedEvent` become lookups
(`KeyMapping::ActionFromMouse`), and their tests (`document` `gotoclick*`, `session` `workspaceview_*click*`) stay as
they are - they check behaviour, not where it's bound.

Open: the names (`Click`, `DoubleClick`, `MiddleClick`?), and whether a view without a `mouse:` binding falls back to
today's behaviour or does nothing.

**Decided and built (2026-11-12):**
- **The click always goes to the view first**, unchanged (with `MouseEvent::modifiers`): caret, row selection, drags,
  the wheel and the terminal stay in the views. Then `Editor::DispatchMouseBinding` looks the press up in the view's
  keymap (`KeyMapping::ActionFromMouse`) and dispatches a match through `Runloop::DispatchAction`, as a key's action.
  No binding: nothing more - only the view's own handling.
- **One path per action:** the view never runs a click's action itself (`IsGoToClick` and the `clicks == 2` call to
  `OpenSelectedItem` are gone). `OpenSelectedItem` is reached through `CommitLine` only.
- **Names:** `Click`, `DoubleClick`, `TripleClick` (left button, 1/2/3 presses), `MiddleClick`; modifiers before them as
  a key's (`CopyPasteModifier + Click`, `KeyCode_Alt + Click`). No `@` optionals. Unknown names fail the keymap's load.
- **Matching is exact:** the click count (a triple-click is no double-click, so the tree's triple-click toggles once),
  the button, and the modifiers by kind (either Ctrl is Ctrl; Ctrl+Shift+click is not Ctrl+click).
- **Not inherited** (a change from the plan above): `GotoToggle` is a global action on the editor's caret, so an
  inherited go-to click would make Cmd/Ctrl+click on a tree row jump in the editor. A click acts on what is under the
  pointer, which belongs to the keymap's own view.
- `MouseEvent::kButtonLeft/Middle/Right` (1/2/3, SDL's numbering) name the buttons.
- **Tests:** `keymapping` `mouse` (matching), `mouse_errors`, `mouse_notinherited` (the real keymaps);
  `session` `workspaceview_dblclick_once` (exactly one `CommitLine`, and nothing toggled when nobody takes it). The
  `gotoclick*` and `workspaceview_*click*` tests pass unchanged apart from the press now naming its button. Checked by
  putting the view's own call back (4 tests fail: toggled twice) and by inheriting the clicks (`mouse_notinherited`
  fails).


## 14. Note - `Cmd` held highlights the word under the pointer (not scheduled)

Filed 2026-11-13. While `CopyPasteModifier` is held (`Cmd` on macOS, `Ctrl` on Linux), the word under the mouse pointer
is highlighted - it shows what a `Cmd+click` (§13, code-index §5.6) would jump from, as other editors do. This is the
"Later" item in code-index §5.6 (an underline under the name while the modifier is held).

What it needs:
- **Pressing the modifier must update it without the pointer moving.** Today a hover is sent only when the pointer
  reaches another cell, and only `RootView` sees it (for the pointer's shape, §2). So a modifier going down or up has to
  re-ask the view under the pointer, and the view must get the hover, not only the shape question.
- **The view draws it, the model stays as it is** - a transient overlay on the hovered word's cells, like the selection.
  It goes away when the modifier is released, the pointer leaves the word, or a key is pressed.
- **Which modifier comes from the keymap**, as the click's does (`GotoToggle: CopyPasteModifier + Click`) - not a
  hard-coded `Cmd`.

Decided 2026-11-15:
- **Only a name that has a target.** The highlight answers "would a click jump from here?", so a word the index can't
  resolve isn't marked - marking every word would promise jumps that don't happen. Needs a resolve per hovered word
  (the index's Go to definition); cache the answer per word so moving within it, or back to it, doesn't resolve again.
  `gedit-bench --chains` times the resolve, if its cost needs a number first.
- **An underline**, as VS Code and CLion do - it reads as a link, and a selection-like highlight would look like a real
  selection. Its own theme key.

Open:
- Gansi: no hover motion there (§2), so SDL only.
- Comes after the hover plumbing (hovers reaching the view under the pointer, and "the pointer left"), which §15 and
  §16 need as well.

## 15. Note - a close button on each file in the header (not scheduled)

Filed 2026-11-13. Each file in the editor header (`EditorHeaderView`, §1) gets a close cell to the right of its name,
as CLion does:
- **Unchanged file:** the cell is blank; hovering anywhere on the file's name shows `x` there. A click on the `x` closes
  the file.
- **Changed file:** the cell shows `*` (the changed marker moves there from `Workspace::StatusMarkers`' place). Hovering
  the name leaves the `*`; only hovering the `*` cell itself turns it into `x` - so a changed file is never one careless
  click from the save question.
- **Closing** goes the way `.cb` does (`closeactive.js`), for the clicked file rather than the active one: a changed file
  asks first (`ConfirmModal`).
- **The cell is always reserved**, blank or not, so the row doesn't shift when the pointer moves over it; `LayoutEntries`
  counts it in each entry's width.

What it needs:
- **A button** - the widget in §16. The header places one close button per entry where it records its click spans
  today (`headerHits`).
- **Hovers reaching the view** - the same dependency as §14: today a hover goes to `RootView` for the pointer's shape
  only. The header must see hover moves (and the pointer leaving it) to show and hide the `x`.

Open:
- The glyph: `x`, `×` (needs the font, §6) or an icon.
- Middle-click on a name closing the file too (browsers, CLion) - one `mouse:` binding (§13) once there is an action that
  closes the file under the pointer.

## 16. Note - a button widget in the UI toolkit (not scheduled)

Filed 2026-11-13. Decided: a proper button widget in the generic toolkit (`src/Core/UI/`), not a one-off in the header.
First user: the header's close button (§15); then the modals (`ConfirmModal`'s choices clickable, not keys only) and
possibly the tree's rows.

**No layout engine needed.** The UI has no general layout mechanism, but a button doesn't need one: everything is in
cells, and the owner already knows where things go. The owner places each button at a rectangle in its own content
cells, during its own layout or draw (as the header computes its click spans now). A button is fixed and logical: a
label, a rectangle, a state.

What a button is:
- **Label:** text or a single glyph (`x`, `*`, `[ OK ]`); may change with the state (`*` -> `x` on hover, §15).
- **State:** normal, hovered, pressed, disabled - drawn with theme keys per state.
- **Action:** what a click does - a callback, or an `EditorAction` dispatched as a key's is (so it lands where a key
  binding would, §13).
- **Hit test:** the owner forwards the mouse events that fall in the button's cells; the button turns press + release
  inside it into a click (a press dragged out and released elsewhere is no click).

Open:
- **A view or not?** A `ViewBase` subview brings layout and focus it doesn't need; a small object held and drawn by
  its owning view (the owner forwards mouse events) is lighter and fits a cell grid. Leaning: not a view.
- **Hover:** a button needs hover moves and "the pointer left" - the dependency shared with §14 and §15 (today a hover
  reaches `RootView` only, for the pointer's shape).
- **Keyboard:** whether a button can take focus (Tab between a modal's buttons) or stays mouse-only next to the
  modal's existing keys.
- **Tests:** headless, as `layout` and `openfiles` are - a press/release inside fires once, outside not at all, the
  state follows hover, the label drawn is the state's.

## 17. Note - ready-made panel tabs and `.panel add` (not scheduled)

Filed 2026-11-20 (the user's idea, after #53 step 4-5). Configured tabs (`panel.tabs`, `panel-tabs.md` §7) need the
user to know the format: a tab entry, a section, `inherit:`, `bootstrap`, `promote_target`. A user treat instead:
ready-made tabs and a dot-command - install the editor, type `.panel add claude`, done.

- **The sections ship in the default config** (the user's simplification): `claude:`, `codex:`, ... next to
  `terminal:` and `messages:` in `Assets/Resources/config.yml` - a section nothing names costs a few YAML nodes. Each
  says its tab's name: `claude: { label: Claude, inherit: terminal, bootstrap: ["claude"], promote_target: yes }`.
  No template files, nothing copied.
- **`.panel add <section>`** appends `{ name: <label>, config: <section> }` to `panel.tabs` in the user config;
  **`.panel del <section>`** takes it out; **`.panel list`** - the sections a tab can be made from (those with a
  `label`), and which are in `panel.tabs`. `--user` (default) / `--project` as `.cfg` has them.
- **`--project` just works:** a project only names a section - the commands come from the shipped / user config, never
  the project's (`ProjectConfigPolicy` strips them there). A teammate has the same shipped section.
- **Changing one:** set only that key in your own `claude:` (as with `terminal:` today) - merged over the shipped one.
- **Now, not only next time:** `panel.tabs` is read only when the project has no session, so `add` also opens the tab
  in the running panel (and `del` closes it) - the session then keeps it.

Open:
- **`.cfg` writes scalars only.** `ConfigFilePatcher` edits one value in place (comments kept); appending to / removing
  from a list (`panel.tabs`) needs a patcher step first.
- **Lists merge by position** (open-bugs #28, hitlist #17) - twice here: a project's `panel.tabs` lands on the user's
  tab by tab, and a user's own `bootstrap:` in `claude:` would merge into the shipped list item by item. Fix #17 first
  (a list replaces the list below it whole - as `inherit:` already does).

## 18. Note - build errors in the minimap (not scheduled)

Filed 2026-11-20 (the user, after #52 step 4). After a long session the minimap is sometimes used to look over where
the errors are. Today it shows only the change marks; an error line got a red mark there by chance - a deleted line
near it (`gutter_deleted`, the same red as `gutter_error`). A real mark: `OverviewMap` gets an error / warning kind,
fed from `BuildMessages::LineMarks` as the gutter is, in `gutter_error` / `gutter_warning`.

Low priority - the Messages tab is what gets used for this; the minimap is small.


## 19. The panel on the right (hitlist #77 - built on `feature/layout-right-panel` 2026-11-23/24, for review)

**Status (2026-11-24).** Built as below: `main.layout` (default `portrait`), `auto` = the window wider than 3:2 (cells taken
as 1:2) - at start-up, and while running with a 0.1 margin either side so a window dragged across the line switches once.
**While running:** `PanelHost` (`src/Core/Editor/Views/`) owns both panels and the split; a switch hands the tab views from
one panel to the other (`TabbedView::TakeTab` - nothing closes, a running `claude` goes on) and swaps the status split's
upper part. `auto`'s switch runs from `RootView`'s resize hook **before** the tree below the root is laid out: posted after
it (the first try), the old layout was laid out at the new size first - the right panel squeezed to 5 columns cut the
terminal's lines, and its divider was clamped to the edge. `.layout [portrait | landscape | auto]` switches for this run
(`main.layout` is the start); `.panel move` sends the focused panel's shown tab to the other one, its home with it (in
portrait only the home changes). The views can change parent now: `ViewBase::AddView` takes a view from the parent it
had, the splits let the old child go, `RootView::RemoveTopView`. `PanelLayout` (`src/Core/Editor/Views/`) plans which tab goes where from the session or
`panel.tabs` / `panel_right.tabs` - plain data, tested (`test_panellayout`); `main.cpp` builds the right column
(`VSplitView` `split.panel_right`, the editor 3/5) and registers it as the `glbTerminalRightView` top view. Decisions taken
without the user, to review:
- **Focus:** no new key - `Opt/Alt+T` from outside the panels goes to the one focused last (the bottom at start), and in one
  panel to the other. With no right panel it is today's.
- **Session:** one tab list, each tab with its `home` (not a `terminal_right` list); the shown tab per panel by id
  (`activeTabId`, `activeTabIdRight` - optional, since `""` is the first tab's id); the old `activeTab` index is still
  written and read for a session from before. A portrait run keeps `activeTabIdRight` for the next landscape start.
- **Ids are unique over both panels** (they name the scrollback / history files): each panel asks both for the ids in use.
- **The right panel keeps its last tab** (as the bottom keeps its last terminal) - hiding an empty panel is "later".
- **The output console** is the bottom panel's terminal at start-up (`Editor::RegisterPanelOutputConsole` after the tree
  is initialized - before, the terminal that started last had it); a terminal used later still takes it, as before.
- **Messages:** `Cmd/Ctrl+F8` looks in the bottom panel first, then the right.
- **The default bottom Shell takes the first id** when only `panel_right` is configured (else it was 'Shell 2').
Not done: dragging a tab between the panels, the bottom panel hidden when empty, maximise height in the right panel.


Filed 2026-11-21 (the user). Monitors are wide; the lower panel takes height from the editor and gives the terminal few
rows. Running an agent in the panel (`agentic-questions.md`) is mostly reading a long scrollback - the reason Claude Code is
run in a terminal at all - so the panel wants **height**: a column on the right, full height, instead of a strip at the
bottom.

**Today** (`main.cpp`): `RootView > HSplitViewStatus[ upper = VSplitView[ workspace | editor ], lower = PanelView ]`. The
status line - and the quick-command line, `SetQuickCmdView(&hSplitViewStatus)` - are drawn **on the splitter row**
(`HSplitViewStatus::DrawSplitter`). So the status line exists only because there is a horizontal split.

**The shape - two panels, the splitter kept** (the user's, 2026-11-21):

```
upper:  VSplitView[ VSplitView[ workspace | editor ] | right PanelView ]
mid:    HSplitViewStatus - the status / quick-command line on the splitter row, as today
lower:  bottom PanelView
```

- **Two `PanelView`s, each a `TabbedView`, each handed its own section:** `panel` (the bottom, as today) and `panel_right`,
  the same shape (`tabs:`, `inherit:`). A view is handed its section resolved and never looks one up (CLAUDE.md).
- **The right panel exists only when `panel_right.tabs` has tabs**; without it the layout is today's. So nothing changes for
  a config that doesn't ask.
- **The status line stays on the splitter** - no new status view, no second path.
- **The default config:** the bottom panel for the build (Shell + Messages), the right one for the agent (`ai_agent`). Whether
  the shipped default starts `claude` is #61's question (ready-made tabs; not everyone has it installed - a missing command
  should leave a plain shell with a notice).
- **Scrollback is per tab already:** `TerminalController` reads `scrollback_lines` from the tab's resolved section, so
  `ai_agent: { inherit: terminal, scrollback_lines: 100000 }` (0 = unlimited) works today, `persist_scrollback_lines` too.

**Two layouts: portrait and landscape** (the user, 2026-11-21). Not everyone maximises - some keep two windows side by
side, or turn a monitor upright - so both stay:
- **portrait** - today's: editor on top, one panel below holding **all** tabs (`panel`'s, then `panel_right`'s).
- **landscape** - the right panel for `panel_right`'s tabs, the bottom one for `panel`'s.
- `main.layout: portrait | landscape | auto` - `auto` picks by the window's shape (wider than some ratio -> landscape), with
  a margin so a window near the ratio doesn't flip back and forth while it is resized. Default: `portrait` (today) until
  `auto` has been lived with.
- So `panel_right` says where a tab goes **when there is room**, not that a second panel always exists. A config with no
  `panel_right` tabs is today's layout in both.
- **One config, both layouts - a tab keeps its home** (the user, 2026-11-21). Each tab carries where it belongs (`bottom` /
  `right`), not where it is shown: portrait shows every tab in the bottom panel, landscape shows each in its home. Switching
  never changes a config or the tabs - only where they are drawn - so a landscape config works in portrait as it is, and the
  right-hand tabs pop back up there when the window is wide again.
  - The session stores the home, not the panel a tab sits in today: a restart in the other layout puts each one right.
  - A tab opened while running (`Cmd+T`) gets the home of the panel it was opened from; opened from a right-homed tab shown
    in portrait, it is right-homed too.
- `auto` and a live switch are the same work: moving the right panel's tab views into the bottom one and back.
  `TabbedView` owns its tabs (`RemoveTab` deletes), so it needs a "take" that hands the view over without deleting it - a
  running `claude` must survive the move. Start-up choice first (portrait / landscape), `auto` after.

**What assumes one panel today** (each needs a decision, none is big):
- `Editor.cpp` `GetPanelView()` - one panel, the `glbTerminalView` top view. Becomes a list of panels.
- **Promote to terminal:** the first tab with `promote_target` - searched in the right panel first, then the bottom.
- **Messages:** `Cmd/Ctrl+F8` shows the Messages tab in whichever panel has one.
- **"The terminal"** (`PanelView::ActiveTerminal()`: dot-command output, `.co`, start-up notices) - the bottom panel's.
- **Focus:** `Option/Alt+T` goes to the bottom panel today; the right one needs a key of its own (UI control -> `Option/Alt`,
  a free one to find; check macOS), or `Option/Alt+T` toggles between the two.
- **The session:** `terminal.tabs` + `activeTab` per panel (`terminal_right`, additive - an older session is all bottom).
- **Splitters:** `split.terminal` (bottom) as today, a new `split.panel_right` for the right column; the resize keys go to
  the nearest splitter of their axis already (CLAUDE.md), so `Alt+a` / `Alt+d` in the right panel move its divide - to check.

**Later:** `auto` / a live switch (above); move a tab between the panels (a key, or dragging the tab); the bottom panel
hidden when it has no tabs (the status row then at the window's foot).

**Tests:** `test_layout` with a right panel: the three columns fill the width, the right panel spans the upper part, both
splitters clamped; with no `panel_right` tabs the tree is today's. `test_session`: both panels' tabs round-trip, an older
session restores all to the bottom. Promote finds the right panel's target first.

## 20. Note - a new app icon, after macOS's icon rules ✅ (2026-12-09)

**Built (2026-12-09), the user's pick:** not the pixel goat below - today's picture kept, made into a proper macOS icon:
the green frame painted as the plate, the plate opaque, corners rounded as macOS's (~22.5% of the plate) with the goat
still breaking out of it, the plate on Apple's grid (824 of 1024) with a soft shadow. `Assets/Graphics/convert.sh` makes
every file from `IconBase_Layers_1024x1024.png` (ImageMagick 7 + `iconutil`): `GoatEdit_1024.png`, the `.icns`,
`appicon.png` (window / Dock), Linux `.png` + `.svg` (the PNG embedded - the old one was a black potrace outline), Windows
`.ico`. Plate colour and corner radius are one line each there.

**The problem (user, 2026-11-26):** tabbing through open apps (Cmd+Tab), GoatEdit always looks picked. The icon
(`Assets/CMake/GoatEdit.icns`, `Assets/Graphics/com.gnilk.goatedit.png` / `.svg`, from `IconBase_Layers_1024x1024.png`) has
a bright green rounded border - the same thing the switcher draws around the selected app. It is only the picture.

**The new one:** based on `Assets/Graphics/lillen_orig_24bit_alpha.png` (256x256, alpha) - the small grey pixel goat - and
following macOS's app icon rules (Big Sur and later):
- The standard rounded-square plate on the 1024 grid (about 824 x 824, centred, the rest transparent) with the system's
  soft drop shadow - the shape every other app has, so nothing reads as a selection ring. No coloured border.
- One calm plate colour behind the goat (a dark editor grey, or a light neutral) - not green, nothing that glows.
- The goat as the one motif, centred, filling about two thirds of the plate. Pixel art scales by whole steps with
  nearest-neighbour (256 -> 768 is x3) so the pixels stay crisp; or redraw it as a vector in the same pose.
- Legible at 16 and 32 px (the Dock's smallest, Finder lists): check those sizes, not only 1024.

**Outputs:** the `.icns` (all sizes, `iconutil`), the Linux `.svg` + 512 `.png` (`Assets/Graphics/com.gnilk.goatedit.*`), and a
Windows `.ico` for the port's packaging (`windows-port.md` §7, phase 5). `Assets/Graphics/convert.sh` makes the sizes today.

## 21. Note - a file changed on disk has to be seen (not scheduled)

**The problem (user, 2026-11-30):** working next to an agent, the agent rewrites a file the user is editing. §0b handles it
correctly but quietly: no unsaved edits - a silent reload; unsaved edits - kept, `[!]` in the header and one status-line
message (`Workspace` folder flush), autosave won't write over it (`Node::AutoSaveData`), `.s` / `Cmd+S` asks Overwrite /
Reload / Cancel. The user misses the `[!]` and the message, keeps editing, and in the end one side is lost - a reload drops
the edits, an overwrite drops the agent's change. There is no merge.

**Wanted:** something that can't be missed while it lasts. Not decided what (user, 2026-12-01) - ideas:
- A banner across the top of the editor while `[!]` is set: "Changed on disk - Reload / Overwrite / Diff", with keys.
- A background tint on the editor (or its header / gutter) while in conflict.
- The file marked in the workspace tree and the open-files row too, not only the header.
- A short notice for a silent reload of the file being looked at ("reloaded - changed by another program"), so a jump in the
  text has a cause.
- Later: a diff of the two sides (#68's diff view), then a three-way merge - larger, its own row when wanted.

**Decided (user, 2026-12-09) - three ways were sketched:** A, a conflict bar; B, stop the next keystroke into a stale
buffer and ask; C, merge (base = the text as last loaded / saved, mine = the buffer, theirs = the disk - lines apart merge
by themselves, only overlapping ones are a conflict). **A now; then a proper diff engine and view (#67, #68) before B / C or
anything else that builds on them - both need it; C afterwards** (B probably not: interrupting the typing is the wrong
default next to an agent that changes files all the time).

**A, as built:**
- A bar between the editor's header and its text while the shown file is in conflict (unsaved edits here, the file
  rewritten on disk): two rows - what happened, and what to do: `.rl!` takes theirs (drops yours), `.s!` keeps yours
  (overwrites theirs). Coloured, so it reads as a warning, not as text. It goes when the conflict does (a save, a reload).
- A silent reload of the shown file (no unsaved edits) says so in the same place, calmly, for a few seconds: which lines
  changed - so a jump in the text has a cause.
- The file is marked `[!]` in the workspace tree too (the open-files list already shows the header's markers).

**C, as built (2026-12-28, hitlist #85)** - the merge, on #67's line diff:
- A file rewritten under unsaved edits is merged, not only marked: base = the file as the editor last read or wrote it,
  mine = the buffer, theirs = the file now (`LineMerge`, diff3 over line hashes). Their changes apart from yours come in
  as one undo step, the caret kept on its text; the bar says it calmly for 4 s ("Merged 'x' - your edits kept", their
  lines). Changes next to each other - no line shared - merge (user, 12-28); a line both changed, or two insertions at
  the same place, is a conflict, unless both made the same change.
- A conflict keeps yours there and says where, in amber: "you both changed lines 40-44, 80: yours kept there", with
  `.take theirs` (the file's lines in those places only - the rest of your edits stay, unsaved), `.s!` / `.take mine`
  (keep yours, write the file) and `.rl!` (the file as is, drops all your edits). The autosave waits while it lasts.
- **The base moves to the file after every merge** (and the disk stamp with it): merged twice against the same base, a
  change next to theirs comes out of the diff as one hunk holding their line too, and the line is taken twice. So the
  places in conflict are kept as lines of the file - they don't move while you type - and `.take theirs` diffs the
  buffer against the file and puts the file's lines back where a hunk lands on a place. The file rewritten again during a
  conflict merges again; the places move with it. A place you make the same as theirs is no longer one.
- The base is hashes only (`TextBuffer::DiskLineHashes`, 8 bytes a line): a merged text holds only lines of mine or
  theirs. They are the lines as WRITTEN - a save trims an edited line's trailing blanks (#83), and an autosave mid-word
  would otherwise make the next line you type on a conflict.
- Left: the bar's line numbers are those of the merge (they don't follow typing); no `.diff disk` yet (the conflict side
  by side in #68's view); a file whose line endings changed takes theirs only for the lines merged in.
- Risk, not seen yet: the folder monitor's flush has no quiet time, so a merge can read a file another program is still
  writing - a reload has the same exposure, but for a merge the half file also becomes the next base. If it shows, wait
  for the file to be quiet (size / mtime unchanged for ~100 ms) before `MergeFromDisk` reads it.

## 22. Note - close files from the open-files list (built 2026-12-11, hitlist #88)

Filed 2026-12-07 (user, daily use on a larger project). A common way of working: open a lot of files to wade through
them, then close a bunch. Today each one is `.cb` / `.cb!` - tiresome. The open-files list (`Cmd+E` / `Ctrl+E`,
`OpenFilesModal`, §1) already shows exactly what is open; closing from it is the natural place.

**Behaviour:**
- A key closes the selected file; the list stays open, the next row selected (the previous one at the end), the filter
  kept. The last file closed closes the list.
- Unsaved edits: asks as `.cb` does - Save / Discard / Cancel - on top of the list, then back to it.
- The file being edited closed: the editor shows another open file, as `.cb` does.
- Maybe: mark several rows (e.g. `Space`) and close the marked ones in one go - one question listing the edited ones,
  as `.ca` does. Start without it; add it if closing one at a time from the list is still slow.

**The key (user, 2026-12-08): `Cmd+W` / `Ctrl+W`** - "close what has focus", as the terminal's `Cmd+W` closes its tab;
in the list the focus is the row, so it closes the selected file. SDL doesn't trap it. In the modal's own keymap.
(`Delete` was rejected - reads as deleting the file, and clashes with editing the filter text.)

**A status row at the bottom of the list** (user): `Cmd+W : Close file` (`Ctrl+W` on Linux / Windows) - the list's own
keys named where they are used, so they can be found. Taken from the keymap, not a fixed string.

Size: half a day - the question on top of an open modal, the row kept after a close, tests over the list.

**Built 2026-12-11** as above, without marking several. The keymap: a modal names its own (`ModalView::KeymapName`,
`modal_keymap` by default), told up through the modal hook whenever the top modal changes - the Save / Discard question
shown over the list gets the plain modal keys, the list its own back after it.

## 23. Note - select and copy in the terminal with the mouse; open a URL (built 2026-12-11, hitlist #90)

Filed 2026-12-10 (user, daily use with an agent). The scenario: the agent says something needs a log looked at; the user
switches to the terminal, `tail`s / greps the log, and the line holds a URL to open in the browser. Getting that one
line out is hard: the terminal view has no mouse selection - only `.co` / `.ob` (the last command's whole output) and
`Cmd`/`Ctrl`+click, which opens a `file:line`, not a URL. #64 (an older command's output) is a different need.

**Part 1 - `Cmd`/`Ctrl`+click on a URL opens it in the browser** (the smallest thing that solves the scenario).
- `OpenPlaceAtClick` first asks for a URL under the pointer (`http://`, `https://`, `file://`; ends at a blank or a
  closing `)` `]` `>` `"` `'` not opened inside it, trailing `.` `,` `;` `:` dropped), then a `file:line` as today.
- A URL wrapped over several rows (a long one, a narrow panel) is read as one: the rows are joined where the terminal
  wrapped them itself (gvt's soft-wrap flag per row - check it is kept into scrollback `Line`s), not at a real newline.
- Opened through the platform layer: `Platform::OpenURL` (`open` on macOS, `xdg-open` on Linux, `ShellExecute` on
  Windows), run with `Process`, never through a shell (no quoting of the URL). Only those schemes - never a bare word.
- The pointer over a URL with `Cmd`/`Ctrl` held: underlined, as the place is (if that is cheap; not required).

**Part 2 - drag to select, copy** (what every terminal app does).
- Drag selects, from the press cell to the pointer; double-click a word, triple-click a line. Over scrollback and the
  live grid alike - the selection is held in absolute rows (the abs-row spine), so it stays put while output scrolls.
- Dragging past the top / bottom edge scrolls the view.
- `Cmd+C` copies on macOS. On Linux / Windows `Ctrl+C` stays the interrupt: `Ctrl+Shift+C` copies (and `Ctrl+Shift+V`
  pastes, beside `Ctrl+V`). In the terminal keymap. With a selection, copy goes through the OS pasteboard (E.18).
- The text: from the rows as `RowToLine` builds them - wide characters once, trailing blanks per line trimmed, soft-wrapped
  rows joined without a newline, real line ends as `\n`.
- The selection goes on typing (a key sent to the shell) or a new press; new output alone leaves it (it is in absolute
  rows), unless the rows it covers are rewritten (alt screen redraws) - then it goes.
- A program that reports the mouse (vim, claude?): `Shift`+drag selects anyway - the override the view already has for
  clicks.
- Drawn in the editor's selection colours.

**Built 2026-12-11**, both parts. Differences from the above: the opener is `Platform::OpenURLCommand` (a command line,
run with `Process` - Windows: `rundll32 url.dll,FileProtocolHandler`, no shell); no underline on hover yet; a drag
past the edge scrolls a row per pointer move (no repeat while the pointer rests); the click tracker counts triple
clicks for all views now. Known: a wide character in a scrollback row (`RowToLine` keeps it once) shifts the cells after
it by one for the selection's columns.

**The underline, built 2026-12-11 (hitlist #92):** with the open-modifier held (the keymap's `OpenPlaceAtClick`: `Cmd`
on the Mac, `Ctrl` elsewhere), the URL under the pointer is underlined on every row it is wrapped over, else a
`file:line` whose file is there - what the click would open, nothing else. The backends send a buttonless `Move` while a
modifier is held (`MouseEvent::kButtonNone`; without one it stays a `Hover`), only when the cell or the modifiers
change; `RootView` routes it like a press without focus or drag, and sends `Leave` to the view that had it when the
pointer moves on or the modifier is let go. Only in the SDL window - the ANSI backend reports motion only with a button.

Size: part 1 half a day (the URL scan with tests, `Platform::OpenURL` per platform, the wrapped-row join); part 2 a day
or two (selection model in absolute rows, drawing, the keys, word / line clicks, edge scroll, tests in the terminal
screen tests + a `checks.py` check on the ANSI backend where it reports the mouse).

## 24. Note - a terminal tab can keep the mouse from the app (not scheduled, hitlist #95)

Filed 2026-12-14 (user, daily use with Claude Code in the right panel). A drag in a plain terminal tab selects (§23), in
the `ai_agent` tab it doesn't: Claude Code turns mouse reporting on (`?1000h` / `?1002h` / `?1003h` / `?1006h`), so
`TerminalView::OnMouseEvent` sends the press to the app (`ForwardMouseToApp`) and no selection starts. `Shift`+drag
works today (the xterm override), but selecting the agent's text is the common case in that tab, not the exception.

**A per-tab setting in the terminal section, e.g. `mouse_to_app: yes | no`** (default `yes` - today's behaviour). With
`no` the view never forwards presses / motion / the wheel to the app: drag, double and triple click select, the wheel
scrolls the scrollback, as with no app running. `Shift` then has nothing to override (or flips it: `Shift`+click goes to
the app - decide when building). The shipped `ai_agent:` section sets `no`, so `config: ai_agent` tabs select out of the
box. Read from `controller.Settings()` (the tab's resolved section), as `keymap` is - never by section name.

Cost: the app's own mouse use is gone in that tab (clicking in its UI, its own wheel scrolling). Alt-screen apps (vim,
less) in such a tab lose the mouse too - acceptable for an agent tab; a plain terminal keeps the default.

**Checked 2026-12-14** (Claude Code 2.1.347 started in a pty, startup bytes recorded, nothing typed):
- Claude Code picks its renderer from `TERM_PROGRAM`. With `TERM_PROGRAM=ghostty` it goes full screen: alt screen
  (`?1049h`) and mouse reporting (`?1000h` `?1002h` `?1003h` `?1006h`). Without it (`TERM=xterm-256color`, no
  `TERM_PROGRAM`) it asks for no mouse at all, and a drag in our tab would select as in any shell.
- The editor's tab gets `TERM_PROGRAM=ghostty` when the editor itself was started from Ghostty: `UnixPty` sets only `TERM`
  and the rest of the environment is inherited. So the tab claims to be Ghostty, which it isn't.
- In Ghostty the highlight is **Claude Code's own** selection, drawn by the app from the mouse reports. In our tab the
  same thing fails because of a routing bug from #90: a plain left press forwarded to the app still makes
  `TerminalView::KeepsDragAfterPress` true, so `RootView` gives the drag to `TerminalView::OnMouseDrag`, which
  treats it as our selection and never forwards it. The app gets the press and never sees the motion or the
  release. That breaks every app that reports the mouse (vim's drag in visual mode too), not just Claude Code.

What follows from it:
1. Fix the routing (a bug, needed whatever else is done): a press that went to the app makes its drag go to the app,
   motion and release, even outside the view.
2. The tab's environment: the host terminal's variables (`TERM_PROGRAM`, `TERM_PROGRAM_VERSION`, `GHOSTTY_*`,
   `TERMINFO`) are dropped, so a tab behaves the same however the editor was started.
3. `mouse_to_app: no` for a tab whose app asks for the mouse when the tab should keep it.

**Checked again 2026-12-23** (Claude Code 2.1.357, the same probe in a trusted folder): the modes have turned around -
with no `TERM_PROGRAM` (the editor's tab) it goes full screen (`?1049h` + `?1000h` `?1002h` `?1003h` `?1006h`); with
`TERM_PROGRAM=ghostty` it asks for neither. So `mouse_to_app: no` met a full-screen app, and the wheel was lost: not
forwarded, and the alt screen has no scrollback. Since then the wheel on the alt screen goes to the app even with `no`;
`no` keeps the clicks and drags (`terminalcontroller mouse_keptfromapp_wheel`). 2026-12-24: with the default `yes` Claude Code's own
selection copies a long path whole (the user, Mac) - the shipped `ai_agent:` no longer suggests `no`; `no` stays for an
app that takes the mouse and has no selection of its own.

**Revised 2026-12-14 (after §26):** don't push Claude Code into its plain mode - there it lays its text out with real
line breaks, so a long path always copies broken (a terminal can't join what the app broke). Its full-screen mode
copies the logical text itself (OSC 52), as in Ghostty. Which mode an app runs in is the tab's choice, not a Claude Code
rule in the editor: the tab's section gets `env:` (variables for its shell) and `mouse_to_app`, both explained in the
shipped `config.yml`'s comments, so each terminal tab picks what its app needs. See §26.

Size: an hour or two - the setting, the guard in `OnMouseEvent`, the shipped default, a `checks.py` check with a fake
app that turns mouse reporting on.

## 25. Note - `.cfg enable`: turn features on from ready-made snippets; `.restart` (not scheduled, hitlist #96, #97)

Filed 2026-12-14 (user: starting up on Linux, the Claude panel wasn't on, and turning it on meant finding the
commented-out block in the shipped `config.yml` and copying it over by hand).

**The command:** `.cfg [--user | --project] enable [<name>]`, `.cfg [--user | --project] disable <name>`.
- `.cfg enable` with no name lists: each snippet's name (file name without `.yml`), its description (the first line
  `# desc: <text>`), the levels it is allowed at, and where it is already enabled (user / project - from the fences,
  below).
- `--user` or `--project` is required to write, as for `set`; there is no write to the system config.

**Snippets:** one `.yml` file per feature, in `Assets/Resources/ConfigSnippets/` and the user's `snippets/` (a user's
own wins by name). Never a project's - they are written into config. Each one sets what the feature needs and lists
its other options commented out at their defaults (`# promote_target: yes`), so the file is the feature's
documentation. Header lines:
- `# desc: <one line>` - what `enable` lists.
- `# level: user` (or `user, project`, the default) - where it may be written. A snippet with keys that
  `ProjectConfigPolicy` strips (`bootstrap`, `main.ai_integration`, ...) is `user` only; `enable --project` refuses it
  up front and says why, rather than writing what the policy then drops without a word.

The first snippet: `agent-panel` (user): `main.layout`, `panel_right.tabs` with a `Claude` tab (`config: ai_agent`),
`ai_agent.bootstrap: [ "claude" ]`, the rest of `ai_agent` commented out. The commented-out block in the shipped
`config.yml` becomes one line: `# .cfg --user enable agent-panel`.

**Writing (text, never through yaml-cpp - comments are kept):** a snippet is whole top-level sections, each placed on
its own:
- The section isn't in the target file: the snippet's text for it is appended as is, comments included, fenced:
  `# >>> enable: agent-panel` ... `# <<< enable: agent-panel`.
- The section is there (a user's own `ai_agent:`): only the keys it lacks are inserted at the end of that section (the
  insert `ConfigFilePatcher` already does for `set`); keys already set are left as they are and named in the reply.
- As for `set`: the result is parsed again and must equal the file plus what was meant, or nothing is written.

**Disable:** shows what it will take out and asks, then removes the fenced text and the keys it inserted into
existing sections (`ConfigFilePatcher::RemoveScalar`). A hand edit inside a fence goes with it - accepted (user): the
user who edited it knows.

**Depends on open-bugs #28** (a user / project list overwrites the default list by position): a snippet that adds a
tab to `panel.tabs` would overwrite the default's first one. #28 is fixed first.

**A test keeps the snippets honest:** every commented `# key: value` in a shipped snippet parses and equals the shipped
default in `config.yml`.

**Takes effect:** panel tabs and the layout are read at startup, so `enable` says "restart" as `set` does - and
offers `.restart` (below). Applying it live (through `PanelHost`) can come later.

### `.restart` (hitlist #97)

Quit as `.q` does - unsaved buffers asked about, the session saved - then start the same executable again with the
same arguments, so the session brings the files, tabs and layout back under the new config. Through the platform layer
(`Platform::RelaunchSelf`): on Unix start the new process and exit (not `execv` in place - the SDL window, the ptys and
the other descriptors would have to be closed first); Windows `CreateProcess`. On macOS start the bundle's own binary,
so it stays the same app. A terminal tab running a command (`IsForegroundJobRunning`) is named in a question first -
the shells end, the tabs come back with new shells. `--unit-test` / the checks: a `checks.py` check that `.restart`
brings the same files back.

Size: `enable` / `disable` / the listing a day or two (the per-section placement, fences, the policy check, tests
over the text); the snippet test an hour; `.restart` half a day.

## 26. Note - a terminal app's own copy; the line being typed wraps (not scheduled, hitlist #98, #99)

Filed 2026-12-14 (user, daily use: copying a long path from the Claude tab gave two lines, broken where Claude Code
had wrapped it; the same copy in Ghostty gives one).

**Why it breaks:** our selection joins rows only where the terminal wrapped them itself (gvt's soft-wrap flag, #90).
Claude Code doesn't let the terminal wrap: in its plain mode it lays text out for the width and sends real line breaks;
in full screen it places every row with cursor moves. To any terminal those are separate lines. In full screen Claude
Code selects with the mouse itself and puts the logical text on the clipboard with OSC 52 - that is how Ghostty gets it
right. In our tab that path is cut twice: the drag never reaches the app (open-bugs #44), and **OSC 52 is dropped** -
gvt parses it, `TerminalScreen::OnClipboardWrite` passes it to its host, but `TerminalController` doesn't implement it.
Checked 2026-12-14: copying a soft-wrapped line from a plain shell tab, and from the editor with `editorview.wrap` on,
both come out whole - the gap is only an app that wraps for itself.

**What is needed (#98):**
- OSC 52 set -> the OS pasteboard, through `ClipBoard` as every copy (E.18); the `c` / `p` / empty selection param
  all mean the clipboard; a size cap; queries stay unanswered (clipboard reads are not offered). Test over the
  external round-trip, as E.18 says.
- open-bugs #44 fixed (the drag reaches the app).
- The tab's section: `env:` - variables set for its shell (e.g. what puts an app in full screen); with `mouse_to_app`
  (§24) explained in the shipped `config.yml`'s comments on the terminal section: when an app does its own selection
  and copy, leave the mouse to it; when the tab should select, keep it. Per tab and per app - nothing Claude-specific
  in the code. The host terminal's variables are dropped (§24 point 2), then `env:` applies.
- Whether Claude Code has its own switch for full screen (the binary names `CLAUDE_CODE_DISABLE_MOUSE_CLICKS` and a
  `"fullscreen"` setting) - check, and name it in the `ai_agent` comments if there is one.

Full screen's cost in our tab, for those comments: the conversation is on the alternate screen, so our scrollback
never has it (`.co` / `.ob` read nothing), our selection covers only what is shown, the wheel goes to the app.

**The line being typed doesn't wrap (#99).** At a plain prompt the editor edits the line itself and sends it on Enter,
so the grid has nothing to wrap: `TerminalView` draws prompt + input on the bottom row with one `DrawStringAt`
(`TerminalView.cpp`, the shell-mode bottom row), and what is wider than the panel runs off the right edge, caret too.
After Enter the shell's echo lands in the grid and wraps. Fix: draw prompt + input over as many bottom rows as it needs
(the history moves up), the caret on its row and column, the rows recorded as wrapped (`drawnWrapped`) so a selection
over them joins. Up / Down in a wrapped input line keep their history meaning. Tests on the row / column arithmetic,
a `checks.py` check pasting a long line into a narrow panel.

Size: #98 half a day + the setting; #99 half a day.

## 27. Note - Up / Down move one drawn row when lines wrap (not scheduled, hitlist #100)

Filed 2026-12-18 (user, `screenshots/Cursor_Movement_WrappedLine.png` - the green marker is where the caret lands).

With `editorview.wrap` on, Up / Down still move one *text* line and keep the wanted column as a column in that text
line. Standing at column 5 of a short line below a line wrapped over three rows, Up lands on column 5 of the long
line - its first row, three rows up. Expected (as VS Code, and every editor with soft wrap): one *drawn* row up, the
caret at the same on-screen column, at the row's end when that row is shorter.

**Where it is today:** `VerticalNavigationViewModel::OnNavigateUp` / `Down` step `idxActiveLine` by text lines (with
the view's top / bottom line); `Document::CaptureWantedColumn` / `ApplyWantedColumn` keep `cursor.wantedColumn` as a
visual (tab-expanded) column of the text line. The wrap knowledge is only in `WrapProjection` (`WrapLine`, the
`WrapSegment`s per line, `TextToScreen` / `ScreenToText`), used by `EditorView` to draw and for clicks.

**What is needed:**
- With wrap on, a step moves from the caret's row (its `WrapSegment`) to the row above / below - inside the same text
  line, or into the last / first row of the line before / after.
- The wanted column is the on-screen column *within the row* (offset from the segment's start, a continuation row's
  indent counted as drawn); landing on a shorter row snaps to its end; keeps across several steps (a short row in
  between doesn't lose it), as `wantedColumn` does today.
- From `WrapProjection`, not a second wrap computation (the segments for the lines involved; the line above the view
  may need its segments though it isn't in the projected rows). Scrolling the view by rows, not lines, when the caret
  leaves it.
- Wrap off: unchanged.
- Tests on the row arithmetic (pure: lines + width -> the caret's position after Up / Down), the screenshot's case
  among them; a `checks.py` check with a narrow window.

**The navigation model (checked 2026-12-18).** The two styles are still wired: `editorview.pgupdown_content_first`
(shipped `yes`) makes `Document::Begin` pick `VerticalNavigationCLion`, else `VerticalNavigationVSCode`. Every vertical
move in `Document` goes through the model (`OnActionLineUp` / `Down`, `PageUp` / `Down`, `MoveCursorByLines` for the
wheel, the selection steps). But:
- They differ only in Page Up / Down: both send a one-line step to the base class, and `VerticalNavigationVSCode` is a
  pure pass-through - the *base* class is the VS Code style (cursor first; its comment says so), `CLion` overrides the
  page steps (content first). The header's TODO still reads as if the split were to come.
- Only the CLion style is tested (`test_vnav`); the VS Code style isn't.
- Home / End, top / bottom of the view and the rest live in `Document`, not the model - so a style can't change them
  today.
- The model knows nothing of wrap: it moves `idxActiveLine` / `viewTopLine` in lines and
  `DocumentViewState::ScrollActiveRowIntoView` corrects the scroll afterwards.
- `EditorView` reads `pgupdown_content_first` into its own `bUseCLionPageNav` and never uses it (dead).
- `TreeView`, `ListSelectionModal` (and `TreeSelectionModal`) use `VerticalNavigationCLion` too - the model is shared
  with the UI toolkit, so whatever it learns about rows must stay generic.

**So the fix belongs in the model, as the user intended:** the model steps *rows*, from a row source it is given (plain
data / a callback: how many rows item *i* has, and a row's start / length - one row per item when nothing wraps, which
is all the tree and the lists ever give it); `Document` builds that source from `WrapProjection`. The step, the wanted
column within the row and the scrolling by rows are then the model's, once, and a style differs only where it should:
Page Up / Down (content first or cursor first, in rows), and - moved into the model - Home / End (row first, then the
line - VS Code; or the line). `pgupdown_content_first` becomes a style name (`navigation: clion | vscode`, the old key
still read). Tests for both styles, wrap on and off.

**Home / End (decided 2026-12-18, user - a long-standing wish, part of #100).** Today Home always goes to column 0
(`Document::OnActionLineHome`) and End to the line's end. Into the model, the same in both styles:
- Home: to the first non-blank character; pressed again there, to column 0 (and back - it toggles). With wrap on, on a
  continuation row: the row's start first, then the line rule.
- End: with wrap on, the row's end first, then the line's end; without wrap, the line's end as today.
- Both set the wanted column (Home at column 0 clears it, as today). Shift+Home / End select over the same stops.

Size: a day (the step + the model's row source); Home / End into the model half a day more.

**Built 2026-12-21** (`feature/navigation-rows`, with §28): `NavRowLayout` in `VerticalNavigationViewModel.h` - the rows
of an item as plain answers (`NavRow`: chars, visual start; first non-blank; char <-> visual column), `Document` answers
it from `WrapProjection` (`DocumentRowLayout`), one row per line without wrap. The base model's `OnRowUp` / `Down`,
`OnHome` / `OnEnd`, `OnStepLeft` / `Right` - the same in both styles (tested: `vnav styles_same`); a change of line
goes through the style's `OnNavigateUp` / `Down(1)`, the scroll correction for wrap stays
`ScrollActiveRowIntoView`. The wanted column stays a visual column of the line, re-based on each row it lands on, so
nothing else that sets it changed. Up on the first row goes to the start (mirrors Down on the last row going to the
end). Left: Page Up / Down still step lines (rows - a later step, with a view top part-way into a line); the dead
`EditorView::bUseCLionPageNav`; the setting's rename to a style name.

## 28. Note - Left / Right cross the line break (not scheduled, hitlist #101)

Filed 2026-12-18 (user). Left at column 0 should go to the end of the line above; Right at a line's end to the start of
the line below - as every editor does. Today both stop: `Document::OnActionStepLeft` / `StepRight` clamp `position.x`
to `[0, Length()]`.

The word steps already cross (`OnActionWordLeft` at column 0 steps up through `verticalNavigationViewModel` and goes
to the line's end) - the char steps do the same: up / down through the navigation model (so the view scrolls as for
Up / Down, and #100's row work comes with it), then column = the line's end / 0, the wanted column captured. Nothing
at the first line's start / the last line's end. Shift+Left / Right select across the break (the selection takes the
line break, as a drag over it does). With wrap on nothing extra: a step inside a wrapped line is already a char step.

Tests: both edges, the buffer's first / last line, a step that scrolls the view, Shift selecting over the break and
copying it.

Size: an hour or two.
