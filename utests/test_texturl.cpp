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

using namespace gedit;

extern "C" {
    DLL_EXPORT int test_texturl(ITesting *t);
    DLL_EXPORT int test_texturl_line(ITesting *t);
    DLL_EXPORT int test_texturl_wrapped(ITesting *t);
    DLL_EXPORT int test_texturl_screenwrap(ITesting *t);
    DLL_EXPORT int test_texturl_opener(ITesting *t);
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
