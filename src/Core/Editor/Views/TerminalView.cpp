//
// Created by gnilk on 22.02.2024.
//

#include <algorithm>
#include <filesystem>
#include <mutex>

#include "TerminalView.h"
#include "Core/ActionHelper.h"
#include "Core/Build/TextPlace.h"
#include "Core/Platform.h"
#include "Core/Process.h"
#include "Core/RuntimeConfig.h"
#include "Core/TextUrl.h"
#include "Core/Editor.h"
#include "Core/Editor/LineRender.h"
#include "Core/PathUtil.h"
#include "Core/TextBuffer.h"
#include "Core/UnicodeHelper.h"

using namespace gedit;

void TerminalView::InitView() {
    logger = gnilk::Logger::GetLogger("TerminalView");
    auto screen = RuntimeConfig::Instance().GetScreen();
    logger->Debug("InitView!");
    if (viewRect.IsEmpty()) {
        viewRect = screen->Dimensions();
    }
    window = screen->CreateWindow(viewRect, WindowBase::kWin_Visible, WindowBase::kWinDeco_None);
    window->SetCaption("Terminal");

    controller.Begin();

    linesPerScrollWheelNotch = controller.Settings().GetInt("lines_per_scroll_wheel_notch", 3);

    // Size the terminal screen to the full content area.
    // The grid's last row is the cursor row (prompt); it is rendered as the input
    // composition line in DrawViewContents rather than in the history loop.
    auto &dc = window->GetContentDC();
    controller.Resize(dc.GetRect().Width(), dc.GetRect().Height());
}

void TerminalView::ReInitView() {
    logger->Debug("ReInitialize View!");
    auto screen = RuntimeConfig::Instance().GetScreen();
    if (viewRect.IsEmpty()) {
        viewRect = screen->Dimensions();
    }
    window = screen->UpdateWindow(window, viewRect, WindowBase::kWin_Visible, WindowBase::kWinDeco_None);

    linesPerScrollWheelNotch = controller.Settings().GetInt("lines_per_scroll_wheel_notch", 3);

    auto &dc = window->GetContentDC();
    controller.Resize(dc.GetRect().Width(), dc.GetRect().Height());
}

void TerminalView::OnActivate(bool isActivated) {
    logger->Debug("OnActive, isActivated: %s", isActivated ? "yes" : "no");
    controller.SetFocus(isActivated);
    if (!isActivated) {
        parentView->RestoreContentHeight();
    } else {
        parentView->RestoreContentHeight();
        Editor::Instance().SetActiveKeyMapping(controller.Settings().GetStr("keymap", "terminal_keymap"));
        // With several terminals (hitlist #53) the one in use gets dot-command output and the JS console
        controller.RegisterAsOutputConsole();
    }
}

void TerminalView::OnKeyPress(const KeyPress &keyPress) {
    logger->Debug("OnKeyPress");
    // Typing goes on - the selection was for a copy before it
    ClearSelection();
    auto strCursor = cursor;
    size_t dummyLineIndex = 0;
    if (controller.HandleKeyPress(strCursor, dummyLineIndex, keyPress)) {
        cursor = strCursor;
        return;
    }
    ViewBase::OnKeyPress(keyPress);
}

bool TerminalView::OnAction(const EditorAction &kpAction) {
    // Copy with a selection: Cmd+C on the Mac, Ctrl+Shift+C on Linux / Windows (Ctrl+C stays the interrupt) - before
    // the app gets the key, whatever runs
    if ((kpAction.action == kAction::kActionCopyToClipboard) && !TerminalController::IsInterruptKey(kpAction.keyPress) &&
        CopySelection()) {
        return true;
    }
    // Paging the view keeps the selection (it is in absolute rows); anything else goes on from here
    switch (kpAction.uiAction) {
        case kUIAction::kUIActionPageUp :
        case kUIAction::kUIActionPageDown :
        case kUIAction::kUIActionBufferStart :
        case kUIAction::kUIActionBufferEnd :
            break;
        default:
            if (kpAction.action != kAction::kActionCopyToClipboard) {
                ClearSelection();
            }
            break;
    }
    if (kpAction.action == kAction::kActionPasteFromClipboard) {
        PasteFromClipboard();
        return true;
    }
    // A click's - never the app's, whatever runs
    if (kpAction.action == kAction::kActionOpenPlaceAtClick) {
        OpenPlaceAtClick();
        return true;
    }
    // An app owns the terminal (alt screen, foreground job) or readline owns the line: the action's key goes to
    // the pty. Escape-hatch actions (view/buffer switching, resizing, Cmd) come back unhandled - the view takes
    // its own (resize) and the rest falls through to the editor.
    if (controller.IsAppActive() || controller.DoesShellOwnLineEditing()) {
        if (controller.ForwardActionToShell(kpAction)) {
            return true;
        }
        return ViewBase::OnAction(kpAction);
    }
    if (kpAction.uiAction == kUIAction::kUIActionCommitLine) {
        return OnActionCommitLine();
    }
    if (controller.OnAction(kpAction)) {
        cursor.position.x = controller.GetCursorXPos();
        return true;
    }
    return ViewBase::OnAction(kpAction);
}

// What another application put on the OS pasteboard first (E.18: paste round-trips through the external item)
void TerminalView::PasteFromClipboard() {
    auto screen = RuntimeConfig::Instance().GetScreen();
    if (screen != nullptr) {
        screen->UpdateClipboardData();
    }
    auto item = Editor::Instance().GetClipBoard().Top();
    if (item == nullptr) {
        return;
    }
    controller.Paste(item->AsText());
    cursor.position.x = controller.GetCursorXPos();
    InvalidateView();
}

