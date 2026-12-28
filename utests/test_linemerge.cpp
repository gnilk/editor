//
// LineMerge (hitlist #85, way C) - the three-way merge of a buffer with a file changed on disk, on strings
//
#include <testinterface.h>

#include <random>
#include <string>
#include <vector>

#include "Core/Line.h"
#include "Core/Diff/LineMerge.h"

using namespace gedit;

extern "C" {
    DLL_EXPORT int test_linemerge(ITesting *t);
    DLL_EXPORT int test_linemerge_theirsonly(ITesting *t);
    DLL_EXPORT int test_linemerge_mineonly(ITesting *t);
    DLL_EXPORT int test_linemerge_apart(ITesting *t);
    DLL_EXPORT int test_linemerge_adjacent(ITesting *t);
    DLL_EXPORT int test_linemerge_insertbefore(ITesting *t);
    DLL_EXPORT int test_linemerge_sameinsert(ITesting *t);
    DLL_EXPORT int test_linemerge_samechange(ITesting *t);
    DLL_EXPORT int test_linemerge_conflict(ITesting *t);
    DLL_EXPORT int test_linemerge_prefertheirs(ITesting *t);
    DLL_EXPORT int test_linemerge_chained(ITesting *t);
    DLL_EXPORT int test_linemerge_remerge(ITesting *t);
    DLL_EXPORT int test_linemerge_maprange(ITesting *t);
    DLL_EXPORT int test_linemerge_sweep(ITesting *t);
}

namespace {
    using Text = std::vector<std::u32string>;

    std::vector<uint64_t> Hashes(const Text &lines) {
        std::vector<uint64_t> hashes;
        for (auto &line : lines) {
            hashes.push_back(Line::HashOf(line));
        }
        return hashes;
    }

    // Mine with the edits done, bottom up - as the document does it
    Text Apply(const Text &mine, const Text &theirs, const LineMerge::Result &result) {
        Text out = mine;
        for (auto it = result.edits.rbegin(); it != result.edits.rend(); ++it) {
            out.erase(out.begin() + (long)it->mineStart, out.begin() + (long)(it->mineStart + it->mineCount));
            out.insert(out.begin() + (long)it->mineStart, theirs.begin() + (long)it->theirsStart,
                       theirs.begin() + (long)(it->theirsStart + it->theirsCount));
        }
        return out;
    }

    struct Merged {
        Text text;
        LineMerge::Result result;
    };
    Merged Merge(const Text &base, const Text &mine, const Text &theirs,
                 LineMerge::kPrefer prefer = LineMerge::kPrefer::kMine) {
        auto result = LineMerge::Merge(Hashes(base), Hashes(mine), Hashes(theirs), prefer);
        return {Apply(mine, theirs, result), result};
    }

    // Every edit's 'resultStart' points at theirs' lines in the merged text, every conflict's at its lines there
    bool IsResultPlaced(const Merged &merged, const Text &mine, const Text &theirs,
                        LineMerge::kPrefer prefer = LineMerge::kPrefer::kMine) {
        for (auto &edit : merged.result.edits) {
            for (size_t i = 0; i < edit.theirsCount; i++) {
                if (merged.text.at(edit.resultStart + i) != theirs.at(edit.theirsStart + i)) {
                    return false;
                }
            }
        }
        for (auto &conflict : merged.result.conflicts) {
            bool isMine = (prefer == LineMerge::kPrefer::kMine);
            for (size_t i = 0; i < conflict.resultCount; i++) {
                auto &want = isMine ? mine.at(conflict.mineStart + i) : theirs.at(conflict.theirsStart + i);
                if (merged.text.at(conflict.resultStart + i) != want) {
                    return false;
                }
            }
        }
        return true;
    }

    const Text kBase = {U"a", U"b", U"c", U"d", U"e", U"f", U"g", U"h"};
}

DLL_EXPORT int test_linemerge(ITesting *t) {
    return kTR_Pass;
}

