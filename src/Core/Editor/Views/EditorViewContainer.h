//
// Created by gnilk on 09.06.26.
//
// EditorViewContainer — the single editing slot in the layout, and the registered *top view* for that
// slot (focus/keymap/status hub). It holds one view per view mode of the active document - the text
// EditorView, the read-only HexView, the ImageView, the GraphView (an SVG, docs/graph-view.md) - and swaps
// between them on a view-mode action or a document switch. Exactly one item is active+visible at a time; the
// container forwards input, status and focus to that active item, so the rest of the app keeps talking to one
// stable top view regardless of which representation is showing. A mode with no view (Image on a backend that
// can't draw one) falls back to the Text view.
//

#ifndef EDITOR_EDITORVIEWCONTAINER_H
#define EDITOR_EDITORVIEWCONTAINER_H

#include <map>

#include "Core/Editor.h"
#include "Core/RuntimeConfig.h"
#include "Core/UI/Views/ViewBase.h"
#include "Core/ActionHelper.h"

namespace gedit {

    class EditorViewContainer : public ViewBase {
    public:
        EditorViewContainer() = default;
        explicit EditorViewContainer(const Rect &rect) : ViewBase(rect) {
        }
        virtual ~EditorViewContainer() = default;

        void InitView() override {
            auto screen = RuntimeConfig::Instance().GetScreen();
            if (viewRect.IsEmpty()) {
                viewRect = screen->Dimensions();
            }
            window = screen->CreateWindow(viewRect, WindowBase::kWin_Invisible, WindowBase::kWinDeco_None);
            window->SetCaption("EditorViewContainer");
            LayoutContentView();
        }

        void ReInitView() override {
            auto screen = RuntimeConfig::Instance().GetScreen();
            if (viewRect.IsEmpty()) {
                viewRect = screen->Dimensions();
            }
            window = screen->UpdateWindow(window, viewRect, WindowBase::kWin_Invisible, WindowBase::kWinDeco_None);
            LayoutContentView();
            // A document switch re-initializes the whole view tree (Editor::SetActiveDocument ->
            // RootView::Initialize). Reconcile the visible item to the now-active document's stored
            // view-mode, so the mode restores per-document across a switch.
            SyncToActiveDocument();
        }

        // The view that shows the document in 'mode'. Modelled on HStackView::AddSubView: the item's layout handler
        // is the container (which delegates resizing on up), and it becomes a regular subview so the base class
        // drives its Initialize/Draw/Resize. The first view set is the active one until a switch; the others stay
        // hidden. Setting a mode twice replaces nothing - the first view stays.
        void SetView(DocumentViewMode mode, ViewBase *view) {
            if ((view == nullptr) || items.contains(mode)) {
                return;
            }
            items[mode] = view;
            view->SetLayoutHandler(this);
            AddView(view);
            view->SetVisible(activeItem == nullptr);
            if (activeItem == nullptr) {
                activeItem = view;
            }
            LayoutContentView();
        }

        // What a mode shows in: its own view, else the Text view (a mode this container has no view for)
        ViewBase *ViewFor(DocumentViewMode mode) const {
            auto it = items.find(mode);
            if (it != items.end()) {
                return it->second;
            }
            it = items.find(DocumentViewMode::kText);
            return (it != items.end()) ? it->second : nullptr;
        }
        ViewBase *ActiveItem() const {
            return activeItem;
        }
        // The keymap of the view showing the document now
        std::string KeymapName() const override {
            return (activeItem != nullptr) ? activeItem->KeymapName() : std::string();
        }

        // --- Top-view proxy. The container is registered as the top view for the editing slot, so input,
        //     status and focus are forwarded to whichever item is currently active. ---

        void HandleKeyPress(const KeyPress &keyPress) override {
            if (activeItem != nullptr) {
                activeItem->HandleKeyPress(keyPress);
            }
        }

        bool OnAction(const EditorAction &kpAction) override {
            // The container owns the swap (it holds both items); the active item never sees these.
            if (kpAction.action == kAction::kActionViewModeText) {
                SwitchToViewMode(DocumentViewMode::kText);
                return true;
            }
            if (kpAction.action == kAction::kActionViewModeHex) {
                SwitchToViewMode(DocumentViewMode::kHex);
                return true;
            }
            if (kpAction.action == kAction::kActionViewModeImage) {
                SwitchToViewMode(PictureModeOfActiveDocument());
                return true;
            }
            if (kpAction.action == kAction::kActionViewModeDiff) {
                SwitchToViewMode(DocumentViewMode::kDiff);
                return true;
            }
            if (kpAction.action == kAction::kActionCycleActiveBufferNext) {
                ActionHelper::SwitchToNextBuffer();
                InvalidateAll();
                return true;
            }
            if (kpAction.action == kAction::kActionCycleActiveBufferPrev) {
                ActionHelper::SwitchToPreviousBuffer();
                InvalidateAll();
                return true;
            }
            if ((activeItem != nullptr) && activeItem->OnAction(kpAction)) {
                return true;
            }
            return ViewBase::OnAction(kpAction);
        }

        const std::u32string &GetStatusBarAbbreviation() override {
            if (activeItem != nullptr) {
                return activeItem->GetStatusBarAbbreviation();
            }
            return ViewBase::GetStatusBarAbbreviation();
        }
        std::pair<std::u32string, std::u32string> GetStatusBarInfo() override {
            if (activeItem != nullptr) {
                return activeItem->GetStatusBarInfo();
            }
            return ViewBase::GetStatusBarInfo();
        }