bool TerminalView::OnMouseEvent(const MouseEvent &mouseEvent) {
    // The modifier let go, or the pointer went elsewhere
    if (mouseEvent.kind == MouseEvent::kMouseEventKind_Leave) {
        ClearUnderline();
        return true;
    }
    // The terminal scrolls - and tells an app - by whole notches: a trackpad's fraction of one does nothing until they
    // add up
    if ((mouseEvent.kind == MouseEvent::kMouseEventKind_Wheel) && (mouseEvent.wheelDelta == 0)) {
        return true;
    }
    if (mouseEvent.kind == MouseEvent::kMouseEventKind_Press) {
        // A new press: an app drag before it is over (its release was lost)
        appDragButton = MouseEvent::kButtonNone;
    }
    if (controller.IsAppActive()) {
        // Shift keeps the mouse for the editor even when the app reports it (xterm's override); 'mouse_to_app: no' in the
        // tab's section keeps it always - drag, double / triple click select, as with no app (usability §24)
        bool isShift = (mouseEvent.modifiers & (Keyboard::kMod_LeftShift | Keyboard::kMod_RightShift)) != 0;
        bool isMouseToApp = controller.Settings().GetBool("mouse_to_app", true);
        // The wheel on the alt screen is the app's all the same: there is no scrollback to scroll (Claude Code full
        // screen) - 'no' keeps the clicks and drags for selecting
        bool isAltScreenWheel = (mouseEvent.kind == MouseEvent::kMouseEventKind_Wheel) && controller.GetScreen().IsAltScreen();
        if (!isShift && (isMouseToApp || isAltScreenWheel) && ForwardMouseToApp(mouseEvent)) {
            if (mouseEvent.kind == MouseEvent::kMouseEventKind_Press) {
                appDragButton = mouseEvent.button;
            }
            return true;
        }
        // Alt-screen apps (vi/less) own scrolling themselves (§5.2: never scrollable here)
        if (controller.GetScreen().IsAltScreen() && (mouseEvent.kind == MouseEvent::kMouseEventKind_Wheel)) {
            return false;
        }
    }
    // No button, a modifier held (RootView: a buttonless move) - if it is the one a click opens with, what it would open
    if ((mouseEvent.kind == MouseEvent::kMouseEventKind_Move) && (mouseEvent.button == MouseEvent::kButtonNone)) {
        UnderlineAtPointer(mouseEvent);
        return true;
    }
    if (mouseEvent.kind == MouseEvent::kMouseEventKind_Press) {
        auto origin = GetContentRect().TopLeft();
        pressedCell = Point(mouseEvent.x - origin.x, mouseEvent.y - origin.y);
        // What the click stands for (Cmd/Ctrl+click: OpenPlaceAtClick) - from the keymap's 'mouse:' section
        if (Editor::Instance().DispatchMouseBinding(controller.Settings().GetStr("keymap", "terminal_keymap"), mouseEvent)) {
            return true;
        }
        // A plain left press: a selection starts - characters once it is dragged, a word on a double click, a line on
        // a triple one. A press that selects nothing drops the one there was.
        ClearSelection();
        if (mouseEvent.button != MouseEvent::kButtonLeft) {
            return false;
        }
        auto cell = SelectionCellAt(mouseEvent);
        if (!cell.has_value()) {
            return false;
        }
        auto unit = (mouseEvent.clicks >= 3) ? TerminalSelection::kUnit::kLine :
                    (mouseEvent.clicks == 2) ? TerminalSelection::kUnit::kWord : TerminalSelection::kUnit::kChar;
        {
            std::lock_guard<std::mutex> guard(controller.GetScreenLock());
            isSelectionOnAltScreen = controller.GetScreen().IsAltScreen();
            auto &screen = controller.GetScreen();
            selection.Start(*cell, unit, [this](uint64_t abs) { return SelectionRowText(abs); },
                            [&screen](uint64_t abs) { return screen.IsAbsRowWrapped(abs); });
        }
        InvalidateView();
        return true;
    }
    if (mouseEvent.kind != MouseEvent::kMouseEventKind_Wheel) {
        return ViewBase::OnMouseEvent(mouseEvent);
    }
    controller.ScrollViewport(-(int64_t)mouseEvent.wheelDelta * linesPerScrollWheelNotch);
    InvalidateView();
    return true;
}

// A left press OnMouseEvent took for a selection (not a Cmd/Ctrl+click), or any press it forwarded to the app - that
// drag is the app's, wherever the pointer goes
bool TerminalView::KeepsDragAfterPress(const MouseEvent &press) {
    if ((appDragButton != MouseEvent::kButtonNone) && (press.button == appDragButton)) {
        return true;
    }
    return (press.button == MouseEvent::kButtonLeft) &&
           ((press.modifiers & (Keyboard::CtrlMask() | Keyboard::CmdMask() | Keyboard::AltMask())) == 0);
}