DLL_EXPORT int test_linemerge_theirsonly(ITesting *t) {
    Text theirs = {U"a", U"B", U"c", U"d", U"x", U"e", U"f", U"h"};
    auto merged = Merge(kBase, kBase, theirs);
    TR_ASSERT(t, merged.text == theirs);
    TR_ASSERT(t, !merged.result.HasConflicts());
    TR_ASSERT(t, IsResultPlaced(merged, kBase, theirs));
    return kTR_Pass;
}

DLL_EXPORT int test_linemerge_mineonly(ITesting *t) {
    Text mine = {U"a", U"b", U"C", U"d", U"e", U"f", U"g", U"h", U"i"};
    auto merged = Merge(kBase, mine, kBase);
    TR_ASSERT(t, merged.text == mine);
    TR_ASSERT(t, merged.result.edits.empty());
    TR_ASSERT(t, !merged.result.HasConflicts());
    return kTR_Pass;
}

DLL_EXPORT int test_linemerge_apart(ITesting *t) {
    // Mine changes b and adds after h, theirs removes d and changes g
    Text mine = {U"a", U"B", U"c", U"d", U"e", U"f", U"g", U"h", U"i"};
    Text theirs = {U"a", U"b", U"c", U"e", U"f", U"G", U"h"};
    auto merged = Merge(kBase, mine, theirs);
    TR_ASSERT(t, !merged.result.HasConflicts());
    TR_ASSERT(t, merged.text == Text({U"a", U"B", U"c", U"e", U"f", U"G", U"h", U"i"}));
    TR_ASSERT(t, IsResultPlaced(merged, mine, theirs));
    return kTR_Pass;
}

DLL_EXPORT int test_linemerge_adjacent(ITesting *t) {
    // Next to each other, no base line shared: merged (user, 2026-12-28)
    Text mine = {U"a", U"b", U"C", U"d", U"e", U"f", U"g", U"h"};
    Text theirs = {U"a", U"b", U"c", U"D", U"e", U"f", U"g", U"h"};
    auto merged = Merge(kBase, mine, theirs);
    TR_ASSERT(t, !merged.result.HasConflicts());
    TR_ASSERT(t, merged.text == Text({U"a", U"b", U"C", U"D", U"e", U"f", U"g", U"h"}));
    return kTR_Pass;
}

DLL_EXPORT int test_linemerge_insertbefore(ITesting *t) {
    // Theirs inserts right before the line mine changes, and right after it: both clear, in that order
    Text mine = {U"a", U"b", U"C", U"d", U"e", U"f", U"g", U"h"};
    Text theirs = {U"a", U"b", U"x", U"c", U"y", U"d", U"e", U"f", U"g", U"h"};
    auto merged = Merge(kBase, mine, theirs);
    TR_ASSERT(t, !merged.result.HasConflicts());
    TR_ASSERT(t, merged.text == Text({U"a", U"b", U"x", U"C", U"y", U"d", U"e", U"f", U"g", U"h"}));
    TR_ASSERT(t, IsResultPlaced(merged, mine, theirs));
    // Mirrored: mine inserts around the line theirs changes
    auto mirrored = Merge(kBase, theirs, mine);
    TR_ASSERT(t, !mirrored.result.HasConflicts());
    TR_ASSERT(t, mirrored.text == Text({U"a", U"b", U"x", U"C", U"y", U"d", U"e", U"f", U"g", U"h"}));
    return kTR_Pass;
}

DLL_EXPORT int test_linemerge_sameinsert(ITesting *t) {
    // Both insert at the same place: which goes first isn't clear - a conflict
    Text mine = {U"a", U"b", U"m", U"c", U"d", U"e", U"f", U"g", U"h"};
    Text theirs = {U"a", U"b", U"t", U"c", U"d", U"e", U"f", U"g", U"h"};
    auto merged = Merge(kBase, mine, theirs);
    TR_ASSERT(t, merged.result.conflicts.size() == 1);
    TR_ASSERT(t, merged.text == mine);
    auto &conflict = merged.result.conflicts[0];
    TR_ASSERT(t, (conflict.mineStart == 2) && (conflict.mineCount == 1));
    TR_ASSERT(t, (conflict.theirsStart == 2) && (conflict.theirsCount == 1));
    return kTR_Pass;
}

