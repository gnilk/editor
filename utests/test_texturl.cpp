//
// TextUrl (hitlist #90, usability §23 part 1): the URL Cmd/Ctrl+click in the terminal opens - where one starts and ends
// in running text, and across rows the terminal wrapped. And the opener's command line per platform.
//
#include <testinterface.h>

#include <string>
#include <vector>

#include "Core/Platform.h"
#include "Core/TerminalScreen.h"
#include "Core/TextUrl.h"
#include "Core/Editor/Views/TerminalView.h"
#include "Core/Keyboard.h"

using namespace gedit;

extern "C" {
    DLL_EXPORT int test_texturl(ITesting *t);
    DLL_EXPORT int test_texturl_line(ITesting *t);
    DLL_EXPORT int test_texturl_wrapped(ITesting *t);
    DLL_EXPORT int test_texturl_screenwrap(ITesting *t);
    DLL_EXPORT int test_texturl_opener(ITesting *t);
    DLL_EXPORT int test_texturl_spans(ITesting *t);
    DLL_EXPORT int test_texturl_underline(ITesting *t);
    DLL_EXPORT int test_texturl_underline_modifier(ITesting *t);
}

DLL_EXPORT int test_texturl(ITesting *t) {
    return kTR_Pass;
}

namespace {
    bool Is(const std::optional<std::string> &found, const std::string &expected) {
        if (!found.has_value()) {
            fprintf(stderr, "texturl: nothing, expected '%s'\n", expected.c_str());
            return false;
        }
        if (*found != expected) {
            fprintf(stderr, "texturl: '%s', expected '%s'\n", found->c_str(), expected.c_str());
        }
        return *found == expected;
    }
}

// Every column of the URL finds it, none outside it; where it ends in running text
DLL_EXPORT int test_texturl_line(ITesting *t) {
    std::u32string log = U"2026-12-10 ERROR upload failed, see https://ci.example.com/build/1234?log=1&x=%20y#end. Retrying";
    auto start = log.find(U"https://");
    auto end = log.find(U"#end") + 4;
    for (size_t column = 0; column < log.size(); column++) {
        auto found = TextUrl::At(log, column);
        if ((column >= start) && (column < end)) {
            TR_ASSERT(t, Is(found, "https://ci.example.com/build/1234?log=1&x=%20y#end"));
        } else {
            TR_ASSERT(t, !found.has_value());
        }
    }

    // A ')' it didn't open ends it, one it did is kept (Wikipedia's links)
    TR_ASSERT(t, Is(TextUrl::At(U"(see http://x.org/a)", 6), "http://x.org/a"));
    TR_ASSERT(t, Is(TextUrl::At(U"https://en.wikipedia.org/wiki/Go_(game), the game", 10), "https://en.wikipedia.org/wiki/Go_(game)"));
    TR_ASSERT(t, Is(TextUrl::At(U"[docs](https://x.org/d/a.md)", 10), "https://x.org/d/a.md"));
    // Quotes and angle brackets around it, trailing punctuation dropped
    TR_ASSERT(t, Is(TextUrl::At(U"url=\"https://a.b/c\";", 8), "https://a.b/c"));
    TR_ASSERT(t, Is(TextUrl::At(U"<https://a.b/c>", 3), "https://a.b/c"));
    TR_ASSERT(t, Is(TextUrl::At(U"go to https://a.b/c...", 8), "https://a.b/c"));
    TR_ASSERT(t, Is(TextUrl::At(U"http://localhost:8080/api", 0), "http://localhost:8080/api"));
    TR_ASSERT(t, Is(TextUrl::At(U"file:///tmp/report.html", 3), "file:///tmp/report.html"));
    // Two on a line: the one clicked
    TR_ASSERT(t, Is(TextUrl::At(U"http://a.b/1 http://a.b/2", 20), "http://a.b/2"));
    TR_ASSERT(t, Is(TextUrl::At(U"http://a.b/1 http://a.b/2", 2), "http://a.b/1"));

    // Not URLs: a bare word, another scheme, the scheme alone, a word that holds one
    TR_ASSERT(t, !TextUrl::At(U"www.example.com", 3).has_value());
    TR_ASSERT(t, !TextUrl::At(U"ftp://a.b/c", 3).has_value());
    TR_ASSERT(t, !TextUrl::At(U"https:// nothing", 3).has_value());
    TR_ASSERT(t, !TextUrl::At(U"xhttps://a.b/c", 4).has_value());
    TR_ASSERT(t, !TextUrl::At(U"", 0).has_value());
    // Non-ASCII in the path is kept (UTF-8 out)
    TR_ASSERT(t, Is(TextUrl::At(U"https://sv.wikipedia.org/wiki/Räksmörgås", 9), "https://sv.wikipedia.org/wiki/Räksmörgås"));
    return kTR_Pass;
}

