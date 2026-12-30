//
// Created by gnilk on 28.05.2026.
//
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <testinterface.h>
#include "Core/Editor.h"
#include "Core/UI/Views/ViewBase.h"
#include "Core/UI/Views/RootView.h"
#include "Core/UI/Views/HSplitView.h"
#include "Core/UI/Views/VSplitView.h"
#include "Core/UI/Views/TabbedView.h"
#include "Core/UI/Views/HStackView.h"
#include "Core/UI/Views/VStackView.h"
#include "Core/UI/UIHost.h"
#include "Core/MouseEvent.h"
#include "Core/Keyboard.h"
#include "Core/Graphics/Headless/HLScreen.h"
#include "Core/Editor/Views/MessagesView.h"
#include "logger.h"

using namespace gedit;

extern "C" int test_layout(ITesting *t) {
    // We need an openscreen for this to work
    Editor::Instance().OpenScreen();
    // Note: This can be implicit
    RuntimeConfig::Instance().SetMainThreadID();
    return kTR_Pass;
}

extern "C" int test_layout_simple(ITesting *t) {

    //TestKeyBoardDriver();




    RootView rootView;

    HSplitView hSplitView;
    rootView.AddView(&hSplitView);

    ViewBase upperView;
    ViewBase lowerView;

    hSplitView.SetUpper(&upperView);
    hSplitView.SetLower(&lowerView);



    rootView.Initialize();
    TR_ASSERT(t, upperView.GetHeight() == 50);

    rootView.DumpLayout(0);
    EditorAction kpAction;
    kpAction.uiAction = kUIAction::kUIActionIncreaseViewHeight;
    upperView.OnAction(kpAction);
    //upperView.SetHeight(20);
    rootView.Initialize();
    rootView.DumpLayout(0);

    TR_ASSERT(t, upperView.GetHeight() == 51);

    return kTR_Pass;
}

// Default split follows the initial RATIO (not an absolute row), both on first layout and after a
// ResetContentHeight - so the editor|terminal proportion is independent of window size.
extern "C" int test_layout_initial_ratio(ITesting *t) {
    RootView rootView;
    HSplitView hSplitView;
    rootView.AddView(&hSplitView);
    ViewBase upperView;
    ViewBase lowerView;
    hSplitView.SetUpper(&upperView);
    hSplitView.SetLower(&lowerView);
    hSplitView.SetInitialSplitterRatio(0.75f);

    rootView.Initialize();
    int contentHeight = hSplitView.GetContentRect().Height();
    TR_ASSERT(t, hSplitView.GetSplitterPos() == static_cast<int>(contentHeight * 0.75f));
    TR_ASSERT(t, upperView.GetHeight() > lowerView.GetHeight());

    hSplitView.SetSplitterPos(contentHeight / 4);
    hSplitView.ResetContentHeight();
    TR_ASSERT(t, hSplitView.GetSplitterPos() == static_cast<int>(contentHeight * 0.75f));

    return kTR_Pass;
}

// ---------------------------------------------------------------------------------------------------
// Splitter bounds (regression: increase/decrease height/width had no clamp, so the splitter - and the
// status line drawn on it - could be pushed off-screen, or a view given a negative extent).
// We drive the action far past the screen size and assert the splitter stays on-screen with both
// views keeping a positive extent.
// ---------------------------------------------------------------------------------------------------

static EditorAction MakeAction(kUIAction a) {
    EditorAction kp;
    kp.uiAction = a;
    return kp;
}

// Increasing height must never push the splitter (status bar) past the bottom of the content area.
extern "C" int test_layout_height_max(ITesting *t) {
    RootView rootView;
    HSplitView hSplitView;
    rootView.AddView(&hSplitView);
    ViewBase upperView;
    ViewBase lowerView;
    hSplitView.SetUpper(&upperView);
    hSplitView.SetLower(&lowerView);
    rootView.Initialize();

    int contentH = hSplitView.GetContentRect().Height();
    TR_ASSERT(t, contentH > 0);

    // Hammer the increase action well past the screen height.
    auto kp = MakeAction(kUIAction::kUIActionIncreaseViewHeight);
    for (int i = 0; i < contentH + 50; i++) {
        upperView.OnAction(kp);
    }
    rootView.Initialize();

    int sp = hSplitView.GetSplitterPos();
    fprintf(stderr, "  height_max: contentH=%d splitterPos=%d upper=%d lower=%d\n",
            contentH, sp, upperView.GetHeight(), lowerView.GetHeight());

    // Splitter row (carrying the status line) stays strictly inside the content area...
    TR_ASSERT(t, sp > 0);
    TR_ASSERT(t, sp < contentH);
    // ...and the lower view is never collapsed to <= 0 (which would mean a negative rect).
    TR_ASSERT(t, lowerView.GetHeight() > 0);
    TR_ASSERT(t, upperView.GetHeight() < contentH);

    return kTR_Pass;
}

// Regression: a window resize (corner-drag) ratcheted the HSplit splitter to the bottom, so the
// editor filled the screen and the terminal collapsed. Cause: ReInitView adopted the upper view's
// live height as the new splitterPos, misreading a resize-driven relayout of the upper view as a
// deliberate splitter move. Here we reproduce that exact trigger - force the upper child to fill the
// content height, then re-initialize - and assert the splitter does NOT follow it (splitterPos is the
// authority; child heights are derived from it). We run several cycles to catch any ratchet/drift.
extern "C" int test_layout_hsplit_resize_stability(ITesting *t) {
    RootView rootView;
    HSplitView hSplitView;
    rootView.AddView(&hSplitView);
    ViewBase upperView;
    ViewBase lowerView;
    hSplitView.SetUpper(&upperView);
    hSplitView.SetLower(&lowerView);
    rootView.Initialize();

    int contentH = hSplitView.GetContentRect().Height();
    TR_ASSERT(t, contentH > 0);
    int spInitial = hSplitView.GetSplitterPos();

    for (int cycle = 0; cycle < 5; cycle++) {
        // Mimic the resize traversal independently relaying the upper view out to fill the content.
        upperView.SetHeight(contentH);
        rootView.Initialize();

        int sp = hSplitView.GetSplitterPos();
        fprintf(stderr, "  resize_stability cycle %d: contentH=%d splitterPos=%d upper=%d lower=%d\n",
                cycle, contentH, sp, upperView.GetHeight(), lowerView.GetHeight());

        // The splitter must stay where the user left it - never adopt the upper view's fill height.
        TR_ASSERT(t, sp == spInitial);
        // Both views keep a positive extent; the splitter (status line) stays on-screen.
        TR_ASSERT(t, sp > 0);
        TR_ASSERT(t, sp < contentH);
        TR_ASSERT(t, lowerView.GetHeight() > 0);
    }

    return kTR_Pass;
}

// Same regression as above, on the VSplit (workspace | editor) width axis: a corner-drag must not let
// the vertical divider adopt a child's resize-driven width and ratchet into an edge.
extern "C" int test_layout_vsplit_resize_stability(ITesting *t) {
    RootView rootView;
    VSplitView vSplitView;
    rootView.AddView(&vSplitView);
    ViewBase leftView;
    ViewBase rightView;
    vSplitView.SetLeft(&leftView);
    vSplitView.SetRight(&rightView);
    rootView.Initialize();

    int contentW = vSplitView.GetViewRect().Width();
    TR_ASSERT(t, contentW > 0);
    int spInitial = vSplitView.GetSplitterPos();

    for (int cycle = 0; cycle < 5; cycle++) {
        leftView.SetWidth(contentW);            // mimic the resize traversal relaying the left view to fill
        rootView.Initialize();

        int sp = vSplitView.GetSplitterPos();
        TR_ASSERT(t, sp == spInitial);
        TR_ASSERT(t, sp > 0);
        TR_ASSERT(t, sp < contentW);
        TR_ASSERT(t, rightView.GetWidth() > 0);
    }

    return kTR_Pass;
}

