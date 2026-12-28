//
// DiffView - see DiffView.h
//
#include <algorithm>

#include "Core/ActionHelper.h"
#include "Core/Config/Config.h"
#include "Core/Editor.h"
#include "Core/KeyMapping.h"
#include "Core/RuntimeConfig.h"
#include "Core/UnicodeHelper.h"
#include "DiffView.h"

using namespace gedit;

static const std::string cfgSectionName = "diffview";

namespace {
    ColorRGBA Blend(const ColorRGBA &from, const ColorRGBA &to, float amount) {
        return ColorRGBA::FromRGBA(from.R() + (to.R() - from.R()) * amount, from.G() + (to.G() - from.G()) * amount,
                                   from.B() + (to.B() - from.B()) * amount, 1.0f);
    }

    bool IsSameColour(const ColorRGBA &a, const ColorRGBA &b) {
        return (a.R() == b.R()) && (a.G() == b.G()) && (a.B() == b.B()) && (a.A() == b.A());
    }

    bool IsInSpans(const std::vector<DiffProjection::Span> &spans, size_t idxChar) {
        return std::any_of(spans.begin(), spans.end(), [idxChar](const DiffProjection::Span &span) {
            return (idxChar >= span.start) && (idxChar < span.end);
        });
    }

    int Digits(size_t value) {
        int digits = 1;
        while (value >= 10) {
            value /= 10;
            digits++;
        }
        return digits;
    }

    std::u32string LineText(TextBuffer *buffer, size_t idxLine) {
        if ((buffer == nullptr) || (idxLine == LineDiff::kNoLine) || (idxLine >= buffer->NumLines())) {
            return {};
        }
        auto line = buffer->LineAt(idxLine);
        line->Lock();
        auto text = line->Buffer();
        line->Release();
        return text;
    }
}

void DiffView::InitView() {
    auto screen = RuntimeConfig::Instance().GetScreen();
    if (viewRect.IsEmpty()) {
        viewRect = screen->Dimensions();
    }
    window = screen->CreateWindow(viewRect, WindowBase::kWin_Visible, WindowBase::kWinDeco_None);
    window->SetCaption("DiffView");
    SetDocument(Editor::Instance().GetActiveDocument());
}

void DiffView::ReInitView() {
    auto screen = RuntimeConfig::Instance().GetScreen();
    if (viewRect.IsEmpty()) {
        viewRect = screen->Dimensions();
    }
    window = screen->UpdateWindow(window, viewRect, WindowBase::kWin_Visible, WindowBase::kWinDeco_None);
    SetDocument(Editor::Instance().GetActiveDocument());
}

// Another document starts at its first change; the same one is shown again with its edits since
void DiffView::SetDocument(Document::Ref newDocument) {
    if (newDocument != document) {
        diff = nullptr;
        topRow = 0;
        cursorRow = 0;
        leftColumn = 0;
        isPlaced = false;
    } else if (diff != nullptr) {
        diff->MarkStale();
    }
    document = newDocument;
}

std::string DiffView::KeymapName() const {
    return Config::Instance()[cfgSectionName].GetStr("keymap", "diffview_keymap");
}

void DiffView::OnActivate(bool isActivated) {
    if (isActivated) {
        Editor::Instance().SetViewKeyMapping(KeymapName());
    }
}

// A diff of the document against its base - a new one when either changed ('.diff bp' while it is shown)
void DiffView::EnsureDiff() {
    if ((document == nullptr) || (document->GetTextBuffer() == nullptr)) {
        diff = nullptr;
        return;
    }
    if ((diff != nullptr) && (diff->GetDocument() == document) && (diff->Base() == document->GetDiffBase())) {
        return;
    }
    diff = DocumentDiff::Create(document, document->GetDiffBase());
    diff->SetContext((size_t)std::max(0, Config::Instance()["diff"].GetInt("context", (int)DocumentDiff::kDefaultContext)));
    isPlaced = false;
    topRow = 0;
    cursorRow = 0;
    diff->Start([this]() {
        InvalidateAll();
        Editor::Instance().TriggerUIRedraw();
    });
}

