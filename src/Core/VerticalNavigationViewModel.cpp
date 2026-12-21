//
// Created by gnilk on 15.04.23.
//
// This implements a common model for moving vertically in a list of items
//
//

#include <stdlib.h>

#include "logger.h"

#include "Rect.h"
#include "Core/Graphics/Cursor.h"
#include "VerticalNavigationViewModel.h"
#include <assert.h>
#include <algorithm>
using namespace gedit;


void VerticalNavigationViewModel::HandleResize(const Rect &viewRect) {
    assert(lineCursor != nullptr);

    auto logger = gnilk::Logger::GetLogger("VNavModel");

    // Clip source (lines) to view if view is smaller
    if (lineCursor->Height() > viewRect.Height()) {
        logger->Debug("Clip visual view smaller than line-view");
        logger->Debug("Current visual height: %d", viewRect.Height());
        logger->Debug("Current Line-View, top=%zu bottom=%zu", lineCursor->viewTopLine, lineCursor->viewBottomLine);

        auto delta = lineCursor->Height() - viewRect.Height();
        logger->Debug("Diff: %zu",delta);

        if (delta > lineCursor->viewTopLine) {
            logger->Debug("Already at top...");
            lineCursor->viewTopLine = 0;
            lineCursor->viewBottomLine = viewRect.Height();
        }  else {
            lineCursor->viewBottomLine -= delta;
        }
        // did the active line go outside the visible spectrum?
        if (lineCursor->idxActiveLine > (size_t)lineCursor->viewBottomLine) {
            logger->Debug("Active Line outside visible scope, readjusting visible scope");

            int activeDelta = lineCursor->Height() / 2;
            lineCursor->viewTopLine = lineCursor->idxActiveLine - activeDelta;
            lineCursor->viewBottomLine = lineCursor->viewTopLine + viewRect.Height();
            logger->Debug("New Line-View, top=%zu bottom=%zu", lineCursor->viewTopLine, lineCursor->viewBottomLine);
        }
    } else if (lineCursor->Height() < viewRect.Height()) {
        auto delta = viewRect.Height() - lineCursor->Height();
        lineCursor->viewBottomLine += delta;
    }

    // Now do cursor..
    if (lineCursor->idxActiveLine < (size_t)lineCursor->viewTopLine) {
        logger->Error("idxActiveLine < viewTopLine!!!!!");
    }
    lineCursor->cursor.position.y = lineCursor->idxActiveLine - lineCursor->viewTopLine;
}

//
// Base style of navigation - this follows VSCode which reused for single line navigation
//
void VerticalNavigationViewModel::OnNavigateDown(size_t rows, const Rect& rect, size_t nItems) {
    assert(lineCursor != nullptr);

    auto logger = gnilk::Logger::GetLogger("VNavModel");

    logger->Debug("OnNavDown,  before, active list = %d", lineCursor->idxActiveLine);

    lineCursor->idxActiveLine+=rows;
    if (lineCursor->idxActiveLine > nItems-1) {
        lineCursor->idxActiveLine = nItems-1;
    }

    if (lineCursor->idxActiveLine > static_cast<size_t>(rect.Height()-1)) {
        if (!(lineCursor->cursor.position.y < rect.Height()-1)) {
            if ((lineCursor->viewBottomLine + rows) < nItems) {
                logger->Debug("Clipping top/bottom lines");
                lineCursor->viewTopLine += rows;
                lineCursor->viewBottomLine += rows;
            } else {
                lineCursor->ScrollToEnd(rect.Height(), nItems);
            }
        }
    }

    lineCursor->cursor.position.y = lineCursor->idxActiveLine - lineCursor->viewTopLine;
    if (lineCursor->cursor.position.y > rect.Height()-1) {
        lineCursor->cursor.position.y = rect.Height()-1;
    }
    logger->Debug("OnNavDown, rows=%d, new active line=%d", rows, lineCursor->idxActiveLine);
    logger->Debug("                 viewTopLine=%d, viewBottomLine=%d", lineCursor->viewTopLine, lineCursor->viewBottomLine);
    logger->Debug("                 cursor.pos.y=%d", lineCursor->cursor.position.y);

    //    logger->Debug("OnNavDownVSCode, activeLine=%d, rows=%d, ypos=%d, height=%d", idxActiveLine, rows, cursor.position.y, rect.Height());

}

