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
        // The URL the text at 'column' (from 0) is part of. It ends at a blank, a quote or '<' / '>', at a ')' / ']' it
        // didn't open itself ('(see https://x.org/a)'), and drops a trailing '.' ',' ';' ':' '!' '?' (the sentence's)
        static std::optional<std::string> At(const std::u32string &text, size_t column);

        // The same over screen rows: 'isWrapped[i]' says row i continues on row i + 1 (the terminal wrapped it, it isn't
        // a line end) - the rows around 'idxRow' are joined into the line they show, then read at the column
        static std::optional<std::string> At(const std::vector<std::u32string> &rows, const std::vector<bool> &isWrapped,
                                             size_t idxRow, size_t column);
    };
}

#endif //GEDIT_TEXTURL_H
