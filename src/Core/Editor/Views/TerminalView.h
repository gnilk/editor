//
// Created by gnilk on 22.02.2024.
//

#ifndef GOATEDIT_TERMINALVIEW_H
#define GOATEDIT_TERMINALVIEW_H

#include <functional>
#include <optional>
#include <string>
#include <unordered_map>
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
        // What a Cmd/Ctrl+click would open, underlined while the modifier is held over it (hitlist #92): per row it is on,
        // the absolute row and columns [start, end). For tests.
        struct UnderlineSpan {
            uint64_t abs = 0;
            int start = 0;
            int end = 0;
            bool operator==(const UnderlineSpan &other) const = default;
        };
        const std::vector<UnderlineSpan> &Underlined() const { return underlined; }
        // What would be underlined at a view cell: the rows as drawn (text, wrapped on, the absolute row shown or -1), a
        // URL first, else a 'file:line' whose file 'isFile' finds
        static std::vector<UnderlineSpan> OpenableSpansAt(const std::vector<std::u32string> &rows,
                                                          const std::vector<bool> &isWrapped,
                                                          const std::vector<int64_t> &absRows, int viewX, int viewY,
                                                          const std::function<bool(const std::string &)> &isFile);
        // The keymap's 'mouse:' binding for a left click with these modifiers is OpenPlaceAtClick
        static bool IsOpenPlaceClick(const std::string &keymapName, const MouseEvent &mouseEvent);

        // The line being typed at the prompt, wrapped at the view's width (hitlist #99): prompt + input from column 0 of
        // the first of 'nRows' bottom rows, the caret at (caretRow, caretCol) of them. A caret just past a full row is on
        // the next one. At most 'maxRows' rows - the first ones go past the top.
        struct InputRows {
            int nRows = 1;
            int caretRow = 0;
            int caretCol = 0;
            int skippedRows = 0;    // rows of it past the top of the view (the prompt's among them)
            bool operator==(const InputRows &other) const = default;
        };
        static InputRows LayoutInputRows(int promptLen, int inputLen, int caretX, int width, int maxRows);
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
        void ForwardDragToApp(const MouseEvent &mouseEvent);
        // A move with a modifier held and no button: underline what a click with it would open, if it opens anything
        void UnderlineAtPointer(const MouseEvent &mouseEvent);
        bool IsClickablePath(const std::string &path);
        void ClearUnderline();
        void DrawUnderline(DrawContext &dc);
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
        // The button of a press that went to the app (it reports the mouse): its drag is the app's - the moves and the
        // release go to it, not to our selection (open-bugs #44). kButtonNone: no such drag
        int appDragButton = MouseEvent::kButtonNone;
        // Under the pointer while the open-modifier is held; the paths looked up meanwhile (a file or not), so a move along a
        // word doesn't ask the file system again
        std::vector<UnderlineSpan> underlined;
        std::unordered_map<std::string, bool> checkedPaths;
    };
}

#endif //GOATEDIT_TERMINALVIEW_H
