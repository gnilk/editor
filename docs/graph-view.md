# Graph view (hitlist #72, with #73)

A structure graph drawn natively in the editor area. It zooms and pans, links to the code, and expands into detail.
It starts from the diff (#73): an operator's structural overview of a project while working with agents
(user, 2026-12-27). Decided 2026-12-28.

## Decisions

1. **The document is SVG, written by Graphviz** (`dot -Tsvg`). The tools (`graphdiff.py`, later `typegraph.py` and
   `flowgraph.py`) give each part an id and a class, plus a link and a tooltip. The same file opens in a browser.
2. **We read and draw it ourselves.** The reader handles the subset of SVG Graphviz writes (`g` + transform, `polygon`,
   `polyline`, `ellipse`, `path` with `M`/`C`, `text`, `a`). It is drawn with `DrawContext`'s pixel calls, so text stays
   sharp at any zoom and a click knows which type or row it hit. A rasterising library (nanosvg drops text, lunasvg)
   would give neither.
3. **XML: gnilk/Marshalling's `XMLParser`,** pinned by hash through FetchContent like gnklog and dukglue (the user's own
   library; nlohmann JSON stays as it is). It is being fixed upstream on `fix/xml-for-svg`:
   - character references decoded;
   - the parent/child `shared_ptr` cycle (it leaked every parse);
   - DOCTYPE handling, and smaller bugs;
   - an XML-only `marshalling::xml` target, with no flags leaking into the consumer.
4. **Layers:**
   - the reader, `SvgDocument` (`src/Core/UI/Graphics/Svg/`, the generic UI toolkit, so the `ui-toolkit-*` architecture
     rules keep it free of the editor): shapes in document units, transforms applied, curves flattened, groups and links
     nested; it sits below the editor, with no editor dependencies;
   - the meaning (`GraphBuffer`: which shape is a type, a row, an edge, a link) is the editor's;
   - `GraphView` is modelled on `ImageView` / `ImageViewport` (zoom, pan, fit).
5. **The tools choose what to draw** (folding, weights, context) for now; the editor only draws and handles input.
   Expanding means re-running the tool with other options (focus a type, one step of context, the methods) and
   opening the new document, with Back stepping through a history.
6. **Which files open as a graph:** an `.svg` whose root `<g>` has the class `goatedit-graph` opens in the graph view.
   Any other SVG draws as far as the subset reaches, says so on the status line, and can always be opened as text.
7. **Links are relative to the project root,** `src/Core/Document.h#L20`, which a browser and GitHub read as well.
8. **Fonts:** Graphviz sizes the boxes before we draw. The plan is a monospace font at a fixed point size in the layout,
   scaled to the editor's font when drawing, with text clipped to its cell. This is judged at step 2.
9. **Live re-run on save** is opt-in per graph tab (step 5). `.run graphdiff` switches to the SVG once the view
   can open it (step 2). Until then it keeps writing the PNG, and `-o x.png` always works. #70 (the diff as a tree) is closed: this view
   and `typediff`'s report cover it.

## The document (format 1)

The root `<g>` written by Graphviz has the tool as its id and `goatedit-graph format-1` among its classes (Graphviz adds
its own words, such as `graph`, `node`, `edge` and `cluster`, first). Ids and titles are XML-escaped (`&#45;&gt;` for `->`).