// Decreasing height must never drive the splitter to/below zero.
extern "C" int test_layout_height_min(ITesting *t) {
    RootView rootView;
    HSplitView hSplitView;
    rootView.AddView(&hSplitView);
    ViewBase upperView;
    ViewBase lowerView;
    hSplitView.SetUpper(&upperView);
    hSplitView.SetLower(&lowerView);
    rootView.Initialize();

    int contentH = hSplitView.GetContentRect().Height();

    auto kp = MakeAction(kUIAction::kUIActionDecreaseViewHeight);
    for (int i = 0; i < contentH + 50; i++) {
        upperView.OnAction(kp);
    }
    rootView.Initialize();

    int sp = hSplitView.GetSplitterPos();
    fprintf(stderr, "  height_min: contentH=%d splitterPos=%d upper=%d lower=%d\n",
            contentH, sp, upperView.GetHeight(), lowerView.GetHeight());

    TR_ASSERT(t, sp > 0);
    TR_ASSERT(t, upperView.GetHeight() > 0);
    TR_ASSERT(t, lowerView.GetHeight() < contentH);

    return kTR_Pass;
}

// Increasing width must never push the divider past the right edge (right panel negative width).
extern "C" int test_layout_width_max(ITesting *t) {
    RootView rootView;
    VSplitView vSplitView;
    rootView.AddView(&vSplitView);
    ViewBase leftView;
    ViewBase rightView;
    vSplitView.SetLeft(&leftView);
    vSplitView.SetRight(&rightView);
    rootView.Initialize();

    int contentW = vSplitView.GetViewRect().Width();
    TR_ASSERT(t, contentW > 0);

    auto kp = MakeAction(kUIAction::kUIActionIncreaseViewWidth);
    for (int i = 0; i < contentW + 50; i++) {
        leftView.OnAction(kp);
    }
    rootView.Initialize();

    int sp = vSplitView.GetSplitterPos();
    fprintf(stderr, "  width_max: contentW=%d splitterPos=%d left=%d right=%d\n",
            contentW, sp, leftView.GetWidth(), rightView.GetWidth());

    TR_ASSERT(t, sp > 0);
    TR_ASSERT(t, sp < contentW);
    TR_ASSERT(t, rightView.GetWidth() > 0);
    TR_ASSERT(t, leftView.GetWidth() < contentW);

    return kTR_Pass;
}

// Decreasing width must never drive the divider to/below zero (left panel negative width).
extern "C" int test_layout_width_min(ITesting *t) {
    RootView rootView;
    VSplitView vSplitView;
    rootView.AddView(&vSplitView);
    ViewBase leftView;
    ViewBase rightView;
    vSplitView.SetLeft(&leftView);
    vSplitView.SetRight(&rightView);
    rootView.Initialize();

    int contentW = vSplitView.GetViewRect().Width();

    auto kp = MakeAction(kUIAction::kUIActionDecreaseViewWidth);
    for (int i = 0; i < contentW + 50; i++) {
        leftView.OnAction(kp);
    }
    rootView.Initialize();

    int sp = vSplitView.GetSplitterPos();
    fprintf(stderr, "  width_min: contentW=%d splitterPos=%d left=%d right=%d\n",
            contentW, sp, leftView.GetWidth(), rightView.GetWidth());

    TR_ASSERT(t, sp > 0);
    TR_ASSERT(t, leftView.GetWidth() > 0);
    TR_ASSERT(t, rightView.GetWidth() < contentW);

    return kTR_Pass;
}

// ---------------------------------------------------------------------------------------------------
// Nested delegation (regression: matches the real app layout HSplit[ VSplit[...], terminal ]). A
// height action fired from a view DEEP inside the VSplitView must bubble up to the HSplitView that
// actually owns the divide - a vertical splitter only manages width. Before the fix the action died
// at the VSplitView (ViewBase::SetHeight on itself), so the HSplit divide never moved and the status
// bar could be pushed off-screen by growing the inner view unbounded instead.
// ---------------------------------------------------------------------------------------------------

// Height fired from inside a VSplitView reaches the enclosing HSplitView and clamps there.
extern "C" int test_layout_nested_height(ITesting *t) {
    RootView rootView;
    HSplitView hSplitView;
    rootView.AddView(&hSplitView);

    VSplitView vSplitView;       // upper half is itself a left|right split
    ViewBase leftView;
    ViewBase rightView;
    ViewBase lowerView;
    hSplitView.SetUpper(&vSplitView);
    hSplitView.SetLower(&lowerView);
    vSplitView.SetLeft(&leftView);
    vSplitView.SetRight(&rightView);
    rootView.Initialize();

    int contentH = hSplitView.GetContentRect().Height();
    int initialSp = hSplitView.GetSplitterPos();
    TR_ASSERT(t, contentH > 0);

    // Fire the height action from the deeply-nested right pane.
    auto kp = MakeAction(kUIAction::kUIActionIncreaseViewHeight);
    for (int i = 0; i < contentH + 50; i++) {
        rightView.OnAction(kp);
    }
    rootView.Initialize();

    int sp = hSplitView.GetSplitterPos();
    fprintf(stderr, "  nested_height: contentH=%d initialSp=%d splitterPos=%d lower=%d\n",
            contentH, initialSp, sp, lowerView.GetHeight());

    // The action must have reached the HSplitView (divide moved past its start) ...
    TR_ASSERT(t, sp > initialSp);
    // ... travelled to the clamp region near the bottom ...
    TR_ASSERT(t, sp >= contentH - 10);
    // ... but never off-screen, and the lower view (status/terminal) stays positive.
    TR_ASSERT(t, sp < contentH);
    TR_ASSERT(t, lowerView.GetHeight() > 0);

    return kTR_Pass;
}

// Width fired from inside an HSplitView reaches the enclosing VSplitView and clamps there.
extern "C" int test_layout_nested_width(ITesting *t) {
    RootView rootView;
    VSplitView vSplitView;
    rootView.AddView(&vSplitView);

    ViewBase leftView;
    HSplitView hSplitView;       // right half is itself an upper|lower split
    ViewBase upperView;
    ViewBase lowerView;
    vSplitView.SetLeft(&leftView);
    vSplitView.SetRight(&hSplitView);
    hSplitView.SetUpper(&upperView);
    hSplitView.SetLower(&lowerView);
    rootView.Initialize();

    int contentW = vSplitView.GetViewRect().Width();
    int initialSp = vSplitView.GetSplitterPos();
    TR_ASSERT(t, contentW > 0);

    auto kp = MakeAction(kUIAction::kUIActionIncreaseViewWidth);
    for (int i = 0; i < contentW + 50; i++) {
        upperView.OnAction(kp);
    }
    rootView.Initialize();

    int sp = vSplitView.GetSplitterPos();
    fprintf(stderr, "  nested_width: contentW=%d initialSp=%d splitterPos=%d left=%d\n",
            contentW, initialSp, sp, leftView.GetWidth());

    TR_ASSERT(t, sp > initialSp);
    TR_ASSERT(t, sp >= contentW - 10);
    TR_ASSERT(t, sp < contentW);
    TR_ASSERT(t, leftView.GetWidth() > 0);

    return kTR_Pass;
}

