//
// TextUrl - a URL at a column of a line, or of wrapped screen rows
//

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
                return UnicodeHelper::utf32to8(text.substr(start, end - start));
            }
            start = end;        // the next one starts after this one
            break;
        }
    }
    return {};
}

std::optional<std::string> TextUrl::At(const std::vector<std::u32string> &rows, const std::vector<bool> &isWrapped,
                                       size_t idxRow, size_t column) {
    if (idxRow >= rows.size()) {
        return {};
    }
    auto wraps = [&isWrapped](size_t idx) {
        return (idx < isWrapped.size()) && isWrapped[idx];
    };
    auto first = idxRow;
    while ((first > 0) && wraps(first - 1)) {
        first--;
    }
    std::u32string line;
    size_t columnInLine = 0;
    for (auto idx = first; idx < rows.size(); idx++) {
        if (idx == idxRow) {
            columnInLine = line.size() + column;
        }
        line += rows[idx];
        if (!wraps(idx)) {
            break;
        }
    }
    // A click past the row's text is not on the next row's
    if (column >= rows[idxRow].size()) {
        return {};
    }
    return At(line, columnInLine);
}