// Each move takes the selection to the pointer; past the top or the bottom the view scrolls a row a move, so a drag
// reaches into the scrollback. A drag the app has: the moves and the release go to it.
void TerminalView::OnMouseDrag(const MouseEvent &mouseEvent) {
    if (appDragButton != MouseEvent::kButtonNone) {
        ForwardDragToApp(mouseEvent);
        return;
    }
    if (mouseEvent.kind != MouseEvent::kMouseEventKind_Move) {
        return;
    }
    auto contentRect = GetContentRect();
    int viewY = mouseEvent.y - contentRect.TopLeft().y;
    if (viewY < 0) {
        controller.ScrollViewport(-1);
    } else if ((viewY >= contentRect.Height()) && !controller.IsFollowingBottom()) {
        controller.ScrollViewport(1);
    }
    auto cell = SelectionCellAt(mouseEvent);
    if (!cell.has_value()) {
        return;
    }
    {
        std::lock_guard<std::mutex> guard(controller.GetScreenLock());
        auto &screen = controller.GetScreen();
        selection.Extend(*cell, [this](uint64_t abs) { return SelectionRowText(abs); },
                         [&screen](uint64_t abs) { return screen.IsAbsRowWrapped(abs); });
    }
    InvalidateView();
}

std::optional<TerminalSelection::Pos> TerminalView::SelectionCellAt(const MouseEvent &mouseEvent) {
    auto origin = GetContentRect().TopLeft();
    int viewY = mouseEvent.y - origin.y;
    int col = std::max(0, mouseEvent.x - origin.x);
    // The rows that show an absolute row - blank padding and the 'scrolled' line show none
    int firstShown = -1;
    int lastShown = -1;
    for (int y = 0; y < (int)drawnAbs.size(); y++) {
        if (drawnAbs[(size_t)y] >= 0) {
            firstShown = (firstShown < 0) ? y : firstShown;
            lastShown = y;
        }
    }
    if (firstShown < 0) {
        return {};
    }
    if (viewY < firstShown) {
        // Above the text: the row before the first shown, from its start
        auto abs = (uint64_t)drawnAbs[(size_t)firstShown];
        bool isAbove = (viewY < 0) && (abs > controller.GetScreen().ScrollbackBase());
        return TerminalSelection::Pos{isAbove ? abs - 1 : abs, 0};
    }
    if (viewY > lastShown) {
        // Below it: the last row shown, to its end
        auto abs = (uint64_t)drawnAbs[(size_t)lastShown];
        return TerminalSelection::Pos{abs, std::max(col, (int)drawnRows[(size_t)lastShown].size())};
    }
    return TerminalSelection::Pos{(uint64_t)drawnAbs[(size_t)viewY], col};
}

std::u32string TerminalView::SelectionRowText(uint64_t abs) {
    for (size_t y = 0; y < drawnAbs.size(); y++) {
        if (drawnAbs[y] == (int64_t)abs) {
            return drawnRows[y];
        }
    }
    auto &screen = controller.GetScreen();
    auto located = screen.RowAtAbs(abs);
    if (auto *line = std::get_if<Line::Ref>(&located)) {
        return (*line)->Buffer();
    }
    if (auto *gridRow = std::get_if<const TerminalScreen::Row *>(&located)) {
        std::u32string text;
        for (auto &cell : **gridRow) {
            text.push_back((cell.ch == 0) ? U'\0' : cell.ch);
        }
        return text;
    }
    return {};
}

std::u32string TerminalView::SelectedText() {
    std::lock_guard<std::mutex> guard(controller.GetScreenLock());
    auto &screen = controller.GetScreen();
    return selection.Text([this](uint64_t abs) { return SelectionRowText(abs); },
                          [&screen](uint64_t abs) { return screen.IsAbsRowWrapped(abs); });
}

// Through the OS pasteboard, as every copy (E.18). False: nothing selected - the key does what it did before
bool TerminalView::CopySelection() {
    if (!selection.IsActive()) {
        return false;
    }
    auto text = SelectedText();
    if (text.empty()) {
        return false;
    }
    Editor::Instance().GetClipBoard().CopyText(text);
    return true;
}

void TerminalView::ClearSelection() {
    if (selection.IsActive()) {
        selection.Clear();
        InvalidateView();
    }
}

// The rows on the view the selection covers, as one overlay from its first cell to the cell after its last - a part
// above or below the view starts at the top / ends past the bottom
void TerminalView::DrawSelection(DrawContext &dc) {
    dc.ClearOverlays();
    if (!selection.IsActive()) {
        return;
    }
    auto [first, last] = selection.Range();
    std::optional<Point> start;
    std::optional<Point> end;
    int lastShown = -1;
    for (int y = 0; y < (int)drawnAbs.size(); y++) {
        auto abs = drawnAbs[(size_t)y];
        if (abs < 0) {
            continue;
        }
        lastShown = y;
        if (!start.has_value() && ((uint64_t)abs >= first.abs) && ((uint64_t)abs <= last.abs)) {
            start = Point(((uint64_t)abs == first.abs) ? first.col : 0, y);
        }
        if ((uint64_t)abs == last.abs) {
            end = Point(last.col, y);
        }
    }
    if (!start.has_value()) {
        return;
    }
    if (!end.has_value()) {
        end = Point(0, lastShown + 1);
    }
    DrawContext::Overlay overlay;
    overlay.Set(*start, *end);
    overlay.color = Editor::Instance().GetTheme()->GetContentColors()["selection"];
    overlay.isActive = true;
    dc.AddOverlay(overlay);
    for (int y = start->y; y <= std::min(end->y, (int)drawnAbs.size() - 1); y++) {
        dc.DrawLineOverlays(y);
    }
    dc.ClearOverlays();
}