// open-bug 13: a single click that resolves to the ALREADY-ACTIVE top view must still fire the
// leave-quick-command notification from RootView::DispatchMouse. The app wires that notification to
// Editor::LeaveCommandMode (gated on quickmode.leave_when_switching_view), so this is the precise
// mechanism that strands the user in quick-command mode after they ESC out of a view and then click
// straight back into it. Before the fix SetActiveTopViewByName short-circuited the same-view case and
// the notification never fired. We observe the notification directly via the UIHost hook (the app
// policy point), which keeps the test off the heavier Editor state machine.
extern "C" int test_layout_quickcmdclick(ITesting *t) {
    RootView rootView;

    ViewBase topContent;
    rootView.AddView(&topContent);
    rootView.AddTopView(&topContent, "editor");
    rootView.Initialize();

    // The single registered top view is the active one - so clicking it is the same-view case.
    TR_ASSERT(t, rootView.GetTopViewName().has_value());
    TR_ASSERT(t, rootView.GetTopViewName().value() == "editor");

    bool leaveNotified = false;
    UIHost::Instance().SetOnLeaveQuickCommand([&leaveNotified]() {
        leaveNotified = true;
    });

    auto hitPoint = topContent.GetViewRect().MidPt();

    // A PRESS inside the active top view must fire the leave notification (the fix).
    MouseEvent press;
    press.kind = MouseEvent::kMouseEventKind_Press;
    press.x = hitPoint.x;
    press.y = hitPoint.y;
    rootView.DispatchMouse(press);
    TR_ASSERT(t, leaveNotified == true);

    // A RELEASE is the tail of a gesture and must NOT re-fire the focus/leave path.
    leaveNotified = false;
    MouseEvent release = press;
    release.kind = MouseEvent::kMouseEventKind_Release;
    rootView.DispatchMouse(release);
    TR_ASSERT(t, leaveNotified == false);

    UIHost::Instance().SetOnLeaveQuickCommand(nullptr);
    return kTR_Pass;
}
// ---------------------------------------------------------------------------------------------------
// Dragging a splitter with the mouse (docs/usability-round.md §2): a press on the divider takes the
// drag, the moves and the release go to the splitter wherever the pointer is, and nothing else sees
// them - not the panel under the divider, not focus.
// ---------------------------------------------------------------------------------------------------

namespace {
    // A panel that takes every press it is given - as the tree or the editor does
    struct PressCountingView : public ViewBase {
        int numPresses = 0;
        bool OnMouseEvent(const MouseEvent &mouseEvent) override {
            if (mouseEvent.kind == MouseEvent::kMouseEventKind_Press) {
                numPresses++;
            }
            return true;
        }
    };

    MouseEvent Mouse(MouseEvent::kMouseEventKind kind, int x, int y) {
        MouseEvent mouseEvent;
        mouseEvent.kind = kind;
        mouseEvent.x = x;
        mouseEvent.y = y;
        mouseEvent.button = 1;
        return mouseEvent;
    }
}

namespace {
    // A view that handles a press and keeps the drag after it - as the editor does to select
    struct SelectingView : public ViewBase {
        int numPresses = 0;
        std::vector<MouseEvent::kMouseEventKind> drags;
        bool OnMouseEvent(const MouseEvent &mouseEvent) override {
            numPresses += (mouseEvent.kind == MouseEvent::kMouseEventKind_Press) ? 1 : 0;
            return true;
        }
        bool KeepsDragAfterPress(const MouseEvent &press) override {
            return true;
        }
        void OnMouseDrag(const MouseEvent &mouseEvent) override {
            drags.push_back(mouseEvent.kind);
        }
    };
}

// Hitlist #41: the view that handled a press keeps the moves and the release, wherever the pointer goes - over the
// other panel too; the next press is an ordinary one again
extern "C" int test_layout_drag_after_press(ITesting *t) {
    RootView rootView;
    HSplitView hSplitView;
    rootView.AddView(&hSplitView);
    SelectingView upperView;
    PressCountingView lowerView;
    hSplitView.SetUpper(&upperView);
    hSplitView.SetLower(&lowerView);
    rootView.Initialize();
    int x = hSplitView.GetContentRect().Width() / 2;
    int split = hSplitView.GetSplitterPos();

    TR_ASSERT(t, rootView.DispatchMouse(Mouse(MouseEvent::kMouseEventKind_Press, x, 1)));
    TR_ASSERT(t, upperView.numPresses == 1);
    rootView.DispatchMouse(Mouse(MouseEvent::kMouseEventKind_Move, x, 2));
    rootView.DispatchMouse(Mouse(MouseEvent::kMouseEventKind_Move, x, split + 3));    // over the lower panel
    rootView.DispatchMouse(Mouse(MouseEvent::kMouseEventKind_Release, x, split + 3));
    TR_ASSERT(t, upperView.drags.size() == 3);
    TR_ASSERT(t, upperView.drags.back() == MouseEvent::kMouseEventKind_Release);
    TR_ASSERT(t, lowerView.numPresses == 0);

    rootView.DispatchMouse(Mouse(MouseEvent::kMouseEventKind_Press, x, split + 3));
    TR_ASSERT(t, lowerView.numPresses == 1);
    TR_ASSERT(t, upperView.drags.size() == 3);
    return kTR_Pass;
}

extern "C" int test_layout_drag_hsplit(ITesting *t) {
    RootView rootView;
    HSplitView hSplitView;
    rootView.AddView(&hSplitView);
    PressCountingView upperView;
    PressCountingView lowerView;
    hSplitView.SetUpper(&upperView);
    hSplitView.SetLower(&lowerView);
    rootView.Initialize();

    int contentH = hSplitView.GetContentRect().Height();
    int x = hSplitView.GetContentRect().Width() / 2;
    int start = hSplitView.GetSplitterPos();

    TR_ASSERT(t, rootView.DispatchMouse(Mouse(MouseEvent::kMouseEventKind_Press, x, start)));
    rootView.DispatchMouse(Mouse(MouseEvent::kMouseEventKind_Move, x, start - 10));
    TR_ASSERT(t, hSplitView.GetSplitterPos() == start - 10);
    TR_ASSERT(t, upperView.GetHeight() + lowerView.GetHeight() + 1 == contentH);
    // Far past the bottom, and outside the view: still the splitter's, and clamped
    rootView.DispatchMouse(Mouse(MouseEvent::kMouseEventKind_Move, x + 1000, contentH + 100));
    TR_ASSERT(t, hSplitView.GetSplitterPos() < contentH);
    TR_ASSERT(t, lowerView.GetHeight() > 0);
    rootView.DispatchMouse(Mouse(MouseEvent::kMouseEventKind_Move, x, start + 3));
    rootView.DispatchMouse(Mouse(MouseEvent::kMouseEventKind_Release, x, start + 3));
    TR_ASSERT(t, hSplitView.GetSplitterPos() == start + 3);
    // The panels saw none of it
    TR_ASSERT(t, (upperView.numPresses == 0) && (lowerView.numPresses == 0));

    // After the release a move is nobody's drag
    rootView.DispatchMouse(Mouse(MouseEvent::kMouseEventKind_Move, x, start - 5));
    TR_ASSERT(t, hSplitView.GetSplitterPos() == start + 3);
    // A press elsewhere is the panel's
    rootView.DispatchMouse(Mouse(MouseEvent::kMouseEventKind_Press, x, 2));
    TR_ASSERT(t, upperView.numPresses == 1);
    return kTR_Pass;
}

extern "C" int test_layout_drag_vsplit(ITesting *t) {
    // The vertical divide has no column of its own - it is the left panel's last column, which the panel would take
    RootView rootView;
    VSplitView vSplitView;
    rootView.AddView(&vSplitView);
    PressCountingView leftView;
    PressCountingView rightView;
    vSplitView.SetLeft(&leftView);
    vSplitView.SetRight(&rightView);
    rootView.Initialize();

    int y = vSplitView.GetViewRect().Height() / 2;
    int start = vSplitView.GetSplitterPos();
    int dividerColumn = vSplitView.GetViewRect().TopLeft().x + start - 1;

    rootView.DispatchMouse(Mouse(MouseEvent::kMouseEventKind_Press, dividerColumn, y));
    TR_ASSERT(t, leftView.numPresses == 0);
    rootView.DispatchMouse(Mouse(MouseEvent::kMouseEventKind_Move, dividerColumn + 7, y));
    rootView.DispatchMouse(Mouse(MouseEvent::kMouseEventKind_Release, dividerColumn + 7, y));
    TR_ASSERT(t, vSplitView.GetSplitterPos() == start + 7);
    TR_ASSERT(t, leftView.GetWidth() == start + 7);
    // The divider follows: its new column drags again
    rootView.DispatchMouse(Mouse(MouseEvent::kMouseEventKind_Press, dividerColumn + 7, y));
    rootView.DispatchMouse(Mouse(MouseEvent::kMouseEventKind_Release, dividerColumn + 2, y));
    TR_ASSERT(t, vSplitView.GetSplitterPos() == start + 2);

    // The column right of the line is a handle too - one cell is easy to miss
    int divider = vSplitView.GetViewRect().TopLeft().x + vSplitView.GetSplitterPos() - 1;
    rootView.DispatchMouse(Mouse(MouseEvent::kMouseEventKind_Press, divider + 1, y));
    rootView.DispatchMouse(Mouse(MouseEvent::kMouseEventKind_Move, divider + 4, y));
    rootView.DispatchMouse(Mouse(MouseEvent::kMouseEventKind_Release, divider + 4, y));
    TR_ASSERT(t, vSplitView.GetSplitterPos() == start + 5);
    TR_ASSERT(t, (leftView.numPresses == 0) && (rightView.numPresses == 0));
    // Two columns to the right, the right panel's own press
    divider = vSplitView.GetViewRect().TopLeft().x + vSplitView.GetSplitterPos() - 1;
    rootView.DispatchMouse(Mouse(MouseEvent::kMouseEventKind_Press, divider + 2, y));
    TR_ASSERT(t, (leftView.numPresses == 0) && (rightView.numPresses == 1));
    // Another button on the divider isn't a drag: the panel under it gets it
    auto rightButton = Mouse(MouseEvent::kMouseEventKind_Press, divider, y);
    rightButton.button = 3;
    rootView.DispatchMouse(rightButton);
    TR_ASSERT(t, leftView.numPresses == 1);
    TR_ASSERT(t, vSplitView.GetSplitterPos() == start + 5);
    return kTR_Pass;
}

