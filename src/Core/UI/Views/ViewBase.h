//
// Created by gnilk on 24.02.23.
//

#ifndef NCWIN_VIEWBASE_H
#define NCWIN_VIEWBASE_H

#include <algorithm>
#include <functional>
#include <memory>
#include <optional>
#if __has_include(<cxxabi.h>)
#include <cxxabi.h>
#endif
#include <string>
#include <string_view>
#include <typeinfo>


#include "Core/Rect.h"
#include "Core/UI/Graphics/WindowBase.h"
#include "Core/KeyPress.h"
#include "Core/MouseEvent.h"
#include "Core/UI/Graphics/PointerShape.h"
#include "Core/Graphics/Cursor.h"
#include "Core/Action.h"
#include "Core/KeyMapping.h"
#include "Core/SafeQueue.h"
#include "Core/KeypressAndActionHandler.h"
#include "Core/UI/ILayoutSink.h"

namespace gedit {



    class VStackView;

    // Should never be used on it's own...
    class ViewBase : public KeypressAndActionHandler {
        friend VStackView;
    public:
        using Ref = std::shared_ptr<ViewBase>;
        using MessageCallback = std::function<void(void)>;
    public:
        ViewBase() = default;
        explicit ViewBase(const Rect &rect) : viewRect(rect) {
            hasExplicitSize = true;
        }
        virtual ~ViewBase() = default;

        // Layout addressing (docs/session-cache.md §4.1, docs/ui-refactor.md AI-5). A persistable view
        // (a splitter) is tagged with a stable id in main.cpp; the layout hooks below let the app pull/
        // push its splitter position generically through ILayoutSink - the toolkit never sees the app's
        // LayoutSession DTO. ToSession/FromSession default to no-ops; splitter views override.
        void SetSessionId(const std::string &newSessionId) {
            sessionId = newSessionId;
        }
        const std::string &GetSessionId() const {
            return sessionId;
        }
        virtual void ToSession(ILayoutSink &sink) {
        }
        virtual void FromSession(const ILayoutSink &sink) {
        }

        // Recursively pull/push layout state over the whole subtree. ToSession/FromSession touch only
        // self; these walk self + all subviews so the app can persist the layout from one call at the
        // root without knowing the tree shape. Non-persistable views (the default no-op) contribute
        // nothing on the way through.
        void CollectLayout(ILayoutSink &sink) {
            ToSession(sink);
            for (auto view : subviews) {
                view->CollectLayout(sink);
            }
        }
        void ApplyLayout(const ILayoutSink &sink) {
            FromSession(sink);
            for (auto view : subviews) {
                view->ApplyLayout(sink);
            }
        }
        // Schedule a debounced session autosave (e.g. after a splitter move), via a handler the app
        // injects with SetLayoutChangedHandler - the toolkit never calls SessionManager directly.
        // Defined in the .cpp so <functional>'s std::function plumbing stays out of this widely-included
        // header's hot path.
        void NotifySessionChanged();
        static void SetLayoutChangedHandler(std::function<void()> handler);

        std::string GetClassName() const {
            return Demangle(typeid(*this).name());
        }

        virtual void Initialize() final {
            if (!isInitialized) {
                DoInitialize();
            } else {
                DoReInitialize();
            }
        }

        virtual void SetViewRect(const Rect &rect) {
            viewRect = rect;
            hasExplicitSize = true;
        }

        virtual Rect GetViewRect() {
            return viewRect;
        }
        virtual Rect GetContentRect() {
            if (window == nullptr) {
                return viewRect;
            }
            return window->GetContentDC().GetRect();
        }

        // this is just a shortcut
        virtual void SetWidth(int newWidth) {
            viewRect.SetWidth(newWidth);
        }
        virtual void SetHeight(int newHeight) {
            viewRect.SetHeight(newHeight);
        }
        virtual int GetWidth() final {
            return viewRect.Width();
        }
        virtual int GetHeight() final {
            return viewRect.Height();
        }
        virtual void AdjustHeight(int deltaHeight) {
            // we do nothing, you are supposed to override this
        }

