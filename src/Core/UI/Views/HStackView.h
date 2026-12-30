//
// Created by gnilk on 24.02.23.
//

#ifndef NCWIN_HSTACKVIEW_H
#define NCWIN_HSTACKVIEW_H

#include <vector>

#include "Core/UI/UIHost.h"
#include "ViewBase.h"
#include "StackableView.h"

namespace gedit {


    class HStackView : public ViewBase {
    public:
    public:
        HStackView() = default;
        explicit HStackView(const Rect &rect) : ViewBase (rect) {

        }
        virtual ~HStackView() = default;
        void InitView() override {
            auto screen = UIHost::Instance().GetScreen();
            if (viewRect.IsEmpty()) {
                viewRect = screen->Dimensions();
            }
            window = screen->CreateWindow(viewRect, WindowBase::kWin_Invisible, WindowBase::kWinDeco_None);
            //window = screen->CreateWindow(viewRect, WindowBase::kWin_Visible, (WindowBase::kWinDecoration)(WindowBase::kWinDeco_Border | WindowBase::kWinDeco_DrawCaption));
            window->SetCaption("HStackView");
            RecomputeLayout();
        }

        void ReInitView() override {
            auto screen = UIHost::Instance().GetScreen();
            if (viewRect.IsEmpty()) {
                viewRect = screen->Dimensions();
            }
            window = screen->UpdateWindow(window, viewRect, WindowBase::kWin_Invisible, WindowBase::kWinDeco_None);
            RecomputeLayout();
        }

        void AddSubView(ViewBase *view, kLayout layout) {
            StackableView stackView = {.layout = layout, .view = view};
            viewStack.push_back(stackView);
            view->SetLayoutHandler(this);
            // A fixed item's width is its own: said explicitly, so a window resize doesn't clear it (ViewBase::DoResize)
            // while the item is hidden - the minimap, hidden from the start under a graph, came back as wide as the screen
            if (layout == kFixed) {
                view->SetViewRect(view->GetViewRect());
            }
            AddView(view);
            RecomputeLayout();
        }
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
        // Delegate height up — HStackView manages horizontal sizing only
        void OnActionIncreaseHeight() override { GetLayoutHandler()->OnActionIncreaseHeight(); }
        void OnActionDecreaseHeight()  override { GetLayoutHandler()->OnActionDecreaseHeight(); }

        // Delegate width up — HStackView manages horizontal layout only, VSplitView owns resizing
        void OnActionIncreaseWidth() override { GetLayoutHandler()->OnActionIncreaseWidth(); }
        void OnActionDecreaseWidth()  override { GetLayoutHandler()->OnActionDecreaseWidth(); }

            // Recompute the layout - we stack items horizontally (i.e. along the X-axis)
        // This is VERY simple
        // 1) Calculate how much all fixed items need
        // 2) Distribute the rest evenly across the 'fill' (dynamic) items
        // Enforce the height to be the full height of the view...
        void RecomputeLayout() {
            if (window == nullptr) {
                return;
            }

            // 1) Calculate amount occupied by fixed width items
            int fixedWidth = 0;
            for(auto &view : viewStack) {
                if (view.view->IsVisible() && (view.layout == kFixed)) {
                    fixedWidth += view.view->GetViewRect().Width();
                }
            }
            // 2) Distribute the rest amongst the visible flexible width items - a hidden fixed one is neither (it was
            //    counted as flexible, halving the editor when the gutter hides, image-view phase 2)
            int nFlexible = 0;
            for (auto &view : viewStack) {
                if ((view.layout != kFixed) && view.view->IsVisible()) {
                    nFlexible++;
                }
            }
            int flexWidth = 0;
            if (nFlexible > 0) {
                flexWidth = (GetContentRect().Width() - fixedWidth) / nFlexible;
            }

            // All subwindows are full height (enforced)
            int xPos = GetContentRect().TopLeft().x;
            int yPos = GetContentRect().TopLeft().y;

            for(auto &view : viewStack) {
                if (!view.view->IsVisible()) continue;
                auto childRect = view.view->GetViewRect();
                childRect.MoveTo(xPos,yPos);
                // Set the flex-width, otherwise keep the width (assuming the user has set its width properly)
                if (view.layout != kFixed) {
                    childRect.SetWidth(flexWidth);
                }
                // Enforce height of stacked views..
                childRect.SetHeight(GetContentRect().Height());
                view.view->SetViewRect(childRect);
                xPos += childRect.Width();
            }
        }
    protected:
        std::vector<StackableView> viewStack;
    };
}

#endif //NCWIN_HSTACKVIEW_H