extern "C" int test_layout_drag_nofocus(ITesting *t) {
    // A drag on a divider is no click into a view: focus stays, quick-command mode isn't left
    RootView rootView;
    HSplitView hSplitView;
    rootView.AddView(&hSplitView);
    PressCountingView upperView;
    PressCountingView lowerView;
    hSplitView.SetUpper(&upperView);
    hSplitView.SetLower(&lowerView);
    rootView.AddTopView(&upperView, "upper");
    rootView.AddTopView(&lowerView, "lower");
    rootView.Initialize();
    TR_ASSERT(t, rootView.GetTopViewName().value() == "upper");

    bool leaveNotified = false;
    UIHost::Instance().SetOnLeaveQuickCommand([&leaveNotified]() {
        leaveNotified = true;
    });
    int x = hSplitView.GetContentRect().Width() / 2;
    int start = hSplitView.GetSplitterPos();
    rootView.DispatchMouse(Mouse(MouseEvent::kMouseEventKind_Press, x, start));
    rootView.DispatchMouse(Mouse(MouseEvent::kMouseEventKind_Move, x, start + 4));
    rootView.DispatchMouse(Mouse(MouseEvent::kMouseEventKind_Release, x, start + 4));
    TR_ASSERT(t, rootView.GetTopViewName().value() == "upper");
    TR_ASSERT(t, !leaveNotified);
    UIHost::Instance().SetOnLeaveQuickCommand(nullptr);

    // A press with no release before it (let go outside the window): the drag is over, the press is a new one
    rootView.DispatchMouse(Mouse(MouseEvent::kMouseEventKind_Press, x, hSplitView.GetSplitterPos()));
    rootView.DispatchMouse(Mouse(MouseEvent::kMouseEventKind_Press, x, 1));
    TR_ASSERT(t, upperView.numPresses == 1);
    int splitterPos = hSplitView.GetSplitterPos();
    rootView.DispatchMouse(Mouse(MouseEvent::kMouseEventKind_Move, x, splitterPos + 6));
    TR_ASSERT(t, hSplitView.GetSplitterPos() == splitterPos);
    return kTR_Pass;
}

// ---------------------------------------------------------------------------------------------------
// Hitlist #92: a move with a modifier held and no button (the open-modifier: what a click would open is underlined) goes
// to the view under the pointer - focus stays, quick-command mode isn't left - and that view hears when it is over: the
// pointer reaching another view, or the modifier let go (a Hover).
// ---------------------------------------------------------------------------------------------------
namespace {
    // Takes every event, writes down the kinds
    struct RecordingView : public ViewBase {
        std::vector<MouseEvent::kMouseEventKind> events;
        bool OnMouseEvent(const MouseEvent &mouseEvent) override {
            events.push_back(mouseEvent.kind);
            return true;
        }
        size_t Count(MouseEvent::kMouseEventKind kind) const {
            return (size_t)std::count(events.begin(), events.end(), kind);
        }
    };

    MouseEvent ModifierMove(int x, int y, uint8_t modifiers = Keyboard::kMod_LeftCtrl) {
        auto move = Mouse(MouseEvent::kMouseEventKind_Move, x, y);
        move.button = MouseEvent::kButtonNone;
        move.modifiers = modifiers;
        return move;
    }
}

extern "C" int test_layout_modifier_move(ITesting *t) {
    RootView rootView;
    HSplitView hSplitView;
    rootView.AddView(&hSplitView);
    RecordingView upperView;
    RecordingView lowerView;
    hSplitView.SetUpper(&upperView);
    hSplitView.SetLower(&lowerView);
    rootView.AddTopView(&upperView, "upper");
    rootView.AddTopView(&lowerView, "lower");
    rootView.Initialize();
    TR_ASSERT(t, rootView.GetTopViewName().value() == "upper");
    bool leaveNotified = false;
    UIHost::Instance().SetOnLeaveQuickCommand([&leaveNotified]() {
        leaveNotified = true;
    });
    int x = hSplitView.GetContentRect().Width() / 2;
    int lowerY = hSplitView.GetSplitterPos() + 3;

    // Over the lower panel: it gets the move; the upper one keeps the focus
    TR_ASSERT(t, rootView.DispatchMouse(ModifierMove(x, lowerY)));
    TR_ASSERT(t, lowerView.Count(MouseEvent::kMouseEventKind_Move) == 1);
    TR_ASSERT(t, rootView.GetTopViewName().value() == "upper");
    TR_ASSERT(t, !leaveNotified);
    // The same cell again: a modifier pressed or let go there - it goes on too
    rootView.DispatchMouse(ModifierMove(x, lowerY, Keyboard::kMod_LeftCtrl | Keyboard::kMod_LeftShift));
    TR_ASSERT(t, lowerView.Count(MouseEvent::kMouseEventKind_Move) == 2);
    TR_ASSERT(t, lowerView.Count(MouseEvent::kMouseEventKind_Leave) == 0);

    // Into the upper panel: the lower one is told the pointer left
    rootView.DispatchMouse(ModifierMove(x, 1));
    TR_ASSERT(t, lowerView.Count(MouseEvent::kMouseEventKind_Leave) == 1);
    TR_ASSERT(t, upperView.Count(MouseEvent::kMouseEventKind_Move) == 1);
    TR_ASSERT(t, rootView.GetTopViewName().value() == "upper");

    // The modifier let go: a Hover - the upper one is told, once
    rootView.DispatchMouse(Mouse(MouseEvent::kMouseEventKind_Hover, x, 2));
    rootView.DispatchMouse(Mouse(MouseEvent::kMouseEventKind_Hover, x, 3));
    TR_ASSERT(t, upperView.Count(MouseEvent::kMouseEventKind_Leave) == 1);
    TR_ASSERT(t, upperView.Count(MouseEvent::kMouseEventKind_Hover) == 0);
    TR_ASSERT(t, !leaveNotified);

    // Held again where it was let go: it goes on (the cell isn't 'the same as before')
    rootView.DispatchMouse(ModifierMove(x, 3));
    TR_ASSERT(t, upperView.Count(MouseEvent::kMouseEventKind_Move) == 2);
    UIHost::Instance().SetOnLeaveQuickCommand(nullptr);
    return kTR_Pass;
}

// A view that asks for hover (the graph view, WantsHover) gets the plain pointer moves over it and hears when the
// pointer leaves it; a view that doesn't ask still gets none, and the focus never moves
namespace {
    struct HoverView : public RecordingView {
        bool WantsHover() const override {
            return true;
        }
    };
}

