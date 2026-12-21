# Markdown view - a simplified rendered view of `.md` files

Status: **filed 2026-12-21 (user), feasibility first.** Nothing built. Hitlist #103.

A third view mode for Markdown documents, beside Text (today) and Hex: **Markdown** - the file drawn as a reader sees it
(headings larger, emphasis as bold / italic, lists indented, code blocks on a tinted background), read-only to begin
with. Like the image view (`image-view.md`) it is a projection of a document, picked per view, kept in the session.

Simplified: one font family is enough (sizes and styles of it, not several fonts). Not a CommonMark renderer.

---

## 1. Why it is more than a projection

Everything drawn today sits in a **character grid**: views lay out in cells, `SDLScreen::ComputeScalingFactors` derives
rows / cols from one font's metrics, and `DrawContext` takes cell coordinates (`DrawStringAt(x, y, ...)`,
`DrawImage(cellRect, ...)`). The Markdown view breaks that:

- **Several font sizes** - a heading is larger than body text. `SDLFontManager` holds ONE active `SDLFont`, created at
  one pixel height (`SDLFont::Create(renderer, data, size, pixelHeight, density)`), with one glyph cache.
- **Dynamic line height** - a row's height follows the largest text on it; rows no longer map 1:1 to cells, so
  scrolling, the visible range and hit testing (a click -> a source line) are by pixel, not by row.
- **Wrapping by pixel width** - proportional runs (a larger heading is wider per char) wrap on measured width, not on a
  column count (today's `WrapProjection` counts columns).
- **Styles** - bold / italic / underline exist (`font_styles`, #55; italic is a slant, bold is drawn), so they come
  almost for free.

## 2. Feasibility questions (the first step)

1. **A pixel-space drawing surface for one view.** Can a view get a `DrawContext` that draws text at pixel positions
   inside its cell rect (as the minimap and the image view - #66 `DrawImagePixels` - need pixels too)? Shared with the
   image view's work: #66 is the same question for images.
2. **Fonts at more than one size.** One `SDLFont` per size (body, h1..h3, code) with their own glyph caches - memory and
   upload cost at start; or one large cache scaled down (blurry for small sizes). stb_truetype rasterises any size, so it
   is a cache question, not a font one. Both backends (SDL2 / SDL3) - or after #87 (drop SDL2) only one.
3. **Layout model.** A pure, headless-testable layout: Markdown blocks (from the existing `MarkdownLanguage` tokens,
   `docs/done/support-markdown.md` - headings, lists, quotes, fences, emphasis, links) -> laid-out rows of styled runs
   with pixel heights. Is the tokenizer's output enough, or does it need a small block parser (lists nesting,
   paragraphs joined across soft line breaks)?
4. **The view mode plumbing.** `DocumentViewMode { kText, kHex }` + `EditorViewContainer` (primary / alternate) - the
   image view's #65 (a mode -> view map) makes a third mode simple; do #65 first or alongside.
5. **The ANSI backend.** No sizes there: show the Text view (or bold headings, no sizes) - decide.
6. **Scroll sync / caret.** Read-only first: where does the view start (the text view's top line, mapped), and does
   switching back put the text view at what was read?

## 3. Later (not part of the first step)

- Images inline (`![]()`) - after the image view.
- Tables, links that open on click (the terminal's #90 machinery), a live side-by-side preview while editing.
- Several fonts (a proportional body font, monospace for code).

## 4. Relation to other work

- `image-view.md` (#7, #65, #66, #13): shares the view-mode container (#65) and pixel drawing (#66).
- #87 (drop SDL2): fewer backends to give a multi-size font cache.
- #60 (the minimap follows soft wrap): same "rows are not lines" family.
