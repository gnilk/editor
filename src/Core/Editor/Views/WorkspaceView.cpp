//
// Created by gnilk on 09.05.23.
//

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <optional>
#include <unordered_map>
#include "Core/Editor.h"
#include "Core/UI/Views/RootView.h"
#include "WorkspaceView.h"

namespace fs = std::filesystem;


using namespace gedit;

static const std::string cfgSectionName = "workspaceview";

// As strcasecmp(a, b) < 0 - ASCII letters without case, byte by byte (strcasecmp isn't on Windows)
static bool IsLessIgnoringCase(const std::string &a, const std::string &b) {
    return std::lexicographical_compare(a.begin(), a.end(), b.begin(), b.end(), [](unsigned char x, unsigned char y) {
        return std::tolower(x) < std::tolower(y);
    });
}

static bool IsStringExcluded(const std::string &str, const std::vector<std::string> &excludePrefixes) {
    if (excludePrefixes.empty()) return false;
    for(auto &prefix : excludePrefixes) {
        if (strutil::startsWith(str, prefix)) {
            return true;
        }
    }
    return false;
}

static void FillTreeView(WorkspaceView::TreeRef tree, WorkspaceView::TreeNodeRef parent, Workspace::Node::Ref node, const std::vector<std::string> &excludePrefixes, bool showIgnored, const std::unordered_map<std::string, bool> &expandCollapseCache) {
    std::vector<Workspace::Node::Ref> children;

    auto itExpandCollapse = expandCollapseCache.find(node->GetNodePath().string());
    if (itExpandCollapse != expandCollapseCache.end()) {
        parent->isExpanded = itExpandCollapse->second;
        // Expanded in the saved session but not read this run - an ignored folder (the start-up scan stops at it) or one
        // past the scan's limits. Listed here as an expand lists it, so it shows - and an ignored one is watched (open-bugs #40)
        if (parent->isExpanded && node->IsFolder() && !node->IsScanned() && !fs::is_symlink(node->GetNodePath())) {
            Editor::Instance().GetWorkspace()->ScanNode(node);
            parent->hasUnfetchedChildren = false;
        }
    }


    node->FlattenChilds(children);
    if (children.size() > 0) {

        // Sort based on child nodes - this makes directories being on top...
        std::sort(children.begin(), children.end(), [](const Workspace::Node::Ref &a, const Workspace::Node::Ref &b) -> bool {
            bool aIsFolder = a->IsFolder();
            bool bIsFolder = b->IsFolder();

            if (aIsFolder && !bIsFolder)
                return true;

            if (!aIsFolder && bIsFolder)
                return false;

            // b Must be folder...
            if (aIsFolder)
                return IsLessIgnoringCase(a->GetDisplayName(), b->GetDisplayName());

            return IsLessIgnoringCase(a->GetDisplayName(), b->GetDisplayName());
        });



        for (auto &child: children) {
            // This is probably not right
            if (IsStringExcluded(child->GetDisplayName(), excludePrefixes)) {
                continue;
            }
            // Like the dot files, a view-time filter: the nodes stay
            if (child->IsIgnored() && !showIgnored) {
                continue;
            }
            auto newParent = tree->AddItemNoFlatten(parent, child);
            // FS-6 W5: the ONLY place where Workspace::Node::isScanned is translated into the
            // view flag. !is_symlink keeps non-followed symlink dirs as leaves (consistent with
            // scan behaviour — a symlink dir is emitted but not descended).
            newParent->hasUnfetchedChildren = child->IsFolder() && !child->IsScanned()
                                              && !fs::is_symlink(child->GetNodePath());
            FillTreeView(tree, newParent, child, excludePrefixes, showIgnored, expandCollapseCache);
        }
    }
}

void WorkspaceView::InitView() {
    VisibleView::InitView();
    isShowingIgnored = Config::Instance()[cfgSectionName].GetBool("show_ignored", true);
    linesPerScrollWheelNotch = Config::Instance()[cfgSectionName].GetInt("lines_per_scroll_wheel_notch", 3);
    typeToFindPauseMs = Config::Instance()[cfgSectionName].GetInt("type_to_find_pause_ms", 1000);
    CreateTree();
    AddView(treeView.get());

    PopulateTree();
    auto workspace = Editor::Instance().GetWorkspace();
    // Repopulate the tree on changes...
    workspace->SetChangeDelegate([this](){
       PopulateTree();
    });

}