std::pair<std::u32string, std::u32string> DiffView::GetStatusBarInfo() {
    if ((diff == nullptr) || (diff->State() != DocumentDiff::kState::kReady)) {
        return {U"diff", {}};
    }
    auto counts = diff->GetCounts();
    auto text = "+" + std::to_string(counts.added + counts.changed) + " -" + std::to_string(counts.removed + counts.changed) +
                "  " + std::to_string(counts.hunks) + ((counts.hunks == 1) ? " change" : " changes");
    return {UnicodeHelper::utf8to32("vs " + diff->Label()), UnicodeHelper::utf8to32(text)};
}

int DiffView::BodyHeight() {
    if (window == nullptr) {
        return 1;
    }
    return std::max(1, window->GetContentDC().GetRect().Height() - 1);
}

bool DiffView::OnAction(const EditorAction &kpAction) {
    EnsureDiff();
    auto numRows = (diff != nullptr) ? diff->Rows().size() : 0;
    auto lastRow = (numRows > 0) ? numRows - 1 : 0;
    auto page = (size_t)std::max(1, BodyHeight() - 1);
    bool isHandled = true;
    switch (kpAction.uiAction) {
        case kUIAction::kUIActionLineDown:
            MoveCursorTo(std::min(cursorRow + 1, lastRow), false);
            break;
        case kUIAction::kUIActionLineUp:
            MoveCursorTo((cursorRow > 0) ? cursorRow - 1 : 0, false);
            break;
        case kUIAction::kUIActionPageDown:
            topRow = std::min(topRow + page, lastRow);
            MoveCursorTo(std::min(cursorRow + page, lastRow), false);
            break;
        case kUIAction::kUIActionPageUp:
            topRow = (topRow > page) ? topRow - page : 0;
            MoveCursorTo((cursorRow > page) ? cursorRow - page : 0, false);
            break;
        case kUIAction::kUIActionBufferStart:
            MoveCursorTo(0, false);
            break;
        case kUIAction::kUIActionBufferEnd:
            MoveCursorTo(lastRow, false);
            break;
        case kUIAction::kUIActionLineRight:
            leftColumn += 8;
            break;
        case kUIAction::kUIActionLineLeft:
            leftColumn = std::max(0, leftColumn - 8);
            break;
        case kUIAction::kUIActionLineHome:
            leftColumn = 0;
            break;
        case kUIAction::kUIActionCommitLine:
            OpenTextAtCursor();
            return true;
        default:
            isHandled = false;
            break;
    }
    if (!isHandled) {
        isHandled = true;
        switch (kpAction.action) {
            case kAction::kActionDiffNextHunk: {
                auto next = (diff != nullptr) ? DiffProjection::NextHunk(diff->Rows(), cursorRow) : DiffProjection::kNoRow;
                if (next == DiffProjection::kNoRow) {
                    Editor::Instance().ShowStatusMessage(U"No change after this one");
                } else {
                    MoveCursorTo(next, true);
                }
                break;
            }
            case kAction::kActionDiffPreviousHunk: {
                auto previous = (diff != nullptr) ? DiffProjection::PreviousHunk(diff->Rows(), cursorRow) : DiffProjection::kNoRow;
                if (previous == DiffProjection::kNoRow) {
                    Editor::Instance().ShowStatusMessage(U"No change before this one");
                } else {
                    MoveCursorTo(previous, true);
                }
                break;
            }
            case kAction::kActionDiffToggleContext:
                ToggleContext();
                break;
            default:
                isHandled = false;
                break;
        }
    }
    if (isHandled) {
        InvalidateAll();
        return true;
    }
    return ViewBase::OnAction(kpAction);
}