// Rows the terminal wrapped are one line: a click on any of them finds the whole URL; a real line end is not crossed
DLL_EXPORT int test_texturl_wrapped(ITesting *t) {
    std::vector<std::u32string> rows = {
        U"$ tail log",
        U"see https://ci.exa",
        U"mple.com/build/12",
        U"34 for details",
        U"https://other.org/x",
    };
    std::vector<bool> wrapped = { false, true, true, false, false };
    TR_ASSERT(t, Is(TextUrl::At(rows, wrapped, 1, 6), "https://ci.example.com/build/1234"));
    TR_ASSERT(t, Is(TextUrl::At(rows, wrapped, 2, 0), "https://ci.example.com/build/1234"));
    TR_ASSERT(t, Is(TextUrl::At(rows, wrapped, 3, 1), "https://ci.example.com/build/1234"));
    TR_ASSERT(t, !TextUrl::At(rows, wrapped, 3, 5).has_value());       // 'for' - after it
    TR_ASSERT(t, !TextUrl::At(rows, wrapped, 1, 1).has_value());       // 'see'
    TR_ASSERT(t, Is(TextUrl::At(rows, wrapped, 4, 3), "https://other.org/x"));
    // Not wrapped: the row ends the URL
    std::vector<bool> notWrapped(rows.size(), false);
    TR_ASSERT(t, Is(TextUrl::At(rows, notWrapped, 1, 6), "https://ci.exa"));
    TR_ASSERT(t, !TextUrl::At(rows, notWrapped, 2, 0).has_value());
    // Past a row's text is nothing, not the next row's start
    TR_ASSERT(t, !TextUrl::At(rows, wrapped, 4, 40).has_value());
    TR_ASSERT(t, !TextUrl::At(rows, wrapped, 9, 0).has_value());
    return kTR_Pass;
}

// The wrap flag the view reads: a line longer than the terminal is wrapped on the grid and still after it has scrolled
// into the scrollback; a line that ended on its own is not
DLL_EXPORT int test_texturl_screenwrap(ITesting *t) {
    TerminalScreen screen;
    screen.Resize(10, 3);
    screen.Feed("short\r\n0123456789abcdefghij-end\r\n");
    auto base = screen.ScrollbackBase();
    // Row 0 'short' ends by itself; rows 1, 2 are one line wrapped twice
    TR_ASSERT(t, !screen.IsAbsRowWrapped(base + 0));
    TR_ASSERT(t, screen.IsAbsRowWrapped(base + 1));
    TR_ASSERT(t, screen.IsAbsRowWrapped(base + 2));
    TR_ASSERT(t, !screen.IsAbsRowWrapped(base + 3));

    // Push them all into the scrollback: the flags go with them
    screen.Feed("\r\n\r\n\r\n\r\n");
    TR_ASSERT(t, screen.ScrollbackBase() == base);
    auto rowShort = std::get<Line::Ref>(screen.RowAtAbs(base + 0));
    TR_ASSERT(t, rowShort->BufferAsUTF8() == "short");
    TR_ASSERT(t, !screen.IsAbsRowWrapped(base + 0));
    TR_ASSERT(t, screen.IsAbsRowWrapped(base + 1));
    TR_ASSERT(t, screen.IsAbsRowWrapped(base + 2));
    TR_ASSERT(t, !screen.IsAbsRowWrapped(base + 3));

    // Evicted rows aren't wrapped (and the set doesn't keep them)
    screen.SetScrollbackCap(1);
    screen.Feed("x\r\n");
    TR_ASSERT(t, !screen.IsAbsRowWrapped(base + 1));
    return kTR_Pass;
}

// The opener: the URL one argument as it is - no shell, so '&' and spaces need no quoting
DLL_EXPORT int test_texturl_opener(ITesting *t) {
    auto command = Platform::OpenURLCommand("https://a.b/c?x=1&y=2");
    TR_ASSERT(t, command.size() >= 2);
    TR_ASSERT(t, command.back() == "https://a.b/c?x=1&y=2");
#if defined(GEDIT_MACOS)
    TR_ASSERT(t, command.front() == "open");
#elif defined(GEDIT_LINUX)
    TR_ASSERT(t, command.front() == "xdg-open");
#else
    TR_ASSERT(t, command.front() == "rundll32");
#endif
    return kTR_Pass;
}

