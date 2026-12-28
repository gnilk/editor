//
// LineDiff (docs/usability-round.md §0c) - the change marks of a text against its base, on strings
//
#include <testinterface.h>

#include <random>
#include <string>
#include <vector>

#include "Core/Line.h"
#include "Core/LineDiff.h"

using namespace gedit;

extern "C" {
    DLL_EXPORT int test_linediff(ITesting *t);
    DLL_EXPORT int test_linediff_same(ITesting *t);
    DLL_EXPORT int test_linediff_added(ITesting *t);
    DLL_EXPORT int test_linediff_removed(ITesting *t);
    DLL_EXPORT int test_linediff_changed(ITesting *t);
    DLL_EXPORT int test_linediff_moved(ITesting *t);
    DLL_EXPORT int test_linediff_empty(ITesting *t);
    DLL_EXPORT int test_linediff_large(ITesting *t);
    DLL_EXPORT int test_linediff_limit(ITesting *t);
    DLL_EXPORT int test_linediff_sweep(ITesting *t);
    DLL_EXPORT int test_linediff_hunks(ITesting *t);
    DLL_EXPORT int test_linediff_hunks_rebuild(ITesting *t);
    DLL_EXPORT int test_linediff_hunks_limit(ITesting *t);
    DLL_EXPORT int test_linediff_rows(ITesting *t);
    DLL_EXPORT int test_linediff_rows_everyline(ITesting *t);
}

namespace {
    std::vector<uint64_t> Hashes(const std::vector<std::u32string> &lines) {
        std::vector<uint64_t> hashes;
        for (auto &line : lines) {
            hashes.push_back(Line::HashOf(line));
        }
        return hashes;
    }

    // The marks as a string, one character per line: '.' none, 'A' added, 'M' modified; '^' / 'v' after it for a
    // removal above / below
    std::string Marks(const std::vector<std::u32string> &base, const std::vector<std::u32string> &current,
                      size_t maxEdits = LineDiff::kDefaultMaxEdits) {
        auto changes = LineDiff::Compute(Hashes(base), Hashes(current), maxEdits);
        std::string out;
        for (auto mark : changes.marks) {
            out += (mark & LineDiff::kAdded) ? 'A' : (mark & LineDiff::kModified) ? 'M' : '.';
            if (mark & LineDiff::kRemovedAbove) {
                out += '^';
            }
            if (mark & LineDiff::kRemovedBelow) {
                out += 'v';
            }
        }
        return out;
    }

    const std::vector<std::u32string> kBase = {U"a", U"b", U"c", U"d", U"e"};
}

DLL_EXPORT int test_linediff(ITesting *t) {
    return kTR_Pass;
}

DLL_EXPORT int test_linediff_same(ITesting *t) {
    TR_ASSERT(t, Marks(kBase, kBase) == ".....");
    TR_ASSERT(t, LineDiff::Compute(Hashes(kBase), Hashes(kBase)).IsEmpty());
    return kTR_Pass;
}

DLL_EXPORT int test_linediff_added(ITesting *t) {
    TR_ASSERT(t, Marks(kBase, {U"x", U"a", U"b", U"c", U"d", U"e"}) == "A.....");
    TR_ASSERT(t, Marks(kBase, {U"a", U"b", U"x", U"y", U"c", U"d", U"e"}) == "..AA...");
    TR_ASSERT(t, Marks(kBase, {U"a", U"b", U"c", U"d", U"e", U"x"}) == ".....A");
    return kTR_Pass;
}

DLL_EXPORT int test_linediff_removed(ITesting *t) {
    // The mark is on the line after the removed ones
    TR_ASSERT(t, Marks(kBase, {U"b", U"c", U"d", U"e"}) == ".^...");
    TR_ASSERT(t, Marks(kBase, {U"a", U"b", U"e"}) == "...^");
    // The end removed: on the last line
    TR_ASSERT(t, Marks(kBase, {U"a", U"b", U"c"}) == "...v");
    return kTR_Pass;
}

DLL_EXPORT int test_linediff_changed(ITesting *t) {
    TR_ASSERT(t, Marks(kBase, {U"a", U"B", U"c", U"d", U"e"}) == ".M...");
    // Two changed, one more added
    TR_ASSERT(t, Marks(kBase, {U"a", U"B", U"C", U"X", U"d", U"e"}) == ".MMA..");
    // Three replaced by one: changed, and removed below it
    TR_ASSERT(t, Marks(kBase, {U"a", U"X", U"e"}) == ".M.^");
    return kTR_Pass;
}