// Note: Should add 'reason' (or action) perhaps to why this was called - we called for a number of reasons right now
// - active buffer changes
// - window resize
// - view resize
// - etc..
// Actually: 'InvalidateAll' and 'Reinitialize' is the 'goto' redraw mechanism (since I have no clue how the UI work anymore)
void WorkspaceView::ReInitView() {
    VisibleView::ReInitView();
    linesPerScrollWheelNotch = Config::Instance()[cfgSectionName].GetInt("lines_per_scroll_wheel_notch", 3);
    typeToFindPauseMs = Config::Instance()[cfgSectionName].GetInt("type_to_find_pause_ms", 1000);


    // Re-Init is called by a lot of reasons...
    // resync IF the user wants the buffers in workspace view to reflect the editor (this is VSCode behaviour)

    // Only when the buffer did change: a reinit from anything else (a view being resized) must not move the
    // user's selection, or expand the folders on the way to the active file.
    bool syncOnBufferChange = Config::Instance()[cfgSectionName].GetBool("sync_on_active_buffer_changed", true);
    auto activeDocument = Editor::Instance().GetActiveDocument();
    if (syncOnBufferChange && (activeDocument != nullptr) && (activeDocument.get() != syncedDocument)) {
        auto activeNode = Editor::Instance().GetWorkspaceNodeForActiveDocument();
        // The selection moved to the active buffer - its folder is now the one the view points at
        if (treeView->SetCurrentlySelectedItem(activeNode)) {
            Editor::Instance().GetWorkspace()->SetActiveFolderNode(activeNode);
            syncedDocument = activeDocument.get();
        }
    }


}

WorkspaceView::TreeNodeRef WorkspaceView::FindDocumentNode(TreeNodeRef node, const std::string &pathName) {
    auto workspaceNode = node->data;
    if (workspaceNode->GetNodePath() == pathName) {
        return node;
    }
    for (auto &child : node->children) {
        auto res = FindDocumentNode(child, pathName);
        if (res != nullptr) {
            return res;
        }
    }
    return nullptr;
}
static void BuildExpandCollapseCacheFromNode(const WorkspaceView::TreeNodeRef &node, std::unordered_map<std::string, bool> &cache) {
    auto workspaceNode = node->data;
    if ((workspaceNode != nullptr) && (node->isExpanded)) {
        auto path = workspaceNode->GetNodePath();
        cache[path.string()] = node->isExpanded;
    }
    for(auto &child : node->children) {
        BuildExpandCollapseCacheFromNode(child, cache);
    }
}

void WorkspaceView::BuildExpandCollapseCache(std::unordered_map<std::string, bool> &cache) {
    BuildExpandCollapseCacheFromNode(treeView->GetRootNode(), cache);
}

void WorkspaceView::SaveExpandCollapseState(std::unordered_map<std::string, bool> &out) {
    if (treeView == nullptr) {
        return;
    }
    BuildExpandCollapseCache(out);
}

void WorkspaceView::RestoreExpandCollapseState(const std::unordered_map<std::string, bool> &state) {
    pendingExpandCollapseSeed = state;
    hasPendingExpandCollapseSeed = true;
    // If the tree already exists (folder already open), re-apply now; otherwise the seed waits for the
    // first PopulateTree.
    if (treeView != nullptr) {
        PopulateTree();
    }
}

// C changed, N new (not added), A added, D deleted, R renamed, ! conflict
std::string WorkspaceView::ChangeLetter(GitStatus::kChange change) {
    switch (change) {
        case GitStatus::kChange::kModified :
            return "C";
        case GitStatus::kChange::kUntracked :
            return "N";
        case GitStatus::kChange::kAdded :
            return "A";
        case GitStatus::kChange::kDeleted :
            return "D";
        case GitStatus::kChange::kRenamed :
            return "R";
        case GitStatus::kChange::kConflicted :
            return "!";
        case GitStatus::kChange::kNone :
            break;
    }
    return "";
}

// A theme without the key (an imported one, an older one) shows the change by its letter alone
std::optional<ColorRGBA> WorkspaceView::ChangeColour(GitStatus::kChange change) {
    static const std::unordered_map<GitStatus::kChange, std::string> keys = {
        {GitStatus::kChange::kModified, "tree_modified"},
        {GitStatus::kChange::kAdded, "tree_added"},
        {GitStatus::kChange::kRenamed, "tree_added"},
        {GitStatus::kChange::kUntracked, "tree_untracked"},
        {GitStatus::kChange::kDeleted, "tree_deleted"},
        {GitStatus::kChange::kConflicted, "tree_conflicted"},
    };
    auto itKey = keys.find(change);
    if (itKey == keys.end()) {
        return std::nullopt;
    }
    auto &uiColors = Editor::Instance().GetTheme()->GetUIColors();
    if (!uiColors.HasColor(itKey->second)) {
        return std::nullopt;
    }
    return uiColors[itKey->second];
}

