//
// Created by gnilk on 18.10.23.
//
//
// Created by gnilk on 15.10.23.
//
#include <testinterface.h>
#include "Core/Graphics/Cursor.h"
#include "Core/VerticalNavigationViewModel.h"
#include "Core/RuntimeConfig.h"


using namespace gedit;
using namespace std::chrono_literals;

extern "C" {
DLL_EXPORT int test_vnav(ITesting *t);
DLL_EXPORT int test_vnav_exit(ITesting *t);

// tests the clion vertical navigation model
DLL_EXPORT int test_vnav_linedown(ITesting *t);
DLL_EXPORT int test_vnav_pagedown(ITesting *t);
DLL_EXPORT int test_vnav_pagedown_window(ITesting *t);
DLL_EXPORT int test_vnav_lineup(ITesting *t);
DLL_EXPORT int test_vnav_pageup(ITesting *t);
// the caret steps (rows, Home / End, Left / Right), the same in every style
DLL_EXPORT int test_vnav_rowup_wrapped(ITesting *t);
DLL_EXPORT int test_vnav_rowdown_wrapped(ITesting *t);
DLL_EXPORT int test_vnav_row_keepscolumn(ITesting *t);
DLL_EXPORT int test_vnav_row_nowrap(ITesting *t);
DLL_EXPORT int test_vnav_home(ITesting *t);
DLL_EXPORT int test_vnav_end(ITesting *t);
DLL_EXPORT int test_vnav_stepleftright(ITesting *t);
DLL_EXPORT int test_vnav_styles_same(ITesting *t);
}

static auto viewRect = gedit::Rect(80, 40);

namespace {
    // Lines of plain text (no tabs), hard-wrapped every 'width' chars - width 0 = no wrap
    class FakeRowLayout : public NavRowLayout {
    public:
        FakeRowLayout(std::vector<std::u32string> newLines, size_t newWidth) : lines(std::move(newLines)), width(newWidth) {
        }
        size_t ItemCount() const override {
            return lines.size();
        }
        size_t ItemLength(size_t idxItem) const override {
            return lines[idxItem].size();
        }
        std::vector<NavRow> Rows(size_t idxItem) const override {
            auto len = lines[idxItem].size();
            if ((width == 0) || (len <= width)) {
                return { NavRow{ 0, len, 0 } };
            }
            std::vector<NavRow> rows;
            for (size_t start = 0; start < len; start += width) {
                rows.push_back({ start, std::min(start + width, len), (int)start });
            }
            return rows;
        }
        size_t FirstNonBlank(size_t idxItem) const override {
            auto idx = lines[idxItem].find_first_not_of(U' ');
            return (idx == std::u32string::npos) ? lines[idxItem].size() : idx;
        }
        int CharToVisual(size_t, size_t idxChar) const override {
            return (int)idxChar;
        }
        size_t VisualToChar(size_t idxItem, int visualColumn) const override {
            return std::min((size_t)std::max(visualColumn, 0), lines[idxItem].size());
        }
    private:
        std::vector<std::u32string> lines;
        size_t width;
    };

    void PlaceCaret(LineCursor &lineCursor, const NavRowLayout &layout, size_t idxLine, int x) {
        lineCursor.idxActiveLine = idxLine;
        lineCursor.viewTopLine = 0;
        lineCursor.viewBottomLine = viewRect.Height();
        lineCursor.cursor.position.y = (int)idxLine;
        lineCursor.cursor.position.x = x;
        lineCursor.cursor.wantedColumn = layout.CharToVisual(idxLine, x);
    }
}


static void DefaultLineCursor(LineCursor &lineCursor) {
    // Create default stuff
    lineCursor.idxActiveLine = 0;
    lineCursor.viewTopLine = 0;
    lineCursor.viewBottomLine = viewRect.Height();
    lineCursor.cursor.position.x = 0;
    lineCursor.cursor.position.y = 0;
    lineCursor.cursor.wantedColumn = 0;
}

