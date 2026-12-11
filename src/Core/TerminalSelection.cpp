//
// TerminalSelection - see TerminalSelection.h
//

#include <algorithm>

#include "TerminalSelection.h"

using namespace gedit;

// How far back / forward a triple click looks for the rows of one wrapped line - a guard, not a limit anyone meets
static constexpr uint64_t kMaxWrappedRows = 10000;

// A path, a URL, a name, a number: what a double click selects as one
static bool IsWordChar(char32_t ch) {
    if (ch <= U' ') {
        return false;
    }
    switch (ch) {
        case U'"': case U'\'': case U'`':
        case U'(': case U')': case U'[': case U']': case U'{': case U'}': case U'<': case U'>':
        case U'|': case U',': case U';':
            return false;
        default:
            return true;
    }
}

void TerminalSelection::Start(const Pos &at, kUnit newUnit, const RowText &rowText, const IsRowWrapped &isWrapped) {
    unit = newUnit;
    anchor = at;
    isActive = false;
    start = at;
    end = at;
    if (unit != kUnit::kChar) {
        Update(at, rowText, isWrapped);
    }
}

void TerminalSelection::Extend(const Pos &to, const RowText &rowText, const IsRowWrapped &isWrapped) {
    if ((unit == kUnit::kChar) && !isActive && (to == anchor)) {
        return;     // still on the cell pressed - a click
    }
    Update(to, rowText, isWrapped);
}

void TerminalSelection::Clear() {
    isActive = false;
    unit = kUnit::kChar;
}

void TerminalSelection::Update(const Pos &to, const RowText &rowText, const IsRowWrapped &isWrapped) {
    auto first = std::min(anchor, to);
    auto last = std::max(anchor, to);
    switch (unit) {
        case kUnit::kChar :
            // The cells from one to the other, both included
            start = first;
            end = {last.abs, last.col + 1};
            break;
        case kUnit::kWord : {
            auto firstWord = WordAt(rowText(first.abs), first.col);
            auto lastWord = WordAt(rowText(last.abs), last.col);
            start = {first.abs, firstWord.first};
            end = {last.abs, lastWord.second};
            break;
        }
        case kUnit::kLine : {
            auto firstRow = LineRows(first.abs, isWrapped).first;
            auto lastRow = LineRows(last.abs, isWrapped).second;
            start = {firstRow, 0};
            end = {lastRow, (int)rowText(lastRow).size()};
            break;
        }
    }
    isActive = start < end;
}

std::pair<int, int> TerminalSelection::WordAt(const std::u32string &text, int col) {
    if ((col < 0) || ((size_t)col >= text.size())) {
        return {col, col + 1};
    }
    if (!IsWordChar(text[(size_t)col])) {
        return {col, col + 1};
    }
    auto first = (size_t)col;
    while ((first > 0) && (IsWordChar(text[first - 1]) || (text[first - 1] == U'\0'))) {
        first--;
    }
    auto last = (size_t)col + 1;
    while ((last < text.size()) && (IsWordChar(text[last]) || (text[last] == U'\0'))) {
        last++;
    }
    return {(int)first, (int)last};
}

std::pair<uint64_t, uint64_t> TerminalSelection::LineRows(uint64_t abs, const IsRowWrapped &isWrapped) {
    auto first = abs;
    while ((first > 0) && isWrapped(first - 1) && ((abs - first) < kMaxWrappedRows)) {
        first--;
    }
    auto last = abs;
    while (isWrapped(last) && ((last - abs) < kMaxWrappedRows)) {
        last++;
    }
    return {first, last};
}

std::u32string TerminalSelection::Text(const RowText &rowText, const IsRowWrapped &isWrapped) const {
    std::u32string text;
    if (!isActive) {
        return text;
    }
    for (auto abs = start.abs; abs <= end.abs; abs++) {
        auto row = rowText(abs);
        auto first = (abs == start.abs) ? (size_t)std::max(0, start.col) : 0;
        auto last = (abs == end.abs) ? (size_t)std::max(0, end.col) : row.size();
        first = std::min(first, row.size());
        last = std::clamp(last, first, row.size());
        std::u32string part;
        for (auto i = first; i < last; i++) {
            if (row[i] != U'\0') {
                part.push_back(row[i]);
            }
        }
        // A wrapped row's blanks are text (they continue on the next row); a line end's are padding
        bool isContinued = (abs < end.abs) && isWrapped(abs);
        if (!isContinued) {
            while (!part.empty() && (part.back() == U' ')) {
                part.pop_back();
            }
        }
        text += part;
        if ((abs < end.abs) && !isContinued) {
            text += U'\n';
        }
    }
    return text;
}
