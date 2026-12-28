//
// LineDiff - which lines of a text differ from a base: the change marks in the gutter (docs/usability-round.md §0c),
// and the hunks and side-by-side rows a diff view draws (hitlist #67 / #68). Plain: lines in as hashes (Line::HashOf),
// hunks / rows / marks out; knows nothing of git or buffers.
//
// Myers' O(ND) diff - cheap when the differences are few, the common case - after the common start and end are
// taken off. Past 'maxEdits' differences it stops looking for the shortest script and marks the whole middle as
// changed: right about where the changes are, rough about which line is which.
//
#ifndef GEDIT_LINEDIFF_H
#define GEDIT_LINEDIFF_H

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace gedit {

    class LineDiff {
    public:
        // Per line of the current text; a line can carry a removal mark next to its own
        enum kMark : uint8_t {
            kNone = 0,
            kAdded = 1,
            kModified = 2,
            kRemovedAbove = 4,      // base lines were removed just above this line
            kRemovedBelow = 8,      // ... just below it - only on the last line, when the end was removed
        };

        struct Changes {
            using Ref = std::shared_ptr<const Changes>;
            std::vector<uint8_t> marks;     // one per current line

            bool IsEmpty() const;
            uint8_t MarkOf(size_t idxLine) const {
                return (idxLine < marks.size()) ? marks[idxLine] : (uint8_t)kNone;
            }
        };

        // A run of base lines replaced by a run of current lines, between equal ones; either count can be 0. Hunks come in
        // order, never touch, and the lines between them are equal.
        struct Hunk {
            size_t baseStart = 0;
            size_t baseCount = 0;
            size_t currentStart = 0;
            size_t currentCount = 0;

            bool operator==(const Hunk &other) const = default;
        };

        // One row of a side-by-side view: a line from each side, or a gap on the side that has none
        enum class kRow : uint8_t {
            kEqual,         // the same line on both sides
            kChanged,       // a base line and the current line that took its place
            kRemoved,       // a base line, a gap on the right
            kAdded,         // a gap on the left, a current line
        };
        static constexpr size_t kNoLine = SIZE_MAX;
        struct Row {
            kRow kind = kRow::kEqual;
            size_t baseLine = kNoLine;
            size_t currentLine = kNoLine;
        };

        static constexpr size_t kDefaultMaxEdits = 2000;

    public:
        // What changed, as hunks. Past 'maxEdits' differences: one hunk over the whole middle (see above).
        static std::vector<Hunk> Hunks(const std::vector<uint64_t> &base, const std::vector<uint64_t> &current,
                                       size_t maxEdits = kDefaultMaxEdits);
        // Both texts as rows, every line of each side once and in order: in a hunk the first lines pair as changed,
        // the rest of the longer side is removed / added against gaps
        static std::vector<Row> AlignedRows(const std::vector<Hunk> &hunks, size_t numBase, size_t numCurrent);

        static Changes Compute(const std::vector<uint64_t> &base, const std::vector<uint64_t> &current,
                               size_t maxEdits = kDefaultMaxEdits);
        // Every line added: a file the base doesn't have
        static Changes AllAdded(size_t numLines);
    };

}

#endif //GEDIT_LINEDIFF_H