static void PositionAbsolute(LineCursor &lineCursor, size_t idxActiveLine, int cursorYPos) {

    int dy = idxActiveLine - cursorYPos;
    if (dy < 0) dy = 0;

    lineCursor.idxActiveLine = idxActiveLine;
    lineCursor.viewTopLine = dy;
    lineCursor.viewBottomLine = viewRect.Height() + dy;
    lineCursor.cursor.position.x = 0;
    lineCursor.cursor.position.y = cursorYPos;
    lineCursor.cursor.wantedColumn = 0;

}

DLL_EXPORT int test_vnav(ITesting *t) {
    return kTR_Pass;
}

DLL_EXPORT int test_vnav_exit(ITesting *t) {
    return kTR_Pass;
}

DLL_EXPORT int test_vnav_linedown(ITesting *t) {
    LineCursor lineCursor;
    DefaultLineCursor(lineCursor);

    VerticalNavigationCLion vnav;
    vnav.lineCursor = &lineCursor;


    // Navigate from the top one line down
    vnav.OnNavigateDown(1, viewRect, 10);
    TR_ASSERT(t, lineCursor.idxActiveLine == 1);
    TR_ASSERT(t, lineCursor.viewTopLine == 0);
    TR_ASSERT(t, lineCursor.viewBottomLine == viewRect.Height());

    // Try navigate from last line and one forward, this should stay
    lineCursor.idxActiveLine = 9;
    lineCursor.cursor.position.y = 9;
    vnav.OnNavigateDown(1, viewRect, 10);
    TR_ASSERT(t, lineCursor.idxActiveLine == 9);
    TR_ASSERT(t, lineCursor.viewTopLine == 0);
    TR_ASSERT(t, lineCursor.viewBottomLine == viewRect.Height());


    // This should move the full view, we are on the last line and moving one line down
    lineCursor.idxActiveLine = 39;
    lineCursor.cursor.position.y = 39;
    vnav.OnNavigateDown(1, viewRect, 100);

    TR_ASSERT(t, lineCursor.idxActiveLine == 40);
    TR_ASSERT(t, lineCursor.viewTopLine == 1);
    TR_ASSERT(t, lineCursor.viewBottomLine == 41);

    return kTR_Pass;
}

