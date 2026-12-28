//
// DiffProjection (hitlist #68): the rows a side-by-side diff shows - long unchanged runs folded, context kept around each
// change - the hunks to step between, and what differs inside a changed line.
//
#include <testinterface.h>

#include <random>
#include <string>
#include <vector>

#include "Core/Diff/DiffProjection.h"
#include "Core/LineDiff.h"

using namespace gedit;
using kKind = DiffProjection::kKind;
using Span = DiffProjection::Span;

extern "C" {
    DLL_EXPORT int test_diffprojection(ITesting *t);
    DLL_EXPORT int test_diffprojection_all(ITesting *t);
    DLL_EXPORT int test_diffprojection_fold(ITesting *t);
    DLL_EXPORT int test_diffprojection_shortrun(ITesting *t);
    DLL_EXPORT int test_diffprojection_nochange(ITesting *t);
    DLL_EXPORT int test_diffprojection_everyline(ITesting *t);
    DLL_EXPORT int test_diffprojection_hunks(ITesting *t);
    DLL_EXPORT int test_diffprojection_currentline(ITesting *t);
    DLL_EXPORT int test_diffprojection_spans(ITesting *t);
}

namespace {
    std::vector<uint64_t> Numbers(size_t count, size_t from = 0) {
        std::vector<uint64_t> lines;
        for (size_t i = 0; i < count; i++) {
            lines.push_back(from + i);
        }
        return lines;
    }

    std::vector<DiffProjection::ViewRow> Project(const std::vector<uint64_t> &base, const std::vector<uint64_t> &current, size_t context) {
        auto rows = LineDiff::AlignedRows(LineDiff::Hunks(base, current), base.size(), current.size());
        return DiffProjection::Build(rows, context);
    }

    // '=' equal, '~' changed, '-' removed, '+' added, 'F<n>' folded
    std::string Shape(const std::vector<DiffProjection::ViewRow> &viewRows) {
        std::string out;
        for (auto &row : viewRows) {
            if (row.kind == kKind::kFold) {
                out += "F" + std::to_string(row.numFolded);
                continue;
            }
            out += (row.change == LineDiff::kRow::kEqual) ? '=' : (row.change == LineDiff::kRow::kChanged) ? '~' :
                   (row.change == LineDiff::kRow::kRemoved) ? '-' : '+';
        }
        return out;
    }
}

DLL_EXPORT int test_diffprojection(ITesting *t) {
    return kTR_Pass;
}

DLL_EXPORT int test_diffprojection_all(ITesting *t) {
    auto base = Numbers(30);
    auto current = base;
    current[10] = 1000;
    auto viewRows = Project(base, current, DiffProjection::kAllLines);
    TR_ASSERT(t, viewRows.size() == 30);
    TR_ASSERT(t, viewRows[10].change == LineDiff::kRow::kChanged);
    return kTR_Pass;
}

// One change in the middle of 100 lines: 3 lines each side, the rest folded
DLL_EXPORT int test_diffprojection_fold(ITesting *t) {
    auto base = Numbers(100);
    auto current = base;
    current[50] = 1000;
    auto viewRows = Project(base, current, 3);
    TR_ASSERT(t, Shape(viewRows) == "F47===~===F46");
    TR_ASSERT(t, viewRows[0].currentLine == 0);
    TR_ASSERT(t, viewRows.back().currentLine == 54);
    return kTR_Pass;
}

// Between two changes a gap shorter than a fold is worth is shown
DLL_EXPORT int test_diffprojection_shortrun(ITesting *t) {
    auto base = Numbers(40);
    auto current = base;
    current[10] = 1000;
    current[19] = 1001;      // 8 equal between: 3 + 2 + 3 - the 2 are shown, not a fold of 2
    TR_ASSERT(t, Shape(Project(base, current, 3)) == "F7===~========~===F17");
    current[19] = 19;
    current[30] = 1001;      // 19 equal between: 3 + 13 folded + 3
    TR_ASSERT(t, Shape(Project(base, current, 3)) == "F7===~===F13===~===F6");
    return kTR_Pass;
}

DLL_EXPORT int test_diffprojection_nochange(ITesting *t) {
    auto base = Numbers(20);
    TR_ASSERT(t, Shape(Project(base, base, 3)) == "F20");
    TR_ASSERT(t, Shape(Project(Numbers(2), Numbers(2), 3)) == "==");
    TR_ASSERT(t, Project({}, {}, 3).empty());
    return kTR_Pass;
}