void VerticalNavigationViewModel::OnNavigateUp(size_t rows, const Rect &rect, size_t nItems) {
    assert(lineCursor != nullptr);

    if (lineCursor->idxActiveLine < rows) {
        lineCursor->idxActiveLine = 0;
    } else {
        lineCursor->idxActiveLine -= rows;
    }

    lineCursor->cursor.position.y -= rows;
    if (lineCursor->cursor.position.y < 0) {
        int delta = 0 - lineCursor->cursor.position.y;
        lineCursor->cursor.position.y = 0;
        if (delta <= lineCursor->viewTopLine) {
            lineCursor->viewTopLine -= delta;
            lineCursor->viewBottomLine -= delta;
        }
        if (lineCursor->viewTopLine < 0) {
            lineCursor->viewTopLine = 0;
            lineCursor->viewBottomLine = rect.Height();
        }
    }
}




//
// Caret steps - the same in every style; a change of item goes through the style's line step
//
size_t VerticalNavigationViewModel::RowOf(const std::vector<NavRow> &rows, size_t idxChar) {
    size_t idxRow = 0;
    while (((idxRow + 1) < rows.size()) && (idxChar >= rows[idxRow].charEnd)) {
        ++idxRow;
    }
    return idxRow;
}

bool VerticalNavigationViewModel::OnRowUp(const NavRowLayout &layout, const Rect &viewRect) {
    assert(lineCursor != nullptr);
    auto idxItem = lineCursor->idxActiveLine;
    if (idxItem >= layout.ItemCount()) {
        return false;
    }
    auto rows = layout.Rows(idxItem);
    auto idxRow = RowOf(rows, (size_t)std::max(lineCursor->cursor.position.x, 0));
    auto rowColumn = std::max(lineCursor->cursor.wantedColumn - rows[idxRow].visualStart, 0);
    if (idxRow > 0) {
        PlaceOnRow(layout, rows[idxRow - 1], false, rowColumn);
        return true;
    }
    if (idxItem == 0) {
        return false;
    }
    OnNavigateUp(1, viewRect, layout.ItemCount());
    auto rowsAbove = layout.Rows(lineCursor->idxActiveLine);
    PlaceOnRow(layout, rowsAbove.back(), true, rowColumn);
    return true;
}

bool VerticalNavigationViewModel::OnRowDown(const NavRowLayout &layout, const Rect &viewRect) {
    assert(lineCursor != nullptr);
    auto idxItem = lineCursor->idxActiveLine;
    if (idxItem >= layout.ItemCount()) {
        return false;
    }
    auto rows = layout.Rows(idxItem);
    auto idxRow = RowOf(rows, (size_t)std::max(lineCursor->cursor.position.x, 0));
    auto rowColumn = std::max(lineCursor->cursor.wantedColumn - rows[idxRow].visualStart, 0);
    if ((idxRow + 1) < rows.size()) {
        PlaceOnRow(layout, rows[idxRow + 1], (idxRow + 2) == rows.size(), rowColumn);
        return true;
    }
    if ((idxItem + 1) >= layout.ItemCount()) {
        return false;
    }
    OnNavigateDown(1, viewRect, layout.ItemCount());
    auto rowsBelow = layout.Rows(lineCursor->idxActiveLine);
    PlaceOnRow(layout, rowsBelow.front(), rowsBelow.size() == 1, rowColumn);
    return true;
}

void VerticalNavigationViewModel::OnHome(const NavRowLayout &layout) {
    assert(lineCursor != nullptr);
    auto idxItem = lineCursor->idxActiveLine;
    if (idxItem >= layout.ItemCount()) {
        return;
    }
    auto x = (size_t)std::max(lineCursor->cursor.position.x, 0);
    auto rows = layout.Rows(idxItem);
    auto idxRow = RowOf(rows, x);
    if ((idxRow > 0) && (x != rows[idxRow].charStart)) {
        SetX(layout, rows[idxRow].charStart);
        return;
    }
    auto firstNonBlank = layout.FirstNonBlank(idxItem);
    SetX(layout, (x == firstNonBlank) ? 0 : firstNonBlank);
}

