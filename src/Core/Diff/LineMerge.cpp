//
// LineMerge - see LineMerge.h
//
#include <algorithm>

#include "LineMerge.h"

using namespace gedit;

namespace {
    // One side's hunks, walked in order, with how much longer than the base that side is before the next hunk
    struct Side {
        const std::vector<LineDiff::Hunk> &hunks;
        size_t idxNext = 0;
        long delta = 0;

        bool HasNext() const {
            return idxNext < hunks.size();
        }
        const LineDiff::Hunk &Next() const {
            return hunks[idxNext];
        }
        void Take() {
            auto &hunk = hunks[idxNext];
            delta += (long)hunk.currentCount - (long)hunk.baseCount;
            idxNext++;
        }
    };

    bool IsSameLines(const std::vector<uint64_t> &mine, size_t mineStart, size_t mineCount,
                     const std::vector<uint64_t> &theirs, size_t theirsStart, size_t theirsCount) {
        if (mineCount != theirsCount) {
            return false;
        }
        return std::equal(mine.begin() + (long)mineStart, mine.begin() + (long)(mineStart + mineCount),
                          theirs.begin() + (long)theirsStart);
    }
}

LineMerge::Result LineMerge::Merge(const std::vector<uint64_t> &base, const std::vector<uint64_t> &mine,
                                   const std::vector<uint64_t> &theirs, kPrefer prefer) {
    auto mineHunks = LineDiff::Hunks(base, mine);
    auto theirsHunks = LineDiff::Hunks(base, theirs);
    Side mineSide{mineHunks};
    Side theirsSide{theirsHunks};

    Result result;
    long resultDelta = 0;       // the merged text against mine, before the region being looked at
    while (mineSide.HasNext() || theirsSide.HasNext()) {
        // A region starts at the next hunk of either side and takes in every hunk in its way, from both sides
        long mineDeltaBefore = mineSide.delta;
        long theirsDeltaBefore = theirsSide.delta;
        // At the same base line an insertion goes first: its lines come before the other side's change there
        auto isBefore = [](const LineDiff::Hunk &a, const LineDiff::Hunk &b) {
            if (a.baseStart != b.baseStart) {
                return a.baseStart < b.baseStart;
            }
            return (a.baseCount == 0) || (b.baseCount != 0);
        };
        bool isMineFirst = mineSide.HasNext() && (!theirsSide.HasNext() || isBefore(mineSide.Next(), theirsSide.Next()));
        Side &first = isMineFirst ? mineSide : theirsSide;
        size_t regionStart = first.Next().baseStart;
        size_t regionEnd = regionStart + first.Next().baseCount;
        bool hasMine = isMineFirst;
        bool hasTheirs = !isMineFirst;
        first.Take();

        bool isGrowing = true;
        while (isGrowing) {
            isGrowing = false;
            for (Side *side : {&mineSide, &theirsSide}) {
                if (!side->HasNext()) {
                    continue;
                }
                auto &hunk = side->Next();
                if (!LineMerge::IsInTheWay(regionStart, regionEnd, hunk.baseStart, hunk.baseStart + hunk.baseCount)) {
                    continue;
                }
                regionStart = std::min(regionStart, hunk.baseStart);
                regionEnd = std::max(regionEnd, hunk.baseStart + hunk.baseCount);
                ((side == &mineSide) ? hasMine : hasTheirs) = true;
                side->Take();
                isGrowing = true;
            }
        }

        // The region's lines on each side: the base range moved by the side's hunks before it, grown by its own
        size_t mineStart = (size_t)((long)regionStart + mineDeltaBefore);
        size_t mineEnd = (size_t)((long)regionEnd + mineSide.delta);
        size_t theirsStart = (size_t)((long)regionStart + theirsDeltaBefore);
        size_t theirsEnd = (size_t)((long)regionEnd + theirsSide.delta);
        size_t mineCount = mineEnd - mineStart;
        size_t theirsCount = theirsEnd - theirsStart;
        size_t resultStart = (size_t)((long)mineStart + resultDelta);

        if (!hasMine) {
            result.edits.push_back({mineStart, mineCount, theirsStart, theirsCount, resultStart});
            resultDelta += (long)theirsCount - (long)mineCount;
            continue;
        }
        if (!hasTheirs || IsSameLines(mine, mineStart, mineCount, theirs, theirsStart, theirsCount)) {
            continue;
        }
        if (prefer == kPrefer::kTheirs) {
            result.edits.push_back({mineStart, mineCount, theirsStart, theirsCount, resultStart});
            result.conflicts.push_back({mineStart, mineCount, theirsStart, theirsCount, resultStart, theirsCount});
            resultDelta += (long)theirsCount - (long)mineCount;
        } else {
            result.conflicts.push_back({mineStart, mineCount, theirsStart, theirsCount, resultStart, mineCount});
        }
    }
    return result;
}

bool LineMerge::IsInTheWay(size_t start1, size_t end1, size_t start2, size_t end2) {
    bool isEmpty1 = (start1 == end1);
    bool isEmpty2 = (start2 == end2);
    if (isEmpty1 && isEmpty2) {
        return start1 == start2;
    }
    if (isEmpty1) {
        return (start2 < start1) && (start1 < end2);
    }
    if (isEmpty2) {
        return (start1 < start2) && (start2 < end1);
    }
    return (start1 < end2) && (start2 < end1);
}

bool LineMerge::MapRange(const std::vector<LineDiff::Hunk> &hunks, size_t &inOutStart, size_t count) {
    long delta = 0;
    for (auto &hunk : hunks) {
        if (IsInTheWay(inOutStart, inOutStart + count, hunk.baseStart, hunk.baseStart + hunk.baseCount)) {
            return false;
        }
        // Before the range - an insertion right at its start too
        bool isBefore = (hunk.baseStart + hunk.baseCount <= inOutStart)
                        && !((hunk.baseCount == 0) && (count == 0) && (hunk.baseStart == inOutStart));
        if (!isBefore) {
            break;
        }
        delta += (long)hunk.currentCount - (long)hunk.baseCount;
    }
    inOutStart = (size_t)((long)inOutStart + delta);
    return true;
}