// The app's drag (open-bugs #44): each move with the pressed button held, the release - at the cell under the pointer,
// clamped into the view when it is outside (as xterm reports it), so the app hears the end of a drag past the edge
void TerminalView::ForwardDragToApp(const MouseEvent &mouseEvent) {
    auto contentRect = GetContentRect();
    auto origin = contentRect.TopLeft();
    MouseEvent event = mouseEvent;
    event.x = std::clamp(event.x, origin.x, origin.x + std::max(contentRect.Width() - 1, 0));
    event.y = std::clamp(event.y, origin.y, origin.y + std::max(contentRect.Height() - 1, 0));
    event.button = appDragButton;
    if (mouseEvent.kind == MouseEvent::kMouseEventKind_Release) {
        appDragButton = MouseEvent::kButtonNone;
    }
    if ((event.kind == MouseEvent::kMouseEventKind_Move) || (event.kind == MouseEvent::kMouseEventKind_Release)) {
        ForwardMouseToApp(event);
    }
}

// Mouse reporting (?1000/1002/1003, SGR or X10 bytes): the event at its grid cell, if the app's mode reports it
bool TerminalView::ForwardMouseToApp(const MouseEvent &mouseEvent) {
    using gnilk::vt::MouseAction;
    using gnilk::vt::MouseButton;
    auto origin = GetContentRect().TopLeft();
    int x = mouseEvent.x - origin.x;
    int y = mouseEvent.y - origin.y + gridRowAtViewTop;
    if ((x < 0) || (y < 0)) {
        return false;
    }
    uint8_t modifiers = gnilk::vt::kModNone;
    if (mouseEvent.modifiers & (Keyboard::kMod_LeftAlt | Keyboard::kMod_RightAlt)) {
        modifiers |= gnilk::vt::kModAlt;
    }
    if (mouseEvent.modifiers & (Keyboard::kMod_LeftCtrl | Keyboard::kMod_RightCtrl)) {
        modifiers |= gnilk::vt::kModCtrl;
    }
    // SDL numbers the buttons 1 left, 2 middle, 3 right; a move without one (a modifier held) is plain motion
    auto button = (mouseEvent.button == MouseEvent::kButtonNone) ? MouseButton::kNone :
                  (mouseEvent.button == MouseEvent::kButtonMiddle) ? MouseButton::kMiddle :
                  (mouseEvent.button == MouseEvent::kButtonRight) ? MouseButton::kRight : MouseButton::kLeft;
    switch (mouseEvent.kind) {
        case MouseEvent::kMouseEventKind_Press:
            return controller.ForwardMouse(button, MouseAction::kPress, x, y, modifiers);
        case MouseEvent::kMouseEventKind_Release:
            return controller.ForwardMouse(button, MouseAction::kRelease, x, y, modifiers);
        case MouseEvent::kMouseEventKind_Move:
            return controller.ForwardMouse(button, MouseAction::kMotion, x, y, modifiers);
        case MouseEvent::kMouseEventKind_Hover:
            return controller.ForwardMouse(MouseButton::kNone, MouseAction::kMotion, x, y, modifiers);
        case MouseEvent::kMouseEventKind_Leave:
        case MouseEvent::kMouseEventKind_Pinch:
            return false;
        case MouseEvent::kMouseEventKind_Wheel: {
            auto wheel = (mouseEvent.wheelDelta > 0) ? MouseButton::kWheelUp : MouseButton::kWheelDown;
            bool isSent = false;
            for (int i = 0; i < std::abs(mouseEvent.wheelDelta); i++) {
                isSent = controller.ForwardMouse(wheel, MouseAction::kPress, x, y, modifiers) || isSent;
            }
            return isSent;
        }
    }
    return false;
}

// Only when the modifiers are the ones the keymap's 'mouse:' OpenPlaceAtClick binding clicks with - the underline says
// what that click would do
void TerminalView::UnderlineAtPointer(const MouseEvent &mouseEvent) {
    std::vector<UnderlineSpan> spans;
    if (IsOpenPlaceClick(controller.Settings().GetStr("keymap", "terminal_keymap"), mouseEvent)) {
        auto origin = GetContentRect().TopLeft();
        spans = OpenableSpansAt(drawnRows, drawnWrapped, drawnAbs, mouseEvent.x - origin.x, mouseEvent.y - origin.y,
                                [this](const std::string &path) { return IsClickablePath(path); });
    }
    if (spans != underlined) {
        underlined = std::move(spans);
        InvalidateView();
    }
}

bool TerminalView::IsOpenPlaceClick(const std::string &keymapName, const MouseEvent &mouseEvent) {
    auto keymap = Editor::Instance().GetKeyMapping(keymapName);
    if (keymap == nullptr) {
        return false;
    }
    MouseEvent click = mouseEvent;
    click.kind = MouseEvent::kMouseEventKind_Press;
    click.button = MouseEvent::kButtonLeft;
    click.clicks = 1;
    auto action = keymap->ActionFromMouse(click);
    return action.has_value() && (action->action == kAction::kActionOpenPlaceAtClick);
}