void VerticalNavigationViewModel::OnEnd(const NavRowLayout &layout) {
    assert(lineCursor != nullptr);
    auto idxItem = lineCursor->idxActiveLine;
    if (idxItem >= layout.ItemCount()) {
        return;
    }
    auto x = (size_t)std::max(lineCursor->cursor.position.x, 0);
    auto rows = layout.Rows(idxItem);
    auto idxRow = RowOf(rows, x);
    bool isLastRow = (idxRow + 1) == rows.size();
    if (!isLastRow && (x + 1 != rows[idxRow].charEnd)) {
        SetX(layout, rows[idxRow].charEnd - 1);
        return;
    }
    SetX(layout, layout.ItemLength(idxItem));
}

void VerticalNavigationViewModel::OnStepLeft(const NavRowLayout &layout, const Rect &viewRect) {
    assert(lineCursor != nullptr);
    if (lineCursor->idxActiveLine >= layout.ItemCount()) {
        return;
    }
    if (lineCursor->cursor.position.x > 0) {
        SetX(layout, (size_t)lineCursor->cursor.position.x - 1);
        return;
    }
    if (lineCursor->idxActiveLine == 0) {
        return;
    }
    OnNavigateUp(1, viewRect, layout.ItemCount());
    SetX(layout, layout.ItemLength(lineCursor->idxActiveLine));
}

void VerticalNavigationViewModel::OnStepRight(const NavRowLayout &layout, const Rect &viewRect) {
    assert(lineCursor != nullptr);
    auto idxItem = lineCursor->idxActiveLine;
    if (idxItem >= layout.ItemCount()) {
        return;
    }
    auto x = (size_t)std::max(lineCursor->cursor.position.x, 0);
    if (x < layout.ItemLength(idxItem)) {
        SetX(layout, x + 1);
        return;
    }
    if ((idxItem + 1) >= layout.ItemCount()) {
        return;
    }
    OnNavigateDown(1, viewRect, layout.ItemCount());
    SetX(layout, 0);
}

// The caret on 'row' of the active item at 'rowColumn' columns into it, snapped to the row's end; the wanted column
// re-based on this row, unclamped (a short row keeps it)
void VerticalNavigationViewModel::PlaceOnRow(const NavRowLayout &layout, const NavRow &row, bool isLastRow, int rowColumn) {
    auto idxItem = lineCursor->idxActiveLine;
    auto wanted = row.visualStart + rowColumn;
    auto x = std::max(layout.VisualToChar(idxItem, wanted), row.charStart);
    if (!isLastRow && (row.charEnd > row.charStart) && (x >= row.charEnd)) {
        // A wrapped row's end is the next row's first char - stay on this row's last char
        x = row.charEnd - 1;
    }
    x = std::min(x, layout.ItemLength(idxItem));
    lineCursor->cursor.position.x = (int)x;
    lineCursor->cursor.wantedColumn = wanted;
}

void VerticalNavigationViewModel::SetX(const NavRowLayout &layout, size_t idxChar) {
    auto idxItem = lineCursor->idxActiveLine;
    idxChar = std::min(idxChar, layout.ItemLength(idxItem));
    lineCursor->cursor.position.x = (int)idxChar;
    lineCursor->cursor.wantedColumn = layout.CharToVisual(idxItem, idxChar);
}

//
// VSCode style of navigation
//
void VerticalNavigationVSCode::OnNavigateDown(size_t rows, const Rect& rect, size_t nItems) {
    VerticalNavigationViewModel::OnNavigateDown(rows, rect, nItems);
}

void VerticalNavigationVSCode::OnNavigateUp(size_t rows, const Rect &rect, size_t nItems) {
    VerticalNavigationViewModel::OnNavigateUp(rows, rect, nItems);
}

