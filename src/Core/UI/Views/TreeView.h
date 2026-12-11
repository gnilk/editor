//
// Created by gnilk on 16.04.23.
//

#ifndef EDITOR_TREEVIEW_H
#define EDITOR_TREEVIEW_H

#include <algorithm>
#include <memory>
#include <functional>
#include <optional>
#include "VisibleView.h"
#include "Core/UI/UIHost.h"
#include "Core/VerticalNavigationViewModel.h"
#include "Core/UI/TypeToFind.h"
#include "Core/UnicodeHelper.h"

namespace gedit {

    //
    // Generic tree view - you MUST call 'SetToStringDelegate' with a function that converts your data to a std::string
    //

    //
    // Note to self: ANY modification to the tree MUST call 'Flatten' in order for the change to be reflected during drawing!!!!
    //

    template<typename T>
    class TreeView : public VisibleView {
    public:
        struct TreeNode {
            using Ref = std::shared_ptr<TreeNode>;
            T data = {};
            Ref parent = nullptr;
            bool isExpanded = false;

            // this one is clipped and mutiliated during drawing - should now be relied on for anything
            // Filled in during 'Flatten' - decoded from the UTF-8 name, so its length is characters (cells) and it is
            // drawn as text, not as bytes (a 'räksmörgås.h' showed as 'r  ksm  rg  s.h')
            std::u32string drawString = {};
            std::string markers = {};       // right-aligned, filled in during 'Flatten'

            int indent = 0;

            // FS-6: true = model has children below this node that haven't been mirrored into
            // the view tree yet. Set by FillTreeView when Node::isScanned==false. Cleared by
            // Expand() before firing cbFetchChildrenForNode. Drives the '+' glyph predicate.
            bool hasUnfetchedChildren = false;

            std::vector<Ref> children = {};

            void Clear() {
                if (children.size() != 0) {
                    for(auto &child : children) {
                        child->Clear();
                    }
                    children.clear();
                }
                data = {};
            }

            static Ref Create(const T &itemData) {
                auto treeItem = std::make_shared<TreeNode>();
                treeItem->data = itemData;
                return treeItem;
            }
        };
    public:
        using Ref = std::shared_ptr<TreeView>;
        using ToStringDelegate = std::function<std::string(const T &data)>;
        // Optional - extra attributes for an item (e.g. kStrikethrough), combined with the normal/selected ones
        using StyleDelegate = std::function<kTextAttributes(const T &data)>;
        // True for a row that steps back - drawn in 'tree_dimmed', or between the foreground and the background
        using DimDelegate = std::function<bool(const T &data)>;
        // Optional - a row's own foreground (a file in the change set). Empty: the normal one, or dimmed.
        using ColourDelegate = std::function<std::optional<ColorRGBA>(const T &data)>;
        // Optional - a few characters drawn right-aligned in the row ('C' for a changed file), more than one as they come.
        // A name that would run into them is cut with '...'. Asked when the tree is flattened, not on every draw.
        using MarkersDelegate = std::function<std::string(const T &data)>;
        // Optional - draws a row itself from 'x', behind its +/-, within 'width' columns from the left of the view. False: draw
        // it the normal way.
        // Not asked for the selected row, which stays one inverted bar.
        using DrawRowDelegate = std::function<bool(DrawContext &dc, int x, int y, int width, const T &data)>;
        // FS-6: fired from Expand()/ExpandToNode() when a node carries hasUnfetchedChildren.
        // The node is passed BY VALUE (shared_ptr copy) — the callback may call AddItem or
        // AddItemNoFlatten, which can trigger Flatten() and rebuild flattenNodeList; holding
        // the node by reference into that list would dangle. The widget clears the flag before
        // firing so the callback sees hasUnfetchedChildren==false. Wire to Workspace::ScanNode
        // in WorkspaceView (W5).
        std::function<void(typename TreeNode::Ref)> cbFetchChildrenForNode;
    public:
        TreeView() {
            rootNode = TreeNode::Create({});
        }
        virtual ~TreeView() = default;
        void InitView() override {
            VisibleView::InitView();
            rootNode->isExpanded = false;
            verticalNavigationViewModel.lineCursor = &treeLineCursor;
            treeLineCursor.viewTopLine = 0;
            treeLineCursor.viewBottomLine = viewRect.Height();

        }
        void ReInitView() override {
            VisibleView::ReInitView();
            verticalNavigationViewModel.lineCursor = &treeLineCursor;
            // This will recompute the draw-strings
            Flatten();
            // Not back to the top: a re-layout comes with every switch of the active document, and the tree would
            // jump to its first row, leaving the selection off screen
            FitViewToHeight(viewRect.Height());
        }