// Test various page-down movments...
DLL_EXPORT int test_vnav_pagedown(ITesting *t) {
    LineCursor lineCursor;
    DefaultLineCursor(lineCursor);

    VerticalNavigationCLion vnav;
    vnav.lineCursor = &lineCursor;

    // Consistent with movement in editor
    size_t szPageSize = viewRect.Height()-1;

    // case 1) Move one page where there are just a few lines
    // Navigate from the top one page down - with only 10 items on the page
    vnav.OnNavigateDown(szPageSize, viewRect, 10);
    TR_ASSERT(t, lineCursor.idxActiveLine == 9);
    TR_ASSERT(t, lineCursor.cursor.position.y == 9);
    TR_ASSERT(t, lineCursor.viewTopLine == 0);
    // The window keeps the view's height - a window of 10 would draw 10 rows and scroll early (open-bugs #30)
    TR_ASSERT(t, lineCursor.viewBottomLine == viewRect.Height());

    // case 2) Move beyond the last line of the view...
    // Navigate from the top one page down - with 100 items in the buffer
    // expect cursor to stay on top and everything to move szPageSize - 1
    // expect clipping
    DefaultLineCursor(lineCursor);
    PositionAbsolute(lineCursor, 80, 20);
    vnav.OnNavigateDown(szPageSize, viewRect, 100);
    TR_ASSERT(t, lineCursor.idxActiveLine == 99);
    TR_ASSERT(t, lineCursor.cursor.position.y == viewRect.Height()-1);
    TR_ASSERT(t, lineCursor.viewTopLine == 100 - viewRect.Height());
    TR_ASSERT(t, lineCursor.viewBottomLine == 100);   // or 100??


    // case 3) Move from the top one page down in a buffer with many items
    // Content-first navigation: the view scrolls by exactly szPageSize and the caret keeps its
    // on-screen row (0), so the active line advances by szPageSize - making PageDown/PageUp
    // symmetric (a following PageUp returns cleanly to line 0).
    DefaultLineCursor(lineCursor);
    PositionAbsolute(lineCursor, 0,0);
    vnav.OnNavigateDown(szPageSize, viewRect, 100);
    TR_ASSERT(t, lineCursor.idxActiveLine == szPageSize);
    TR_ASSERT(t, lineCursor.cursor.position.y == 0);
    TR_ASSERT(t, (size_t)lineCursor.viewTopLine == szPageSize);
    TR_ASSERT(t, lineCursor.viewBottomLine == lineCursor.viewTopLine + viewRect.Height());

    // case 4) Move one page from within the buffer and stay within the buffer
    // Same contract: active line and view both advance by szPageSize, caret keeps its screen row.
    DefaultLineCursor(lineCursor);
    PositionAbsolute(lineCursor, 40,20);
    auto topLineBefore = lineCursor.viewTopLine;
    auto bottomLineBefore = lineCursor.viewBottomLine;
    vnav.OnNavigateDown(szPageSize, viewRect, 100);
    TR_ASSERT(t, lineCursor.idxActiveLine == 40 + szPageSize);
    TR_ASSERT(t, lineCursor.cursor.position.y == 20);
    TR_ASSERT(t, (size_t)lineCursor.viewTopLine == topLineBefore + szPageSize);
    TR_ASSERT(t, (size_t)lineCursor.viewBottomLine == bottomLineBefore + szPageSize);

    return kTR_Pass;
}

// PageDown never leaves a scroll window shorter than the view (open-bugs #30), and the active line stays inside it
DLL_EXPORT int test_vnav_pagedown_window(ITesting *t) {
    LineCursor lineCursor;
    VerticalNavigationCLion vnav;
    vnav.lineCursor = &lineCursor;
    size_t szPageSize = viewRect.Height()-1;

    // Fewer lines than the view, from the middle: past the end
    DefaultLineCursor(lineCursor);
    PositionAbsolute(lineCursor, 6, 6);
    vnav.OnNavigateDown(szPageSize, viewRect, 13);
    TR_ASSERT(t, lineCursor.idxActiveLine == 12);
    TR_ASSERT(t, lineCursor.viewTopLine == 0);
    TR_ASSERT(t, lineCursor.Height() == viewRect.Height());
    TR_ASSERT(t, lineCursor.cursor.position.y == 12);

    // Within the buffer, but the page reaches the end: the last line is in the window and the caret on it
    DefaultLineCursor(lineCursor);
    PositionAbsolute(lineCursor, 60, 30);
    vnav.OnNavigateDown(szPageSize, viewRect, 100);
    TR_ASSERT(t, lineCursor.idxActiveLine == 99);
    TR_ASSERT(t, lineCursor.Height() == viewRect.Height());
    TR_ASSERT(t, lineCursor.viewBottomLine == 100);
    TR_ASSERT(t, lineCursor.IsInside(lineCursor.idxActiveLine));
    TR_ASSERT(t, lineCursor.cursor.position.y == (int)lineCursor.idxActiveLine - lineCursor.viewTopLine);
    return kTR_Pass;
}

