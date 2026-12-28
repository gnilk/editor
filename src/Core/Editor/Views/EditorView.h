//
// Created by gnilk on 14.02.23.
//

#ifndef EDITOR_EDITORVIEW_H
#define EDITOR_EDITORVIEW_H

#include "Core/Editor/Controllers/EditController.h"
#include "Core/Graphics/Cursor.h"
#include "Core/Document.h"
#include "Core/UI/Views/ViewBase.h"

#include "logger.h"
#include "Core/VerticalNavigationViewModel.h"

namespace gedit {

    class EditorView : public ViewBase {
    public:
        EditorView() = default;
        explicit EditorView(const Rect &viewArea) : ViewBase(viewArea) {

        }
        virtual ~EditorView() = default;

        void InitView() override;
        void ReInitView() override;

        // Pass this on to someone who actually know how to deal with this - HStackView don't deal with height related stuff
        void MaximizeContentHeight() override {
            parentView->MaximizeContentHeight();
        }
        void RestoreContentHeight() override {
            parentView->RestoreContentHeight();
        }
        void ResetContentHeight() override {
            parentView->ResetContentHeight();
        }

        void SetDocument(Document::Ref newDocument) {
            document = newDocument;
        }

        void SetWindowCursor(const Cursor &cursor) override;

        bool OnAction(const EditorAction &kpAction) override;
        bool OnMouseEvent(const MouseEvent &mouseEvent) override;
        // A plain left click is followed: dragging selects (hitlist #41)
        bool KeepsDragAfterPress(const MouseEvent &press) override;
        void OnMouseDrag(const MouseEvent &mouseEvent) override;
        // The I-beam: what is under the pointer is text
        std::optional<kPointerShape> PointerShapeAt(int x, int y) override {
            return viewRect.PointInRect(x, y) ? std::optional(kPointerShape::kText) : std::nullopt;
        }


        const std::u32string &GetStatusBarAbbreviation() override {
            static std::u32string defaultAbbr = U"EDT";
            return defaultAbbr;
        }
        std::pair<std::u32string, std::u32string> GetStatusBarInfo() override;

    protected:
        void OnKeyPress(const KeyPress &keyPress) override;
        void OnResized() override;
        void OnActivate(bool isActive) override;
        std::string KeymapName() const override;
        void DrawViewContents() override;
        bool OnMousePressedEvent(const MouseEvent &mouseEvent);
        // The text position under the pointer; above or below the text: the line before / after the visible ones
        // (a drag past the edge scrolls). Columns past the line end clamp to it.
        Point TextPositionAt(const MouseEvent &mouseEvent);
    private:
        void DrawSearchResultOverlays(DrawContext &dc, const std::vector<WrapRow> &rows, int tabSize);
        void DrawSelectionOverlay(DrawContext &dc, const std::vector<WrapRow> &rows, int tabSize);
    private:
        bool bUseCLionPageNav = true;
        // Cached from config ("editorview.lines_per_scroll_wheel_notch") in InitView/ReInitView.
        int linesPerScrollWheelNotch = 5;
        // Cached from config ("editorview.wrap"); pushed into the document's view state with our width.
        WrapMode wrapMode = WrapMode::kNone;
        Document::Ref document;
        // The edit controller is a per-item member (1:1 with this view), like TerminalController in
        // TerminalView. It borrows the active document; we Attach/Detach it on document switch.
        EditController editController;
        // --
        gnilk::ILogger *logger = nullptr;
    };
}


#endif //EDITOR_EDITORVIEW_H