bool DiffView::OnMouseEvent(const MouseEvent &mouseEvent) {
    if ((diff == nullptr) || diff->Rows().empty()) {
        return false;
    }
    auto lastRow = diff->Rows().size() - 1;
    if (mouseEvent.kind == MouseEvent::kMouseEventKind_Wheel) {
        auto steps = (size_t)(std::abs(mouseEvent.wheelDelta) * 3);
        if (mouseEvent.wheelDelta > 0) {
            topRow = (topRow > steps) ? topRow - steps : 0;
        } else {
            topRow = std::min(topRow + steps, lastRow);
        }
        InvalidateAll();
        return true;
    }
    if ((mouseEvent.kind == MouseEvent::kMouseEventKind_Press) && (mouseEvent.y >= 1)) {
        auto row = topRow + (size_t)(mouseEvent.y - 1);
        if (row <= lastRow) {
            cursorRow = row;
            if (mouseEvent.clicks >= 2) {
                OpenTextAtCursor();
            }
            InvalidateAll();
        }
        return true;
    }
    return false;
}

// 'isHunk': a change is put a third of the way down, so what comes before it shows too
void DiffView::MoveCursorTo(size_t row, bool isHunk) {
    cursorRow = row;
    if (isHunk) {
        auto third = (size_t)(BodyHeight() / 3);
        topRow = (row > third) ? row - third : 0;
        return;
    }
    ScrollToCursor();
}

void DiffView::ScrollToCursor() {
    auto height = (size_t)BodyHeight();
    if (cursorRow < topRow) {
        topRow = cursorRow;
    } else if (cursorRow >= topRow + height) {
        topRow = cursorRow - height + 1;
    }
}

// The same line stays under the cursor
void DiffView::ToggleContext() {
    if (diff == nullptr) {
        return;
    }
    auto &rows = diff->Rows();
    size_t idxLine = 0;
    if (cursorRow < rows.size()) {
        idxLine = (rows[cursorRow].currentLine != LineDiff::kNoLine) ? rows[cursorRow].currentLine : 0;
    }
    bool isAll = (diff->Context() == DiffProjection::kAllLines);
    diff->SetContext(isAll ? (size_t)std::max(0, Config::Instance()["diff"].GetInt("context", (int)DocumentDiff::kDefaultContext))
                           : DiffProjection::kAllLines);
    cursorRow = DiffProjection::RowOfCurrentLine(diff->Rows(), idxLine);
    auto third = (size_t)(BodyHeight() / 3);
    topRow = (cursorRow > third) ? cursorRow - third : 0;
    Editor::Instance().ShowStatusMessage(isAll ? U"The changes, a few lines around each" : U"The whole file");
}

// The text, at the line under the cursor (a removed line: the line after it)
void DiffView::OpenTextAtCursor() {
    if ((diff == nullptr) || (document == nullptr)) {
        return;
    }
    auto &rows = diff->Rows();
    size_t idxLine = LineDiff::kNoLine;
    for (size_t row = cursorRow; (row < rows.size()) && (idxLine == LineDiff::kNoLine); row++) {
        idxLine = rows[row].currentLine;
    }
    if (idxLine == LineDiff::kNoLine) {
        idxLine = (document->GetTextBuffer()->NumLines() > 0) ? document->GetTextBuffer()->NumLines() - 1 : 0;
    }
    EditorAction textMode;
    textMode.action = kAction::kActionViewModeText;
    if (parentView != nullptr) {
        parentView->OnAction(textMode);
    }
    ActionHelper::GotoLine(document, idxLine + 1);
}

void DiffView::Layout(int width, size_t numLines, int separatorWidth, PaneLayout &left, PaneLayout &right, int &separator) {
    separatorWidth = std::clamp(separatorWidth, 0, std::max(0, width));
    int numberWidth = std::max(4, Digits(std::max<size_t>(numLines, 1)) + 1);
    int paneWidth = std::max(0, (width - separatorWidth) / 2);
    left = {0, paneWidth, std::min(numberWidth, paneWidth)};
    separator = paneWidth;
    right = {paneWidth + separatorWidth, std::max(0, width - paneWidth - separatorWidth), 0};
    right.numberWidth = std::min(numberWidth, right.width);
}