        virtual void MaximizeContentHeight() {
            // Do nothing, override in specific view to handle
        }
        // Lousy name????
        virtual void RestoreContentHeight() {

        }

        virtual void ResetContentHeight() {

        }
        // This is purely done in order to handle the window stuff...
        virtual void Draw() {
            DoDraw();
        }

        virtual void FinalizeDraw() final {
            window->Refresh();
            for (auto view : subviews) {
                view->FinalizeDraw();
            }
        }

        virtual void DoDraw() {

            window->DrawWindowDecoration();
            if (window->GetFlags() & WindowBase::kWin_Visible) {
                DrawViewContents();
            }
            window->Refresh();


            for(auto view : subviews) {
                if (view->IsVisible()) {
                    view->Draw();
                }
            }

            if (isActive) {
                SetWindowCursor(cursor);
            }

            // Reset once we are done..
            isInvalid = false;
        }

        // We override this in the editor view as we have a cursor in the Document that is shared
        virtual void SetWindowCursor(const Cursor &cursor);

        virtual void AddView(ViewBase *view) final {
            // We don't allow an empty view rect, so let's set it to our own...
            if (view->GetViewRect().IsEmpty()) {
                view->SetViewRect(GetContentRect());
            }
            // A view has one parent: moved here, it leaves the one it had (a layout switch re-parents a part of the tree)
            if ((view->parentView != nullptr) && (view->parentView != this)) {
                view->parentView->RemoveView(view);
            }
            if (std::find(subviews.begin(), subviews.end(), view) != subviews.end()) {
                return;
            }
            subviews.push_back(view);
            view->parentView = this;
            if (!view->IsInitialized()) {
                view->Initialize();
            }

        }

        // Out of this view's tree - not deleted (a view is owned by whoever made it)
        virtual void RemoveView(ViewBase *view) final {
            std::erase(subviews, view);
            if (view->parentView == this) {
                view->parentView = nullptr;
            }
        }

        virtual ViewBase *GetParentView() {
            return parentView;
        }

        virtual WindowBase *GetWindow() final {
            return window;
        }

        bool IsInitialized() {
            return isInitialized;
        }
        bool IsInvalid() {
            return isInvalid;
        }
        virtual bool IsVisible() {
            return isVisible;
        }
        virtual void SetVisible(bool newIsVisible) {
            isVisible = newIsVisible;
        }
        virtual void SetActive(bool newIsActive) final {
            isActive = newIsActive;
            OnActivate(isActive);
        }
        bool IsActive() {
            if (!isActive) {
                for(auto s : subviews) {
                    if (s->IsActive()) {
                        return true;
                    }
                }
            }
            return isActive;
        }

        // This will mark all views in the full view hierarchy as invalid...
        virtual void InvalidateAll() final {
            isInvalid = true;
            for(auto s : subviews) {
                if (!s->IsInvalid()) {
                    s->InvalidateAll();
                }
            }
            if (parentView != nullptr) {
                parentView->InvalidateAll();
            }

        }
        // This will mark the hierarchy from the view and down to root as invalid - without touching siblings of
        // the underlying windows
        virtual void InvalidateView() {
            isInvalid = true;
            if (parentView != nullptr) {
                parentView->InvalidateView();
            }
        }

        void SetSharedData(void *newSharedData) {
            sharedDataPtr = newSharedData;
        }
        template<typename T>
        const T *GetSharedData() {
            return ((T *)(sharedDataPtr));
        }
        bool HasSharedData() {
            return (sharedDataPtr != nullptr);
        }

        bool HandleAction(const EditorAction &action) override {
            return OnAction(action);
        }
        void HandleKeyPress(const KeyPress &keyPress) override;

        virtual void OnKeyPress(const KeyPress &keyPress) {
            if (parentView != nullptr) {
                parentView->OnKeyPress(keyPress);
            }
        }