void WorkspaceView::CreateTree() {
    if (treeView == nullptr) {
        treeView = TreeView<Workspace::Node::Ref>::Create();

        treeView->SetToStringDelegate([](Workspace::Node::Ref node) -> std::string {
            // Highlight folders with '/'
            if (node->IsFolder()) {
                return (node->GetDisplayName() + "/");
            }
            // Changed on disk while it has unsaved edits here - as the header marks it (hitlist #85)
            auto document = node->GetDocument();
            if ((document != nullptr) && document->HasConflictOnDisk()) {
                return node->GetDisplayName() + " [!]";
            }
            return node->GetDisplayName();
        });
        // A file's place in the change set, by letter, at the right edge - the tree itself stays as it is
        treeView->SetMarkersDelegate([](Workspace::Node::Ref node) -> std::string {
            if (node->IsFolder()) {
                return "";
            }
            return ChangeLetter(Editor::Instance().GetWorkspace()->ChangeOf(node));
        });
        // The change set (docs/usability-round.md §0): a file by its own change, a folder by the heaviest below it
        treeView->SetColourDelegate([](Workspace::Node::Ref node) -> std::optional<ColorRGBA> {
            return ChangeColour(Editor::Instance().GetWorkspace()->ChangeOf(node));
        });
        // Gone from disk but kept for an open document (Workspace::ReconcileFolder)
        treeView->SetStyleDelegate([](Workspace::Node::Ref node) -> kTextAttributes {
            if ((node != nullptr) && node->IsMissingOnDisk()) {
                return kTextAttributes::kStrikethrough;
            }
            return kTextAttributes::kNormal;
        });

        // Not source, but there to browse (what the repository's '.gitignore' leaves out)
        treeView->SetDimDelegate([](Workspace::Node::Ref node) -> bool {
            return (node != nullptr) && node->IsIgnored();
        });

        // FS-6 W5: on expand of a node with hasUnfetchedChildren, run a shallow ScanNode
        // to populate the model, then mirror the new level into the view tree node.
        // No full PopulateTree — the cursor stays put and only this branch is updated.
        treeView->cbFetchChildrenForNode = [this](TreeNodeRef viewNode) {
            auto workspace = Editor::Instance().GetWorkspace();
            workspace->ScanNode(viewNode->data);

            std::vector<std::string> excludePrefixes;
            if (Config::Instance()[cfgSectionName].GetBool("hide_dot_files", false)) {
                excludePrefixes.push_back(".");
            }
            // A frontier can already show some children (a file opened below it was scanned in) - the scan
            // keeps those model nodes, so mirror the whole level afresh instead of appending duplicates.
            treeView->RemoveChildren(viewNode);
            // Empty expand/collapse cache: freshly-scanned nodes have no saved state.
            FillTreeView(treeView, viewNode, viewNode->data, excludePrefixes, isShowingIgnored, {});
            treeView->FinishAdding();
        };
    }
}

