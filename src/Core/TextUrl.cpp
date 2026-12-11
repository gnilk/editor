//
// TextUrl - a URL at a column of a line, or of wrapped screen rows
//

#include <algorithm>
#include <cctype>

#include "TextUrl.h"
#include "UnicodeHelper.h"

using namespace gedit;

static const std::u32string kSchemes[] = { U"https://", U"http://", U"file://" };

// Never part of a URL as written in running text
static bool IsStop(char32_t ch) {
    return (ch <= U' ') || (ch == U'"') || (ch == U'\'') || (ch == U'`') || (ch == U'<') || (ch == U'>') ||
           (ch == U'\x7f') || (ch == U' ');
}

static bool IsTrailingPunctuation(char32_t ch) {
    return (ch == U'.') || (ch == U',') || (ch == U';') || (ch == U':') || (ch == U'!') || (ch == U'?');
}

// The end (exclusive) of the URL that starts at 'start' (its scheme)
static size_t EndOfUrl(const std::u32string &text, size_t start) {
    int depthRound = 0;
    int depthSquare = 0;
    size_t end = start;
    while ((end < text.size()) && !IsStop(text[end])) {
        auto ch = text[end];
        if (ch == U'(') {
            depthRound++;
        } else if (ch == U')') {
            if (depthRound == 0) {
                break;
            }
            depthRound--;
        } else if (ch == U'[') {
            depthSquare++;
        } else if (ch == U']') {
            if (depthSquare == 0) {
                break;
            }
            depthSquare--;
        }
        end++;
    }
    while ((end > start) && IsTrailingPunctuation(text[end - 1])) {
        end--;
    }
    return end;
}

std::optional<std::string> TextUrl::At(const std::u32string &text, size_t column) {
    auto span = SpanAt(text, column);
    if (!span.has_value()) {
        return {};
    }
    return UnicodeHelper::utf32to8(text.substr(span->start, span->end - span->start));
}

std::optional<TextUrl::Span> TextUrl::SpanAt(const std::u32string &text, size_t column) {
    if (column >= text.size()) {
        return {};
    }
    for (size_t start = 0; start < text.size(); start++) {
        for (auto &scheme : kSchemes) {
            if (text.compare(start, scheme.size(), scheme) != 0) {
                continue;
            }
            // 'xhttps://' is a word that happens to hold one
            if ((start > 0) && (text[start - 1] < 0x80) && (std::isalnum((int)text[start - 1]) != 0)) {
                continue;
            }
            auto end = EndOfUrl(text, start);
            if (end <= start + scheme.size()) {
                continue;       // the scheme alone
            }
            if ((column >= start) && (column < end)) {
                return Span{0, start, end};
            }
            start = end;        // the next one starts after this one
            break;
        }
    }
    return {};
}

// The rows around 'idxRow' the terminal wrapped, as the one line they show: its text, where each row starts in it
namespace {
    struct JoinedRows {
        std::u32string line;
        size_t idxFirst = 0;
        std::vector<size_t> rowStarts;
    };
}

static JoinedRows JoinWrapped(const std::vector<std::u32string> &rows, const std::vector<bool> &isWrapped, size_t idxRow) {
    auto wraps = [&isWrapped](size_t idx) {
        return (idx < isWrapped.size()) && isWrapped[idx];
    };
    JoinedRows joined;
    joined.idxFirst = idxRow;
    while ((joined.idxFirst > 0) && wraps(joined.idxFirst - 1)) {
        joined.idxFirst--;
    }
    for (auto idx = joined.idxFirst; idx < rows.size(); idx++) {
        joined.rowStarts.push_back(joined.line.size());
        joined.line += rows[idx];
        if (!wraps(idx)) {
            break;
        }
    }
    return joined;
}

std::optional<std::string> TextUrl::At(const std::vector<std::u32string> &rows, const std::vector<bool> &isWrapped,
                                       size_t idxRow, size_t column) {
    // A click past the row's text is not on the next row's
    if ((idxRow >= rows.size()) || (column >= rows[idxRow].size())) {
        return {};
    }
    auto joined = JoinWrapped(rows, isWrapped, idxRow);
    return At(joined.line, joined.rowStarts[idxRow - joined.idxFirst] + column);
}

std::vector<TextUrl::Span> TextUrl::SpansAt(const std::vector<std::u32string> &rows, const std::vector<bool> &isWrapped,
                                            size_t idxRow, size_t column) {
    if ((idxRow >= rows.size()) || (column >= rows[idxRow].size())) {
        return {};
    }
    auto joined = JoinWrapped(rows, isWrapped, idxRow);
    auto span = SpanAt(joined.line, joined.rowStarts[idxRow - joined.idxFirst] + column);
    if (!span.has_value()) {
        return {};
    }
    std::vector<Span> spans;
    for (size_t i = 0; i < joined.rowStarts.size(); i++) {
        auto rowStart = joined.rowStarts[i];
        auto rowEnd = rowStart + rows[joined.idxFirst + i].size();
        auto start = std::max(span->start, rowStart);
        auto end = std::min(span->end, rowEnd);
        if (start < end) {
            spans.push_back(Span{joined.idxFirst + i, start - rowStart, end - rowStart});
        }
    }
    return spans;
}