        // The view is 'height' rows now: it stays scrolled where it was, moved only as far as needed to keep the
        // selection in sight, and with no empty rows below the last when the tree is shorter than the view
        void FitViewToHeight(int height) {
            height = std::max(0, height);
            int top = treeLineCursor.viewTopLine;
            int idxActive = (int)treeLineCursor.idxActiveLine;
            int numRows = (int)flattenNodeList.size();
            if (height > 0) {
                if (idxActive < top) {
                    top = idxActive;
                } else if (idxActive >= top + height) {
                    top = idxActive - height + 1;
                }
                if (top + height > numRows) {
                    top = numRows - height;
                }
            }
            top = std::max(0, top);
            treeLineCursor.viewTopLine = top;
            treeLineCursor.viewBottomLine = top + height;
        }

        // An empty tree has no selection - returns a default T (nullptr for a Ref)
        const T &GetCurrentSelectedItem() {
            static const T noItem = {};
            if (treeLineCursor.idxActiveLine >= flattenNodeList.size()) {
                Flatten();
                if (treeLineCursor.idxActiveLine >= flattenNodeList.size()) {
                    treeLineCursor.idxActiveLine = 0;
                }
            }
            if (flattenNodeList.empty()) {
                return noItem;
            }
            return flattenNodeList[treeLineCursor.idxActiveLine]->data;
        }

        // The selected row's offset from the top of the view - to put it back in place after a rebuild
        int GetSelectionViewRow() {
            return static_cast<int>(treeLineCursor.idxActiveLine) - treeLineCursor.viewTopLine;
        }

        // Scroll so the selected row sits 'viewRow' rows from the top of the view (clamped to the view)
        void SetSelectionViewRow(int viewRow) {
            auto height = treeLineCursor.viewBottomLine - treeLineCursor.viewTopLine;
            if ((height > 0) && (viewRow >= height)) {
                viewRow = height - 1;
            }
            if (viewRow < 0) {
                viewRow = 0;
            }
            auto top = static_cast<int>(treeLineCursor.idxActiveLine) - viewRow;
            if (top < 0) {
                top = 0;
            }
            treeLineCursor.viewTopLine = top;
            treeLineCursor.viewBottomLine = top + height;
        }

        void Clear() {
            if (rootNode != nullptr) {
                rootNode->Clear();
            }
            flattenNodeList.clear();
        }

        const auto &GetRootNode() {
            return rootNode;
        }

        bool OnAction(const EditorAction &kpAction) override {
            bool wasHandled = true;
            switch(kpAction.uiAction) {
                case kUIAction::kUIActionLineLeft :
                    Collapse();
                    break;
                case kUIAction::kUIActionLineRight :
                    Expand();
                    break;
                case kUIAction::kUIActionLineUp :
                    verticalNavigationViewModel.OnNavigateUp(1, GetContentRect(), flattenNodeList.size());
                    break;
                case kUIAction::kUIActionLineDown :
                    verticalNavigationViewModel.OnNavigateDown(1, GetContentRect(), flattenNodeList.size());
                    break;
                case kUIAction::kUIActionPageUp :
                    verticalNavigationViewModel.OnNavigateUp(GetContentRect().Height()-1, GetContentRect(), flattenNodeList.size());
                    break;
                case kUIAction::kUIActionPageDown :
                    verticalNavigationViewModel.OnNavigateDown(GetContentRect().Height()-1, GetContentRect(), flattenNodeList.size());
                    break;
                default:
                    wasHandled = false;
                    break;
            }
            if (!wasHandled) {
                return false;
            }
            // Moved by hand: the next letter typed starts a new name
            typeToFind.Reset();
            InvalidateAll();
            return true;
        }

        // A letter typed in the tree (docs/usability-round.md §3 a): the selection jumps to the next visible row whose
        // name starts with the letters typed within a pause (TypeToFind). False when no row does - it stays put.
        bool FindByTyping(char32_t ch) {
            auto &prefix = typeToFind.Type(ch, TypeToFind::Clock::now());
            if (!cbToString) {
                return false;
            }
            std::vector<std::u32string> names;
            names.reserve(flattenNodeList.size());
            for (auto &node : flattenNodeList) {
                names.push_back(UnicodeHelper::utf8to32(cbToString(node->data)));
            }
            auto idxFound = TypeToFind::FindNext(names, treeLineCursor.idxActiveLine, prefix);
            if (!idxFound.has_value()) {
                return false;
            }
            treeLineCursor.idxActiveLine = *idxFound;
            FitViewToHeight(treeLineCursor.viewBottomLine - treeLineCursor.viewTopLine);
            InvalidateAll();
            return true;
        }