| What | Element | id | class | Link / tooltip |
|---|---|---|---|---|
| The graph | root `<g>` | `graphdiff` | `goatedit-graph format-1` | Its label (header, legend) is plain shapes and text |
| A folder | cluster `<g>` | `folder:src/Core/Editor` | `folder` | - |
| A type | node `<g>` | `type:gedit::Document` | `type <state>`; state is `added`, `removed`, `changed`, `methods` (only methods changed) or `context` | `<a xlink:href="src/Core/Document.h#L20" xlink:title="<name>\n<file>:<line>">`. A removed type has no link (its file is the base's) |
| A type's title | `<g id="a_title:<type>">` inside the node | as written by Graphviz | - | The type's link; the tooltip is the qualified name |
| A row | `<g id="a_row:<type>:<n>">` inside the node, n from 0 top-down | as written by Graphviz | - | The member's line now. A moved row links to the other type, a nested-type row to that type. A row without a link of its own (removed, `N methods`, `... N more`) carries its type's link (Graphviz). The tooltip is the whole line; `... N more` and `N methods` list the hidden lines |
| An edge | edge `<g>` | `edge:<from>-><to>:<kind>`, reading the way the relation reads (an inherits edge is drawn from the base, its id starts at the derived type) | `<kind> <state> [<own>]`; kind is `inherits` or `holds`, state is `added`, `removed`, `changed` or `unchanged`, own is `owns`, `shares` or `borrows` | Tooltip `Document holds BufferBase (shares) - added` |
| Moved members | edge `<g>` | `move:<from>-><to>` | `move` | Tooltip lists the members |
| Calls | edge `<g>` | `call:<from>-><to>:<state>` | `call added` / `call removed` | Tooltip lists the calls (`Load -> Load`) |

Each row and title cell is filled with its box's colour, so Graphviz writes a polygon for it. That rectangle is what the
view hits. Every `<g>` id is unique (tested). Tests: `scripts/tests/test_graphdiff.py` checks the DOT text, and the
SVG wherever `dot` is installed.

## Steps

1. **The document** (done 2026-12-28): `graphdiff` writes the attributes above; tests.
2. **The view** (done 2026-12-28): the SVG reader (`SvgDocument`, Marshalling pinned at `1ef080ad`; `test_svgdocument`,
   including a whole graphdiff SVG from `Assets/testfiles`). No `GraphBuffer`: an SVG's buffer is a plain `TextBuffer`
   (the `graph` file kind, `.svg`: Graph by default, Text and Hex allowed - Text is the file's XML, and an edit there
   shows when drawn again); `GraphView` parses it when the buffer's revision changes. Alt+I is "the picture it is":
   Image for an image, Graph for an SVG. Zoom / pan / fit as the image view (its keymap, `ImageViewport`; 100 % = a
   point per logical pixel). Fonts: `DrawContext::DrawSizedTextPixels` - the SDL3 backend keeps the active face at a
   ladder of sizes (whole pixels to 16, about an eighth apart above), made when first asked; a text shrinks to its
   room (`Shape::room` - its cell's edge, or the next run on its line), because the editor's face is wider than the
   Helvetica Graphviz measured; under 5 screen pixels it isn't drawn. `.run graphdiff` writes `graphdiff.svg`.
   Checks: `test_graphview`, `checks.py graph_view` (the ANSI summary, the mode switches).
3. **Interaction** (done 2026-12-28):
   - **Open:** a double-click or Cmd / Ctrl+click (`graphview_keymap`, which inherits the image view's keys; the
     `mouse:` binding `OpenPlaceAtClick`) opens the innermost link under the pointer - `path#Lline` from the project
     root, else the SVG's folder (`ActionHelper::JumpTo`). A plain drag still pans.
   - **Hover:** the toolkit's plain hover reaches a view that asks (`ViewBase::WantsHover`, `RootView::HoverViewAt`; a
     Leave when the pointer goes on). The box under the pointer, the edges at it and the boxes at their other ends stay;
     the rest is dimmed (mixed towards the drawing's white - no blending needed); the lit edges are drawn thicker. The
     innermost link's tooltip shows next to the pointer. Hits are on what is drawn (`SvgDocument::LinkAt`: inside an
     outline, near a line, over a text), not on the rectangle around an edge's curve; boxes by their outline
     (`Group::outline` - the box, not the text spilling out of it). Edges are told apart by Graphviz's title
     (`tail->head`), so it works on any Graphviz SVG.
   - **Detail by zoom:** when a box's title would be drawn under `kReadableTextPixels` (10 logical), the box shows its
     name alone, centred, as large as reads and fits - drawn after every shape so the rows' cells don't cover it; its
     rows come back as you zoom in.
4. **Expand** (done 2026-12-28): Enter on the box under the pointer runs the tool that wrote the graph again around it,
   `]` / `[` a step more / less, Backspace opens the graph before (a stack of the files the view came from).
   - **Only what this editor ran:** `ToolRun` remembers each run by the file it wrote (recipe and values); a recipe
     with `focus:` (`graphdiff.yml`: `--focus={node} --context={steps}`) can run again with those words added, the
     node's name from the drawing as one argument each (`--focus=<name>` - it can't become a flag). An SVG never says
     what to run - a cloned repository's file can't. So a graph reopened after a restart (or written by hand) can't
     be focused until it is `.run` again.
   - **Files:** a focus writes its own file, `graphdiff.focus-<node>[-<steps>].svg`, so Back just opens the file
     before - instant, no run.
   - **`graphdiff --focus NAME`:** the type (qualified, or its short name when only one has it) and what is `--context`
     steps away over inherits / holds at either revision, a moved member, a call - changed or not, nothing folded
     (methods-only and value types are boxes), its own lines not cut, at most `--max`, the changed first. Unchanged
     lines and calls are drawn only when they touch the focus; the change's own lines everywhere.