DLL_EXPORT int test_linediff_moved(ITesting *t) {
    // A block moved down: removed where it was, added where it is
    auto marks = Marks(kBase, {U"c", U"d", U"a", U"b", U"e"});
    TR_ASSERT(t, marks.length() >= 5);
    TR_ASSERT(t, marks.find('A') != std::string::npos);
    TR_ASSERT(t, marks.find('^') != std::string::npos);
    TR_ASSERT(t, marks.back() == '.');
    return kTR_Pass;
}

DLL_EXPORT int test_linediff_empty(ITesting *t) {
    // No base: all added
    TR_ASSERT(t, Marks({}, {U"a", U"b"}) == "AA");
    TR_ASSERT(t, LineDiff::AllAdded(3).marks.size() == 3);
    // Everything removed - an empty buffer still has its one line
    TR_ASSERT(t, Marks(kBase, {U""}) == "Mv");
    TR_ASSERT(t, Marks(kBase, {}) == "");
    return kTR_Pass;
}

DLL_EXPORT int test_linediff_large(ITesting *t) {
    // A large file with one change: found exactly
    std::vector<std::u32string> base;
    for (int i = 0; i < 100000; i++) {
        base.push_back(U"line " + std::u32string(1, (char32_t)(U'a' + i % 26)) + std::u32string(i % 7, U'x') + U"#" +
                       std::u32string(1, (char32_t)(0x4e00 + i)));
    }
    auto current = base;
    current[50000] = U"changed";
    current.insert(current.begin() + 70000, U"new");
    auto changes = LineDiff::Compute(Hashes(base), Hashes(current));
    for (size_t i = 0; i < changes.marks.size(); i++) {
        uint8_t expected = (i == 50000) ? LineDiff::kModified : (i == 70000) ? LineDiff::kAdded : LineDiff::kNone;
        TR_ASSERT(t, changes.marks[i] == expected);
    }
    return kTR_Pass;
}

DLL_EXPORT int test_linediff_limit(ITesting *t) {
    // Past the limit: the middle - from the first difference to the last - is marked changed, nothing outside it
    std::vector<std::u32string> base = {U"head", U"a", U"b", U"c", U"d", U"tail"};
    std::vector<std::u32string> current = {U"head", U"w", U"x", U"y", U"z", U"tail"};
    TR_ASSERT(t, Marks(base, current, 2) == ".MMMM.");
    return kTR_Pass;
}

// Any base and edit: one mark per current line, an unchanged line is unmarked only if the edit left it, and the
// number of added + changed lines is what was put in
DLL_EXPORT int test_linediff_sweep(ITesting *t) {
    for (size_t idxAt = 0; idxAt <= kBase.size(); idxAt++) {
        for (size_t numRemoved = 0; idxAt + numRemoved <= kBase.size(); numRemoved++) {
            for (size_t numInserted = 0; numInserted <= 3; numInserted++) {
                auto current = kBase;
                current.erase(current.begin() + idxAt, current.begin() + idxAt + numRemoved);
                for (size_t i = 0; i < numInserted; i++) {
                    current.insert(current.begin() + idxAt + i, U"new" + std::u32string(1, (char32_t)(U'0' + i)));
                }
                auto changes = LineDiff::Compute(Hashes(kBase), Hashes(current));
                TR_ASSERT(t, changes.marks.size() == current.size());
                size_t numMarked = 0;
                bool hasRemoval = false;
                for (size_t i = 0; i < current.size(); i++) {
                    auto mark = changes.marks[i];
                    bool isNew = (i >= idxAt) && (i < idxAt + numInserted);
                    TR_ASSERT(t, isNew == ((mark & (LineDiff::kAdded | LineDiff::kModified)) != 0));
                    numMarked += isNew ? 1 : 0;
                    hasRemoval = hasRemoval || ((mark & (LineDiff::kRemovedAbove | LineDiff::kRemovedBelow)) != 0);
                }
                TR_ASSERT(t, numMarked == numInserted);
                TR_ASSERT(t, hasRemoval == ((numRemoved > numInserted) && !current.empty()));
            }
        }
    }
    return kTR_Pass;
}