extern "C" int test_layout_hover_optin(ITesting *t) {
    RootView rootView;
    HSplitView hSplitView;
    rootView.AddView(&hSplitView);
    HoverView upperView;
    RecordingView lowerView;
    hSplitView.SetUpper(&upperView);
    hSplitView.SetLower(&lowerView);
    rootView.AddTopView(&lowerView, "lower");
    rootView.AddTopView(&upperView, "upper");
    rootView.Initialize();
    auto focused = rootView.GetTopViewName().value();
    int x = hSplitView.GetContentRect().Width() / 2;
    int lowerY = hSplitView.GetSplitterPos() + 3;

    TR_ASSERT(t, rootView.DispatchMouse(Mouse(MouseEvent::kMouseEventKind_Hover, x, 1)));
    TR_ASSERT(t, upperView.Count(MouseEvent::kMouseEventKind_Hover) == 1);
    rootView.DispatchMouse(Mouse(MouseEvent::kMouseEventKind_Hover, x, 2));
    TR_ASSERT(t, upperView.Count(MouseEvent::kMouseEventKind_Hover) == 2);
    TR_ASSERT(t, upperView.Count(MouseEvent::kMouseEventKind_Leave) == 0);
    TR_ASSERT(t, rootView.GetTopViewName().value() == focused);

    // Over the view that didn't ask: the hover view is told the pointer left, once; the other hears nothing
    rootView.DispatchMouse(Mouse(MouseEvent::kMouseEventKind_Hover, x, lowerY));
    rootView.DispatchMouse(Mouse(MouseEvent::kMouseEventKind_Hover, x, lowerY + 1));
    TR_ASSERT(t, upperView.Count(MouseEvent::kMouseEventKind_Leave) == 1);
    TR_ASSERT(t, lowerView.events.empty());
    TR_ASSERT(t, rootView.GetTopViewName().value() == focused);
    return kTR_Pass;
}

// A drag whose release was lost (let go outside the window): the next move comes with no button - the drag is over, and
// the move goes to the view under the pointer, not to the drag
extern "C" int test_layout_modifier_move_stuckdrag(ITesting *t) {
    RootView rootView;
    HSplitView hSplitView;
    rootView.AddView(&hSplitView);
    SelectingView upperView;
    RecordingView lowerView;
    hSplitView.SetUpper(&upperView);
    hSplitView.SetLower(&lowerView);
    rootView.Initialize();
    int x = hSplitView.GetContentRect().Width() / 2;
    int lowerY = hSplitView.GetSplitterPos() + 3;

    rootView.DispatchMouse(Mouse(MouseEvent::kMouseEventKind_Press, x, 1));
    rootView.DispatchMouse(Mouse(MouseEvent::kMouseEventKind_Move, x, 2));
    TR_ASSERT(t, upperView.drags.size() == 1);
    rootView.DispatchMouse(ModifierMove(x, lowerY));
    TR_ASSERT(t, upperView.drags.size() == 1);
    TR_ASSERT(t, lowerView.Count(MouseEvent::kMouseEventKind_Move) == 1);
    // A move with a button after it is no drag of the upper view's any more
    rootView.DispatchMouse(Mouse(MouseEvent::kMouseEventKind_Move, x, 2));
    TR_ASSERT(t, upperView.drags.size() == 1);
    // And the splitter's divider is no drag either: a buttonless move over it moves nothing
    int splitterPos = hSplitView.GetSplitterPos();
    rootView.DispatchMouse(ModifierMove(x, splitterPos));
    rootView.DispatchMouse(ModifierMove(x, splitterPos + 4));
    TR_ASSERT(t, hSplitView.GetSplitterPos() == splitterPos);
    return kTR_Pass;
}

// The view that had the moves left the tree meanwhile (a tab closed with Cmd+W while Cmd is held): it hears nothing
extern "C" int test_layout_modifier_move_removed(ITesting *t) {
    RootView rootView;
    HSplitView hSplitView;
    rootView.AddView(&hSplitView);
    RecordingView upperView;
    RecordingView lowerView;
    hSplitView.SetUpper(&upperView);
    hSplitView.SetLower(&lowerView);
    rootView.Initialize();
    int x = hSplitView.GetContentRect().Width() / 2;
    int lowerY = hSplitView.GetSplitterPos() + 3;

    rootView.DispatchMouse(ModifierMove(x, lowerY));
    TR_ASSERT(t, lowerView.Count(MouseEvent::kMouseEventKind_Move) == 1);
    hSplitView.RemoveView(&lowerView);
    rootView.DispatchMouse(Mouse(MouseEvent::kMouseEventKind_Hover, x, 1));
    TR_ASSERT(t, lowerView.Count(MouseEvent::kMouseEventKind_Leave) == 0);
    return kTR_Pass;
}

// The headless screen draws into a cell grid (docs/usability-round.md §5b): the workspace divide is a '│' (U+2502) down the
// left panel's last column, on every row, over the panel and nowhere else - and it follows a drag
namespace {
    // A panel with a window of its own, filled with '.' - so a divider drawn over it shows, and one drawn under it doesn't
    struct FilledView : public ViewBase {
        void InitView() override {
            window = UIHost::Instance().GetScreen()->CreateWindow(viewRect, WindowBase::kWin_Visible, WindowBase::kWinDeco_None);
        }
        void ReInitView() override {
            window = UIHost::Instance().GetScreen()->UpdateWindow(window, viewRect, WindowBase::kWin_Visible, WindowBase::kWinDeco_None);
        }
        void DrawViewContents() override {
            auto &dc = window->GetContentDC();
            std::u32string row(viewRect.Width(), U'.');
            for (int y = 0; y < viewRect.Height(); y++) {
                dc.DrawStringAt(0, y, row);
            }
        }
    };
}

static bool IsDividerAt(HLScreen *screen, const gedit::Rect &rect, int column) {
    for (int y = rect.TopLeft().y; y < rect.BottomRight().y; y++) {
        for (int x = rect.TopLeft().x; x < rect.BottomRight().x; x++) {
            auto expected = (x == column) ? U'\u2502' : U'.';
            if (screen->CellAt(x, y).ch != expected) {
                return false;
            }
        }
    }
    return true;
}

extern "C" int test_layout_draw_vsplit(ITesting *t) {
    auto screen = HLScreen::FromRuntime();
    TR_ASSERT(t, screen != nullptr);

    RootView rootView;
    VSplitView vSplitView;
    rootView.AddView(&vSplitView);
    FilledView leftView;
    FilledView rightView;
    vSplitView.SetLeft(&leftView);
    vSplitView.SetRight(&rightView);
    rootView.Initialize();

    auto rect = vSplitView.GetViewRect();
    int divider = rect.TopLeft().x + vSplitView.GetSplitterPos() - 1;
    screen->ClearGrid();
    rootView.Draw();
    TR_ASSERT(t, IsDividerAt(screen, rect, divider));

    // Dragged 7 columns right: drawn there, and gone from where it was
    int y = rect.Height() / 2;
    rootView.DispatchMouse(Mouse(MouseEvent::kMouseEventKind_Press, divider, y));
    rootView.DispatchMouse(Mouse(MouseEvent::kMouseEventKind_Move, divider + 7, y));
    rootView.DispatchMouse(Mouse(MouseEvent::kMouseEventKind_Release, divider + 7, y));
    screen->ClearGrid();
    rootView.Draw();
    TR_ASSERT(t, IsDividerAt(screen, rect, divider + 7));

    // The same row read back as text
    auto row = gedit::Rect(gedit::Point(rect.TopLeft().x, y), rect.Width(), 1);
    auto expected = std::string(divider + 7 - rect.TopLeft().x, '.') + "\u2502" + std::string(rect.BottomRight().x - divider - 8, '.') + "\n";
    TR_ASSERT(t, screen->Dump(row) == expected);
    return kTR_Pass;
}

// ---------------------------------------------------------------------------------------------------
// The pointer's shape (docs/usability-round.md §2): a divider beats the panel under it, text shows the I-beam, a drag keeps
// its shape wherever the pointer goes, and a hover reaches no view - only the screen, and only on a change.
// ---------------------------------------------------------------------------------------------------