DLL_EXPORT int test_vnav_lineup(ITesting *t) {
    LineCursor lineCursor;
    DefaultLineCursor(lineCursor);

    VerticalNavigationCLion vnav;
    vnav.lineCursor = &lineCursor;

    // case 1) move up from start - shouldn't move at all
    PositionAbsolute(lineCursor, 0, 0);
    vnav.OnNavigateUp(1, viewRect, 10);
    TR_ASSERT(t, lineCursor.idxActiveLine == 0);
    TR_ASSERT(t, lineCursor.cursor.position.y == 0);
    TR_ASSERT(t, lineCursor.viewTopLine == 0);
    TR_ASSERT(t, lineCursor.viewBottomLine == viewRect.Height());

    // case 2) move up from within - should keep view and move one up
    PositionAbsolute(lineCursor, 5, 5);
    vnav.OnNavigateUp(1, viewRect, 10);
    TR_ASSERT(t, lineCursor.idxActiveLine == 4);
    TR_ASSERT(t, lineCursor.cursor.position.y == 4);
    TR_ASSERT(t, lineCursor.viewTopLine == 0);
    TR_ASSERT(t, lineCursor.viewBottomLine == viewRect.Height());

    // case 4) move up from top line and there are more lines above
    PositionAbsolute(lineCursor, 75, 0);
    vnav.OnNavigateUp(1, viewRect, 100);
    TR_ASSERT(t, lineCursor.idxActiveLine == 74);
    TR_ASSERT(t, lineCursor.cursor.position.y == 0);
    TR_ASSERT(t, lineCursor.viewTopLine == 74);
    TR_ASSERT(t, lineCursor.viewBottomLine == 74+viewRect.Height());

    // case 4) move up from top line and there are more lines above
    PositionAbsolute(lineCursor, 75, 10);
    vnav.OnNavigateUp(1, viewRect, 100);
    TR_ASSERT(t, lineCursor.idxActiveLine == 74);
    TR_ASSERT(t, lineCursor.cursor.position.y == 9);
    TR_ASSERT(t, lineCursor.viewTopLine == 65);
    TR_ASSERT(t, lineCursor.viewBottomLine == 65+viewRect.Height());

    return kTR_Pass;
}
DLL_EXPORT int test_vnav_pageup(ITesting *t) {
    LineCursor lineCursor;
    DefaultLineCursor(lineCursor);

    VerticalNavigationCLion vnav;
    vnav.lineCursor = &lineCursor;

    size_t szPageSize = viewRect.Height()-1;

    // case 1) Already at the top — nothing moves
    PositionAbsolute(lineCursor, 0, 0);
    vnav.OnNavigateUp(szPageSize, viewRect, 100);
    TR_ASSERT(t, lineCursor.idxActiveLine == 0);
    TR_ASSERT(t, lineCursor.cursor.position.y == 0);
    TR_ASSERT(t, lineCursor.viewTopLine == 0);
    TR_ASSERT(t, lineCursor.viewBottomLine == viewRect.Height());

    // case 2) Close to top — not enough room for a full page, force to first line
    // nRowsToMove(szPageSize=39) > viewTopLine(10) => forceCursorToFirstLine
    PositionAbsolute(lineCursor, 20, 10);
    vnav.OnNavigateUp(szPageSize, viewRect, 100);
    TR_ASSERT(t, lineCursor.idxActiveLine == 0);
    TR_ASSERT(t, lineCursor.cursor.position.y == 0);
    TR_ASSERT(t, lineCursor.viewTopLine == 0);
    TR_ASSERT(t, lineCursor.viewBottomLine == viewRect.Height());

    // case 3) Symmetric with pagedown case 3: start exactly one page in, page up returns to top.
    // View scrolls back by szPageSize, caret keeps its screen row (0).
    PositionAbsolute(lineCursor, szPageSize, 0);
    vnav.OnNavigateUp(szPageSize, viewRect, 100);
    TR_ASSERT(t, lineCursor.idxActiveLine == 0);
    TR_ASSERT(t, lineCursor.cursor.position.y == 0);
    TR_ASSERT(t, lineCursor.viewTopLine == 0);
    TR_ASSERT(t, lineCursor.viewBottomLine == viewRect.Height());

    // case 4) Symmetric with pagedown case 4: mid-buffer, caret keeps its screen row.
    PositionAbsolute(lineCursor, 40 + szPageSize, 20);
    auto topLineBefore = lineCursor.viewTopLine;
    auto bottomLineBefore = lineCursor.viewBottomLine;
    vnav.OnNavigateUp(szPageSize, viewRect, 100);
    TR_ASSERT(t, lineCursor.idxActiveLine == 40);
    TR_ASSERT(t, lineCursor.cursor.position.y == 20);
    TR_ASSERT(t, lineCursor.viewTopLine == topLineBefore - (int)szPageSize);
    TR_ASSERT(t, lineCursor.viewBottomLine == bottomLineBefore - (int)szPageSize);

    return kTR_Pass;
}