        virtual bool OnAction(const EditorAction &action);
        // The keymap this view's keys are looked up in - a name, the toolkit doesn't load keymaps. Empty: the view
        // has none of its own (a container, a layout). All Actions shows the keys from it (#111).
        virtual std::string KeymapName() const {
            return {};
        }

        // Mouse is spatially-routed (RootView::DispatchMouse hit-tests, then calls this on the hit
        // view, bubbling to parentView while it returns false) - unlike keyboard, which is focus-routed.
        // Override in a concrete view to handle press/release/wheel; return false to bubble.
        virtual bool OnMouseEvent(const MouseEvent &mouseEvent) {
            return false;
        }

        // A press this view takes for a drag before the view under the pointer sees it - a splitter's divider, which a
        // panel may cover. Asked of the views from the outside in. True: the drag is this view's, and every move and
        // the release go to OnMouseDrag until the release, wherever the pointer goes - focus doesn't follow it.
        virtual bool OnMouseDragStart(const MouseEvent &press) {
            return false;
        }
        virtual void OnMouseDrag(const MouseEvent &mouseEvent) {}
        // A press this view has handled (OnMouseEvent returned true) whose drag it follows - text selection: the click
        // is a click (focus, caret), the moves after it select. True: the moves and the release go to OnMouseDrag, as
        // for OnMouseDragStart.
        virtual bool KeepsDragAfterPress(const MouseEvent &press) {
            return false;
        }
        // A drag that draws finer than a cell (the minimap) gets every move; the others only one per cell reached
        virtual bool IsSubCellDrag() const {
            return false;
        }
        // The pointer moving with no button nor modifier held (kMouseEventKind_Hover, a cell at a time) is the root view's
        // alone - only the pointer's shape follows it. A view that follows it (the graph view's highlight and tooltip)
        // says so: it gets the hover while the pointer is over it, and a kMouseEventKind_Leave when the pointer goes on.
        virtual bool WantsHover() const {
            return false;
        }
        // The pointer's shape over (x, y), absolute. Asked of the views from the outside in, as a drag is - none: no
        // opinion, ask the next one in. A view that takes a drag says what the pointer looks like while it lasts.
        virtual std::optional<kPointerShape> PointerShapeAt(int x, int y) {
            return std::nullopt;
        }
        virtual kPointerShape DragPointerShape() {
            return kPointerShape::kDefault;
        }

        // 'view' is this one or in its subview tree - by address, never dereferenced (it may be gone)
        virtual bool ContainsView(const ViewBase *view) const final {
            if (view == this) {
                return true;
            }
            for (auto subview : subviews) {
                if (subview->ContainsView(view)) {
                    return true;
                }
            }
            return false;
        }

        // Deepest visible view whose absolute viewRect contains (x,y) - row/col, same space as
        // viewRect (Core/Rect.h). Rects are absolute screen coordinates (splitters Move() children off
        // the parent's origin), so this generic walk works unchanged for stacks/splitters. Returns
        // nullptr if the point is outside this view (and thus outside the whole subtree).
        virtual ViewBase *HitTest(int x, int y) {
            if (!IsVisible() || !viewRect.PointInRect(x, y)) {
                return nullptr;
            }
            for (auto it = subviews.rbegin(); it != subviews.rend(); ++it) {
                if (auto hit = (*it)->HitTest(x, y); hit != nullptr) {
                    return hit;
                }
            }
            return this;
        }

        virtual void PostMessage(MessageCallback callback) final;
        //virtual int ProcessMessageQueue() final;

        virtual void Resize() final {
            DoResize();
            Initialize();
        }

        // Override this in any TOPVIEW (i.e. views that can receive input) class to show an short for the active view in the statusbar
        virtual const std::u32string &GetStatusBarAbbreviation() {
            static std::u32string defaultAbbr = U"X";
            return defaultAbbr;
        }
        virtual std::pair<std::u32string, std::u32string> GetStatusBarInfo() {
            return {U"",U""};
        }

        void SetLayoutHandler(ViewBase *newLayoutHandler) {
            layoutHandler = newLayoutHandler;
        }