// As OpenPlaceAtClick reads the cell: a URL (on every row it is wrapped over), else a 'file:line' whose file is there.
// View-relative cell in, absolute rows out - output that scrolls the rows keeps the underline on its text.
std::vector<TerminalView::UnderlineSpan> TerminalView::OpenableSpansAt(const std::vector<std::u32string> &rows,
                                                                       const std::vector<bool> &isWrapped,
                                                                       const std::vector<int64_t> &absRows, int viewX,
                                                                       int viewY,
                                                                       const std::function<bool(const std::string &)> &isFile) {
    std::vector<UnderlineSpan> spans;
    if ((viewX < 0) || (viewY < 0) || ((size_t)viewY >= rows.size())) {
        return spans;
    }
    auto absOf = [&absRows](size_t row) {
        return (row < absRows.size()) ? absRows[row] : (int64_t)-1;
    };
    for (auto &span : TextUrl::SpansAt(rows, isWrapped, (size_t)viewY, (size_t)viewX)) {
        if (absOf(span.idxRow) >= 0) {
            spans.push_back({(uint64_t)absOf(span.idxRow), (int)span.start, (int)span.end});
        }
    }
    if (!spans.empty()) {
        return spans;
    }
    auto place = TextPlace::At(rows[(size_t)viewY], (size_t)viewX);
    if (place.has_value() && (absOf((size_t)viewY) >= 0) && isFile(place->path)) {
        spans.push_back({(uint64_t)absOf((size_t)viewY), (int)place->start, (int)place->end});
    }
    return spans;
}

bool TerminalView::IsClickablePath(const std::string &path) {
    auto it = checkedPaths.find(path);
    if (it != checkedPaths.end()) {
        return it->second;
    }
    bool isFile = !ResolveClickedPath(path).empty();
    checkedPaths[path] = isFile;
    return isFile;
}

// The files may come and go before the modifier is held again
void TerminalView::ClearUnderline() {
    checkedPaths.clear();
    if (!underlined.empty()) {
        underlined.clear();
        InvalidateView();
    }
}

// Under the rows just drawn that show the underlined text, in the terminal's foreground colour
void TerminalView::DrawUnderline(DrawContext &dc) {
    if (underlined.empty()) {
        return;
    }
    dc.SetColor(Editor::Instance().GetTheme()->GetTerminalColor().GetColor("foreground"),
                Editor::Instance().GetTheme()->GetTerminalColor().GetColor("background"));
    for (auto &span : underlined) {
        for (size_t y = 0; y < drawnAbs.size(); y++) {
            if (drawnAbs[y] == (int64_t)span.abs) {
                dc.DrawUnderline(span.start, (int)y, span.end - span.start);
            }
        }
    }
}

bool TerminalView::OnActionCommitLine() {
    controller.CommitLine();
    return true;
}

void TerminalView::DrawViewContents() {
    auto &dc = window->GetContentDC();
    DrawTerminal(dc);
    DrawSelection(dc);
    DrawUnderline(dc);
}