// The screenshot's case: a short line below a line wrapped over 3 rows - Up goes one drawn row, the same column
DLL_EXPORT int test_vnav_rowup_wrapped(ITesting *t) {
    FakeRowLayout layout({ U"0123456789" U"abcdefghij" U"ABCDE", U"short line" }, 10);
    LineCursor lineCursor;
    VerticalNavigationCLion vnav;
    vnav.lineCursor = &lineCursor;
    PlaceCaret(lineCursor, layout, 1, 5);

    TR_ASSERT(t, vnav.OnRowUp(layout, viewRect));
    TR_ASSERT(t, lineCursor.idxActiveLine == 0);
    TR_ASSERT(t, lineCursor.cursor.position.x == 25);   // the last row ("ABCDE") is shorter - its end
    TR_ASSERT(t, vnav.OnRowUp(layout, viewRect));
    TR_ASSERT(t, lineCursor.cursor.position.x == 15);   // the middle row, column 5 again
    TR_ASSERT(t, vnav.OnRowUp(layout, viewRect));
    TR_ASSERT(t, lineCursor.cursor.position.x == 5);
    TR_ASSERT(t, !vnav.OnRowUp(layout, viewRect));      // the first row of the first line - nowhere to go
    TR_ASSERT(t, lineCursor.cursor.position.x == 5);
    return kTR_Pass;
}

DLL_EXPORT int test_vnav_rowdown_wrapped(ITesting *t) {
    FakeRowLayout layout({ U"short line", U"0123456789" U"abcdefghij" U"ABCDE", U"end" }, 10);
    LineCursor lineCursor;
    VerticalNavigationCLion vnav;
    vnav.lineCursor = &lineCursor;
    PlaceCaret(lineCursor, layout, 0, 7);

    TR_ASSERT(t, vnav.OnRowDown(layout, viewRect));
    TR_ASSERT(t, lineCursor.idxActiveLine == 1);
    TR_ASSERT(t, lineCursor.cursor.position.x == 7);
    TR_ASSERT(t, vnav.OnRowDown(layout, viewRect));
    TR_ASSERT(t, lineCursor.idxActiveLine == 1);
    TR_ASSERT(t, lineCursor.cursor.position.x == 17);
    TR_ASSERT(t, vnav.OnRowDown(layout, viewRect));
    TR_ASSERT(t, lineCursor.cursor.position.x == 25);   // "ABCDE" - snapped to the line's end
    TR_ASSERT(t, vnav.OnRowDown(layout, viewRect));
    TR_ASSERT(t, lineCursor.idxActiveLine == 2);
    TR_ASSERT(t, lineCursor.cursor.position.x == 3);
    TR_ASSERT(t, !vnav.OnRowDown(layout, viewRect));
    return kTR_Pass;
}

