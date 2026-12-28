//
// LineMerge (hitlist #85, way C, docs/usability-round.md §21) - a three-way merge of lines: base = the file as this
// editor last read or wrote it, mine = the buffer, theirs = the file as another program left it. Plain: lines in as
// hashes (Line::HashOf), out as what to do to MINE - knows nothing of buffers or files.
//
// Both sides are diffed against the base (LineDiff::Hunks). A change only theirs made is taken into mine; one only mine
// made stays; where both changed the same base lines (or inserted at the same place) it is a conflict, unless they
// made the same change. Changes next to each other - no base line shared - are not a conflict: their order is clear.
//
// Every line of the result is a line of mine or of theirs - the base is only there to line the two up, which is why
// hashes are enough for it.
//
#ifndef GOATEDIT_LINEMERGE_H
#define GOATEDIT_LINEMERGE_H

#include <cstddef>
#include <cstdint>
#include <vector>

#include "Core/LineDiff.h"

namespace gedit {
    class LineMerge {
    public:
        enum class kPrefer {
            kMine,          // a conflict keeps mine's lines
            kTheirs,        // ... takes theirs' (an Edit for each)
        };
        // Mine's lines [mineStart, +mineCount) are replaced by theirs' [theirsStart, +theirsCount). 'resultStart' is
        // where theirs' lines are in the merged text. Edits come in order and never touch.
        struct Edit {
            size_t mineStart = 0;
            size_t mineCount = 0;
            size_t theirsStart = 0;
            size_t theirsCount = 0;
            size_t resultStart = 0;

            bool operator==(const Edit &other) const = default;
        };
        // Both sides changed these lines, differently. 'resultStart' / 'resultCount': the lines the merged text has
        // there - mine's (kMine) or theirs' (kTheirs).
        struct Conflict {
            size_t mineStart = 0;
            size_t mineCount = 0;
            size_t theirsStart = 0;
            size_t theirsCount = 0;
            size_t resultStart = 0;
            size_t resultCount = 0;

            bool operator==(const Conflict &other) const = default;
        };
        struct Result {
            std::vector<Edit> edits;
            std::vector<Conflict> conflicts;

            bool HasConflicts() const {
                return !conflicts.empty();
            }
        };
    public:
        static Result Merge(const std::vector<uint64_t> &base, const std::vector<uint64_t> &mine,
                            const std::vector<uint64_t> &theirs, kPrefer prefer = kPrefer::kMine);

        // Two base ranges [start, end) in each other's way: a shared line, an insertion strictly inside a change, or two
        // insertions at the same place. Touching ranges are not.
        static bool IsInTheWay(size_t start1, size_t end1, size_t start2, size_t end2);
        // A range of the base where it is after 'hunks' (base -> current): false when a hunk is in its way
        static bool MapRange(const std::vector<LineDiff::Hunk> &hunks, size_t &inOutStart, size_t count);
    };
}

#endif //GOATEDIT_LINEMERGE_H