        // How long a pause in typing ends a name (FindByTyping)
        void SetTypeToFindPause(TypeToFind::Clock::duration pause) {
            typeToFind.SetPause(pause);
        }

        void SetToStringDelegate(ToStringDelegate newToString) {
            cbToString = newToString;
        }

        void SetStyleDelegate(StyleDelegate newStyle) {
            cbStyle = newStyle;
        }

        void SetDimDelegate(DimDelegate newDim) {
            cbDim = newDim;
        }

        void SetColourDelegate(ColourDelegate newColour) {
            cbColour = newColour;
        }

        void SetMarkersDelegate(MarkersDelegate newMarkers) {
            cbMarkers = newMarkers;
        }

        void SetDrawRowDelegate(DrawRowDelegate newDrawRow) {
            cbDrawRow = newDrawRow;
        }

        typename TreeNode::Ref AddItem(const T &item) {
            return AddItem(rootNode, item);
        }

        typename TreeNode::Ref AddItem(typename TreeNode::Ref parent, const T &item) {
            auto treeItem = TreeNode::Create(item);
            //parent->isExpanded = false;
            parent->children.emplace_back(treeItem);
            treeItem->parent = parent;

            // Flatten tree!!!
            Flatten();

            return treeItem;
        }

        static Ref Create() {
            return std::make_shared<TreeView<T> >();
        }
        void Collapse() {
            auto node = flattenNodeList[treeLineCursor.idxActiveLine];   // value copy (see Expand)
            node->isExpanded = false;
            Flatten();
        }
        // Expanded -> collapse, else expand (a double-click / Enter on a folder, docs/usability-round.md §10).
        // Goes through Expand, so an unfetched node gets its children the same way the arrow key gets them.
        void ToggleExpanded() {
            if (flattenNodeList.empty()) {
                return;
            }
            if (flattenNodeList[treeLineCursor.idxActiveLine]->isExpanded) {
                Collapse();
            } else {
                Expand();
            }
        }
        void Expand() {
            // Hold by value: the callback may call AddItem → Flatten(), which rebuilds
            // flattenNodeList. A by-reference node into that list would dangle.
            auto node = flattenNodeList[treeLineCursor.idxActiveLine];
            if (cbFetchChildrenForNode && node->hasUnfetchedChildren) {
                node->hasUnfetchedChildren = false;   // clear before calling (callback sees false)
                cbFetchChildrenForNode(node);
            }
            node->isExpanded = true;
            Flatten();
        }

        // Batch variant: add an item without triggering Flatten. Use this inside
        // cbFetchChildrenForNode to populate many children in one pass; Expand() calls
        // Flatten() once at the end so the tree is coherent after the callback returns.
        // Drop a node's children from the view (the items themselves are untouched)
        void RemoveChildren(typename TreeNode::Ref parent) {
            parent->children.clear();
            Flatten();
        }

        typename TreeNode::Ref AddItemNoFlatten(typename TreeNode::Ref parent, const T &item) {
            auto treeItem = TreeNode::Create(item);
            parent->children.emplace_back(treeItem);
            treeItem->parent = parent;
            return treeItem;
        }
        // After a batch of AddItemNoFlatten: the rows, once. AddItem flattens on every call - a whole tree built with it
        // re-walks the rows per item (883 items with folders expanded: 6 s on Windows' debug build)
        void FinishAdding() {
            Flatten();
        }


        bool SetCurrentlySelectedItem(const T &item) {
            // 1) we need to find the item in the tree
            auto node = FindNodeForItem(rootNode, item);
            if (node == nullptr) {
                return false;
            }
            // 2) expand all nodes leading up to that item - not the item: a rebuild re-selects the user's row
            if (node->parent != nullptr) {
                ExpandToNode(node->parent);
            }
            // 3) flatten

            Flatten();
            // 4) find index of node in flatten list
            for(size_t i = 0; i < flattenNodeList.size();i++) {
                if (flattenNodeList[i]->data == item) {
                    // 5) update idxActiveLine with index from '4'
                    treeLineCursor.idxActiveLine = i;
                    return true;
                }
            }
            treeLineCursor.idxActiveLine = 0;
            return false;
        }

        LineCursor &GetLineCursor() {
            return treeLineCursor;
        }

