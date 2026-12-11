//
// Created by gnilk on 22.02.2024.
//

#ifndef GOATEDIT_TERMINALVIEW_H
#define GOATEDIT_TERMINALVIEW_H

#include <optional>
#include <string>
#include <vector>

#include "Core/Editor/Controllers/TerminalController.h"
#include "Core/RuntimeConfig.h"
#include "Core/TerminalScreen.h"
#include "Core/TerminalSelection.h"
#include "Core/UI/Graphics/DrawContext.h"
#include "Core/UI/Views/ViewBase.h"
#include "logger.h"

namespace gedit {
    class TerminalView : public ViewBase {
    public:
        TerminalView() = default;
        explicit TerminalView(const Rect &viewArea) : ViewBase(viewArea) {
        }
        virtual ~TerminalView() = default;

        // Its config section, resolved (TerminalController::SetSettings) - before the view is initialized
        void SetSettings(const ConfigNode &settings) { controller.SetSettings(settings); }

        void InitView() override;
        void ReInitView() override;
        void OnKeyPress(const KeyPress &keyPress) override;
        void DrawViewContents() override;

        bool OnAction(const EditorAction &kpAction) override;
        bool OnMouseEvent(const MouseEvent &mouseEvent) override;
        // A plain left press selects (usability §23 part 2): the moves after it drag the selection
        bool KeepsDragAfterPress(const MouseEvent &press) override;
        void OnMouseDrag(const MouseEvent &mouseEvent) override;

        // What a copy would take now - empty without a selection. For tests.
        std::u32string SelectedText();
        // The I-beam: what is under the pointer is text
        std::optional<kPointerShape> PointerShapeAt(int x, int y) override {
            return viewRect.PointInRect(x, y) ? std::optional(kPointerShape::kText) : std::nullopt;
        }

        const std::u32string &GetStatusBarAbbreviation() override {
            static std::u32string defaultAbbr = U"TRM";
            return defaultAbbr;
        }

        // The embedded controller - exposed so the session orchestrator (Editor::SaveSession) can drive
        // scrollback persistence (terminal-scrollback.md §8) through it.
        TerminalController &GetController() { return controller; }

    protected:
        void OnActivate(bool isActive) override;
        bool OnActionCommitLine();

    private:
        void PasteFromClipboard();
        // Cmd/Ctrl+click (the keymap's 'mouse:' OpenPlaceAtClick): the URL written where the press was, opened in the
        // browser; else the 'file:line' there, opened in the editor
        void OpenPlaceAtClick();
        bool OpenUrlAtClick();
        // The file 'path' names, as the shell in this terminal sees it, else as the last build does; empty when none has it
        std::string ResolveClickedPath(const std::string &path);
        bool ForwardMouseToApp(const MouseEvent &mouseEvent);
        void DrawAppFrame(DrawContext &dc, const TerminalScreen &screen, const TerminalScreen::Frame &frame,
                          int viewHeight);
        void DrawAppScreen(DrawContext &dc, const TerminalScreen &screen, const TerminalScreen::Frame &frame,
                           int viewHeight);
        void DrawScreenRow(DrawContext &dc, const TerminalScreen::Row &row, int y);
        void RecordDrawnRow(int y, const std::u32string &text, int x = 0);
        void DrawTerminal(DrawContext &dc);
        // The selection over the rows just drawn, in the editor's selection colour
        void DrawSelection(DrawContext &dc);
        // The selection's cell under the pointer; past the top / bottom of the rows drawn, the row beyond them
        std::optional<TerminalSelection::Pos> SelectionCellAt(const MouseEvent &mouseEvent);
        // A row as the selection reads it: as drawn when it is on the view, else from the screen. Caller holds screenLock.
        std::u32string SelectionRowText(uint64_t abs);
        bool CopySelection();
        void ClearSelection();
        static Cursor::Shape ToCursorShape(gnilk::vt::CursorShape shape);

    private:
        TerminalController controller;
        gnilk::ILogger *logger = nullptr;
        // Cached from its settings ("lines_per_scroll_wheel_notch") in InitView/ReInitView.
        int linesPerScrollWheelNotch = 3;
        // Grid row drawn on view row 0 while an app owns the terminal (set by the draw, read by mouse reporting):
        // grid y = view y + this. 0 on the alternate screen; a foreground job is drawn bottom-anchored.
        int gridRowAtViewTop = 0;
        // The text of each view row as last drawn, one character per cell - what a click is on
        std::vector<std::u32string> drawnRows;
        // Per view row: it continues on the next one (the terminal wrapped it) - a URL across them is one
        std::vector<bool> drawnWrapped;
        // Per view row: the absolute row it shows, -1 for none (blank padding, the 'scrolled' line)
        std::vector<int64_t> drawnAbs;
        // The mouse selection, in absolute rows; made on the main screen or the alternate one - it goes when that changes
        TerminalSelection selection;
        bool isSelectionOnAltScreen = false;

        // The cell of the last press, view relative - read by OpenPlaceAtClick
        std::optional<Point> pressedCell;
    };
}

#endif //GOATEDIT_TERMINALVIEW_H