// The safety property: every line of each side is on a row or in a fold, once; every change is shown
DLL_EXPORT int test_diffprojection_everyline(ITesting *t) {
    std::mt19937 random(68);
    for (int round = 0; round < 1500; round++) {
        std::vector<uint64_t> base;
        std::vector<uint64_t> current;
        auto numLines = random() % 60;
        for (size_t i = 0; i < numLines; i++) {
            auto line = random() % 1000;
            auto what = random() % 10;
            if (what != 0) {
                base.push_back(line);
            }
            if (what != 1) {
                current.push_back((what == 2) ? line + 5000 : line);
            }
        }
        auto rows = LineDiff::AlignedRows(LineDiff::Hunks(base, current), base.size(), current.size());
        size_t numChanges = 0;
        for (auto &row : rows) {
            numChanges += (row.kind != LineDiff::kRow::kEqual) ? 1 : 0;
        }
        for (size_t context : {(size_t)0, (size_t)1, (size_t)3, DiffProjection::kAllLines}) {
            auto viewRows = DiffProjection::Build(rows, context);
            size_t numBase = 0;
            size_t numCurrent = 0;
            size_t numShownChanges = 0;
            for (auto &row : viewRows) {
                if (row.kind == kKind::kFold) {
                    TR_ASSERT(t, row.numFolded >= DiffProjection::kMinFold);
                    numBase += row.numFolded;
                    numCurrent += row.numFolded;
                    continue;
                }
                numBase += (row.baseLine != LineDiff::kNoLine) ? 1 : 0;
                numCurrent += (row.currentLine != LineDiff::kNoLine) ? 1 : 0;
                numShownChanges += row.IsChange() ? 1 : 0;
            }
            TR_ASSERT(t, numBase == base.size());
            TR_ASSERT(t, numCurrent == current.size());
            TR_ASSERT(t, numShownChanges == numChanges);
        }
    }
    return kTR_Pass;
}

DLL_EXPORT int test_diffprojection_hunks(ITesting *t) {
    auto base = Numbers(40);
    auto current = base;
    current[10] = 1000;
    current[11] = 1001;
    current[30] = 1002;
    auto viewRows = Project(base, current, DiffProjection::kAllLines);
    auto starts = DiffProjection::HunkStarts(viewRows);
    TR_ASSERT(t, (starts.size() == 2) && (starts[0] == 10) && (starts[1] == 30));
    TR_ASSERT(t, DiffProjection::NextHunk(viewRows, 0) == 10);
    TR_ASSERT(t, DiffProjection::NextHunk(viewRows, 10) == 30);
    TR_ASSERT(t, DiffProjection::NextHunk(viewRows, 30) == DiffProjection::kNoRow);
    TR_ASSERT(t, DiffProjection::NextHunk(viewRows, DiffProjection::kNoRow) == 10);
    TR_ASSERT(t, DiffProjection::PreviousHunk(viewRows, 39) == 30);
    TR_ASSERT(t, DiffProjection::PreviousHunk(viewRows, 30) == 10);
    TR_ASSERT(t, DiffProjection::PreviousHunk(viewRows, 10) == DiffProjection::kNoRow);
    return kTR_Pass;
}

DLL_EXPORT int test_diffprojection_currentline(ITesting *t) {
    auto base = Numbers(100);
    auto current = base;
    current[50] = 1000;
    auto viewRows = Project(base, current, 3);      // F47 ===~=== F46
    TR_ASSERT(t, DiffProjection::RowOfCurrentLine(viewRows, 50) == 4);
    TR_ASSERT(t, DiffProjection::RowOfCurrentLine(viewRows, 10) == 0);       // in the first fold
    TR_ASSERT(t, DiffProjection::RowOfCurrentLine(viewRows, 99) == 8);       // in the last
    return kTR_Pass;
}

DLL_EXPORT int test_diffprojection_spans(ITesting *t) {
    std::vector<Span> base;
    std::vector<Span> current;
    DiffProjection::ChangedSpans(U"int x = 1;", U"int x = 2;", base, current);
    TR_ASSERT(t, (base.size() == 1) && (base[0] == Span{8, 9}));
    TR_ASSERT(t, (current.size() == 1) && (current[0] == Span{8, 9}));
    // An argument added: nothing went from the base
    DiffProjection::ChangedSpans(U"foo(a, b);", U"foo(a, b, c);", base, current);
    TR_ASSERT(t, base.empty());
    TR_ASSERT(t, (current.size() == 1) && (current[0] == Span{8, 11}));
    // Two places far apart: two spans
    DiffProjection::ChangedSpans(U"alpha = compute(first, beta, gamma, 10);", U"alpha = compute(second, beta, gamma, 20);", base, current);
    TR_ASSERT(t, current.size() == 2);
    // A rewrite: all of both
    DiffProjection::ChangedSpans(U"return value;", U"throw std::runtime_error(x);", base, current);
    TR_ASSERT(t, (base.size() == 1) && (base[0] == Span{0, 13}));
    TR_ASSERT(t, (current.size() == 1) && (current[0] == Span{0, 28}));
    DiffProjection::ChangedSpans(U"", U"new", base, current);
    TR_ASSERT(t, base.empty() && (current.size() == 1));
    return kTR_Pass;
}