namespace {
    struct TextView : public PressCountingView {
        std::optional<kPointerShape> PointerShapeAt(int x, int y) override {
            return viewRect.PointInRect(x, y) ? std::optional(kPointerShape::kText) : std::nullopt;
        }
    };

    // Stands in for the backend: what reached it
    struct PointerRecordingScreen : public ScreenBase {
        std::vector<kPointerShape> shown;
        void SetPointerShape(kPointerShape shape) override {
            shown.push_back(shape);
        }
    };
}

extern "C" int test_layout_pointer_shape(ITesting *t) {
    RootView rootView;
    HSplitView hSplitView;
    VSplitView vSplitView;
    PressCountingView treeView;
    TextView textView;
    PressCountingView terminalView;
    rootView.AddView(&hSplitView);
    vSplitView.SetLeft(&treeView);
    vSplitView.SetRight(&textView);
    hSplitView.SetUpper(&vSplitView);
    hSplitView.SetLower(&terminalView);
    rootView.Initialize();

    int dividerRow = hSplitView.GetSplitterPos();
    int dividerColumn = vSplitView.GetViewRect().TopLeft().x + vSplitView.GetSplitterPos() - 1;
    int y = 2;
    int textX = dividerColumn + 5;

    TR_ASSERT(t, rootView.PointerShapeUnder(textX, y) == kPointerShape::kText);
    TR_ASSERT(t, rootView.PointerShapeUnder(1, y) == kPointerShape::kDefault);
    // Over the panel's last column, and the column right of it: the divider's
    TR_ASSERT(t, rootView.PointerShapeUnder(dividerColumn, y) == kPointerShape::kResizeColumns);
    TR_ASSERT(t, rootView.PointerShapeUnder(dividerColumn + 1, y) == kPointerShape::kResizeColumns);
    TR_ASSERT(t, rootView.PointerShapeUnder(textX, dividerRow) == kPointerShape::kResizeRows);
    TR_ASSERT(t, rootView.PointerShapeUnder(textX, dividerRow + 2) == kPointerShape::kDefault);

    // A drag keeps its shape over the text; the release gives the text's back
    rootView.DispatchMouse(Mouse(MouseEvent::kMouseEventKind_Press, textX, dividerRow));
    rootView.DispatchMouse(Mouse(MouseEvent::kMouseEventKind_Move, textX, y));
    TR_ASSERT(t, rootView.PointerShapeUnder(textX, y) == kPointerShape::kResizeRows);
    rootView.DispatchMouse(Mouse(MouseEvent::kMouseEventKind_Release, textX, y));
    TR_ASSERT(t, rootView.PointerShapeUnder(textX, y) == kPointerShape::kText);
    return kTR_Pass;
}

extern "C" int test_layout_pointer_hover(ITesting *t) {
    RootView rootView;
    VSplitView vSplitView;
    PressCountingView treeView;
    TextView textView;
    rootView.AddView(&vSplitView);
    vSplitView.SetLeft(&treeView);
    vSplitView.SetRight(&textView);
    rootView.Initialize();
    int start = vSplitView.GetSplitterPos();
    int dividerColumn = vSplitView.GetViewRect().TopLeft().x + start - 1;
    // After the views are laid out - the stand-in has no windows to give them
    auto previousScreen = UIHost::Instance().GetScreen();
    auto screen = std::make_shared<PointerRecordingScreen>();
    UIHost::Instance().SetScreen(screen);

    rootView.DispatchMouse(Mouse(MouseEvent::kMouseEventKind_Hover, dividerColumn + 5, 2));
    rootView.DispatchMouse(Mouse(MouseEvent::kMouseEventKind_Hover, dividerColumn + 6, 2));
    rootView.DispatchMouse(Mouse(MouseEvent::kMouseEventKind_Hover, dividerColumn, 2));
    rootView.DispatchMouse(Mouse(MouseEvent::kMouseEventKind_Hover, 1, 2));
    // Only the changes: text, divider, default
    std::vector<kPointerShape> expected = { kPointerShape::kText, kPointerShape::kResizeColumns, kPointerShape::kDefault };
    UIHost::Instance().SetScreen(previousScreen);
    TR_ASSERT(t, screen->shown == expected);
    // No view saw a hover, and nothing moved
    TR_ASSERT(t, (treeView.numPresses == 0) && (textView.numPresses == 0));
    TR_ASSERT(t, vSplitView.GetSplitterPos() == start);
    return kTR_Pass;
}

// ---------------------------------------------------------------------------------------------------
// TabbedView (docs/panel-tabs.md, hitlist #53): one view shown at a time, the tab row only with two or more, focus and
// keys go to the shown tab and move with a switch.
// ---------------------------------------------------------------------------------------------------

namespace {
    struct TabTestView : public ViewBase {
        explicit TabTestView(char32_t newFill, int *newNumDeleted = nullptr) : fill(newFill), numDeleted(newNumDeleted) {
        }
        ~TabTestView() override {
            if (numDeleted != nullptr) {
                (*numDeleted)++;
            }
        }
        void InitView() override {
            window = UIHost::Instance().GetScreen()->CreateWindow(viewRect, WindowBase::kWin_Visible, WindowBase::kWinDeco_None);
        }
        void ReInitView() override {
            window = UIHost::Instance().GetScreen()->UpdateWindow(window, viewRect, WindowBase::kWin_Visible, WindowBase::kWinDeco_None);
        }
        void DrawViewContents() override {
            auto &dc = window->GetContentDC();
            std::u32string row(viewRect.Width(), fill);
            for (int y = 0; y < viewRect.Height(); y++) {
                dc.DrawStringAt(0, y, row);
            }
        }
        void HandleKeyPress(const KeyPress &keyPress) override {
            numKeys++;
        }
        void OnActivate(bool isNowActive) override {
            hasFocus = isNowActive;
            // As TerminalView does (RestoreContentHeight up the chain): losing the focus lays the container out again
            if (!isNowActive && (parentView != nullptr)) {
                parentView->Initialize();
            }
        }
        char32_t fill;
        int *numDeleted = nullptr;
        int numKeys = 0;
        bool hasFocus = false;
    };

    // The container owns its tabs - the test keeps a reference
    TabTestView &AddTestTab(TabbedView &tabbed, char32_t fill, const std::u32string &label, int *numDeleted = nullptr) {
        return *static_cast<TabTestView *>(tabbed.AddTab(std::make_unique<TabTestView>(fill, numDeleted), label));
    }
}

extern "C" int test_layout_tabs_single(ITesting *t) {
    RootView rootView;
    TabbedView tabbed;
    rootView.AddView(&tabbed);
    auto &only = AddTestTab(tabbed, U'a', U"Shell");
    rootView.Initialize();

    // One tab: no row - the view has the whole place, as it would on its own
    TR_ASSERT(t, !tabbed.IsTabRowVisible());
    TR_ASSERT(t, tabbed.ActiveTab() == 0);
    TR_ASSERT(t, only.GetViewRect().TopLeft().y == tabbed.GetContentRect().TopLeft().y);
    TR_ASSERT(t, only.GetViewRect().Height() == tabbed.GetContentRect().Height());
    TR_ASSERT(t, only.IsVisible());
    return kTR_Pass;
}