        ViewBase *GetLayoutHandler() {
            if (layoutHandler == nullptr) {
                // During startup...
                if (parentView != nullptr) {
                    return parentView->GetLayoutHandler();
                }
                return nullptr;
            }
            return layoutHandler;
        }
        virtual void DumpLayout(int indent) {
            auto logger = gnilk::Logger::GetLogger("Layout");
            std::string indentStr(indent, ' ');
            logger->Inf(indentStr + "{}@{} - {}", GetClassName(), (void *)this, viewRect.ToString());

            for (auto view : subviews) {
                view->DumpLayout(indent+2);
            }
        }


        //
        // Override these to handles, they are called in an event kind of manner on certain actions
        //
    protected:
        // An overlay (a modal) is not a subview - not drawn, hit-tested or resized with the tree - but its
        // invalidation and unhandled input still bubble up to us
        void SetOverlayParent(ViewBase *overlay) {
            overlay->parentView = this;
        }
        virtual void OnViewInitialized() {
            for(auto view : subviews) {
                view->OnViewInitialized();
            }
        }
        virtual void OnActivate(bool newIsActive) {
        }

        virtual void OnResized() {}
    protected:
        // Called the first time a view should be created
        virtual void InitView() {

        }
        // Called when view proprties (like size, and so forth) has changed and you
        // need to reinitialize/move or other wise fiddle with the underlying graphical subsystem
        virtual void ReInitView() {
        }
        // You should override these to draw your contents
        virtual void DrawViewContents() {

        }

    public:
        virtual void OnActionIncreaseWidth();
        virtual void OnActionDecreaseWidth();
        virtual void OnActionIncreaseHeight();
        virtual void OnActionDecreaseHeight();

    private:
        void DoResize() {
            // unless the user has set the size explicitly, we clear it...
            if (!hasExplicitSize) {
                viewRect = {};
            }

            ReInitView();
            for(auto &view : subviews) {
                view->DoResize();
            }
        }

        void DoInitialize() {
            InitView();
            for(auto &view : subviews) {
                view->Initialize();
            }
            isInitialized = true;
            OnViewInitialized();
        }
        void DoReInitialize() {
            ReInitView();
            for(auto &view : subviews) {
                view->Initialize();
            }
            isInitialized = true;
            OnViewInitialized();
        }

        // Helper for 'GetClassName' - the Itanium ABI's names (GCC / Clang) are mangled; MSVC's typeid name is
        // readable already ('class gedit::EditorView')
        static std::string Demangle(const char* name) {
#if __has_include(<cxxabi.h>)
            int status = 0;

            std::unique_ptr<char, void(*)(void*)> res{
                abi::__cxa_demangle(name, nullptr, nullptr, &status),
                std::free
            };

            return (status == 0)
                ? res.get()
                : name;
#else
            std::string_view text(name);
            for (std::string_view prefix : {"class ", "struct "}) {
                if (text.starts_with(prefix)) {
                    text.remove_prefix(prefix.size());
                }
            }
            return std::string(text);
#endif
        }
    protected:
        bool hasExplicitSize = false;  // Won't be affected by resize
        bool isActive = false;  // If receiving keyboard/mouse input
        bool isVisible = true; // If subject to draw-call's
        Cursor cursor = {};
        std::vector<ViewBase *> subviews = {};
        WindowBase *window = nullptr;       // The underlying graphical window
        ViewBase *layoutHandler = nullptr;
        ViewBase *parentView = nullptr;
        Rect viewRect = {};
        std::string sessionId = {};         // stable id for layout/session persistence (empty = not persisted)
        bool isInitialized = false;
        bool isInvalid = false;
        void *sharedDataPtr = nullptr;      // Whatever you want - this is to share data between views - liked HSTack or Tab's or similar
        //SafeQueue<MessageCallback> threadMessages;

        // App-injected layout-changed notification (AI-5); see NotifySessionChanged/SetLayoutChangedHandler.
        static std::function<void()> layoutChangedHandler;
    };

}
#endif //NCWIN_VIEWBASE_H
