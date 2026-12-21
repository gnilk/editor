# To hand-test

What is built but not yet tried by hand. Tick when tried; drop a section when all of it is ticked.

## 2026-12-21 - terminal mouse + typed line (`feature/terminal-mouse`, not merged)

- [ ] open-bugs #44: vim with `:set mouse=a` in a tab - drag selects in visual mode (the app gets the drag)
- [ ] open-bugs #44: a drag in an app that reports the mouse, ending outside the panel - the app sees the release
- [ ] #95: `mouse_to_app: no` in the `ai_agent:` section - a plain drag over the agent's output selects, Cmd+C copies
- [ ] #95: editor started from Ghostty - in a tab, `echo $TERM_PROGRAM` is empty; Claude Code runs in its plain mode
- [ ] #99: a long command in a narrow panel wraps over rows - Left / Right, Home / End move the caret across them
- [ ] #99: mouse over the wrapped input rows - select / Cmd+click a URL that wraps
- [ ] Linux SDL2: the above

## 2026-12-21 - on dev, Mac hand-tested

- [ ] Linux SDL2: #100 / #101 - Up / Down over wrapped lines, Home / End, Left / Right across line breaks
- [ ] Linux SDL2: open-bugs #45 - an open file moved with `mv` follows (tab + tree)
- [ ] Windows: open-bugs #45 - `FileIdentityOf` (never compiled) builds, and a moved open file follows
