//
// A URL written in text - 'https://ci.example.com/build/1234?log=1' - picked out at a column: what Cmd/Ctrl+click in the
// terminal opens in the browser (docs/usability-round.md §23 part 1, hitlist #90). Only http://, https:// and file://,
// never a bare word. Rows the terminal wrapped (a long URL, a narrow panel) are read as one line. Only the text is read
// here; opening it is the caller's (Platform::OpenURLCommand).
//

#ifndef GEDIT_TEXTURL_H
#define GEDIT_TEXTURL_H

#include <optional>
#include <string>
#include <vector>

namespace gedit {
    class TextUrl {
    public:
        // Where a URL is: columns [start, end) of a text - of one row ('idxRow') in the rows version
        struct Span {
            size_t idxRow = 0;
            size_t start = 0;
            size_t end = 0;
        };

        // The URL the text at 'column' (from 0) is part of. It ends at a blank, a quote or '<' / '>', at a ')' / ']' it
        // didn't open itself ('(see https://x.org/a)'), and drops a trailing '.' ',' ';' ':' '!' '?' (the sentence's)
        static std::optional<std::string> At(const std::u32string &text, size_t column);

        // The same over screen rows: 'isWrapped[i]' says row i continues on row i + 1 (the terminal wrapped it, it isn't
        // a line end) - the rows around 'idxRow' are joined into the line they show, then read at the column
        static std::optional<std::string> At(const std::vector<std::u32string> &rows, const std::vector<bool> &isWrapped,
                                             size_t idxRow, size_t column);

        // Where the URL At() would read is - what is underlined while Cmd/Ctrl is held over it (hitlist #92). Over rows:
        // a span per row it is on, first to last.
        static std::optional<Span> SpanAt(const std::u32string &text, size_t column);
        static std::vector<Span> SpansAt(const std::vector<std::u32string> &rows, const std::vector<bool> &isWrapped,
                                         size_t idxRow, size_t column);
    };
}

#endif //GEDIT_TEXTURL_H