// A short row passed over doesn't lose the column; a wrapped row's end is its last char (its end is the next row)
DLL_EXPORT int test_vnav_row_keepscolumn(ITesting *t) {
    FakeRowLayout layout({ U"0123456789" U"abcdefghij", U"ab", U"0123456789" U"abcdefghij" }, 10);
    LineCursor lineCursor;
    VerticalNavigationCLion vnav;
    vnav.lineCursor = &lineCursor;
    PlaceCaret(lineCursor, layout, 0, 18);

    TR_ASSERT(t, vnav.OnRowDown(layout, viewRect));
    TR_ASSERT(t, lineCursor.cursor.position.x == 2);    // "ab" - its end
    TR_ASSERT(t, vnav.OnRowDown(layout, viewRect));
    TR_ASSERT(t, lineCursor.cursor.position.x == 8);    // column 8 kept
    TR_ASSERT(t, vnav.OnRowUp(layout, viewRect));
    TR_ASSERT(t, vnav.OnRowUp(layout, viewRect));
    TR_ASSERT(t, lineCursor.cursor.position.x == 18);   // back on the first line's second row

    // Past a wrapped row's width: its last char, so the caret stays on that row
    FakeRowLayout wide({ U"0123456789" U"abc", U"012345678" }, 10);
    PlaceCaret(lineCursor, wide, 1, 9);
    lineCursor.cursor.wantedColumn = 15;    // from a longer line further down
    TR_ASSERT(t, vnav.OnRowUp(wide, viewRect));
    TR_ASSERT(t, lineCursor.cursor.position.x == 13);   // the last row "abc", its end
    TR_ASSERT(t, vnav.OnRowUp(wide, viewRect));
    TR_ASSERT(t, lineCursor.cursor.position.x == 9);    // the first row - its last char, not 10 (the next row)
    return kTR_Pass;
}

// Without wrap a row is the line - the step is the plain line step with the wanted column, as before
DLL_EXPORT int test_vnav_row_nowrap(ITesting *t) {
    FakeRowLayout layout({ U"0123456789012345", U"ab", U"0123456789012345" }, 0);
    LineCursor lineCursor;
    VerticalNavigationCLion vnav;
    vnav.lineCursor = &lineCursor;
    PlaceCaret(lineCursor, layout, 0, 14);

    TR_ASSERT(t, vnav.OnRowDown(layout, viewRect));
    TR_ASSERT(t, lineCursor.idxActiveLine == 1);
    TR_ASSERT(t, lineCursor.cursor.position.x == 2);
    TR_ASSERT(t, vnav.OnRowDown(layout, viewRect));
    TR_ASSERT(t, lineCursor.cursor.position.x == 14);
    TR_ASSERT(t, lineCursor.cursor.position.y == 2);
    return kTR_Pass;
}

// Home: a continuation row's start first, then the first non-blank, then column 0 - and back
DLL_EXPORT int test_vnav_home(ITesting *t) {
    FakeRowLayout layout({ U"    if (x) {", U"    0123456789" U"abcdef", U"" }, 10);
    LineCursor lineCursor;
    VerticalNavigationCLion vnav;
    vnav.lineCursor = &lineCursor;

    PlaceCaret(lineCursor, layout, 0, 9);
    vnav.OnHome(layout);
    TR_ASSERT(t, lineCursor.cursor.position.x == 4);
    TR_ASSERT(t, lineCursor.cursor.wantedColumn == 4);
    vnav.OnHome(layout);
    TR_ASSERT(t, lineCursor.cursor.position.x == 0);
    vnav.OnHome(layout);
    TR_ASSERT(t, lineCursor.cursor.position.x == 4);

    PlaceCaret(lineCursor, layout, 1, 15);  // the second row (10..20)
    vnav.OnHome(layout);
    TR_ASSERT(t, lineCursor.cursor.position.x == 10);
    vnav.OnHome(layout);
    TR_ASSERT(t, lineCursor.cursor.position.x == 4);

    PlaceCaret(lineCursor, layout, 2, 0);   // an empty line
    vnav.OnHome(layout);
    TR_ASSERT(t, lineCursor.cursor.position.x == 0);
    return kTR_Pass;
}