std::vector<DiffView::Joint> DiffView::Joints(const std::vector<DiffProjection::ViewRow> &rows, size_t topRow, int height) {
    std::vector<Joint> joints;
    size_t end = topRow + (size_t)std::max(0, height);
    size_t idx = 0;
    while (idx < rows.size()) {
        if (!rows[idx].IsChange()) {
            idx++;
            continue;
        }
        auto start = idx;
        Joint joint;
        while ((idx < rows.size()) && rows[idx].IsChange()) {
            joint.leftRows += (rows[idx].baseLine != LineDiff::kNoLine) ? 1 : 0;
            joint.rightRows += (rows[idx].currentLine != LineDiff::kNoLine) ? 1 : 0;
            idx++;
        }
        // Seen at all: a row of it in the body
        if ((idx > topRow) && (start < end)) {
            joint.y = (int)((long)start - (long)topRow);
            joints.push_back(joint);
        }
    }
    return joints;
}

std::vector<DiffView::Cell> DiffView::LineCells(Line &line, int tabSize, int leftColumn, int width, const ColorRGBA &defaultFg,
                                                const ColorRGBA &rowBg, const std::vector<DiffProjection::Span> &spans,
                                                const ColorRGBA &spanBg) {
    std::vector<Cell> cells;
    if (width <= 0) {
        return cells;
    }
    int ts = std::max(1, tabSize);
    int column = 0;
    size_t idxChar = 0;
    auto put = [&](char32_t ch, const ColorRGBA &fg, kTextAttributes attributes) {
        auto bg = IsInSpans(spans, idxChar) ? spanBg : rowBg;
        int count = (ch == U'\t') ? ts - (column % ts) : 1;
        for (int i = 0; i < count; i++) {
            if ((column >= leftColumn) && (column < leftColumn + width)) {
                cells.push_back({(ch == U'\t') ? U' ' : ch, fg, bg, attributes});
            }
            column++;
        }
        idxChar++;
    };
    if (line.Attributes().empty()) {
        for (auto ch : line.Buffer()) {
            put(ch, defaultFg, kTextAttributes::kNormal);
        }
    } else {
        line.IterateWithAttributes([&](const Line::LineAttribIterator &itAttrib, std::u32string &chunk) {
            for (auto ch : chunk) {
                put(ch, itAttrib->foregroundColor, itAttrib->textAttributes);
            }
        });
    }
    while ((int)cells.size() < width) {
        cells.push_back({U' ', defaultFg, rowBg, kTextAttributes::kNormal});
    }
    return cells;
}

DiffView::Colours DiffView::CurrentColours() {
    auto theme = Editor::Instance().GetTheme();
    auto &content = theme->GetContentColors();
    auto &ui = theme->GetUIColors();
    auto pick = [&ui](std::initializer_list<const char *> keys, const ColorRGBA &fallback) {
        for (auto key : keys) {
            if (ui.HasColor(key)) {
                return ui[key];
            }
        }
        return fallback;
    };
    Colours colours;
    colours.foreground = content["foreground"];
    colours.background = content["background"];
    colours.dim = pick({"tree_dimmed"}, Blend(colours.background, colours.foreground, 0.5f));
    colours.gutterForeground = pick({"gutter_foreground"}, colours.dim);
    colours.gutterBackground = pick({"gutter_background"}, colours.background);
    colours.added = pick({"diff_added", "gutter_added", "tree_added"}, ColorRGBA::FromRGB(90, 190, 90));
    colours.removed = pick({"diff_removed", "gutter_deleted", "tree_deleted"}, ColorRGBA::FromRGB(220, 90, 90));
    colours.modified = pick({"diff_modified", "gutter_modified"}, Blend(colours.added, colours.removed, 0.5f));
    colours.addedRow = Blend(colours.background, colours.added, 0.16f);
    colours.addedSpan = Blend(colours.background, colours.added, 0.38f);
    colours.removedRow = Blend(colours.background, colours.removed, 0.16f);
    colours.removedSpan = Blend(colours.background, colours.removed, 0.38f);
    colours.gap = Blend(colours.background, colours.foreground, 0.04f);
    colours.cursor = Blend(colours.background, colours.foreground, 0.14f);
    return colours;
}