DLL_EXPORT int test_linemerge_samechange(ITesting *t) {
    // The same change on both sides (the agent wrote what was typed here, or a save of the same text) is no conflict
    Text both = {U"a", U"B", U"c", U"d", U"e", U"F", U"F2", U"g", U"h"};
    auto merged = Merge(kBase, both, both);
    TR_ASSERT(t, !merged.result.HasConflicts());
    TR_ASSERT(t, merged.result.edits.empty());
    TR_ASSERT(t, merged.text == both);
    return kTR_Pass;
}

DLL_EXPORT int test_linemerge_conflict(ITesting *t) {
    // Both change d - and theirs also changes g, apart, which is taken
    Text mine = {U"a", U"b", U"c", U"D-mine", U"e", U"f", U"g", U"h"};
    Text theirs = {U"a", U"b", U"c", U"D-theirs", U"D2", U"e", U"f", U"G", U"h"};
    auto merged = Merge(kBase, mine, theirs);
    TR_ASSERT(t, merged.result.conflicts.size() == 1);
    TR_ASSERT(t, merged.text == Text({U"a", U"b", U"c", U"D-mine", U"e", U"f", U"G", U"h"}));
    auto &conflict = merged.result.conflicts[0];
    TR_ASSERT(t, (conflict.mineStart == 3) && (conflict.mineCount == 1));
    TR_ASSERT(t, (conflict.theirsStart == 3) && (conflict.theirsCount == 2));
    TR_ASSERT(t, (conflict.resultStart == 3) && (conflict.resultCount == 1));
    TR_ASSERT(t, IsResultPlaced(merged, mine, theirs));
    return kTR_Pass;
}

DLL_EXPORT int test_linemerge_prefertheirs(ITesting *t) {
    Text mine = {U"a", U"B", U"c", U"D-mine", U"e", U"f", U"g", U"h"};
    Text theirs = {U"a", U"b", U"c", U"D-theirs", U"D2", U"e", U"f", U"G", U"h"};
    auto merged = Merge(kBase, mine, theirs, LineMerge::kPrefer::kTheirs);
    // Mine's b stays (only mine changed it); d is theirs now
    TR_ASSERT(t, merged.text == Text({U"a", U"B", U"c", U"D-theirs", U"D2", U"e", U"f", U"G", U"h"}));
    TR_ASSERT(t, merged.result.conflicts.size() == 1);
    auto &conflict = merged.result.conflicts[0];
    TR_ASSERT(t, (conflict.resultStart == 3) && (conflict.resultCount == 2));
    TR_ASSERT(t, IsResultPlaced(merged, mine, theirs, LineMerge::kPrefer::kTheirs));
    return kTR_Pass;
}

DLL_EXPORT int test_linemerge_chained(ITesting *t) {
    // Mine changes b-c, theirs c-e, mine e-f: one region over all three, one conflict
    Text mine = {U"a", U"B", U"C", U"d", U"E", U"F", U"g", U"h"};
    Text theirs = {U"a", U"b", U"x", U"y", U"z", U"f", U"g", U"h"};
    auto merged = Merge(kBase, mine, theirs);
    TR_ASSERT(t, merged.result.conflicts.size() == 1);
    auto &conflict = merged.result.conflicts[0];
    TR_ASSERT(t, (conflict.mineStart == 1) && (conflict.mineCount == 5));
    TR_ASSERT(t, (conflict.theirsStart == 1) && (conflict.theirsCount == 5));
    TR_ASSERT(t, merged.text == mine);
    return kTR_Pass;
}

DLL_EXPORT int test_linemerge_remerge(ITesting *t) {
    // Why the document moves its base to theirs after every merge: merged twice against the same base, a change next to
    // theirs comes out as one hunk holding their line too - and their line is taken again (the sweep found it)
    Text mine = {U"a", U"b", U"C", U"d", U"e", U"f", U"g", U"h"};
    Text theirs = {U"a", U"b", U"c", U"x", U"d", U"e", U"f", U"g", U"h"};
    auto first = Merge(kBase, mine, theirs);
    TR_ASSERT(t, first.text == Text({U"a", U"b", U"C", U"x", U"d", U"e", U"f", U"g", U"h"}));
    // With theirs as the base, as the document does it: nothing more to take
    auto again = Merge(theirs, first.text, theirs);
    TR_ASSERT(t, again.result.edits.empty());
    TR_ASSERT(t, again.text == first.text);
    return kTR_Pass;
}

