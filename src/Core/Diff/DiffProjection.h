//
// DiffProjection (hitlist #68) - what a side-by-side diff view shows, as rows: LineDiff's aligned rows (#67), with the
// long unchanged runs folded to a line that says how many there are, a few lines of context kept around each change.
// Plus the rest a view steps and draws by: where each hunk starts, the next / previous from a row, and the parts of a
// changed line pair that differ. Plain data - no buffers, no drawing (the view, DiffView, reads lines by the numbers).
//
#ifndef GOATEDIT_DIFFPROJECTION_H
#define GOATEDIT_DIFFPROJECTION_H

#include <cstddef>
#include <string>
#include <vector>

#include "Core/LineDiff.h"

namespace gedit {
    class DiffProjection {
    public:
        static constexpr size_t kAllLines = SIZE_MAX;       // as 'context': nothing folded
        static constexpr size_t kMinFold = 4;               // a shorter unchanged run is shown, not folded

        enum class kKind : uint8_t {
            kLine,      // a row of LineDiff's: a line on either side or both
            kFold,      // 'numFolded' unchanged lines, not shown
        };
        struct ViewRow {
            kKind kind = kKind::kLine;
            LineDiff::kRow change = LineDiff::kRow::kEqual;
            size_t baseLine = LineDiff::kNoLine;
            size_t currentLine = LineDiff::kNoLine;
            size_t numFolded = 0;

            bool IsChange() const {
                return (kind == kKind::kLine) && (change != LineDiff::kRow::kEqual);
            }
        };
        // A run of characters, [start, end)
        struct Span {
            size_t start = 0;
            size_t end = 0;

            bool operator==(const Span &other) const = default;
        };
    public:
        // The rows to show: every changed row, 'context' equal rows before and after each change, longer equal runs
        // folded (the start and end of the file too)
        static std::vector<ViewRow> Build(const std::vector<LineDiff::Row> &rows, size_t context);
        // The first row of each hunk (a run of changed rows)
        static std::vector<size_t> HunkStarts(const std::vector<ViewRow> &viewRows);
        // The start of the hunk after / before row 'idxRow'; kNoRow when there is none
        static constexpr size_t kNoRow = SIZE_MAX;
        static size_t NextHunk(const std::vector<ViewRow> &viewRows, size_t idxRow);
        static size_t PreviousHunk(const std::vector<ViewRow> &viewRows, size_t idxRow);
        // The row that shows current line 'idxLine' - or, folded or removed, the nearest row before it
        static size_t RowOfCurrentLine(const std::vector<ViewRow> &viewRows, size_t idxLine);
        // What differs between a base line and the current line that took its place, as runs of each - a character
        // diff; a pair with little in common is all changed (no confetti of one-character matches)
        static void ChangedSpans(const std::u32string &base, const std::u32string &current,
                                 std::vector<Span> &outBase, std::vector<Span> &outCurrent);
    };
}

#endif //GOATEDIT_DIFFPROJECTION_H
