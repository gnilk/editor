//
// Created by gnilk on 15.04.23.
//

#ifndef EDITOR_VERTICALNAVIGATIONVIEWMODEL_H
#define EDITOR_VERTICALNAVIGATIONVIEWMODEL_H

#include <stdint.h>
#include <stdlib.h>

#include "Core/Graphics/Cursor.h"
#include "Rect.h"

#include <memory>
#include <vector>

namespace gedit {
    // One screen row of an item: chars [charStart, charEnd), its first char at item-relative visual column visualStart
    struct NavRow {
        size_t charStart = 0;
        size_t charEnd = 0;
        int visualStart = 0;
    };

    // How the items (text lines) split into screen rows, for the caret steps - plain answers, the model knows nothing
    // of text or wrapping. The owner answers it (Document, from WrapProjection); without soft wrap an item is one row.
    class NavRowLayout {
    public:
        virtual ~NavRowLayout() = default;
        virtual size_t ItemCount() const = 0;
        virtual size_t ItemLength(size_t idxItem) const = 0;
        // At least one row; the rows tile [0, ItemLength)
        virtual std::vector<NavRow> Rows(size_t idxItem) const = 0;
        // The char index of the item's first non-blank, ItemLength when it is all blank
        virtual size_t FirstNonBlank(size_t idxItem) const = 0;
        // Item-relative visual column (tabs expanded) of a char, and back (clamped to the item)
        virtual int CharToVisual(size_t idxItem, size_t idxChar) const = 0;
        virtual size_t VisualToChar(size_t idxItem, int visualColumn) const = 0;
    };

    // Vertical navigation over a list of items. The line / page steps (OnNavigateUp / Down) are what a style
    // overrides; the caret steps (rows, Home / End, Left / Right over a line break) are the same in every style and go
    // through the line steps when they change item, so the view scrolls the style's way.
    //
    // The caret's wantedColumn is a visual column of its item. A row step keeps the column WITHIN the row: the target
    // is (wantedColumn - the caret row's visualStart) on the next row, snapped to that row's end, and the wanted column
    // is re-based on the new row unclamped - so a short row passed over doesn't lose it.
    class VerticalNavigationViewModel {
    public:
        using Ref = std::unique_ptr<VerticalNavigationViewModel>;
    public:
        VerticalNavigationViewModel() = default;
        virtual ~VerticalNavigationViewModel() = default;

        void HandleResize(const Rect &viewRect);

        virtual void OnNavigateDown(size_t rowsToMove, const Rect &viewRect, size_t nItems);
        virtual void OnNavigateUp(size_t rowsToMove, const Rect &viewRect,  size_t nItems);

        // Caret steps. Each returns false when there was nowhere to go (Up on the first row, ...).
        bool OnRowUp(const NavRowLayout &layout, const Rect &viewRect);
        bool OnRowDown(const NavRowLayout &layout, const Rect &viewRect);
        // Home: a continuation row's start first; else the first non-blank, and there column 0 (it toggles)
        void OnHome(const NavRowLayout &layout);
        // End: a wrapped row's end first (its last char - the end belongs to the next row), else the item's end
        void OnEnd(const NavRowLayout &layout);
        // Left at column 0 to the end of the item above, Right at the end to the start of the item below
        void OnStepLeft(const NavRowLayout &layout, const Rect &viewRect);
        void OnStepRight(const NavRowLayout &layout, const Rect &viewRect);

        // The caret's row in 'rows': a char on a row boundary belongs to the NEXT row, the end to the last
        static size_t RowOf(const std::vector<NavRow> &rows, size_t idxChar);
    protected:
        void PlaceOnRow(const NavRowLayout &layout, const NavRow &row, bool isLastRow, int rowColumn);
        void SetX(const NavRowLayout &layout, size_t idxChar);

    public:
        // Consider making this private
        LineCursor::Ref lineCursor = nullptr;
    };
    class VerticalNavigationVSCode : public VerticalNavigationViewModel {
    public:
        VerticalNavigationVSCode() = default;
        virtual ~VerticalNavigationVSCode() = default;

        void OnNavigateDown(size_t rowsToMove, const Rect &viewRect, size_t nItems) override;
        void OnNavigateUp(size_t rowsToMove, const Rect &viewRect,  size_t nItems) override;
    };
    class VerticalNavigationCLion : public VerticalNavigationViewModel {
    public:
        VerticalNavigationCLion() = default;
        virtual ~VerticalNavigationCLion() = default;

        void OnNavigateDown(size_t rowsToMove, const Rect &viewRect, size_t nItems) override;
        void OnNavigateUp(size_t rowsToMove, const Rect &viewRect,  size_t nItems) override;

    };


}

#endif //EDITOR_VERTICALNAVIGATIONVIEWMODEL_H