5. **Live** (done 2026-12-28): `l` in a graph keeps it up to date - `ToolRun`'s live outputs.
   - **What counts:** the folder monitor's changed folders (a save, an agent writing files - not only the editor's
     saves), through the one dirty-folders handler the editor has (`Editor::WireCodeIndex`, which also feeds the code
     index - and does when the index is off). Not under `.goatedit/` (the runs' own output) or `.git/` (what the tools'
     git commands touch) - either would run it forever (`ToolRun::IsLiveTrigger`).
   - **When:** `kLiveDelayMs` (800 ms) quiet after the last change; a change during a run gives one more run after it;
     more than one live graph run one after another.
   - **How:** the run that wrote the graph again with the same words (`Ran::arguments` - a focus graph keeps its focus);
     the open file reloads where it is (zoom and pan kept) and is never made the active file - the file the operator is
     in stays in front. Live ends when the graph is closed.
   - **Needs a watched folder:** a launch with a file (`goatedit a.txt`) opens no project folder and watches none - `l`
     says so instead of waiting for nothing.
   - Checks: `checks.py graph_live` (a file written from outside runs it, reloaded in place, no loop, off, not the
     active file, a file launch), `test_graphview livetrigger / liveonlyours`.
6. **The terminal version** - deferred (2026-12-28, the user: the ANSI backend isn't a priority). Meanwhile the graph
   view there says what the drawing is (`graph · N types`), Alt+R shows the XML, and `.run structure` is the diff as
   text. When it comes: a text tree close to typediff's report.

7. **Commits** (#117, built 2026-12-30): a feature run over many commits (the testrunner audit, a commit per finding;
   an agent's session replayed) drawn a commit at a time, without typing a hash.
   - **Keys:** `c` lists the commits since the graph's base - a condensed log, one line a commit (short sha, subject;
     `3/12` and the date dimmed), filtered as you type, newest first, the first row the whole range, the one drawn now
     selected (`CommitListModal`, as `.diff list`); Enter draws it. `n` / `p` the commit after / before the one drawn;
     from the whole range `n` starts at the first commit, `p` at the last; `n` past the last is the whole range again.
     Each goes on the back stack, so Backspace walks back. The status line says `up to commit 3/12 <sha> <subject>`.
   - **Up to a commit, or the commit alone** (2026-12-31, the user on the raytracer replay: "when starting with a
     baseline I would expect that baseline to be what we compare against"): a commit is drawn from the graph's base up
     to it - stepping `n` is the build-up, the last commit the whole picture (the tree's own changes aside). `b`
     switches the commit in front to itself alone (against the one before it, `commit 3/12 alone`) and back; `n` / `p` /
     `c` keep the way the graph in front is drawn. No revision given: the base is the branch point - the same one.
   - **The range:** graphdiff writes the commits it compares into the root group's classes (`base-<sha>`, and
     `head-<sha>` with `--head`; none for the work tree), so a graph whose base was the branch point (no revision
     given) still knows it. The editor asks git for `base..head` (`GitRevision::Range`, first parents, at most 500;
     `HEAD` when the graph is of the work tree). Only full shas are read from the file, and only to ask git - what runs
     is the recipe's.
   - **The runs:** a recipe with `commit:` (`featurediff.yml`, `graphdiff.yml`: `--head {head}`) runs again with those
     words added - up to a commit its arg `revision` as the whole range had it, output `<recipe>.upto-<sha10>.svg`; a
     commit alone `revision` set to `<sha>^`, output `<recipe>.commit-<sha10>.svg` (`RunRecipe::CommitOutputName`), so
     stepping back is instant. A commit run keeps its range and place
     (`ToolRun::CommitOf`), so `n` / `p` from it need no git call. A commit is never drawn around a focus.
   - Checks: `checks.py graph_commits` (a fake tool, three commits: n / p up to each, b alone and back, past either end, c, Backspace),
     `test_graphview commits / commitlist`, `test_runrecipe commit*`, `test_gitrevision range`,
     `test_graphdiff Feature.test_the_commits_in_the_root_classes`.
   - Not done: a right-click menu on a commit (#121); the commit strip drawn above the picture (the list was cheaper and
     filters); a merge's second parent.
Also: `typegraph.py` and `flowgraph.py` get the same attributes so they open in the view too (folders already have them).