        // Set the active row directly to a flattened index - used by a mouse click. Unlike keyboard
        // nav, the clicked row is always already on-screen, so this needs no RefocusViewArea step.
        void SetSelectionAtRow(int flattenedRow) {
            if (flattenNodeList.empty()) {
                return;
            }
            if (flattenedRow < 0) {
                flattenedRow = 0;
            }
            if (flattenedRow >= (int)flattenNodeList.size()) {
                flattenedRow = (int)flattenNodeList.size() - 1;
            }
            treeLineCursor.idxActiveLine = flattenedRow;
        }

        // Move the active row by 'delta' rows (negative = up, positive = down), one row at a time -
        // like a repeated arrow-key press (mirrors Document::MoveCursorByLines for the mouse wheel).
        void MoveSelectionByRows(int delta) {
            for (int i = 0; i < -delta; i++) {
                verticalNavigationViewModel.OnNavigateUp(1, GetContentRect(), flattenNodeList.size());
            }
            for (int i = 0; i < delta; i++) {
                verticalNavigationViewModel.OnNavigateDown(1, GetContentRect(), flattenNodeList.size());
            }
        }

        void ExpandViewToWidestItem() {
            if (flattenNodeList.empty()) return;

            int widthMax = 0;

            for(auto &node : flattenNodeList) {
                auto strWidth = node->drawString.length() + node->indent;
                if (strWidth > widthMax) {
                    widthMax = strWidth;
                }
            }

            // This can only happen when we are rendering
            auto lhandler = GetLayoutHandler();
            if (lhandler == nullptr) return;
            lhandler->SetWidth(widthMax);

            // If this is called during first initialization we don't have the root view yet..
            if (UIHost::Instance().HasRootView()) {
                UIHost::Instance().GetRootView().Initialize();
                UIHost::Instance().GetRootView().InvalidateAll();
            }
        }


    protected:

        typename TreeNode::Ref FindNodeForItem(typename TreeNode::Ref node, const T &item) {
            if(node->data == item) {
                return node;
            }
            for(auto &child : node->children) {
                auto nodeWithItem = FindNodeForItem(child, item);
                if (nodeWithItem != nullptr) {
                    return nodeWithItem;
                }
            }
            return nullptr;
        }
        // Expand tree up to the node (this is done by expanding downwards from the root).
        // Fires cbFetchChildrenForNode if the node carries hasUnfetchedChildren — node is
        // already a shared_ptr by value here so re-entrancy from AddItem is safe.
        void ExpandToNode(typename TreeNode::Ref node) {
            if (cbFetchChildrenForNode && node->hasUnfetchedChildren) {
                node->hasUnfetchedChildren = false;
                cbFetchChildrenForNode(node);
            }
            node->isExpanded = true;
            if (node->parent != nullptr) {
                ExpandToNode(node->parent);
            }
        }

        void AdjustNodeDrawStrings() {
            for(auto &node : flattenNodeList) {
                // The markers, a space before them and the gap after them are the name's limit
                int widthMax = viewRect.Width() - (node->markers.empty() ? 0 : (int)node->markers.length() + 1 + MARKERS_RIGHT_GAP);
                auto strWidth = node->drawString.length() + node->indent;

                if (strWidth < (size_t)widthMax) continue;

                // erase last three chars and replace with '...'                        
                // sanity check for short strings
                if (strWidth > (size_t)(node->indent + 6)) {
                    // A deeply-indented node in a narrow view (small terminal workspace panel) drives
                    // this negative; erase() takes size_t, so a negative value wraps to a huge index
                    // and throws std::out_of_range. Guard it — if there's no room, leave the string
                    // for the DrawContext to clip.
                    int erasePos = widthMax - node->indent - 3;
                    if (erasePos > 0) {
                        node->drawString.erase(erasePos);
                        node->drawString += U"...";
                    }
                }
            }
        }