void DiffView::DrawViewContents() {
    auto &dc = window->GetContentDC();
    auto colours = CurrentColours();
    dc.SetColor(colours.foreground, colours.background);
    dc.Clear();
    // Always the file in front - never one closed since this view was set up
    auto active = Editor::Instance().GetActiveDocument();
    if (active != document) {
        SetDocument(active);
    }
    EnsureDiff();
    if (diff == nullptr) {
        DrawMessage(dc, colours, U"Nothing to diff - not a text file");
        return;
    }
    auto width = dc.GetRect().Width();
    DrawHeader(dc, colours, width);
    if (diff->State() == DocumentDiff::kState::kLoading) {
        DrawMessage(dc, colours, U"Looking up " + UnicodeHelper::utf8to32(diff->Base()) + U" ...");
        return;
    }
    if (diff->State() == DocumentDiff::kState::kFailed) {
        DrawMessage(dc, colours, U"No diff against " + UnicodeHelper::utf8to32(diff->Base()) + U": " +
                                 UnicodeHelper::utf8to32(diff->Problem()));
        return;
    }
    auto &rows = diff->Rows();
    if (!isPlaced) {
        auto first = DiffProjection::NextHunk(rows, DiffProjection::kNoRow);
        MoveCursorTo((first != DiffProjection::kNoRow) ? first : 0, true);
        isPlaced = true;
    }
    if (!rows.empty()) {
        cursorRow = std::min(cursorRow, rows.size() - 1);
        topRow = std::min(topRow, rows.size() - 1);
    }
    auto numLines = std::max(document->GetTextBuffer()->NumLines(), diff->BaseBuffer()->NumLines());
    // With pixels the changes are joined by shapes between the panes - room for them; in cells, a mark per row
    bool hasPixels = !dc.PixelExtent().IsEmpty();
    int separatorWidth = hasPixels ? kSeparatorPixelCells : kSeparatorCells;
    PaneLayout left;
    PaneLayout right;
    int separator = 0;
    Layout(width, numLines, separatorWidth, left, right, separator);
    int height = BodyHeight();
    for (int y = 0; y < height; y++) {
        auto idxRow = topRow + (size_t)y;
        if (idxRow >= rows.size()) {
            break;
        }
        DrawRow(dc, colours, y + 1, idxRow, left, right, separator, separatorWidth);
    }
    if (hasPixels) {
        DrawJoints(dc, colours, separator, separatorWidth);
    }
    if (rows.empty()) {
        DrawMessage(dc, colours, U"Both are empty");
    }
}

void DiffView::DrawHeader(const DrawContext &dc, const Colours &colours, int width) {
    std::u32string left = U" " + UnicodeHelper::utf8to32(diff->Label());
    std::u32string right = U" now";
    if (document->IsModified()) {
        right += U" - with unsaved changes";
    }
    PaneLayout leftPane;
    PaneLayout rightPane;
    int separator = 0;
    Layout(width, 1, dc.PixelExtent().IsEmpty() ? kSeparatorCells : kSeparatorPixelCells, leftPane, rightPane, separator);
    dc.SetColor(colours.gutterForeground, colours.gutterBackground);
    dc.DrawStringAt(0, 0, std::u32string((size_t)std::max(0, width), U' '));
    dc.DrawStringAt(leftPane.x, 0, left.substr(0, (size_t)leftPane.width));
    dc.DrawStringAt(rightPane.x, 0, right.substr(0, (size_t)rightPane.width));
}