        // The container owns no splitter — delegate the resize actions up its layout chain, exactly
        // like the stack views do.
        void OnActionIncreaseWidth() override  { GetLayoutHandler()->OnActionIncreaseWidth(); }
        void OnActionDecreaseWidth() override  { GetLayoutHandler()->OnActionDecreaseWidth(); }
        void OnActionIncreaseHeight() override { GetLayoutHandler()->OnActionIncreaseHeight(); }
        void OnActionDecreaseHeight() override { GetLayoutHandler()->OnActionDecreaseHeight(); }

        // The item forwards these to its parentView (us); pass them on up the real layout chain.
        void MaximizeContentHeight() override { parentView->MaximizeContentHeight(); }
        void RestoreContentHeight() override  { parentView->RestoreContentHeight(); }
        void ResetContentHeight() override    { parentView->ResetContentHeight(); }

    protected:
        // Focus follows the container down to the active item (so its keymap installs and it draws its
        // own caret). The container's own (invisible) window has nothing to draw.
        void OnActivate(bool bActive) override {
            if (activeItem != nullptr) {
                activeItem->SetActive(bActive);
            }
        }
        void SetWindowCursor(const Cursor &) override {
            // no-op: the active item draws its own cursor in its DoDraw.
        }

        // User intent (the toggle action): record the mode on the document so it restores per-document,
        // then apply the swap. A mode the document's kind doesn't allow (Text on an image, Image on a text file) stays
        // where it is and says so (docs/image-view.md §2.3).
        void SwitchToViewMode(DocumentViewMode mode) {
            auto document = Editor::Instance().GetActiveDocument();
            // No file: no mode to show it in - the area stays as it is (text), never a view with nothing in it
            if ((document == nullptr) && (mode != DocumentViewMode::kText)) {
                return;
            }
            if (document != nullptr) {
                if (!document->AllowsViewMode(mode)) {
                    Editor::Instance().ShowStatusMessage(RefusedModeMessage(mode));
                    return;
                }
                document->SetViewMode(mode);
            }
            ApplyViewMode(mode);
            // The gutter and the minimap show for text only (their IsVisible): the editor row is laid out again for
            // them. A document switch needs nothing - its re-init lays the row out from the new document's mode.
            if (RuntimeConfig::Instance().HasRootView()) {
                RuntimeConfig::Instance().GetRootView().Initialize();
                RuntimeConfig::Instance().GetRootView().InvalidateAll();
            }
        }

        // 'Show it as the picture it is' (Alt+I): an image's Image, an SVG's Graph (docs/graph-view.md)
        static DocumentViewMode PictureModeOfActiveDocument() {
            auto document = Editor::Instance().GetActiveDocument();
            if ((document != nullptr) && !document->AllowsViewMode(DocumentViewMode::kImage) &&
                document->AllowsViewMode(DocumentViewMode::kGraph)) {
                return DocumentViewMode::kGraph;
            }
            return DocumentViewMode::kImage;
        }

        static std::u32string RefusedModeMessage(DocumentViewMode mode) {
            switch (mode) {
                case DocumentViewMode::kText:
                    return U"Not opened as text - this kind of file is shown as Image or Hex";
                case DocumentViewMode::kImage:
                    return U"Not an image";
                case DocumentViewMode::kDiff:
                    return U"No text to diff - this file isn't read as text";
                default:
                    return U"Not a view mode of this file";
            }
        }

        // Restore path (a document switch): read the now-active document's stored mode and apply it,
        // without writing intent back. No-ops when the mode already matches the visible item.
        void SyncToActiveDocument() {
            auto document = Editor::Instance().GetActiveDocument();
            // The last file closed: back to the text view, not the mode the closed one was shown in
            ApplyViewMode((document != nullptr) ? document->GetViewMode() : DocumentViewMode::kText);
        }

        // The one place the swap happens. Flips active+visible, re-inits the now-active item (re-point at the
        // active document + geometry; HexView rebuilds its byte stream) and installs its keymap. Focus is
        // transferred only if the outgoing item held it — a document-switch sync runs during the view-tree
        // re-init regardless of which view is focused, and must not steal focus.
        void ApplyViewMode(DocumentViewMode mode) {
            ViewBase *next = ViewFor(mode);
            if ((next == nullptr) || (next == activeItem)) {
                return;
            }
            bool wasActive = activeItem->IsActive();
            activeItem->SetActive(false);
            activeItem->SetVisible(false);

            activeItem = next;
            activeItem->SetVisible(true);
            LayoutContentView();
            activeItem->Initialize();
            if (wasActive) {
                activeItem->SetActive(true);
            }
            InvalidateAll();
        }

        // Every item fills the container's content rect (only the active one is visible)
        void LayoutContentView() {
            if (window == nullptr) {
                return;
            }
            auto rect = GetContentRect();
            for (auto &[mode, item] : items) {
                item->SetViewRect(rect);
            }
        }

    protected:
        std::map<DocumentViewMode, ViewBase *> items;     // a view per mode, not owned (the layout's)
        ViewBase *activeItem = nullptr;
    };
}

#endif //EDITOR_EDITORVIEWCONTAINER_H