// Must call 'CreateTree' before...
void WorkspaceView::PopulateTree() {

    std::unordered_map<std::string, bool> expandCollapseCache;

    BuildExpandCollapseCache(expandCollapseCache);
    // The user's place: a rebuild (a file added on disk, a buffer saved) must not move it
    auto prevSelected = treeView->GetCurrentSelectedItem();
    auto prevViewRow = treeView->GetSelectionViewRow();
    // Merge a one-shot session seed (restored expand/collapse) over the live-tree snapshot, then clear it
    // so subsequent user collapse/expand is preserved on later rebuilds.
    if (hasPendingExpandCollapseSeed) {
        for (const auto &entry : pendingExpandCollapseSeed) {
            expandCollapseCache[entry.first] = entry.second;
        }
        hasPendingExpandCollapseSeed = false;
        pendingExpandCollapseSeed.clear();
    }
    treeView->Clear();

    auto workspace = Editor::Instance().GetWorkspace();

    std::vector<std::string> excludePrefixList;
    // Perhaps have a list somewhere...
    if (Config::Instance()[cfgSectionName].GetBool("hide_dot_files", false)) {
        excludePrefixList.push_back(".");
    }

    // Traverse and add items
    auto projectRoots = workspace->GetProjectRoots();
    for(auto &projectRoot : projectRoots) {
        auto rootNode = projectRoot->GetRootNode();
        auto treeRoot = treeView->AddItem(rootNode);

        FillTreeView(treeView, treeRoot, rootNode, excludePrefixList, isShowingIgnored, expandCollapseCache);
    }
    // The tree is added without its rows (FillTreeView) - they are made once here
    treeView->FinishAdding();
    // All nodes start collapsed, but we want the root to start expanded - on the first build only, a rebuild
    // has the snapshot. Expand() acts on the cursor row, so put it on the root first (a rebuild's stale row
    // index pointed at whatever moved into it).
    if (prevSelected == nullptr) {
        treeView->SetSelectionAtRow(0);
        treeView->Expand();
    }
    if (!SelectAfterRebuild(prevSelected)) {
        // First build, or nothing of the old selection is left: the active buffer (if any)
        if (Editor::Instance().GetActiveDocument() != nullptr) {
            auto activeNode = Editor::Instance().GetWorkspaceNodeForActiveDocument();
            treeView->SetCurrentlySelectedItem(activeNode);
        }
        auto currentItem = treeView->GetCurrentSelectedItem();
        workspace->SetActiveFolderNode(currentItem);
    } else {
        // Same node, same place on screen - and the active folder stays what the user picked
        treeView->SetSelectionViewRow(prevViewRow);
    }


    if (Config::Instance()[cfgSectionName].GetBool("auto_expand_view", true)) {
        //auto clipWidth = Config::Instance()[cfgSectionName].GetInt("view_max_width", 0);
        // 0 - no clip width
        // treeView->ExpandViewToWidestItem();
    }
}

// Re-select the node that was selected before the rebuild. The workspace keeps its nodes across a
// reconcile, so it's found by identity; if it's gone from the tree, its nearest ancestor still there.
bool WorkspaceView::SelectAfterRebuild(Workspace::Node::Ref prevSelected) {
    for (auto node = prevSelected; node != nullptr; node = node->GetParent()) {
        if (treeView->SetCurrentlySelectedItem(node)) {
            return true;
        }
    }
    return false;
}

// A letter no key binding took: find the row by its name (docs/usability-round.md §3 a). Not with Ctrl or Cmd held - those
// are commands, bound or not.
void WorkspaceView::HandleKeyPress(const KeyPress &keyPress) {
    if ((treeView != nullptr) && keyPress.IsHumanReadable() && !keyPress.IsCtrlPressed() && !keyPress.IsCommandPressed()) {
        treeView->SetTypeToFindPause(std::chrono::milliseconds(typeToFindPauseMs));
        treeView->FindByTyping(keyPress.key);
        return;
    }
    VisibleView::HandleKeyPress(keyPress);
}

bool WorkspaceView::OnAction(const EditorAction &kpAction) {
    auto &lineCursor = treeView->GetLineCursor();
    auto idxPrevActiveLine = lineCursor.idxActiveLine;

    if (treeView->OnAction(kpAction)) {
        if (idxPrevActiveLine != lineCursor.idxActiveLine) {
            // node did change - a folder becomes the active folder, a file makes its folder active
            Editor::Instance().GetWorkspace()->SetActiveFolderNode(treeView->GetCurrentSelectedItem());
        }
        return true;
    }
    if (kpAction.uiAction == kUIAction::kUIActionCommitLine) {
        if (OpenSelectedItem()) {
            return true;
        }
    }
    if (kpAction.action == kAction::kActionToggleIgnored) {
        isShowingIgnored = !isShowingIgnored;
        PopulateTree();
        return true;
    }
    if (kpAction.action == kAction::kActionStartSearch) {
        auto logger = gnilk::Logger::GetLogger("WorkspaceView");
        logger->Debug("Start Searching!");
        return true;
    }

    // Not for us - send further down the chain
    return ViewBase::OnAction(kpAction);
}

// Open the currently selected node: file nodes open (document created lazily) + optionally switch to
// the editor view; folder nodes expand or collapse (docs/usability-round.md §10). Reached through CommitLine
// (OnAction) only - Enter, and the double-click bound to it in the keymap's 'mouse:' section. Returns true
// when a file was opened or a folder toggled.
bool WorkspaceView::OpenSelectedItem() {
    auto logger = gnilk::Logger::GetLogger("WorkspaceView");
    auto itemSelected = treeView->GetCurrentSelectedItem();
    // Check the node type rather than presence of a document - scanned file nodes are path-only
    // until opened.
    auto nodeType = itemSelected->GetMeta<int>(Workspace::Node::kMetaKey_NodeType, Workspace::Node::kNodeFolder);
    if (nodeType == Workspace::Node::kNodeFolder) {
        treeView->ToggleExpanded();
        InvalidateAll();
        return true;
    }
    Editor::Instance().OpenDocumentFromWorkspace(itemSelected);
    logger->Debug("Selected Item: %s", itemSelected->GetDisplayName().c_str());

    if (Config::Instance()[cfgSectionName].GetBool("switch_to_editor_on_openfile", true)) {
        SwitchToEditorView();
    }

    InvalidateAll();
    return true;
}

