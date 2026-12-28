//
// DiffView (hitlist #68 step 3): the layout with room for the joining shapes, the joints themselves (which rows each
// change spans on each side, a change scrolled half out), and the '.diff LIST' list's filter.
//
#include <testinterface.h>

#include <string>
#include <vector>

#include "Core/Diff/DiffProjection.h"
#include "Core/Editor/Modals/CommitListModal.h"
#include "Core/Editor/Views/DiffView.h"
#include "Core/LineDiff.h"

using namespace gedit;
using Joint = DiffView::Joint;

extern "C" {
    DLL_EXPORT int test_diffview(ITesting *t);
    DLL_EXPORT int test_diffview_layout(ITesting *t);
    DLL_EXPORT int test_diffview_joints(ITesting *t);
    DLL_EXPORT int test_diffview_joints_scrolled(ITesting *t);
    DLL_EXPORT int test_diffview_commitfilter(ITesting *t);
}

namespace {
    std::vector<DiffProjection::ViewRow> Rows(std::vector<uint64_t> base, std::vector<uint64_t> current) {
        auto rows = LineDiff::AlignedRows(LineDiff::Hunks(base, current), base.size(), current.size());
        return DiffProjection::Build(rows, DiffProjection::kAllLines);
    }
}

DLL_EXPORT int test_diffview(ITesting *t) {
    return kTR_Pass;
}

// Both panes and what is between them fill the width, in cells (a mark) and with pixels (room for the shapes)
DLL_EXPORT int test_diffview_layout(ITesting *t) {
    for (int separatorWidth : {DiffView::kSeparatorCells, DiffView::kSeparatorPixelCells}) {
        for (int width : {0, 1, 3, 9, 80, 81, 200}) {
            DiffView::PaneLayout left;
            DiffView::PaneLayout right;
            int separator = -1;
            DiffView::Layout(width, 1234, separatorWidth, left, right, separator);
            TR_ASSERT(t, (left.x == 0) && (separator == left.width));
            TR_ASSERT(t, (left.width >= 0) && (right.width >= 0));
            TR_ASSERT(t, right.x + right.width == std::max(width, right.x));
            TR_ASSERT(t, (left.numberWidth <= left.width) && (right.numberWidth <= right.width));
            if (width >= 80) {
                TR_ASSERT(t, right.x - separator == separatorWidth);
                TR_ASSERT(t, left.numberWidth == 5);        // '1234' and a space
            }
        }
    }
    return kTR_Pass;
}

// One joint per run of changed rows: base lines on the left, new lines on the right
DLL_EXPORT int test_diffview_joints(ITesting *t) {
    // 0..9; 2 removed, 5 -> 50 + 51 (one changed, one added), 8 -> nothing new before 9: 90 added
    auto rows = Rows({0, 1, 2, 3, 4, 5, 6, 7, 8, 9}, {0, 1, 3, 4, 50, 51, 6, 7, 8, 90, 9});
    auto joints = DiffView::Joints(rows, 0, 40);
    TR_ASSERT(t, joints.size() == 3);
    TR_ASSERT(t, (joints[0].y == 2) && (joints[0].leftRows == 1) && (joints[0].rightRows == 0));
    TR_ASSERT(t, (joints[1].leftRows == 1) && (joints[1].rightRows == 2));
    TR_ASSERT(t, (joints[2].leftRows == 0) && (joints[2].rightRows == 1));
    // Each joint starts on a changed row
    for (auto &joint : joints) {
        TR_ASSERT(t, rows[(size_t)joint.y].IsChange());
    }
    TR_ASSERT(t, DiffView::Joints(Rows({1, 2}, {1, 2}), 0, 40).empty());
    return kTR_Pass;
}

// A change scrolled half out of view is still joined (from above the top); one wholly out of view isn't
DLL_EXPORT int test_diffview_joints_scrolled(ITesting *t) {
    std::vector<uint64_t> base;
    std::vector<uint64_t> current;
    for (uint64_t i = 0; i < 100; i++) {
        base.push_back(i);
        current.push_back(((i >= 20) && (i < 30)) ? 1000 + i : i);     // rows 20..29 changed
    }
    auto rows = Rows(base, current);
    auto halfOut = DiffView::Joints(rows, 25, 10);
    TR_ASSERT(t, halfOut.size() == 1);
    TR_ASSERT(t, (halfOut[0].y == -5) && (halfOut[0].leftRows == 10) && (halfOut[0].rightRows == 10));
    TR_ASSERT(t, DiffView::Joints(rows, 30, 10).empty());
    TR_ASSERT(t, DiffView::Joints(rows, 0, 20).empty());
    TR_ASSERT(t, DiffView::Joints(rows, 0, 21).size() == 1);
    return kTR_Pass;
}

DLL_EXPORT int test_diffview_commitfilter(ITesting *t) {
    std::vector<GitRevision::Commit> commits = {
            {"aaaa1111", "aaaa111", "2026-12-28", "hitlist #68: the diff view"},
            {"bbbb2222", "bbbb222", "2026-12-27", "Merge feature/line-diff"},
            {"cccc3333", "cccc333", "2026-11-02", "Fix the DIFF of a binary"},
    };
    TR_ASSERT(t, CommitListModal::Filter(commits, U"").size() == 3);
    auto byWord = CommitListModal::Filter(commits, U"diff");
    TR_ASSERT(t, byWord.size() == 3);
    auto twoWords = CommitListModal::Filter(commits, U"view #68");
    TR_ASSERT(t, (twoWords.size() == 1) && (twoWords[0] == 0));
    auto byHash = CommitListModal::Filter(commits, U"bbbb2");
    TR_ASSERT(t, (byHash.size() == 1) && (byHash[0] == 1));
    auto byDate = CommitListModal::Filter(commits, U"2026-11");
    TR_ASSERT(t, (byDate.size() == 1) && (byDate[0] == 2));
    TR_ASSERT(t, CommitListModal::Filter(commits, U"nothing like it").empty());
    return kTR_Pass;
}