void DiffView::DrawRow(const DrawContext &dc, const Colours &colours, int y, size_t idxRow, const PaneLayout &left,
                       const PaneLayout &right, int separator, int separatorWidth) {
    auto &row = diff->Rows()[idxRow];
    bool isCursor = (idxRow == cursorRow);
    if (row.kind == DiffProjection::kKind::kFold) {
        auto text = U"⋯ " + UnicodeHelper::utf8to32(std::to_string(row.numFolded)) + U" unchanged lines (C: the whole file) ⋯";
        auto width = left.width + separatorWidth + right.width;
        auto pad = std::max(0, (width - (int)text.size()) / 2);
        dc.SetColor(colours.dim, isCursor ? colours.cursor : colours.gap);
        dc.DrawStringAt(0, y, std::u32string((size_t)width, U' '));
        dc.DrawStringAt(pad, y, text.substr(0, (size_t)width));
        return;
    }
    auto baseBuffer = diff->BaseBuffer().get();
    auto currentBuffer = document->GetTextBuffer().get();
    std::vector<DiffProjection::Span> baseSpans;
    std::vector<DiffProjection::Span> currentSpans;
    if (row.change == LineDiff::kRow::kChanged) {
        DiffProjection::ChangedSpans(LineText(baseBuffer, row.baseLine), LineText(currentBuffer, row.currentLine), baseSpans, currentSpans);
    }
    bool isChange = row.IsChange();
    auto leftBg = isChange ? colours.removedRow : colours.background;
    auto rightBg = isChange ? colours.addedRow : colours.background;
    DrawPane(dc, colours, y, left, baseBuffer, row.baseLine, leftBg, baseSpans, colours.removedSpan, isCursor);
    DrawPane(dc, colours, y, right, currentBuffer, row.currentLine, rightBg, currentSpans, colours.addedSpan, isCursor);
    if (separatorWidth != kSeparatorCells) {
        // The shapes go here (DrawJoints) - the cursor's row is in the line numbers
        dc.SetColor(colours.dim, colours.background);
        dc.DrawStringAt(separator, y, std::u32string((size_t)separatorWidth, U' '));
        return;
    }

    // Between the panes: which way the change goes, the cursor's row marked
    auto mark = U"│";
    auto markColour = colours.dim;
    switch (row.change) {
        case LineDiff::kRow::kAdded:
            mark = U">";
            markColour = colours.added;
            break;
        case LineDiff::kRow::kRemoved:
            mark = U"<";
            markColour = colours.removed;
            break;
        case LineDiff::kRow::kChanged:
            mark = U"≠";
            markColour = colours.added;
            break;
        default:
            break;
    }
    dc.SetColor(markColour, isCursor ? colours.cursor : colours.background);
    dc.DrawStringAt(separator, y, isCursor && !isChange ? std::u32string(U"▸") : std::u32string(mark));
}

void DiffView::DrawPane(const DrawContext &dc, const Colours &colours, int y, const PaneLayout &pane, TextBuffer *buffer,
                        size_t idxLine, const ColorRGBA &rowBg, const std::vector<DiffProjection::Span> &spans,
                        const ColorRGBA &spanBg, bool isCursor) {
    if (pane.width <= 0) {
        return;
    }
    bool hasLine = (buffer != nullptr) && (idxLine != LineDiff::kNoLine) && (idxLine < buffer->NumLines());
    if (!hasLine) {
        // A gap: the other side has lines here (the cursor's row: its number column marked still)
        dc.SetColor(colours.dim, colours.gap);
        dc.DrawStringAt(pane.x, y, std::u32string((size_t)pane.width, U' '));
        if (isCursor) {
            dc.SetColor(colours.foreground, colours.cursor);
            dc.DrawStringAt(pane.x, y, std::u32string((size_t)pane.numberWidth, U' '));
        }
        return;
    }
    auto number = UnicodeHelper::utf8to32(std::to_string(idxLine + 1));
    auto numberText = std::u32string((size_t)std::max(0, pane.numberWidth - 1 - (int)number.size()), U' ') + number + U" ";
    auto numberBg = IsSameColour(rowBg, colours.background) ? colours.gutterBackground : rowBg;
    dc.SetColor(isCursor ? colours.foreground : colours.gutterForeground, isCursor ? colours.cursor : numberBg);
    dc.DrawStringAt(pane.x, y, numberText.substr(0, (size_t)pane.numberWidth));
    auto textWidth = pane.width - pane.numberWidth;
    if (textWidth <= 0) {
        return;
    }
    auto line = buffer->LineAt(idxLine);
    line->Lock();
    auto cells = LineCells(*line, document->GetTabSize(), leftColumn, textWidth, colours.foreground, rowBg, spans, spanBg);
    line->Release();
    DrawCells(dc, pane.x + pane.numberWidth, y, cells);
}