// End: a wrapped row's end first (its last char), then the line's end
DLL_EXPORT int test_vnav_end(ITesting *t) {
    FakeRowLayout layout({ U"0123456789" U"abcdef", U"short" }, 10);
    LineCursor lineCursor;
    VerticalNavigationCLion vnav;
    vnav.lineCursor = &lineCursor;

    PlaceCaret(lineCursor, layout, 0, 3);
    vnav.OnEnd(layout);
    TR_ASSERT(t, lineCursor.cursor.position.x == 9);
    vnav.OnEnd(layout);
    TR_ASSERT(t, lineCursor.cursor.position.x == 16);
    TR_ASSERT(t, lineCursor.cursor.wantedColumn == 16);
    vnav.OnEnd(layout);
    TR_ASSERT(t, lineCursor.cursor.position.x == 16);

    PlaceCaret(lineCursor, layout, 1, 0);
    vnav.OnEnd(layout);
    TR_ASSERT(t, lineCursor.cursor.position.x == 5);
    return kTR_Pass;
}

// Left at column 0 to the end of the line above, Right at the end to the start of the line below; the buffer's
// edges stop
DLL_EXPORT int test_vnav_stepleftright(ITesting *t) {
    FakeRowLayout layout({ U"abc", U"de" }, 0);
    LineCursor lineCursor;
    VerticalNavigationCLion vnav;
    vnav.lineCursor = &lineCursor;

    PlaceCaret(lineCursor, layout, 1, 0);
    vnav.OnStepLeft(layout, viewRect);
    TR_ASSERT(t, lineCursor.idxActiveLine == 0);
    TR_ASSERT(t, lineCursor.cursor.position.x == 3);
    TR_ASSERT(t, lineCursor.cursor.position.y == 0);
    TR_ASSERT(t, lineCursor.cursor.wantedColumn == 3);
    vnav.OnStepRight(layout, viewRect);
    TR_ASSERT(t, lineCursor.idxActiveLine == 1);
    TR_ASSERT(t, lineCursor.cursor.position.x == 0);
    TR_ASSERT(t, lineCursor.cursor.position.y == 1);

    vnav.OnStepRight(layout, viewRect);
    vnav.OnStepRight(layout, viewRect);
    vnav.OnStepRight(layout, viewRect);     // past the last line's end - stays
    TR_ASSERT(t, lineCursor.idxActiveLine == 1);
    TR_ASSERT(t, lineCursor.cursor.position.x == 2);

    PlaceCaret(lineCursor, layout, 0, 0);
    vnav.OnStepLeft(layout, viewRect);      // the first line's start - stays
    TR_ASSERT(t, lineCursor.idxActiveLine == 0);
    TR_ASSERT(t, lineCursor.cursor.position.x == 0);
    return kTR_Pass;
}

// The caret steps are the base's: the VS Code style does the same as CLion, scrolling included
DLL_EXPORT int test_vnav_styles_same(ITesting *t) {
    std::vector<std::u32string> lines;
    for (int i = 0; i < 100; i++) {
        lines.push_back((i % 3) ? U"0123456789" U"abcdefghij" U"xy" : U"ab");
    }
    FakeRowLayout layout(lines, 10);
    LineCursor clionCursor, vscodeCursor;
    VerticalNavigationCLion clion;
    VerticalNavigationVSCode vscode;
    clion.lineCursor = &clionCursor;
    vscode.lineCursor = &vscodeCursor;
    PlaceCaret(clionCursor, layout, 0, 1);
    PlaceCaret(vscodeCursor, layout, 0, 1);

    for (int i = 0; i < 150; i++) {
        clion.OnRowDown(layout, viewRect);
        vscode.OnRowDown(layout, viewRect);
        TR_ASSERT(t, clionCursor.idxActiveLine == vscodeCursor.idxActiveLine);
        TR_ASSERT(t, clionCursor.cursor.position.x == vscodeCursor.cursor.position.x);
        TR_ASSERT(t, clionCursor.viewTopLine == vscodeCursor.viewTopLine);
    }
    TR_ASSERT(t, clionCursor.idxActiveLine > 0);
    return kTR_Pass;
}