DLL_EXPORT int test_linemerge_maprange(ITesting *t) {
    // A place in conflict, base lines [3, 5), moved by the next version of the file
    auto hunks = [](const Text &from, const Text &to) {
        return LineDiff::Hunks(Hashes(from), Hashes(to));
    };
    size_t start = 3;
    // Two lines added above, one removed below: moved down by two
    TR_ASSERT(t, LineMerge::MapRange(hunks(kBase, {U"x", U"y", U"a", U"b", U"c", U"d", U"e", U"f", U"h"}), start, 2));
    TR_ASSERT(t, start == 5);
    // An insertion right before it is above it, right after it below it
    start = 3;
    TR_ASSERT(t, LineMerge::MapRange(hunks(kBase, {U"a", U"b", U"c", U"x", U"d", U"e", U"y", U"f", U"g", U"h"}), start, 2));
    TR_ASSERT(t, start == 4);
    // A change inside it: in the way
    start = 3;
    TR_ASSERT(t, !LineMerge::MapRange(hunks(kBase, {U"a", U"b", U"c", U"d", U"E", U"f", U"g", U"h"}), start, 2));
    // An empty place (theirs had removed the lines) and an insertion at the same line: in the way
    start = 3;
    TR_ASSERT(t, !LineMerge::MapRange(hunks(kBase, {U"a", U"b", U"c", U"x", U"d", U"e", U"f", U"g", U"h"}), start, 0));
    return kTR_Pass;
}

DLL_EXPORT int test_linemerge_sweep(ITesting *t) {
    // Random edits on each side: the properties that must hold whatever the edits are
    std::mt19937 rng(85);
    auto randomEdit = [&rng](const Text &from, char32_t tag) {
        Text out = from;
        int numEdits = (int)(rng() % 4);
        for (int i = 0; i < numEdits; i++) {
            size_t at = out.empty() ? 0 : rng() % (out.size() + 1);
            switch (rng() % 3) {
                case 0:
                    out.insert(out.begin() + (long)at, std::u32string(1, tag) + std::u32string(1, (char32_t)(U'0' + i)));
                    break;
                case 1:
                    if (at < out.size()) {
                        out.erase(out.begin() + (long)at);
                    }
                    break;
                default:
                    if (at < out.size()) {
                        out[at] += tag;
                    }
                    break;
            }
        }
        return out;
    };
    Text base;
    for (int i = 0; i < 30; i++) {
        base.push_back(std::u32string(1, (char32_t)(U'a' + (i % 26))) + std::u32string(1, (char32_t)(U'0' + i / 26)));
    }
    for (int round = 0; round < 500; round++) {
        auto mine = randomEdit(base, U'M');
        auto theirs = randomEdit(base, U'T');

        auto merged = Merge(base, mine, theirs);
        TR_ASSERT(t, IsResultPlaced(merged, mine, theirs));
        auto preferTheirs = Merge(base, mine, theirs, LineMerge::kPrefer::kTheirs);
        TR_ASSERT(t, IsResultPlaced(preferTheirs, mine, theirs, LineMerge::kPrefer::kTheirs));
        TR_ASSERT(t, preferTheirs.result.conflicts.size() == merged.result.conflicts.size());
        // One side untouched: the other side's text
        TR_ASSERT(t, Merge(base, base, theirs).text == theirs);
        TR_ASSERT(t, Merge(base, mine, base).text == mine);
        // No conflicts: merging the other way round gives the same text
        if (!merged.result.HasConflicts()) {
            TR_ASSERT(t, Merge(base, theirs, mine).text == merged.text);
        }
        // Theirs as the next base (what the document does): nothing more to take
        TR_ASSERT(t, Merge(theirs, merged.text, theirs).result.edits.empty());
    }
    return kTR_Pass;
}
