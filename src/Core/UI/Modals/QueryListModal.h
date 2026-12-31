//
// An edit line with a result list below it (docs/modal_fixes.md §3.4 item 2). Each edit runs the query
// again; Up/Down/PageUp/PageDown walk the results (each move is previewed), Return commits the selected
// one, Esc cancels. Left/Right/Home/End/Backspace/Delete edit the line.
//
// Generic: a subclass supplies the rows for a query and decides what preview / commit / cancel mean
// (Find over the active document; later 'search everywhere').
//

#ifndef GOATEDIT_QUERYLISTMODAL_H
#define GOATEDIT_QUERYLISTMODAL_H

#include <string>
#include <vector>

#include "ModalView.h"
#include "Core/Line.h"
#include "Core/UI/Controllers/BaseController.h"

namespace gedit {
    class QueryListModal : public ModalView {
    public:
        QueryListModal(const std::string &newCaption, const std::u32string &prompt);
        virtual ~QueryListModal() = default;

        // Set the text (e.g. from a selection) and run the query
        void SetQuery(const std::u32string &query);
        const std::u32string &GetQuery() const {
            return input->Buffer();
        }

        // -1 when there are no results
        int GetSelectedRow() const {
            return idxSelected;
        }
        size_t GetNumRows() const {
            return rows.size();
        }

        bool OnAction(const EditorAction &kpAction) override;
        void OnKeyPress(const KeyPress &keyPress) override;
    protected:
        // The rows to list for this query (one line each)
        virtual std::vector<std::u32string> OnQuery(const std::u32string &query) = 0;
        // Text for the right of a row, dimmed - e.g. where a hit is. It wins over the row's own text.
        virtual std::u32string OnRowDetail(int idxRow) {
            return {};
        }
        // A row's text set apart - bold (All Actions: the view's own actions)
        virtual bool IsRowEmphasised(int idxRow) {
            return false;
        }
        // Screen lines per row - more when a subclass draws something under each row (the code a message points at)
        virtual int LinesPerRow() const {
            return 1;
        }
        // Line 'idxLine' (1 .. LinesPerRow() - 1) of row 'idxRow', at (x, y) within 'width' columns
        virtual void DrawRowLine(DrawContext &dc, int x, int y, int width, int idxRow, int idxLine) {}
        // The row selected when a query has run - the first unless a subclass knows better (the active file)
        virtual int OnInitialRow(const std::u32string &query) {
            return 0;
        }
        // The selection moved (-1: no results)
        virtual void OnPreview(int idxRow) {}
        // Return on a row
        virtual void OnCommit(int idxRow) {}
        // Esc
        virtual void OnCancel() {}
        // A row at the bottom naming the list's own keys ('Cmd+W : Close file') - none when empty
        virtual std::u32string OnStatusRow() {
            return {};
        }

        // Insert at the edit cursor (e.g. a paste) and run the query again - only up to the first line break
        void InsertText(const std::u32string &text);
        // The query again, as it is typed - for a subclass whose rows changed under it (a list that arrived later)
        void Requery() {
            RunQuery();
        }
        // Select a row after the rows changed under the selection (clamped; the list scrolls to it)
        void SelectRow(int idxRow) {
            Select(idxRow);
        }

        void OnClosed(bool wasCancelled) override;
        void DrawViewContents() override;
        Rect ComputeRect(const Rect &screenRect) override;
    private:
        void RunQuery();
        void Select(int idxRow);
        int ListHeight();
    private:
        std::u32string prompt;
        Line::Ref input = nullptr;
        Cursor inputCursor = {};
        BaseController inputController;

        std::vector<std::u32string> rows;
        int idxSelected = -1;
        int idxTopRow = 0;
        int idxCommitted = -1;
    };
}

#endif //GOATEDIT_QUERYLISTMODAL_H