// Hitlist #92: where the URL is - what is underlined. Every row a wrapped one is on, each with the columns on that row;
// the same URL from any of its columns
DLL_EXPORT int test_texturl_spans(ITesting *t) {
    auto span = TextUrl::SpanAt(U"see https://a.b/c. Next", 6);
    TR_ASSERT(t, span.has_value());
    TR_ASSERT(t, (span->start == 4) && (span->end == 17));      // the '.' is the sentence's
    TR_ASSERT(t, !TextUrl::SpanAt(U"see https://a.b/c. Next", 1).has_value());

    std::vector<std::u32string> rows = {
        U"see https://ci.exa",
        U"mple.com/build/12",
        U"34 for details",
    };
    std::vector<bool> wrapped = { true, true, false };
    for (auto [row, column] : std::vector<std::pair<size_t, size_t>>{{0, 4}, {1, 3}, {2, 0}}) {
        auto spans = TextUrl::SpansAt(rows, wrapped, row, column);
        TR_ASSERT(t, spans.size() == 3);
        TR_ASSERT(t, (spans[0].idxRow == 0) && (spans[0].start == 4) && (spans[0].end == rows[0].size()));
        TR_ASSERT(t, (spans[1].idxRow == 1) && (spans[1].start == 0) && (spans[1].end == rows[1].size()));
        TR_ASSERT(t, (spans[2].idxRow == 2) && (spans[2].start == 0) && (spans[2].end == 2));
    }
    TR_ASSERT(t, TextUrl::SpansAt(rows, wrapped, 2, 5).empty());     // 'for'
    TR_ASSERT(t, TextUrl::SpansAt(rows, wrapped, 0, 40).empty());    // past the row's text
    return kTR_Pass;
}

// What the terminal underlines at a cell: a URL on every row it is drawn on (as absolute rows), a 'file:line' only when
// its file is there, nothing on a row that shows no absolute row
DLL_EXPORT int test_texturl_underline(ITesting *t) {
    std::vector<std::u32string> rows = {
        U"src/a.cpp:3:16: error: oops",
        U"see https://ci.exa",
        U"mple.com/b now",
        U"",
    };
    std::vector<bool> wrapped = { false, true, false, false };
    std::vector<int64_t> abs = { 100, 101, 102, -1 };
    auto isFile = [](const std::string &path) {
        return path == "src/a.cpp";
    };
    using Span = TerminalView::UnderlineSpan;

    auto url = TerminalView::OpenableSpansAt(rows, wrapped, abs, 2, 2, isFile);
    TR_ASSERT(t, (url == std::vector<Span>{{101, 4, 18}, {102, 0, 10}}));

    // The place, its numbers included, not the ':' after them
    auto place = TerminalView::OpenableSpansAt(rows, wrapped, abs, 11, 0, isFile);
    TR_ASSERT(t, (place == std::vector<Span>{{100, 0, 14}}));
    // A word that is no file
    TR_ASSERT(t, TerminalView::OpenableSpansAt(rows, wrapped, abs, 17, 0, isFile).empty());
    // A blank, past the rows, outside the view, a row with no absolute row
    TR_ASSERT(t, TerminalView::OpenableSpansAt(rows, wrapped, abs, 15, 0, isFile).empty());
    TR_ASSERT(t, TerminalView::OpenableSpansAt(rows, wrapped, abs, 0, 7, isFile).empty());
    TR_ASSERT(t, TerminalView::OpenableSpansAt(rows, wrapped, abs, -1, 0, isFile).empty());
    TR_ASSERT(t, TerminalView::OpenableSpansAt({U"src/a.cpp"}, {false}, {-1}, 2, 0, isFile).empty());
    return kTR_Pass;
}

// Underlined only with the modifiers the keymap's OpenPlaceAtClick clicks with - Cmd on the Mac, Ctrl elsewhere
DLL_EXPORT int test_texturl_underline_modifier(ITesting *t) {
    MouseEvent move;
    move.kind = MouseEvent::kMouseEventKind_Move;
    move.button = MouseEvent::kButtonNone;
#ifdef GEDIT_MACOS
    move.modifiers = Keyboard::kMod_LeftCommand;
#else
    move.modifiers = Keyboard::kMod_LeftCtrl;
#endif
    TR_ASSERT(t, TerminalView::IsOpenPlaceClick("terminal_keymap", move));
    move.modifiers = Keyboard::kMod_LeftShift;
    TR_ASSERT(t, !TerminalView::IsOpenPlaceClick("terminal_keymap", move));
    move.modifiers = Keyboard::kMod_LeftAlt;
    TR_ASSERT(t, !TerminalView::IsOpenPlaceClick("terminal_keymap", move));
    TR_ASSERT(t, !TerminalView::IsOpenPlaceClick("no_such_keymap", move));
    return kTR_Pass;
}
