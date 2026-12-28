# GoatEdit as an MCP server - the automation socket and the bridge (hitlist #110)

Agents and scripts ask a running GoatEdit what it knows and what is on screen, and drive it. The editor keeps a small,
stable command channel. MCP lives outside it, in a Python bridge. Written 2026-12-28 (design only, nothing built).

```
GoatEdit ── Unix socket (0600) ── Python MCP bridge ── stdio ── agent (Claude Code, ...)
   │                                     │
   └── checks.py / goatgui.py ───────────┘ the same socket, no MCP client needed
```

## Why this shape

- **No OS security settings.** `SDL_PushEvent` inside the editor's own process needs no Accessibility permission.
  Reading the renderer's own pixels needs no Screen Recording. An outside MCP server posting OS events would need both.
- **No MCP in the C++.** The socket speaks a few JSON commands, one per line. The protocol, its schemas and its
  versions are the bridge's: Python, small, replaceable.
- **No network listener.** The agent starts the bridge as a stdio MCP server, and the bridge connects to the GoatEdit
  that is already running, so the agent never owns the editor's process. HTTP only if a remote agent ever needs it,
  and then in the bridge, with a token.
- **Not everything goes through the editor.** The structure tools (`typediff`, `graphdiff`, `flowgraph`) already run on
  index exports. The bridge can run them itself and ask the editor only for what is live: unsaved buffers, the current
  place, the screen.

## Direction

#78 (`AgentIntegration`, `.ask`, templates) is the editor driving an agent. This is the reverse: an agent asking the
editor. The two share one vocabulary for places (`path:line:column`, from the project root) and symbols (qualified
names, as the index exports them).

## The socket

- **On only when asked:** `goatedit --automation` on the command line, never from a config file.
  `ProjectConfigPolicy` strips any `automation` key, as it strips shell keys. The status line says when it is on.
- **Where:** one socket per editor instance, in a short user-only folder (`$TMPDIR/goatedit-<uid>/<pid>.sock`, folder
  `0700`, socket `0600`). macOS limits a socket path to 104 characters, so the socket can't live in the project. The
  project's `.goatedit/automation.json` points at it (pid, socket, root, version) and is removed on a clean quit; a
  stale one (its pid gone) is ignored. That keeps the project self-contained.
- **Protocol:** JSON lines. A request is `{"id": 1, "cmd": "...", ...}`; the reply is `{"id": 1, "ok": true, ...}` or
  `{"id": 1, "ok": false, "error": "..."}`. An event, later, is `{"event": "...", ...}` with no id. Every command runs on
  the UI thread (`Runloop::PostMessage`); the reply is written after it has run.
- **Tiers:**
  - **Read:** queries and the screen. Allowed while the channel is on.
  - **Act:** input injection, opening and moving. Typing can reach the terminal's shell, so this is a code-execution
    surface. It is switched on separately by the operator (a command, or `--automation=act`), is shown on the status line,
    and can be switched off at any time. This follows the rule that an agent acting in the editor needs consent.

## Commands, in the order they would be built

### 1. Input and the screen (tier: act for input, read for the rest)

| Command | What |
|---|---|
| `key {"keys": "Cmd+Shift+P"}` | A key press, as the keymaps name keys - fed in with `SDL_PushEvent` |
| `text {"text": "..."}` | Typed text (SDL text input) |
| `mouse {"kind": "move/press/release/wheel/pinch", "x", "y", "button", "clicks", "modifiers", ...}` | Window pixels, through the same path as real input (hover routing, drag, double-click) |
| `screenshot {"path"}` | The renderer's pixels (`SDL_RenderReadPixels`) to a PNG |
| `state` | The active view and its mode, the status line, the documents, a picture view's zoom |
| `wait {"for": "idle"}` | Back once nothing is left to draw or parse - so a check doesn't sleep |

Client: `scripts/handtests/goatgui.py`, beside `goatpty.py`. `checks.py` gains SDL checks: graph hover and tooltips, a
double-click opening a link, zoom and pan, pixels where they matter. Then SDL3's offscreen video driver with the
software renderer: no window on the desktop, and the same checks on Linux CI.

### 2. Queries and places (tier: read; `open` is act)

| Command | What |
|---|---|
| `documents` | Open files: path, modified or not, view mode |
| `active` | The active file, caret, selection (text), the visible lines |
| `buffer {"path"}` | A file's text as the editor holds it - unsaved edits included |
| `open {"path", "line", "column"}` | Go there (`ActionHelper::JumpTo`) - the operator sees where the agent looks |
| `symbol {"name"}` | Go to symbol from the live index: definitions with places |
| `definition` / `references {"path", "line", "column"}` | As the editor's own Go to definition / references |
| `relations {"name"}` | Bases, derived, holds, held by (the index's relationship queries) |
| `messages` | The last build's errors and warnings (the Messages tab) |

### 3. Events (later)

`saved`, `active-changed`, `build-finished`, `buffer-changed` (debounced) - what the graph view's live mode (#72 step 5)
and agents that react would follow.

## The bridge

`Assets/Resources/Tools/goatedit_mcp.py`, shipped with the editor, Python with the MCP SDK.

- **Start:** the agent's MCP config runs it in the project root. It reads `.goatedit/automation.json` and connects; with
  no editor running it still offers the tools that need none.
- **Tools:** one MCP tool per socket command, with the schemas in the bridge. On top of those, the structure tools run
  in the bridge itself: `structure_diff {revision}` (typediff's report), `graph_diff {revision}` (opens the SVG in the
  editor when one is running), `call_path {from, to}` (flowgraph).
- **Consent:** act tools fail with a clear message while the editor's act tier is off. The bridge never switches it on.

## First use cases

1. **Scripted GUI checks** (#110 step 1): what #72 step 3 could only check by hand.
2. **"Where is X defined, who uses it" from the live index**, with unsaved edits, instead of grepping. The operator
   sees the places open.
3. **The operator's view while an agent works:** an agent asks for the structure diff of its own change and opens the
   graph. The operator and the agent look at the same picture (#72/#73's purpose).

## Open

- Which queries an agent finds useful enough to come first, beyond use case 2 - to judge on real agent sessions.
- Event delivery to a stdio MCP client (MCP notifications vs polling) - decide at step 3.
- Windows: a named pipe instead of a Unix socket (`docs/windows-port.md`), behind the same JSON lines.