void TerminalView::DrawTerminal(DrawContext &dc) {
    dc.ResetDrawColors();
    auto termColors = Editor::Instance().GetTheme()->GetTerminalColor();
    dc.SetColor(termColors.GetColor("foreground"), termColors.GetColor("background"));
    dc.Clear();

    // Before taking the lock - IsAppActive takes it too
    bool isAppActive = controller.IsAppActive();

    std::lock_guard<std::mutex> guard(controller.GetScreenLock());
    auto &screen = controller.GetScreen();
    int viewHeight = dc.GetRect().Height();
    drawnRows.assign((size_t)std::max(0, viewHeight), std::u32string());
    drawnWrapped.assign((size_t)std::max(0, viewHeight), false);
    drawnAbs.assign((size_t)std::max(0, viewHeight), -1);
    // Output that switched screens rewrote the rows the selection was on
    if (selection.IsActive() && (screen.IsAltScreen() != isSelectionOnAltScreen)) {
        selection.Clear();
    }
    // The editor's bar at the local prompt; an app's own caret (DECSCUSR, DECTCEM) while it owns the terminal
    cursor.shape = Cursor::Shape::kBar;
    cursor.isVisible = true;

    // An app's screen: during a synchronized update (?2026) the frame from before it - whatever else asks for a
    // redraw meanwhile (other views, the caret) - so a half-drawn frame is never shown
    bool isAppScreen = screen.IsAltScreen() || (isAppActive && controller.IsFollowingBottom());
    auto heldFrame = controller.IsHoldingRedraw() ? screen.GetHeldFrame() : nullptr;
    if ((heldFrame != nullptr) && (isAppScreen || heldFrame->isAltScreen)) {
        DrawAppFrame(dc, screen, *heldFrame, viewHeight);
        return;
    }
    if (isAppScreen) {
        DrawAppFrame(dc, screen, screen.CaptureFrame(), viewHeight);
        return;
    }

    // Shell mode: scrollback + grid history above. The history window is H = scrollback ++
    // grid[0..cursorGridRow), addressed by abs id (§3.1/§5.2 of docs/terminal-scrollback.md).
    LineRender lineRender(dc);
    uint64_t historyTop    = screen.ScrollbackBase();
    uint64_t historyBottom = screen.AbsRowCount();   // exclusive — the live/cursor row is NOT in H

    auto drawAbsRow = [&](uint64_t abs, int viewY) {
        drawnWrapped[(size_t)viewY] = screen.IsAbsRowWrapped(abs);
        drawnAbs[(size_t)viewY] = (int64_t)abs;
        auto resolved = screen.RowAtAbs(abs);
        if (std::holds_alternative<Line::Ref>(resolved)) {
            auto historyLine = screen.ResolveHistoryLine(std::get<Line::Ref>(resolved));
                lineRender.DrawLine(0, viewY, historyLine);
                RecordDrawnRow(viewY, historyLine->Buffer());
        } else if (std::holds_alternative<const TerminalScreen::Row *>(resolved)) {
            DrawScreenRow(dc, *std::get<const TerminalScreen::Row *>(resolved), viewY);
        }
        // monostate (evicted/out of range) — line was already cleared, leave it blank.
    };

    if (!controller.IsFollowingBottom()) {
        // Scrolled: the top-visible row is pinned to anchorAbsRow (stays stationary as new
        // output appends below) — no input composite, you're not at the prompt.
        uint64_t windowTop = std::clamp(controller.GetAnchorAbsRow(), historyTop, historyBottom);

        for (int viewY = 0; viewY < viewHeight - 1; viewY++) {
            dc.ClearLine(viewY);
            uint64_t abs = windowTop + (uint64_t)viewY;
            if (abs < historyBottom) {
                drawAbsRow(abs, viewY);
            }
        }

        // Bottom row: a "scrolled" affordance instead of the prompt/input composite.
        int affordanceRow = viewHeight - 1;
        dc.ClearLine(affordanceRow);
        uint64_t shown    = std::min((uint64_t)(viewHeight - 1), historyBottom - windowTop);
        uint64_t below    = historyBottom - (windowTop + shown);   // rows + live prompt not yet shown
        std::u32string affordance = U"-- scrolled, " + UnicodeHelper::utf8to32(std::to_string(below))
                                   + U" more line" + (below == 1 ? U"" : U"s") + U" below (End to return) --";
        dc.SetColor(termColors.GetColor("background"), termColors.GetColor("foreground"));
        dc.DrawStringAt(0, affordanceRow, affordance);

        cursor.position.y = affordanceRow;
        cursor.position.x = 0;
        return;
    }

    int cursorGridRow = screen.GetCursorPos().y;
    int promptLen     = screen.GetCursorPos().x;
    auto inputLine = controller.GetInputLine();
    bool isLocalInput = !controller.DoesShellOwnLineEditing();
    // The prompt and what is typed after it, over as many bottom rows as they need (#99)
    // GetCursorXPos is the grid column (prompt included) - the layout wants the caret's place in the input
    auto inputRows = isLocalInput ? LayoutInputRows(promptLen, (int)inputLine->Length(), controller.GetCursorXPos() - promptLen,
                                                    dc.GetRect().Width(), viewHeight)
                                  : InputRows{};
    int historyViewRows = viewHeight - inputRows.nRows;

    // Following the bottom (default): anchor content to the bottom with blank space at the top
    // when it is shorter than the view (standard terminal behaviour — content flows up from prompt).
    int historyRows = (int)(historyBottom - historyTop);
    uint64_t windowTop = historyBottom - (uint64_t)std::min(historyRows, std::max(historyViewRows, 0));
    int blankRows = std::max(0, historyViewRows - historyRows);

    for (int viewY = 0; viewY < historyViewRows; viewY++) {
        dc.ClearLine(viewY);
        if (viewY < blankRows) {
            continue;
        }
        drawAbsRow(windowTop + (uint64_t)(viewY - blankRows), viewY);
    }

    // The bottom rows: the prompt portion using DrawScreenRow so per-cell colors are preserved, then the user's
    // inputLine text after it, wrapped at the view's width
    int inputViewRow = viewHeight - inputRows.nRows;
    for (int y = inputViewRow; y < viewHeight; y++) {
        dc.ClearLine(y);
    }
    drawnAbs[(size_t)inputViewRow] = (int64_t)historyBottom;

    auto &cursorRow = screen.GetRow(cursorGridRow);

    if (controller.DoesShellOwnLineEditing()) {
        // Shell completion in progress: readline owns the line and has echoed the whole
        // prompt+input into the grid row, so render it directly and place the caret at
        // the grid cursor (no inputLine composite — that would double the text).
        DrawScreenRow(dc, cursorRow, inputViewRow);
        cursor.position.y = inputViewRow;
        cursor.position.x = screen.GetCursorPos().x;
        return;
    }

    if ((promptLen > 0) && (inputRows.skippedRows == 0)) {
        TerminalScreen::Row promptPart(cursorRow.begin(),
                                      cursorRow.begin() + std::min(promptLen, (int)cursorRow.size()));
        DrawScreenRow(dc, promptPart, inputViewRow);
    }

    dc.SetColor(termColors.GetColor("foreground"), termColors.GetColor("background"));
    // Row by row from where the prompt ends; the rows it goes on over are recorded as wrapped, so a selection or a
    // URL across them reads as one line. Rows that went past the top (a line taller than the view) are not drawn.
    int width = std::max(dc.GetRect().Width(), 1);
    auto &text = inputLine->Buffer();
    int firstRow = viewHeight - inputRows.nRows;
    int skippedRows = inputRows.skippedRows;
    size_t idxChar = 0;
    for (int row = 0; idxChar < text.size(); row++) {
        int startCol = (row == 0) ? std::min(promptLen, width) : 0;
        size_t nChars = std::min(text.size() - idxChar, (size_t)std::max(width - startCol, 0));
        int viewY = firstRow + row - std::max(skippedRows, 0);
        if ((viewY >= firstRow) && (viewY < viewHeight)) {
            auto part = text.substr(idxChar, nChars);
            dc.DrawStringAt(startCol, viewY, part);
            RecordDrawnRow(viewY, part, startCol);
            drawnWrapped[(size_t)viewY] = (idxChar + nChars < text.size());
        }
        idxChar += nChars;
    }

    cursor.position.y = firstRow + inputRows.caretRow;
    cursor.position.x = inputRows.caretCol;
}