//
// CLion/Sublime style of navigation on pageup/down - this first moves the content and then adjust cursor
// This moves content first and cursor rather stays
//
// Note: Clion maintains a margin when moving up/down
//   for single line navigation, this is one line
//   for a page this is something like 10 lines (propbably depending on view-area)
//
void VerticalNavigationCLion::OnNavigateDown(size_t rows, const Rect &rect, size_t nItems) {
    assert(lineCursor != nullptr);

    if (rows == 1) {
        return VerticalNavigationViewModel::OnNavigateDown(rows, rect, nItems);
    }

    bool forceCursorToLastLine = false;
    auto nRowsToMove = rows;
    auto lastLineIdx = nItems - 1;

    auto logger = gnilk::Logger::GetLogger("VNavModel");
    logger->Debug("OnNavDownCLion");

    logger->Debug("  nRowsToMove=%d, forceCursor=%s, nLines=%d, lastLineIdx=%d",
                  nRowsToMove, forceCursorToLastLine?"Y":"N", (int)nItems, lastLineIdx);
    logger->Debug("  Before, topLine=%d, bottomLine=%d, activeLine=%d, cursor.y=%d",
                  lineCursor->viewTopLine, lineCursor->viewBottomLine, lineCursor->idxActiveLine,
                  lineCursor->cursor.position.y);

    // Are we moving outside?
    if ((lineCursor->idxActiveLine + nRowsToMove) > lastLineIdx) {
        lineCursor->idxActiveLine = lastLineIdx;
        lineCursor->ScrollToEnd(rect.Height(), nItems);
        lineCursor->cursor.position.y = (int32_t)lastLineIdx - lineCursor->viewTopLine;
    } else {
        // Default - we are moving within the available items..
        lineCursor->idxActiveLine += nRowsToMove;

        if ((lineCursor->viewBottomLine + nRowsToMove) > lastLineIdx) {
            lineCursor->ScrollToEnd(rect.Height(), nItems);
        } else {
            lineCursor->viewTopLine += nRowsToMove;
            lineCursor->viewBottomLine = lineCursor->viewTopLine + rect.Height();
        }

        // Content-first navigation (real CLion/Sublime): the view scrolls by 'nRowsToMove' and the
        // caret keeps its on-screen row, so its buffer line advances by exactly the same amount.
        // PageDown followed by PageUp is therefore a no-op (away from the buffer edges). An earlier
        // version added an extra +1 line here to 'mimic CLion', but real CLion does not overshoot -
        // doing so broke the down/up symmetry (caret drifted +1 every cycle).
        lineCursor->cursor.position.y = lineCursor->idxActiveLine - lineCursor->viewTopLine;
        // Probably not needed...
        if (lineCursor->cursor.position.y > rect.Height()-1) {
            lineCursor->cursor.position.y = rect.Height()-1;
        }
    }

    logger->Debug("  After, topLine=%d, bottomLine=%d, activeLine=%d, cursor.y=%d",
                  lineCursor->viewTopLine, lineCursor->viewBottomLine, lineCursor->idxActiveLine,
                  lineCursor->cursor.position.y);

    return;
}

//
//
//
void VerticalNavigationCLion::OnNavigateUp(size_t rows, const Rect &rect, size_t nItems) {
    assert(lineCursor != nullptr);
    auto logger = gnilk::Logger::GetLogger("VNavModel");

    if (rows == 1) {
        return VerticalNavigationViewModel::OnNavigateUp(rows, rect, nItems);
    }


    int nRowsToMove = rows;
    bool forceCursorToFirstLine = false;

    if (nRowsToMove > lineCursor->viewTopLine) {
        forceCursorToFirstLine = true;
        nRowsToMove = 0;
    }


    logger->Debug("OnNavUpCLion");
    logger->Debug("  nRowsToMove=%d, forceCursor=%s, nLines=%zu, maxRows=%zu",
                  nRowsToMove, forceCursorToFirstLine?"Y":"N", nItems, rows);
    logger->Debug("  Before, topLine=%zu, bottomLine=%zu, activeLine=%zu, cursor.y=%d",
                  lineCursor->viewTopLine, lineCursor->viewBottomLine, lineCursor->idxActiveLine,
                  lineCursor->cursor.position.y);


    // Can't move beyond topline...  size_t would mean underflow -> very high numbers

    // Reposition the view
    lineCursor->viewTopLine -= nRowsToMove;
    lineCursor->viewBottomLine -= nRowsToMove;

    // In case we would have moved beyond the visible part, let's enforce the cursor position..
    if (forceCursorToFirstLine) {
        lineCursor->cursor.position.y = 0;
        lineCursor->idxActiveLine = 0;
        lineCursor->viewTopLine = 0;
        lineCursor->viewBottomLine = rect.Height();
        //logger->Debug("       force to first!");
    } else {
        lineCursor->idxActiveLine -= nRowsToMove;
        lineCursor->cursor.position.y = lineCursor->idxActiveLine - lineCursor->viewTopLine;
        if (lineCursor->cursor.position.y < 0) {
            lineCursor->cursor.position.y = 0;
        }
    }
    logger->Debug("  After, topLine=%zu, bottomLine=%zu, activeLine=%zu, cursor.y=%d",
                  lineCursor->viewTopLine, lineCursor->viewBottomLine, lineCursor->idxActiveLine,
                  lineCursor->cursor.position.y);
}