namespace {
    // The current text again from the base and the hunks - what a hunk list has to be able to do
    std::vector<uint64_t> Rebuild(const std::vector<uint64_t> &base, const std::vector<uint64_t> &current,
                                  const std::vector<LineDiff::Hunk> &hunks) {
        std::vector<uint64_t> out;
        size_t idxBase = 0;
        for (auto &hunk : hunks) {
            out.insert(out.end(), base.begin() + (long)idxBase, base.begin() + (long)hunk.baseStart);
            out.insert(out.end(), current.begin() + (long)hunk.currentStart,
                       current.begin() + (long)(hunk.currentStart + hunk.currentCount));
            idxBase = hunk.baseStart + hunk.baseCount;
        }
        out.insert(out.end(), base.begin() + (long)idxBase, base.end());
        return out;
    }

    // Hunks in order, not touching, the same number of equal lines between them on both sides, inside both texts
    bool IsWellFormed(const std::vector<LineDiff::Hunk> &hunks, size_t numBase, size_t numCurrent) {
        size_t baseEnd = 0;
        size_t currentEnd = 0;
        bool isFirst = true;
        for (auto &hunk : hunks) {
            if ((hunk.baseCount == 0) && (hunk.currentCount == 0)) {
                return false;
            }
            if ((hunk.baseStart < baseEnd) || (hunk.currentStart < currentEnd)) {
                return false;
            }
            if (!isFirst && (hunk.baseStart == baseEnd)) {
                return false;       // touches the one before - should have been one hunk
            }
            if ((hunk.baseStart - baseEnd) != (hunk.currentStart - currentEnd)) {
                return false;
            }
            baseEnd = hunk.baseStart + hunk.baseCount;
            currentEnd = hunk.currentStart + hunk.currentCount;
            isFirst = false;
        }
        return (baseEnd <= numBase) && (currentEnd <= numCurrent) && ((numBase - baseEnd) == (numCurrent - currentEnd));
    }
}

DLL_EXPORT int test_linediff_hunks(ITesting *t) {
    auto base = Hashes(kBase);
    TR_ASSERT(t, LineDiff::Hunks(base, base).empty());
    // 'c' changed
    auto hunks = LineDiff::Hunks(base, Hashes({U"a", U"b", U"C", U"d", U"e"}));
    TR_ASSERT(t, hunks.size() == 1);
    TR_ASSERT(t, (hunks[0] == LineDiff::Hunk{2, 1, 2, 1}));
    // two lines added after 'a', 'e' removed
    hunks = LineDiff::Hunks(base, Hashes({U"a", U"x", U"y", U"b", U"c", U"d"}));
    TR_ASSERT(t, hunks.size() == 2);
    TR_ASSERT(t, (hunks[0] == LineDiff::Hunk{1, 0, 1, 2}));
    TR_ASSERT(t, (hunks[1] == LineDiff::Hunk{4, 1, 6, 0}));
    // everything new
    hunks = LineDiff::Hunks({}, base);
    TR_ASSERT(t, hunks.size() == 1);
    TR_ASSERT(t, (hunks[0] == LineDiff::Hunk{0, 0, 0, 5}));
    return kTR_Pass;
}

// The safety property, over many small random edits: the hunks are well formed and rebuild the current text from the
// base; and they say no more than the marks do (the same lines marked)
DLL_EXPORT int test_linediff_hunks_rebuild(ITesting *t) {
    std::mt19937 random(67);
    const std::vector<std::u32string> words = {U"a", U"b", U"c", U"{", U"}", U""};
    auto randomText = [&](size_t maxLines) {
        std::vector<std::u32string> lines;
        auto numLines = random() % (maxLines + 1);
        for (size_t i = 0; i < numLines; i++) {
            lines.push_back(words[random() % words.size()]);
        }
        return lines;
    };
    for (int round = 0; round < 3000; round++) {
        auto base = Hashes(randomText(12));
        auto current = Hashes(randomText(12));
        auto hunks = LineDiff::Hunks(base, current);
        TR_ASSERT(t, IsWellFormed(hunks, base.size(), current.size()));
        TR_ASSERT(t, Rebuild(base, current, hunks) == current);
        auto marks = LineDiff::Compute(base, current).marks;
        for (size_t i = 0; i < current.size(); i++) {
            bool isInHunk = false;
            for (auto &hunk : hunks) {
                isInHunk = isInHunk || ((i >= hunk.currentStart) && (i < hunk.currentStart + hunk.currentCount));
            }
            TR_ASSERT(t, isInHunk == ((marks[i] & (LineDiff::kAdded | LineDiff::kModified)) != 0));
        }
    }
    return kTR_Pass;
}