TerminalView::InputRows TerminalView::LayoutInputRows(int promptLen, int inputLen, int caretX, int width, int maxRows) {
    InputRows rows;
    width = std::max(width, 1);
    maxRows = std::max(maxRows, 1);
    int caretPos = promptLen + caretX;
    int lastPos = std::max(promptLen + inputLen, caretPos);
    int nNeeded = lastPos / width + 1;
    // A line that exactly fills its last row has its end there - unless the caret is past it
    if ((lastPos > 0) && ((lastPos % width) == 0) && (caretPos < lastPos)) {
        nNeeded -= 1;
    }
    rows.nRows = std::min(nNeeded, maxRows);
    rows.skippedRows = nNeeded - rows.nRows;
    rows.caretRow = std::max(caretPos / width - rows.skippedRows, 0);
    rows.caretCol = caretPos % width;
    return rows;
}

// A foreground job on the primary screen (dialog, python, make, ...): like the shell view - bottom-anchored, history
// above - but down to the last row the app has drawn on, which may lie below the cursor, and without the local
// input line (keys go to the app). Output that just streams (cursor on the last content row) looks exactly as it
// does at the prompt. Caller holds screenLock.
void TerminalView::DrawAppFrame(DrawContext &dc, const TerminalScreen &screen, const TerminalScreen::Frame &frame,
                                int viewHeight) {
    cursor.shape = ToCursorShape(frame.cursorShape);
    cursor.isVisible = frame.isCursorVisible;
    if (frame.isAltScreen) {
        // Full-screen mode (vi, less, ...): render the entire grid directly.
        // No inputLine overlay — keystrokes go straight to the pty.
        for (int y = 0; y < viewHeight; y++) {
            dc.ClearLine(y);
            DrawScreenRow(dc, frame.GetRow(y), y);
            if ((size_t)y < drawnAbs.size()) {
                drawnAbs[(size_t)y] = (int64_t)(frame.gridTopAbs + (uint64_t)y);
            }
        }
        gridRowAtViewTop = 0;
        cursor.position.x = frame.cursor.x;
        cursor.position.y = frame.cursor.y;
        return;
    }
    DrawAppScreen(dc, screen, frame, viewHeight);
}

void TerminalView::DrawAppScreen(DrawContext &dc, const TerminalScreen &screen, const TerminalScreen::Frame &frame,
                                 int viewHeight) {
    auto background = Editor::Instance().GetTheme()->GetTerminalColor().GetColor("background");
    auto isRowEmpty = [&](const TerminalScreen::Row &row) {
        for (auto &cell : row) {
            if (((cell.ch != U' ') && (cell.ch != 0)) || (cell.bg != background)) {
                return false;
            }
        }
        return true;
    };
    int cursorY = frame.cursor.y;
    int lastRow = cursorY;
    for (int y = (int)frame.rows.size() - 1; y > cursorY; y--) {
        if (!isRowEmpty(frame.GetRow(y))) {
            lastRow = y;
            break;
        }
    }

    LineRender lineRender(dc);
    uint64_t historyTop = screen.ScrollbackBase();
    uint64_t gridTop = std::max(frame.gridTopAbs, historyTop);              // abs id of grid row 0
    uint64_t contentEnd = gridTop + (uint64_t)lastRow + 1;                  // exclusive
    int shown = (int)std::min<uint64_t>(contentEnd - historyTop, (uint64_t)viewHeight);
    uint64_t windowTop = contentEnd - (uint64_t)shown;
    int blankRows = viewHeight - shown;

    for (int viewY = 0; viewY < viewHeight; viewY++) {
        dc.ClearLine(viewY);
        if (viewY < blankRows) {
            continue;
        }
        uint64_t abs = windowTop + (uint64_t)(viewY - blankRows);
        drawnWrapped[(size_t)viewY] = screen.IsAbsRowWrapped(abs);
        drawnAbs[(size_t)viewY] = (int64_t)abs;
        if (abs < gridTop) {
            auto resolved = screen.RowAtAbs(abs);
            if (std::holds_alternative<Line::Ref>(resolved)) {
                auto historyLine = screen.ResolveHistoryLine(std::get<Line::Ref>(resolved));
                lineRender.DrawLine(0, viewY, historyLine);
                RecordDrawnRow(viewY, historyLine->Buffer());
            }
        } else {
            DrawScreenRow(dc, frame.GetRow((int)(abs - gridTop)), viewY);
        }
    }
    gridRowAtViewTop = (int)((int64_t)windowTop - (int64_t)gridTop) - blankRows;
    cursor.position.x = frame.cursor.x;
    cursor.position.y = cursorY - gridRowAtViewTop;
}