// Active-line change side-effect for mouse nav: the newly selected node's folder (the node itself when
// it's a folder) becomes the workspace's active folder node.
static void NotifyActiveFolderNodeIfChanged(WorkspaceView::TreeRef treeView) {
    Editor::Instance().GetWorkspace()->SetActiveFolderNode(treeView->GetCurrentSelectedItem());
}

bool WorkspaceView::OnMouseEvent(const MouseEvent &mouseEvent) {
    if (treeView == nullptr) {
        return false;
    }

    switch (mouseEvent.kind) {
        case MouseEvent::kMouseEventKind_Press:
            return OnMousePressedEvent(mouseEvent);
        case MouseEvent::kMouseEventKind_Wheel:
            // Scrolls by whole notches - a fraction of one (a trackpad) moves nothing until they add up
            if (mouseEvent.wheelDelta == 0) {
                return true;
            }
            treeView->MoveSelectionByRows(-mouseEvent.wheelDelta * linesPerScrollWheelNotch);
            NotifyActiveFolderNodeIfChanged(treeView);
            InvalidateAll();
            return true;
        default:
            return false;
    }
}

bool WorkspaceView::OnMousePressedEvent(const MouseEvent &mouseEvent) {
    // Rows are drawn through treeView's own window (TreeView::DrawViewContents), not this
    // wrapper's - so the click must be measured against treeView's content origin, not ours.
    auto contentOrigin = treeView->GetContentRect().TopLeft();
    int row = mouseEvent.y - contentOrigin.y;

    auto &lineCursor = treeView->GetLineCursor();
    treeView->SetSelectionAtRow(lineCursor.viewTopLine + row);
    NotifyActiveFolderNodeIfChanged(treeView);
    InvalidateAll();

    // A press only selects (immediate, no latency). What a click stands for is in the keymap's 'mouse:' section -
    // 'CommitLine: DoubleClick' opens the file or toggles the folder, as Enter does - and is dispatched from there,
    // never called here, so it runs once (docs/usability-round.md §13). A triple-click is no double-click.
    Editor::Instance().DispatchMouseBinding(Config::Instance()[cfgSectionName].GetStr("keymap", "default_keymap"), mouseEvent);
    return true;
}

void WorkspaceView::SwitchToEditorView() {
    auto &rvBase = RuntimeConfig::Instance().GetRootView();
    RootView *rootView = static_cast<RootView *>(&rvBase);
    if (rootView == nullptr) {
        return;
    }
    rootView->SetActiveTopViewByName(glbEditorView);
}

void WorkspaceView::OnActivate(bool isActivated) {
    if (isActivated) {
        Editor::Instance().SetActiveKeyMapping(Config::Instance()[cfgSectionName].GetStr("keymap", "default_keymap"));
    }
}

std::pair<std::u32string, std::u32string> WorkspaceView::GetStatusBarInfo() {
    std::u32string strCenter = U"apakaka";
    std::u32string strRight = {};

    auto node = treeView->GetCurrentSelectedItem();
    if (node == nullptr) {
        return {strCenter, strRight};
    }
    auto &dispName = node->GetDisplayName();
    auto document = node->GetDocument();

    auto nodeType = node->GetMeta<int>(Workspace::Node::kMetaKey_NodeType, Workspace::Node::kNodeFolder);
    auto fileSize = node->GetMeta<size_t>(Workspace::Node::kMetaKey_FileSize, 0);

    char tmp[32];
    if (nodeType == Workspace::Node::kNodeFolder) {
        snprintf(tmp, 32, "%s : <dir>", dispName.c_str());
    } else if (nodeType == Workspace::Node::kNodeFileRef) {
        snprintf(tmp, 32, "%s : %zu", dispName.c_str(), fileSize);
    } else {
        snprintf(tmp, 32, "---");
    }

    UnicodeHelper::ConvertUTF8ToUTF32String(strRight, tmp);

    return {strCenter, strRight};
}