        // Note: Depends on flattening
        void DrawViewContents() override {
            auto &dc = window->GetContentDC();
            dc.ResetDrawColors();

            AdjustNodeDrawStrings();

            auto &uiColors = UIHost::Instance().GetUIColors();
            auto foreground = uiColors["foreground"];
            auto background = uiColors["background"];
            dc.SetColor(foreground, background);
            // A theme without the key (an imported one) still gets a readable row
            auto dimmed = uiColors.HasColor("tree_dimmed") ? uiColors["tree_dimmed"]
                                                           : ColorRGBA::FromRGB((foreground.RedAsInt() + background.RedAsInt()) / 2,
                                                                                (foreground.GreenAsInt() + background.GreenAsInt()) / 2,
                                                                                (foreground.BlueAsInt() + background.BlueAsInt()) / 2);

            for(auto i=treeLineCursor.viewTopLine;i<treeLineCursor.viewBottomLine;i++) {
                if ((size_t)i >= flattenNodeList.size()) {
                    break;
                }
                int yPos = i - treeLineCursor.viewTopLine;
                auto &node = flattenNodeList[i];
                auto &str = node->drawString;


                auto itemAttributes = kTextAttributes::kNormal;
                if (cbStyle != nullptr) {
                    itemAttributes = itemAttributes | cbStyle(node->data);
                }

                auto drawMarkers = [&](kTextAttributes attributes) {
                    int xMarkers = viewRect.Width() - (int)node->markers.length() - MARKERS_RIGHT_GAP;
                    if (!node->markers.empty() && (xMarkers > node->indent)) {
                        dc.DrawStringWithAttributesAt(xMarkers, yPos, attributes, node->markers.c_str());
                    }
                };

                dc.FillLine(yPos, kTextAttributes::kNormal, ' ');
                if ((size_t)i == treeLineCursor.idxActiveLine) {
                    dc.FillLine(yPos, kTextAttributes::kNormal | kTextAttributes::kInverted, ' ');
                    dc.DrawStringWithAttributesAt(node->indent, yPos, itemAttributes | kTextAttributes::kInverted, str);
                    drawMarkers(kTextAttributes::kNormal | kTextAttributes::kInverted);
                    continue;
                }
                if (cbDrawRow != nullptr) {
                    dc.DrawStringWithAttributesAt(node->indent, yPos, itemAttributes, str.substr(0, 1));   // the +/-
                    bool isDrawn = cbDrawRow(dc, node->indent + 1, yPos, viewRect.Width(), node->data);
                    dc.SetColor(foreground, background);
                    if (isDrawn) {
                        continue;
                    }
                }
                auto colour = (cbColour != nullptr) ? cbColour(node->data) : std::nullopt;
                if (colour.has_value()) {
                    dc.SetColor(*colour, background);
                    dc.DrawStringWithAttributesAt(node->indent, yPos, itemAttributes, str);
                    drawMarkers(kTextAttributes::kNormal);
                    dc.SetColor(foreground, background);
                } else if ((cbDim != nullptr) && cbDim(node->data)) {
                    dc.SetColor(dimmed, background);
                    dc.DrawStringWithAttributesAt(node->indent, yPos, itemAttributes, str);
                    drawMarkers(kTextAttributes::kNormal);
                    dc.SetColor(foreground, background);
                } else {
                    dc.DrawStringWithAttributesAt(node->indent, yPos, itemAttributes, str);
                    drawMarkers(kTextAttributes::kNormal);
                }
            }
        }

        //
        // This will flatten the tree to a vector making it way easier to handle during drawing...
        //
        void Flatten() {
            int idxLine = 0;
            flattenNodeList.clear();
            for(auto &node : rootNode->children) {
                idxLine = FlattenFromNode(idxLine, node, 0);
            }
        }

        int FlattenFromNode(int idxLine, typename TreeNode::Ref node, int indent) {
            node->indent = indent;


            auto str = UnicodeHelper::utf8to32(cbToString(node->data));
            node->markers = (cbMarkers != nullptr) ? cbMarkers(node->data) : std::string{};

            // Show +/- when the node has children OR has unfetched children waiting to be
            // populated. `> 0` not `!= 0` — using `== 0` would put a '+' on every file.
            if (node->children.size() > 0 || node->hasUnfetchedChildren) {
                if (node->isExpanded) {
                    str = U"-" + str;
                } else {
                    str = U"+" + str;
                }
            } else {
                str = U" " + str;
            }


            node->drawString = str;


            flattenNodeList.emplace_back(node);
            idxLine += 1;
            if (node->isExpanded) {
                for (auto &child: node->children) {
                    idxLine = FlattenFromNode(idxLine, child, indent+2);
                }
            }
            return idxLine;
        }

    private:
        std::vector<typename TreeNode::Ref> flattenNodeList;
        TypeToFind typeToFind;
        ToStringDelegate cbToString = nullptr;
        StyleDelegate cbStyle = nullptr;
        DimDelegate cbDim = nullptr;
        ColourDelegate cbColour = nullptr;
        MarkersDelegate cbMarkers = nullptr;
        // Air between the markers and the view's edge. A whole cell: the views are a character grid, and the terminal
        // backend has nothing finer.
        static constexpr int MARKERS_RIGHT_GAP = 1;
        DrawRowDelegate cbDrawRow = nullptr;
        typename TreeNode::Ref rootNode;
        LineCursor treeLineCursor;  // This is not really used - just for storage
        VerticalNavigationCLion verticalNavigationViewModel;

    };

}

#endif //EDITOR_TREEVIEW_H