extern "C" int test_layout_tabs_switch(ITesting *t) {
    RootView rootView;
    TabbedView tabbed;
    rootView.AddView(&tabbed);
    auto &a = AddTestTab(tabbed, U'a', U"a");
    rootView.AddTopView(&tabbed, "tabs");
    rootView.Initialize();
    TR_ASSERT(t, a.hasFocus);

    std::vector<size_t> changes;
    tabbed.SetTabChangedHandler([&changes](size_t idxTab) { changes.push_back(idxTab); });
    auto &b = AddTestTab(tabbed, U'b', U"bb");
    auto &c = AddTestTab(tabbed, U'c', U"c");
    // A tab added later doesn't take the place of the shown one
    TR_ASSERT(t, tabbed.ActiveTab() == 0);
    TR_ASSERT(t, changes.empty());
    TR_ASSERT(t, a.hasFocus && !b.hasFocus);
    // The row is there: every tab starts below it
    auto content = tabbed.GetContentRect();
    TR_ASSERT(t, tabbed.IsTabRowVisible());
    for (auto view : {&a, &b, &c}) {
        TR_ASSERT(t, view->GetViewRect().TopLeft().y == content.TopLeft().y + 1);
        TR_ASSERT(t, view->GetViewRect().Height() == content.Height() - 1);
    }
    TR_ASSERT(t, a.IsVisible() && !b.IsVisible() && !c.IsVisible());

    // Focus and keys move with the switch
    tabbed.SetActiveTab(2);
    TR_ASSERT(t, !a.IsVisible() && c.IsVisible());
    TR_ASSERT(t, !a.hasFocus && c.hasFocus);
    rootView.HandleKeyPress(KeyPress());
    TR_ASSERT(t, (c.numKeys == 1) && (a.numKeys == 0));
    TR_ASSERT(t, (changes.size() == 1) && (changes[0] == 2));
    // Next / previous wrap around
    tabbed.NextTab();
    TR_ASSERT(t, tabbed.ActiveTab() == 0);
    tabbed.PreviousTab();
    TR_ASSERT(t, tabbed.ActiveTab() == 2);
    // The shown one again: nothing happens
    tabbed.SetActiveTab(2);
    TR_ASSERT(t, changes.size() == 3);

    // Without focus a switch doesn't take it
    rootView.AddTopView(&b, "other");
    rootView.SetActiveTopViewByName("other");
    TR_ASSERT(t, !c.hasFocus);
    tabbed.SetActiveTab(0);
    TR_ASSERT(t, !a.hasFocus);
    return kTR_Pass;
}

extern "C" int test_layout_tabs_remove(ITesting *t) {
    RootView rootView;
    TabbedView tabbed;
    rootView.AddView(&tabbed);
    int numDeleted = 0;
    auto &a = AddTestTab(tabbed, U'a', U"a", &numDeleted);
    auto *b = &AddTestTab(tabbed, U'b', U"b", &numDeleted);
    auto *c = &AddTestTab(tabbed, U'c', U"c", &numDeleted);
    rootView.AddTopView(&tabbed, "tabs");
    rootView.Initialize();
    tabbed.SetActiveTab(1);
    TR_ASSERT(t, b->hasFocus);

    // The shown one goes: the one after it shows, with the focus; the removed view is deleted
    tabbed.RemoveTab(1);
    TR_ASSERT(t, numDeleted == 1);
    TR_ASSERT(t, tabbed.NumTabs() == 2);
    TR_ASSERT(t, tabbed.ActiveView() == c);
    TR_ASSERT(t, c->IsVisible() && c->hasFocus);
    // The last one goes: the one before
    tabbed.RemoveTab(1);
    TR_ASSERT(t, numDeleted == 2);
    TR_ASSERT(t, tabbed.ActiveView() == &a);
    TR_ASSERT(t, a.hasFocus);
    // One left: no row, the whole place again
    TR_ASSERT(t, !tabbed.IsTabRowVisible());
    TR_ASSERT(t, a.GetViewRect().TopLeft().y == tabbed.GetContentRect().TopLeft().y);
    TR_ASSERT(t, a.GetViewRect().Height() == tabbed.GetContentRect().Height());
    // One that isn't shown goes: the shown one keeps its place
    b = &AddTestTab(tabbed, U'b', U"b", &numDeleted);
    c = &AddTestTab(tabbed, U'c', U"c", &numDeleted);
    tabbed.SetActiveTab(2);
    tabbed.RemoveTab(0);
    TR_ASSERT(t, tabbed.ActiveTab() == 1);
    TR_ASSERT(t, tabbed.ActiveView() == c);
    tabbed.RemoveTab(5);
    TR_ASSERT(t, tabbed.NumTabs() == 2);
    return kTR_Pass;
}

extern "C" int test_layout_tabs_draw(ITesting *t) {
    auto screen = HLScreen::FromRuntime();
    TR_ASSERT(t, screen != nullptr);
    RootView rootView;
    TabbedView tabbed;
    rootView.AddView(&tabbed);
    AddTestTab(tabbed, U'a', U"one");
    AddTestTab(tabbed, U'b', U"two");
    AddTestTab(tabbed, U'c', U"three");
    rootView.Initialize();
    screen->ClearGrid();
    rootView.Draw();

    auto content = tabbed.GetContentRect();
    auto rowRect = gedit::Rect(content.TopLeft(), 18, 1);
    TR_ASSERT(t, screen->Dump(rowRect) == " one | two | three\n");
    // Below the row: the shown tab
    TR_ASSERT(t, screen->CellAt(content.TopLeft().x, content.TopLeft().y + 1).ch == U'a');

    // A click on a label shows it; on a separator nothing changes
    int y = content.TopLeft().y;
    rootView.DispatchMouse(Mouse(MouseEvent::kMouseEventKind_Press, content.TopLeft().x + 7, y));
    rootView.DispatchMouse(Mouse(MouseEvent::kMouseEventKind_Release, content.TopLeft().x + 7, y));
    TR_ASSERT(t, tabbed.ActiveTab() == 1);
    rootView.DispatchMouse(Mouse(MouseEvent::kMouseEventKind_Press, content.TopLeft().x + 10, y));
    TR_ASSERT(t, tabbed.ActiveTab() == 1);
    screen->ClearGrid();
    rootView.Draw();
    TR_ASSERT(t, screen->CellAt(content.TopLeft().x, content.TopLeft().y + 1).ch == U'b');

    // The spans: ' one | two | three'
    auto spans = TabbedView::LayoutTabRow({U"one", U"two", U"three"});
    TR_ASSERT(t, spans.size() == 3);
    TR_ASSERT(t, (spans[0].xStart == 1) && (spans[0].xEnd == 4));
    TR_ASSERT(t, (spans[1].xStart == 7) && (spans[1].xEnd == 10));
    TR_ASSERT(t, (spans[2].xStart == 13) && (spans[2].xEnd == 18));
    return kTR_Pass;
}