// Runs of the same colours, one string each
void DiffView::DrawCells(const DrawContext &dc, int x, int y, const std::vector<Cell> &cells) {
    size_t idx = 0;
    while (idx < cells.size()) {
        auto end = idx + 1;
        while ((end < cells.size()) && IsSameColour(cells[end].fg, cells[idx].fg) && IsSameColour(cells[end].bg, cells[idx].bg) &&
               (cells[end].attributes == cells[idx].attributes)) {
            end++;
        }
        std::u32string text;
        for (auto i = idx; i < end; i++) {
            text.push_back(cells[i].ch);
        }
        dc.SetColor(cells[idx].fg, cells[idx].bg);
        dc.DrawStringWithAttributesAt(x + (int)idx, y, cells[idx].attributes, text);
        idx = end;
    }
}

void DiffView::DrawMessage(const DrawContext &dc, const Colours &colours, const std::u32string &text) {
    dc.SetColor(colours.dim, colours.background);
    dc.DrawStringAt(2, 2, text);
}

// Between the panes, each change a shape from its base lines (left) to its new lines (right): removed lines narrow to
// the place they were, added ones open from it, a change of N lines into M is a band from N rows to M. Over the
// separator only, after the rows.
void DiffView::DrawJoints(const DrawContext &dc, const Colours &colours, int separator, int separatorWidth) {
    auto extent = dc.PixelExtent();
    auto &rect = dc.GetRect();
    if (extent.IsEmpty() || (rect.Width() <= 0) || (rect.Height() <= 0)) {
        return;
    }
    float cellWidth = extent.width / (float)rect.Width();
    float cellHeight = extent.height / (float)rect.Height();
    float bodyTop = cellHeight;                     // under the header row
    float bodyBottom = (float)(1 + BodyHeight()) * cellHeight;
    float xLeft = (float)separator * cellWidth + 1.0f;
    float xRight = (float)(separator + separatorWidth) * cellWidth - 1.0f;
    auto rowY = [&](int row) {
        return std::clamp(bodyTop + (float)row * cellHeight, bodyTop, bodyBottom);
    };
    for (auto &joint : Joints(diff->Rows(), topRow, BodyHeight())) {
        auto colour = (joint.leftRows == 0) ? colours.added : (joint.rightRows == 0) ? colours.removed : colours.modified;
        float leftTop = rowY(joint.y);
        float leftBottom = rowY(joint.y + joint.leftRows);
        float rightTop = rowY(joint.y);
        float rightBottom = rowY(joint.y + joint.rightRows);
        // A side with no lines: a thin edge where they would be, so the shape still reads as pointing there
        if (joint.leftRows == 0) {
            leftBottom = std::min(leftTop + 2.0f, bodyBottom);
        }
        if (joint.rightRows == 0) {
            rightBottom = std::min(rightTop + 2.0f, bodyBottom);
        }
        std::vector<PixelPoint> corners = {{xLeft, leftTop}, {xRight, rightTop}, {xRight, rightBottom}, {xLeft, leftBottom}};
        dc.FillConvexPolygonPixels(corners, Blend(colours.background, colour, 0.35f));
        auto edge = Blend(colours.background, colour, 0.85f);
        dc.DrawLinePixels({xLeft, leftTop}, {xRight, rightTop}, edge);
        dc.DrawLinePixels({xLeft, leftBottom}, {xRight, rightBottom}, edge);
    }
}
