//
// DiffView (hitlist #68) - the Diff view mode: the active document against a base revision, side by side. The base on
// the left (read-only, coloured as the file), the text as it is now on the right - unsaved edits included - with gaps
// where the other side has lines, the long unchanged runs folded, what changed inside a line marked. In character cells,
// so the terminal version draws it too; the colours are backgrounds blended from the theme's change colours.
//
// Read-only: it moves and scrolls (both sides together), steps between changes (N / P, F7 / Shift+F7), shows the whole
// file or the changes (C), and Enter opens the text at the line. The base is the document's ('.diff <base>': HEAD by
// default, BP, a revision) - DocumentDiff looks it up and keeps the rows.
//
#ifndef GOATEDIT_DIFFVIEW_H
#define GOATEDIT_DIFFVIEW_H

#include <string>
#include <vector>

#include "Core/Diff/DocumentDiff.h"
#include "Core/Document.h"
#include "Core/UI/Views/ViewBase.h"

namespace gedit {
    class DiffView : public ViewBase {
    public:
        // One drawn cell of a pane's text: the character and how it is coloured
        struct Cell {
            char32_t ch = U' ';
            ColorRGBA fg;
            ColorRGBA bg;
            kTextAttributes attributes = kTextAttributes::kNormal;
        };
        // How a pane is split: the line numbers, then the text
        struct PaneLayout {
            int x = 0;
            int width = 0;
            int numberWidth = 0;
        };
        // A change as the window version joins its two sides between the panes: from the base's lines on the left
        // ('leftRows' rows from body row 'y', 0: the place they were removed at) to the new lines on the right
        struct Joint {
            int y = 0;              // the first row, from the body's top (can be above it - a change scrolled half out)
            int leftRows = 0;
            int rightRows = 0;
        };
        // Columns between the panes: one mark in cells, room for the shapes when there are pixels
        static constexpr int kSeparatorCells = 1;
        static constexpr int kSeparatorPixelCells = 4;
    public:
        DiffView() = default;
        explicit DiffView(const Rect &rect) : ViewBase(rect) {
        }
        virtual ~DiffView() = default;

        void InitView() override;
        void ReInitView() override;
        void SetDocument(Document::Ref newDocument);

        std::string KeymapName() const override;
        const std::u32string &GetStatusBarAbbreviation() override {
            static std::u32string abbr = U"DIF";
            return abbr;
        }
        std::pair<std::u32string, std::u32string> GetStatusBarInfo() override;
        bool OnAction(const EditorAction &kpAction) override;
        bool OnMouseEvent(const MouseEvent &mouseEvent) override;

        // For tests: the diff shown, the row the cursor is on, the first row on screen
        DocumentDiff::Ref Diff() const {
            return diff;
        }
        size_t CursorRow() const {
            return cursorRow;
        }
        size_t TopRow() const {
            return topRow;
        }
        // The two panes and the column between them for a view 'width' wide, numbers wide enough for 'numLines'
        static void Layout(int width, size_t numLines, int separatorWidth, PaneLayout &left, PaneLayout &right, int &separator);
        // The changes with a row in 'height' rows from 'topRow' - each run of changed rows one joint
        static std::vector<Joint> Joints(const std::vector<DiffProjection::ViewRow> &rows, size_t topRow, int height);
        // A line's cells from column 'leftColumn', 'width' of them: tabs expanded, the line's colours, 'rowBg' behind,
        // 'spanBg' behind the changed spans (character indexes)
        static std::vector<Cell> LineCells(Line &line, int tabSize, int leftColumn, int width, const ColorRGBA &defaultFg,
                                           const ColorRGBA &rowBg, const std::vector<DiffProjection::Span> &spans,
                                           const ColorRGBA &spanBg);
    protected:
        void OnActivate(bool isActivated) override;
        void DrawViewContents() override;
    private:
        struct Colours {
            ColorRGBA foreground;
            ColorRGBA background;
            ColorRGBA dim;
            ColorRGBA gutterForeground;
            ColorRGBA gutterBackground;
            ColorRGBA addedRow;
            ColorRGBA addedSpan;
            ColorRGBA removedRow;
            ColorRGBA removedSpan;
            ColorRGBA gap;
            ColorRGBA cursor;
            ColorRGBA added;
            ColorRGBA removed;
            ColorRGBA modified;
        };
    private:
        void EnsureDiff();
        void MoveCursorTo(size_t row, bool isHunk);
        void ScrollToCursor();
        void ToggleContext();
        void OpenTextAtCursor();
        int BodyHeight();
        Colours CurrentColours();
        void DrawHeader(const DrawContext &dc, const Colours &colours, int width);
        void DrawRow(const DrawContext &dc, const Colours &colours, int y, size_t idxRow, const PaneLayout &left,
                     const PaneLayout &right, int separator, int separatorWidth);
        void DrawPane(const DrawContext &dc, const Colours &colours, int y, const PaneLayout &pane, TextBuffer *buffer,
                      size_t idxLine, const ColorRGBA &rowBg, const std::vector<DiffProjection::Span> &spans,
                      const ColorRGBA &spanBg, bool isCursor);
        void DrawCells(const DrawContext &dc, int x, int y, const std::vector<Cell> &cells);
        void DrawJoints(const DrawContext &dc, const Colours &colours, int separator, int separatorWidth);
        void DrawMessage(const DrawContext &dc, const Colours &colours, const std::u32string &text);
    private:
        Document::Ref document = nullptr;
        DocumentDiff::Ref diff = nullptr;
        size_t topRow = 0;
        size_t cursorRow = 0;
        int leftColumn = 0;
        bool isPlaced = false;      // the cursor has been put on the first change once the rows came
    };
}

#endif //GOATEDIT_DIFFVIEW_H
