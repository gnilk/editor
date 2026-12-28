//
// DiffProjection - see DiffProjection.h
//
#include <algorithm>

#include "DiffProjection.h"

using namespace gedit;

namespace {
    // Spans closer than this are one - 'a.b(c)' -> 'x.y(z)' reads as one change, not three
    constexpr size_t kJoinGap = 2;
    // Past this many character edits a pair is simply all changed
    constexpr size_t kMaxCharEdits = 200;

    void AddSpan(std::vector<DiffProjection::Span> &spans, size_t start, size_t end) {
        if (start >= end) {
            return;
        }
        if (!spans.empty() && (start <= spans.back().end + kJoinGap)) {
            spans.back().end = std::max(spans.back().end, end);
            return;
        }
        spans.push_back({start, end});
    }

    void AllChanged(const std::u32string &base, const std::u32string &current,
                    std::vector<DiffProjection::Span> &outBase, std::vector<DiffProjection::Span> &outCurrent) {
        outBase.clear();
        outCurrent.clear();
        if (!base.empty()) {
            outBase.push_back({0, base.size()});
        }
        if (!current.empty()) {
            outCurrent.push_back({0, current.size()});
        }
    }
}

std::vector<DiffProjection::ViewRow> DiffProjection::Build(const std::vector<LineDiff::Row> &rows, size_t context) {
    std::vector<ViewRow> viewRows;
    auto asViewRow = [](const LineDiff::Row &row) {
        ViewRow viewRow;
        viewRow.change = row.kind;
        viewRow.baseLine = row.baseLine;
        viewRow.currentLine = row.currentLine;
        return viewRow;
    };
    if (context == kAllLines) {
        for (auto &row : rows) {
            viewRows.push_back(asViewRow(row));
        }
        return viewRows;
    }
    // How far each row is from the nearest change, both ways
    const size_t far = SIZE_MAX / 2;
    std::vector<size_t> distance(rows.size(), far);
    size_t last = far;
    for (size_t i = 0; i < rows.size(); i++) {
        if (rows[i].kind != LineDiff::kRow::kEqual) {
            last = i;
        }
        if (last != far) {
            distance[i] = i - last;
        }
    }
    last = far;
    for (size_t i = rows.size(); i-- > 0;) {
        if (rows[i].kind != LineDiff::kRow::kEqual) {
            last = i;
        }
        if (last != far) {
            distance[i] = std::min(distance[i], last - i);
        }
    }

    size_t idx = 0;
    while (idx < rows.size()) {
        if (distance[idx] <= context) {
            viewRows.push_back(asViewRow(rows[idx]));
            idx++;
            continue;
        }
        // A run of equal rows out of reach of any change
        size_t end = idx;
        while ((end < rows.size()) && (distance[end] > context)) {
            end++;
        }
        if (end - idx < kMinFold) {
            for (size_t i = idx; i < end; i++) {
                viewRows.push_back(asViewRow(rows[i]));
            }
        } else {
            ViewRow fold;
            fold.kind = kKind::kFold;
            fold.numFolded = end - idx;
            // The lines it stands for start here - for a view that wants to name them
            fold.baseLine = rows[idx].baseLine;
            fold.currentLine = rows[idx].currentLine;
            viewRows.push_back(fold);
        }
        idx = end;
    }
    return viewRows;
}

std::vector<size_t> DiffProjection::HunkStarts(const std::vector<ViewRow> &viewRows) {
    std::vector<size_t> starts;
    bool isInHunk = false;
    for (size_t i = 0; i < viewRows.size(); i++) {
        bool isChange = viewRows[i].IsChange();
        if (isChange && !isInHunk) {
            starts.push_back(i);
        }
        isInHunk = isChange;
    }
    return starts;
}

size_t DiffProjection::NextHunk(const std::vector<ViewRow> &viewRows, size_t idxRow) {
    for (auto start : HunkStarts(viewRows)) {
        if ((idxRow == kNoRow) || (start > idxRow)) {
            return start;
        }
    }
    return kNoRow;
}

size_t DiffProjection::PreviousHunk(const std::vector<ViewRow> &viewRows, size_t idxRow) {
    auto starts = HunkStarts(viewRows);
    for (size_t i = starts.size(); i-- > 0;) {
        if (starts[i] < idxRow) {
            return starts[i];
        }
    }
    return kNoRow;
}

size_t DiffProjection::RowOfCurrentLine(const std::vector<ViewRow> &viewRows, size_t idxLine) {
    size_t best = 0;
    for (size_t i = 0; i < viewRows.size(); i++) {
        auto &row = viewRows[i];
        if (row.currentLine == LineDiff::kNoLine) {
            continue;
        }
        if (row.currentLine > idxLine) {
            break;
        }
        best = i;
        if ((row.kind == kKind::kLine) && (row.currentLine == idxLine)) {
            return i;
        }
    }
    return best;
}

void DiffProjection::ChangedSpans(const std::u32string &base, const std::u32string &current,
                                  std::vector<Span> &outBase, std::vector<Span> &outCurrent) {
    outBase.clear();
    outCurrent.clear();
    std::vector<uint64_t> a(base.begin(), base.end());
    std::vector<uint64_t> b(current.begin(), current.end());
    auto hunks = LineDiff::Hunks(a, b, kMaxCharEdits);
    // What both keep, against the longer one: too little and the pair is a rewrite, all of it changed
    size_t numChanged = 0;
    for (auto &hunk : hunks) {
        numChanged += hunk.baseCount;
    }
    size_t numKept = base.size() - std::min(base.size(), numChanged);
    if ((numKept * 3) < std::max(base.size(), current.size())) {
        AllChanged(base, current, outBase, outCurrent);
        return;
    }
    for (auto &hunk : hunks) {
        AddSpan(outBase, hunk.baseStart, hunk.baseStart + hunk.baseCount);
        AddSpan(outCurrent, hunk.currentStart, hunk.currentStart + hunk.currentCount);
    }
}