// Past the limit the middle is one hunk - still well formed, still rebuilds
DLL_EXPORT int test_linediff_hunks_limit(ITesting *t) {
    std::vector<uint64_t> base;
    std::vector<uint64_t> current;
    for (uint64_t i = 0; i < 200; i++) {
        base.push_back(i);
        current.push_back((i % 2 == 0) ? i : 1000 + i);
    }
    base.push_back(7777);
    current.push_back(7777);
    auto hunks = LineDiff::Hunks(base, current, 10);
    TR_ASSERT(t, hunks.size() == 1);
    TR_ASSERT(t, (hunks[0] == LineDiff::Hunk{1, 199, 1, 199}));
    TR_ASSERT(t, Rebuild(base, current, hunks) == current);
    return kTR_Pass;
}

DLL_EXPORT int test_linediff_rows(ITesting *t) {
    auto base = Hashes(kBase);
    // 'b' became 'B' + 'B2', 'd' removed
    auto current = Hashes({U"a", U"B", U"B2", U"c", U"e"});
    auto rows = LineDiff::AlignedRows(LineDiff::Hunks(base, current), base.size(), current.size());
    std::string kinds;
    for (auto &row : rows) {
        kinds += (row.kind == LineDiff::kRow::kEqual) ? '=' : (row.kind == LineDiff::kRow::kChanged) ? '~' :
                 (row.kind == LineDiff::kRow::kRemoved) ? '-' : '+';
    }
    TR_ASSERT(t, kinds == "=~+=-=");
    TR_ASSERT(t, (rows[1].baseLine == 1) && (rows[1].currentLine == 1));
    TR_ASSERT(t, (rows[2].baseLine == LineDiff::kNoLine) && (rows[2].currentLine == 2));
    TR_ASSERT(t, (rows[4].baseLine == 3) && (rows[4].currentLine == LineDiff::kNoLine));
    return kTR_Pass;
}

// Every line of each side is on exactly one row, in order; an equal row's lines are the same text; a gap is only on a
// removed / added row
DLL_EXPORT int test_linediff_rows_everyline(ITesting *t) {
    std::mt19937 random(68);
    const std::vector<std::u32string> words = {U"a", U"b", U"c", U""};
    auto randomText = [&](size_t maxLines) {
        std::vector<std::u32string> lines;
        auto numLines = random() % (maxLines + 1);
        for (size_t i = 0; i < numLines; i++) {
            lines.push_back(words[random() % words.size()]);
        }
        return lines;
    };
    for (int round = 0; round < 2000; round++) {
        auto base = Hashes(randomText(10));
        auto current = Hashes(randomText(10));
        auto rows = LineDiff::AlignedRows(LineDiff::Hunks(base, current), base.size(), current.size());
        size_t nextBase = 0;
        size_t nextCurrent = 0;
        for (auto &row : rows) {
            bool hasBase = (row.baseLine != LineDiff::kNoLine);
            bool hasCurrent = (row.currentLine != LineDiff::kNoLine);
            TR_ASSERT(t, hasBase || hasCurrent);
            if (hasBase) {
                TR_ASSERT(t, row.baseLine == nextBase++);
            }
            if (hasCurrent) {
                TR_ASSERT(t, row.currentLine == nextCurrent++);
            }
            TR_ASSERT(t, (hasBase && hasCurrent) == ((row.kind == LineDiff::kRow::kEqual) || (row.kind == LineDiff::kRow::kChanged)));
            if (row.kind == LineDiff::kRow::kEqual) {
                TR_ASSERT(t, base[row.baseLine] == current[row.currentLine]);
            }
        }
        TR_ASSERT(t, (nextBase == base.size()) && (nextCurrent == current.size()));
    }
    return kTR_Pass;
}