// #53 step 5: the Messages tab - the last build's errors then warnings, read when drawn (it fills while the build
// runs), the selection follows F8, a new run starts at the top; the label counts
extern "C" int test_layout_messages_view(ITesting *t) {
    auto screen = HLScreen::FromRuntime();
    TR_ASSERT(t, screen != nullptr);
    BuildMessages build;
    RootView rootView;
    TabbedView tabbed;
    rootView.AddView(&tabbed);
    auto messages = static_cast<MessagesView *>(tabbed.AddTab(std::make_unique<MessagesView>(build), U"Messages"));
    rootView.Initialize();

    // No build yet
    TR_ASSERT(t, messages->NumRows() == 0);
    TR_ASSERT(t, messages->Label("Messages") == U"Messages");
    TR_ASSERT(t, messages->Caption().find("No build yet") == 0);

    // a.c is there - its line shows under the message; b.c and w.c are not - no code line
    auto dir = std::filesystem::temp_directory_path() / "goatedit_layout_messages_view";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    {
        std::ofstream file(dir / "a.c");
        file << "int main() {\n\n\n\n\n    int y = nope + 1;\n}\n";
    }

    // A run, while it runs: the warning printed first is listed after the errors
    int buildShell = 0;
    build.OnCommand("make", dir.string(), dir.string(), &buildShell);
    build.Feed("w.c:2:5: warning: unused variable 'x'\na.c:6:12: error: use of undeclared identifier 'nope'\n", &buildShell);
    TR_ASSERT(t, messages->NumRows() == 2);
    TR_ASSERT(t, messages->Caption().find("(running)") != std::string::npos);
    build.Feed("b.c:8:20: error: expected ';'\n", &buildShell);
    build.EndRun();
    TR_ASSERT(t, messages->NumRows() == 3);
    TR_ASSERT(t, messages->Label("Messages") == U"Messages (3)");
    TR_ASSERT(t, messages->Caption() == "make - 2 errors, 1 warning");

    screen->ClearGrid();
    rootView.Draw();
    auto content = messages->GetContentRect();
    auto rowText = [&](int row) {
        return screen->Dump(gedit::Rect(gedit::Point(content.TopLeft().x, content.TopLeft().y + row), content.Width(), 1));
    };
    TR_ASSERT(t, rowText(0).find("make - 2 errors, 1 warning") != std::string::npos);
    // Each message, then the code it points at - from the line under the place, leading blanks gone
    TR_ASSERT(t, rowText(1).find("error    a.c:6:12  use of undeclared") != std::string::npos);
    TR_ASSERT(t, rowText(2).find("int y = nope + 1;") == (size_t)(1 + BuildMessages::CODE_INDENT));
    TR_ASSERT(t, rowText(3).find("error    b.c:8:20") != std::string::npos);
    TR_ASSERT(t, rowText(4).find_first_not_of(" \n") == std::string::npos);
    TR_ASSERT(t, rowText(5).find("warning  w.c:2:5") != std::string::npos);
    // The selected row (the first) stands out from the others
    TR_ASSERT(t, messages->SelectedRow() == 0);
    auto &selected = screen->CellAt(content.TopLeft().x + 1, content.TopLeft().y + 1);
    auto &other = screen->CellAt(content.TopLeft().x + 1, content.TopLeft().y + 3);
    TR_ASSERT(t, (selected.bg != other.bg) || gnilk::ansi::HasAttr(selected.attr, gnilk::ansi::Attr::Inverse));

    // The arrows move it; F8 (BuildMessages::Next) moves it to where it went
    EditorAction down;
    down.uiAction = kUIAction::kUIActionLineDown;
    messages->OnAction(down);
    messages->OnAction(down);
    messages->OnAction(down);
    TR_ASSERT(t, messages->SelectedRow() == 2);     // stops at the last
    build.Next();
    TR_ASSERT(t, messages->SelectedRow() == 0);
    build.Next();
    TR_ASSERT(t, messages->SelectedRow() == 1);

    // A new run: from the top, the list as it fills
    build.OnCommand("make", "/tmp", "/tmp", &buildShell);
    TR_ASSERT(t, messages->NumRows() == 0);
    build.Feed("c.c:1:1: error: again\n", &buildShell);
    TR_ASSERT(t, (messages->NumRows() == 1) && (messages->SelectedRow() == 0));
    std::filesystem::remove_all(dir);
    return kTR_Pass;
}

// Landscape (hitlist #77, usability-round.md §19): HSplit[ upper = VSplit[ VSplit[ workspace | editor ] | right ],
// lower = bottom ]. The three columns fill the width, the right panel spans the whole upper part; the width keys in the
// right panel move ITS divide (the nearest vertical splitter), clamped; the height keys still reach the bottom panel's.
extern "C" int test_layout_right_panel(ITesting *t) {
    RootView rootView;
    HSplitView hSplitView;
    rootView.AddView(&hSplitView);

    VSplitView panels;
    VSplitView upper;
    ViewBase workspace;
    ViewBase editor;
    ViewBase right;
    ViewBase bottom;
    upper.SetInitialSplitterPos(24);
    upper.SetLeft(&workspace);
    upper.SetRight(&editor);
    panels.SetInitialSplitterRatio(0.6f);
    panels.SetLeft(&upper);
    panels.SetRight(&right);
    hSplitView.SetUpper(&panels);
    hSplitView.SetLower(&bottom);
    rootView.Initialize();

    int width = panels.GetViewRect().Width();
    TR_ASSERT(t, width > 0);
    TR_ASSERT(t, workspace.GetWidth() + editor.GetWidth() + right.GetWidth() == width);
    TR_ASSERT(t, right.GetViewRect().Height() == upper.GetViewRect().Height());
    TR_ASSERT(t, right.GetViewRect().TopLeft().y == workspace.GetViewRect().TopLeft().y);
    // The first split by its ratio
    TR_ASSERT(t, panels.GetSplitterPos() == (int)((float)width * 0.6f));
    TR_ASSERT(t, workspace.GetWidth() == 24);

    // Widen the right panel from inside it - its divide moves, the workspace|editor divide doesn't
    right.SetActive(true);
    auto widen = MakeAction(kUIAction::kUIActionIncreaseViewWidth);
    int before = right.GetWidth();
    right.OnAction(widen);
    rootView.Initialize();
    TR_ASSERT(t, right.GetWidth() == before + 1);
    TR_ASSERT(t, workspace.GetWidth() == 24);
    for (int i = 0; i < width + 50; i++) {
        right.OnAction(widen);
    }
    rootView.Initialize();
    TR_ASSERT(t, (panels.GetSplitterPos() > 0) && (panels.GetSplitterPos() < width));
    TR_ASSERT(t, right.GetWidth() > 0 && upper.GetViewRect().Width() > 0);

    // Height from the right panel goes up to the bottom panel's splitter
    int splitBefore = hSplitView.GetSplitterPos();
    right.OnAction(MakeAction(kUIAction::kUIActionDecreaseViewHeight));
    rootView.Initialize();
    TR_ASSERT(t, hSplitView.GetSplitterPos() != splitBefore);
    TR_ASSERT(t, right.GetViewRect().Height() == upper.GetViewRect().Height());
    return kTR_Pass;
}

// A tab's info line (the Editor Agent's banner): a row of its own below the tab row while that tab is shown - its view
// starts below it; another tab shown gets the row back; one tab alone: the line, no tab row
extern "C" int test_layout_tabs_infoline(ITesting *t) {
    RootView rootView;
    TabbedView tabbed;
    rootView.AddView(&tabbed);
    auto &a = AddTestTab(tabbed, U'a', U"a");
    rootView.Initialize();
    auto content = tabbed.GetContentRect();

    tabbed.SetTabInfoLine(0, U"who and why");
    TR_ASSERT(t, tabbed.TabInfoLine(0) == U"who and why");
    TR_ASSERT(t, a.GetViewRect().TopLeft().y == content.TopLeft().y + 1);
    TR_ASSERT(t, a.GetViewRect().Height() == content.Height() - 1);

    auto &b = AddTestTab(tabbed, U'b', U"b");
    TR_ASSERT(t, a.GetViewRect().TopLeft().y == content.TopLeft().y + 2);
    TR_ASSERT(t, a.GetViewRect().Height() == content.Height() - 2);
    tabbed.SetActiveTab(1);
    TR_ASSERT(t, b.GetViewRect().TopLeft().y == content.TopLeft().y + 1);
    TR_ASSERT(t, b.GetViewRect().Height() == content.Height() - 1);

    // Cleared: the row goes
    tabbed.SetActiveTab(0);
    tabbed.SetTabInfoLine(0, U"");
    TR_ASSERT(t, a.GetViewRect().TopLeft().y == content.TopLeft().y + 1);
    return kTR_Pass;
}

// A fixed item of a stack keeps its own size through a window resize while it is hidden (2026-12-30: the minimap,
// hidden while a graph was shown, lost its width on a resize - ViewBase::DoResize clears a size never set explicitly -
// and came back as wide as the screen, drawn over the editor and the tree)
extern "C" int test_layout_stack_fixed_hidden_resize(ITesting *t) {
    RootView rootView;
    VStackView vStack;
    rootView.AddView(&vStack);
    // Hidden from the start, as the minimap is when the session opens on a graph
    ViewBase header;
    header.SetHeight(2);
    header.SetVisible(false);
    HStackView hStack;
    vStack.AddSubView(&header, kFixed);
    vStack.AddSubView(&hStack, kFill);
    ViewBase fill;
    ViewBase fixed;
    fixed.SetWidth(10);
    fixed.SetVisible(false);
    hStack.AddSubView(&fill, kFill);
    hStack.AddSubView(&fixed, kFixed);

    rootView.Initialize();
    rootView.Resize();
    rootView.Initialize();

    fixed.SetVisible(true);
    header.SetVisible(true);
    rootView.Initialize();
    TR_ASSERT(t, fixed.GetViewRect().Width() == 10);
    TR_ASSERT(t, header.GetViewRect().Height() == 2);
    TR_ASSERT(t, fill.GetViewRect().Width() == hStack.GetContentRect().Width() - 10);
    return kTR_Pass;
}