// Colour runs: consecutive cells with the same fg, bg and attributes are one draw call, which also paints the
// run's background (cell backgrounds, inverse) and its underline / strike-through.
void TerminalView::DrawScreenRow(DrawContext &dc, const TerminalScreen::Row &row, int y) {
    if (row.empty()) {
        return;
    }
    std::u32string text;
    text.reserve(row.size());
    for (auto &cell : row) {
        // A wide character's right half (ch 0) keeps the columns lined up with the cells - '\0': no text of its own
        text.push_back((cell.ch == 0) ? U'\0' : cell.ch);
    }
    RecordDrawnRow(y, text);
    auto toTextAttributes = [](uint8_t attrs) {
        auto result = kTextAttributes::kNormal;
        if (attrs & TerminalScreen::kAttrBold)      { result = result | kTextAttributes::kBold; }
        if (attrs & TerminalScreen::kAttrItalic)    { result = result | kTextAttributes::kItalic; }
        if (attrs & TerminalScreen::kAttrUnderline) { result = result | kTextAttributes::kUnderline; }
        if (attrs & TerminalScreen::kAttrStrike)    { result = result | kTextAttributes::kStrikethrough; }
        return result;
    };

    int xStart = 0;
    std::u32string run;
    const TerminalScreen::Cell *runCell = &row[0];

    auto flush = [&](int upToX) {
        if (run.empty()) {
            return;
        }
        dc.SetColor(runCell->fg, runCell->bg);
        dc.DrawStringWithAttributesAt(xStart, y, toTextAttributes(runCell->attrs), run);
        run.clear();
        xStart = upToX;
    };

    for (int x = 0; x < (int)row.size(); x++) {
        const auto &cell = row[x];
        if ((cell.fg != runCell->fg) || (cell.bg != runCell->bg) || (cell.attrs != runCell->attrs)) {
            flush(x);
            runCell = &cell;
        }
        run += (cell.ch != 0) ? cell.ch : U' ';   // a wide character's right half
    }
    flush((int)row.size());
}

// DECSCUSR's shapes; the default (0) is a block, as in xterm
Cursor::Shape TerminalView::ToCursorShape(gnilk::vt::CursorShape shape) {
    switch (shape) {
        case gnilk::vt::CursorShape::kBar:
            return Cursor::Shape::kBar;
        case gnilk::vt::CursorShape::kUnderline:
            return Cursor::Shape::kUnderline;
        default:
            return Cursor::Shape::kBlock;
    }
}

// What a view row shows from column 'x' on - over what was there
void TerminalView::RecordDrawnRow(int y, const std::u32string &text, int x) {
    if ((y < 0) || ((size_t)y >= drawnRows.size()) || (x < 0)) {
        return;
    }
    auto &row = drawnRows[(size_t)y];
    if (row.size() < (size_t)x + text.size()) {
        row.resize((size_t)x + text.size(), U' ');
    }
    row.replace((size_t)x, text.size(), text);
}

void TerminalView::OpenPlaceAtClick() {
    if (!pressedCell.has_value() || (pressedCell->y < 0) || ((size_t)pressedCell->y >= drawnRows.size()) || (pressedCell->x < 0)) {
        return;
    }
    if (OpenUrlAtClick()) {
        return;
    }
    auto place = TextPlace::At(drawnRows[(size_t)pressedCell->y], (size_t)pressedCell->x);
    if (!place.has_value()) {
        return;
    }
    auto path = ResolveClickedPath(place->path);
    if (path.empty()) {
        // A word alone that is no file is just a word
        if (place->line > 0) {
            Editor::Instance().ShowStatusMessage(UnicodeHelper::utf8to32(place->path + " not found"));
        }
        return;
    }
    // The tools count from 1, the editor from 0
    auto line = (place->line > 0) ? place->line - 1 : 0;
    auto column = (place->column > 0) ? place->column - 1 : 0;
    ActionHelper::JumpTo(path, line, column);
}

// A URL under the press - the rows the terminal wrapped read as one - goes to the browser, through the platform's opener
// (no shell). True: there was one, whether or not the opener started.
bool TerminalView::OpenUrlAtClick() {
    auto url = TextUrl::At(drawnRows, drawnWrapped, (size_t)pressedCell->y, (size_t)pressedCell->x);
    if (!url.has_value()) {
        return false;
    }
    auto command = Platform::OpenURLCommand(*url);
    auto process = Process::Create(command.front(), std::vector<std::string>(command.begin() + 1, command.end()));
    auto opener = command.front();
    process->SetOnExit([opener](const Process::Result &result) {
        if (result.IsSuccess() || !RuntimeConfig::Instance().HasRootView()) {
            return;
        }
        auto why = (result.state == Process::kState::kFailedToStart) ? result.error : "exit " + std::to_string(result.exitCode);
        RuntimeConfig::Instance().GetRootView().PostMessage([opener, why]() {
            Editor::Instance().ShowStatusMessage(UnicodeHelper::utf8to32("Couldn't open the link - " + opener + ": " + why));
        });
    });
    process->Start();
    Editor::Instance().ShowStatusMessage(UnicodeHelper::utf8to32("Opening " + *url));
    return true;
}

std::string TerminalView::ResolveClickedPath(const std::string &path) {
    auto isFile = [](const std::filesystem::path &candidate) {
        std::error_code ec;
        return std::filesystem::is_regular_file(candidate, ec);
    };
    std::filesystem::path clicked(path);
    if (clicked.is_absolute()) {
        return isFile(clicked) ? pathutil::CanonicalPath(clicked).string() : std::string{};
    }
    auto directory = controller.WorkingDirectory();
    if (!directory.empty() && isFile(std::filesystem::path(directory) / clicked)) {
        return pathutil::CanonicalPath(std::filesystem::path(directory) / clicked).string();
    }
    // Where the last build ran - make's directories, the build directory, the project root
    BuildMessage message;
    message.path = path;
    return Editor::Instance().GetBuildMessages().ResolvePath(message);
}
