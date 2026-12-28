//
// Created by gnilk on 15.06.26.
//
// Phase-1 session-cache scaffolding tests. Real round-trip serialisation tests (YAML, atomic write,
// restore-with-missing-file) land as the implementation does — these guard the DTO + singleton seams.
//
#include <testinterface.h>
#include <memory>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <unordered_map>
#include "Core/Editor.h"
#include "Core/Runloop.h"
#include "Core/RuntimeConfig.h"
#include "Core/AssetLoaderBase.h"
#include "Core/Config/Config.h"
#include "Core/Document.h"
#include "Core/DocumentViewState.h"
#include "Core/Workspace.h"
#include "Core/UI/Views/VSplitView.h"
#include "Core/UI/Views/HSplitView.h"
#include "Core/Editor/Views/WorkspaceView.h"
#include "Core/UI/Graphics/ScreenBase.h"
#include "Core/Session/SessionState.h"
#include "Core/Session/SessionManager.h"
#include "Core/Session/SessionSerializer.h"
#include <yaml-cpp/yaml.h>
#include "Core/Session/LayoutSessionSink.h"

using namespace gedit;

namespace {
    // Exposes the protected tree-build path so the expand/collapse round-trip can be driven directly.
    struct SessionTestWorkspaceView : public WorkspaceView {
        void BuildTree() {
            CreateTree();
            PopulateTree();
        }
        void Rebuild() {
            PopulateTree();
        }
        bool Select(const Workspace::Node::Ref &node) {
            return GetTreeView()->SetCurrentlySelectedItem(node);
        }
        Workspace::Node::Ref Selected() {
            return GetTreeView()->GetCurrentSelectedItem();
        }
    };

    // Drives the protected ScreenBase geometry helpers with a stubbed display so the default + clamp
    // logic (and the change callback) can be tested without a real backend / monitor / session.
    struct GeometryTestScreen : public ScreenBase {
        int bx = 0, by = 0, bw = 0, bh = 0;
        bool hasBounds = true;

        bool GetPrimaryDisplayBounds(int &x, int &y, int &width, int &height) override {
            if (!hasBounds) {
                return false;
            }
            x = bx; y = by; width = bw; height = bh;
            return true;
        }
        void Resolve(int &x, int &y, int &width, int &height) {
            ResolveStartupGeometry(x, y, width, height);
        }
        void EmitGeometry(int x, int y, int width, int height) {
            NotifyWindowGeometryChanged(x, y, width, height);
        }
    };

    // Is the rect [gx,gx+gw) x [gy,gy+gh) fully inside the display bounds [x,x+w) x [y,y+h)?
    static bool IsInsideBounds(int gx, int gy, int gw, int gh, int x, int y, int w, int h) {
        return (gx >= x) && (gy >= y) && ((gx + gw) <= (x + w)) && ((gy + gh) <= (y + h));
    }
}

extern "C" {
DLL_EXPORT int test_session(ITesting *t);
DLL_EXPORT int test_session_dto_defaults(ITesting *t);
DLL_EXPORT int test_session_singleton_clear(ITesting *t);
DLL_EXPORT int test_session_documentviewstate_roundtrip(ITesting *t);
DLL_EXPORT int test_session_selection_direction_preserved(ITesting *t);
DLL_EXPORT int test_session_document_roundtrip(ITesting *t);
DLL_EXPORT int test_session_document_shorterfile(ITesting *t);
DLL_EXPORT int test_session_workspace_enumerate(ITesting *t);
DLL_EXPORT int test_session_workspace_reopen_skips_missing(ITesting *t);
DLL_EXPORT int test_session_workspace_reopen_reuses_scanned_node(ITesting *t);
DLL_EXPORT int test_session_workspace_reopen_scans_deep_file(ITesting *t);
DLL_EXPORT int test_session_splitter_roundtrip(ITesting *t);
DLL_EXPORT int test_session_splitter_untagged_noop(ITesting *t);
DLL_EXPORT int test_session_layout_walk_roundtrip(ITesting *t);
DLL_EXPORT int test_session_workspaceview_expandcollapse(ITesting *t);
DLL_EXPORT int test_session_workspaceview_keepselection(ITesting *t);
DLL_EXPORT int test_session_workspaceview_dblclick_folder(ITesting *t);
DLL_EXPORT int test_session_workspaceview_dblclick_unscanned(ITesting *t);
DLL_EXPORT int test_session_workspaceview_enter_folder(ITesting *t);
DLL_EXPORT int test_session_workspaceview_tripleclick(ITesting *t);
DLL_EXPORT int test_session_workspaceview_dblclick_file(ITesting *t);
DLL_EXPORT int test_session_workspaceview_dblclick_once(ITesting *t);
DLL_EXPORT int test_session_yaml_roundtrip(ITesting *t);
DLL_EXPORT int test_session_yaml_bad_version(ITesting *t);
DLL_EXPORT int test_session_yaml_corrupt(ITesting *t);
DLL_EXPORT int test_session_save_load_roundtrip(ITesting *t);
DLL_EXPORT int test_session_assetloader_replace_kproject(ITesting *t);
DLL_EXPORT int test_session_geometry_resolve(ITesting *t);
DLL_EXPORT int test_session_geometry_callback(ITesting *t);
DLL_EXPORT int test_session_terminal_roundtrip(ITesting *t);
DLL_EXPORT int test_session_terminal_backcompat(ITesting *t);
DLL_EXPORT int test_session_picture_roundtrip(ITesting *t);
DLL_EXPORT int test_session_picture_handedited(ITesting *t);
DLL_EXPORT int test_session_diffbase_roundtrip(ITesting *t);
}

DLL_EXPORT int test_session(ITesting *t) {
    // The splitter round-trip tests build real VSplitView/HSplitView, whose SetSplitterPos initialises
    // the view (which needs an open screen). Open one here so this module is hermetic when run in
    // isolation, not only as part of the verified-green set (mirrors test_layout).
    Editor::Instance().OpenScreen();
    RuntimeConfig::Instance().SetMainThreadID();
    return kTR_Pass;
}

// The DTO surface has the defaults the restore logic leans on (version stamped, empty doc list,
// no active doc, text view-mode).
DLL_EXPORT int test_session_dto_defaults(ITesting *t) {
    RootSession rs;
    TR_ASSERT(t, rs.version == RootSession::kVersion);
    TR_ASSERT(t, rs.documents.empty());
    TR_ASSERT(t, rs.activeDocumentIndex == -1);
    TR_ASSERT(t, rs.layout.splitters.empty());
    TR_ASSERT(t, !rs.layout.window.IsValid());     // zero geometry == "use cold-start default"

    DocumentSession ds;
    TR_ASSERT(t, ds.viewMode == DocumentViewMode::kText);
    TR_ASSERT(t, !ds.selection.isActive);
    ds.path = "src/main.cpp";
    ds.viewMode = DocumentViewMode::kHex;
    rs.documents.push_back(ds);
    rs.activeDocumentIndex = 0;
    TR_ASSERT(t, rs.documents.size() == 1);
    TR_ASSERT(t, rs.documents[0].viewMode == DocumentViewMode::kHex);
    return kTR_Pass;
}

// Singleton identity + Clear() resets in-memory state (test-isolation contract).
DLL_EXPORT int test_session_singleton_clear(ITesting *t) {
    auto &mgr = SessionManager::Instance();
    mgr.Clear();
    TR_ASSERT(t, mgr.CurrentSession().documents.empty());
    TR_ASSERT(t, mgr.CurrentSession().activeDocumentIndex == -1);

    mgr.CurrentSession().activeDocumentIndex = 5;
    mgr.CurrentSession().documents.push_back(DocumentSession{});
    // Same instance observes the mutation.
    TR_ASSERT(t, SessionManager::Instance().CurrentSession().activeDocumentIndex == 5);
    TR_ASSERT(t, SessionManager::Instance().CurrentSession().documents.size() == 1);

    mgr.Clear();
    TR_ASSERT(t, mgr.CurrentSession().activeDocumentIndex == -1);
    TR_ASSERT(t, mgr.CurrentSession().documents.empty());
    return kTR_Pass;
}

// The property restore leans on: DocumentViewState -> DocumentSession -> DocumentViewState is lossless
// for cursor, scroll window, selection and view-mode.
DLL_EXPORT int test_session_documentviewstate_roundtrip(ITesting *t) {
    DocumentViewState vs;
    vs.lineCursor.cursor.position = gedit::Point(7, 42);
    vs.lineCursor.cursor.wantedColumn = 9;
    vs.lineCursor.idxActiveLine = 42;
    vs.lineCursor.viewTopLine = 30;
    vs.lineCursor.viewBottomLine = 60;
    vs.currentSelection.SetActive(true);
    vs.currentSelection.SetStart(gedit::Point(3, 40));
    vs.currentSelection.SetEnd(gedit::Point(11, 44));
    vs.viewMode = DocumentViewMode::kHex;

    DocumentViewState restored;
    restored.FromSession(vs.ToSession());

    TR_ASSERT(t, restored.lineCursor.cursor.position.x == 7);
    TR_ASSERT(t, restored.lineCursor.cursor.position.y == 42);
    TR_ASSERT(t, restored.lineCursor.cursor.wantedColumn == 9);
    TR_ASSERT(t, restored.lineCursor.idxActiveLine == 42);
    TR_ASSERT(t, restored.lineCursor.viewTopLine == 30);
    TR_ASSERT(t, restored.lineCursor.viewBottomLine == 60);
    TR_ASSERT(t, restored.viewMode == DocumentViewMode::kHex);
    TR_ASSERT(t, restored.currentSelection.IsActive());
    TR_ASSERT(t, restored.currentSelection.GetRawStart().x == 3);
    TR_ASSERT(t, restored.currentSelection.GetRawStart().y == 40);
    TR_ASSERT(t, restored.currentSelection.GetRawEnd().x == 11);
    TR_ASSERT(t, restored.currentSelection.GetRawEnd().y == 44);
    return kTR_Pass;
}

// A backward selection (start AFTER end) must survive un-normalised — guards the GetRawStart/GetRawEnd
// path against the sorted GetStart/GetEnd that would silently flip the anchor.
DLL_EXPORT int test_session_selection_direction_preserved(ITesting *t) {
    DocumentViewState vs;
    vs.currentSelection.SetActive(true);
    vs.currentSelection.SetStart(gedit::Point(11, 44));   // start is after end
    vs.currentSelection.SetEnd(gedit::Point(3, 40));

    DocumentViewState restored;
    restored.FromSession(vs.ToSession());

    TR_ASSERT(t, restored.currentSelection.GetRawStart().x == 11);
    TR_ASSERT(t, restored.currentSelection.GetRawStart().y == 44);
    TR_ASSERT(t, restored.currentSelection.GetRawEnd().x == 3);
    TR_ASSERT(t, restored.currentSelection.GetRawEnd().y == 40);
    return kTR_Pass;
}

// Document aggregates file identity (path) + its DocumentViewState into one DocumentSession, and
// FromSession restores the view-state. (No TextBuffer needed — these touch only path + view state.)
DLL_EXPORT int test_session_document_roundtrip(ITesting *t) {
    Document doc;
    doc.SetPath("src/Core/Editor.cpp");
    doc.GetLineCursor().cursor.position = gedit::Point(4, 17);
    doc.GetLineCursor().cursor.wantedColumn = 4;
    doc.GetLineCursor().idxActiveLine = 17;
    doc.GetLineCursor().viewTopLine = 10;
    doc.GetLineCursor().viewBottomLine = 40;
    doc.SetViewMode(DocumentViewMode::kHex);

    auto dto = doc.ToSession();
    TR_ASSERT(t, dto.path == "src/Core/Editor.cpp");
    TR_ASSERT(t, dto.cursorX == 4);
    TR_ASSERT(t, dto.cursorY == 17);
    TR_ASSERT(t, dto.idxActiveLine == 17);
    TR_ASSERT(t, dto.viewMode == DocumentViewMode::kHex);

    Document restored;
    restored.FromSession(dto);
    TR_ASSERT(t, restored.GetLineCursor().cursor.position.x == 4);
    TR_ASSERT(t, restored.GetLineCursor().cursor.position.y == 17);
    TR_ASSERT(t, restored.GetLineCursor().cursor.wantedColumn == 4);
    TR_ASSERT(t, restored.GetLineCursor().idxActiveLine == 17);
    TR_ASSERT(t, restored.GetLineCursor().viewTopLine == 10);
    TR_ASSERT(t, restored.GetLineCursor().viewBottomLine == 40);
    TR_ASSERT(t, restored.GetViewMode() == DocumentViewMode::kHex);
    return kTR_Pass;
}

// Workspace enumerates its open documents + the active index into a RootSession.
// The file got shorter while the editor was closed (edited elsewhere): the restored cursor and selection must land
// inside the text, or the first motion dereferences a line that is not there (crash in OnActionStepRight).
DLL_EXPORT int test_session_document_shorterfile(ITesting *t) {
    auto textBuffer = TextBuffer::CreateEmptyBuffer();
    textBuffer->AddLineUTF8("abc");
    auto document = Document::Create(textBuffer);

    DocumentSession dto;
    dto.cursorX = 5;
    dto.cursorY = 2;
    dto.idxActiveLine = 2;
    dto.viewTopLine = 0;
    dto.viewBottomLine = 17;
    dto.selection.isActive = true;
    dto.selection.startX = 3;
    dto.selection.startY = 2;
    dto.selection.endX = 0;
    dto.selection.endY = 0;
    document->FromSession(dto);

    auto numLines = document->GetTextBuffer()->NumLines();
    TR_ASSERT(t, (size_t)document->GetLineCursor().idxActiveLine < numLines);
    TR_ASSERT(t, document->ActiveLine() != nullptr);
    TR_ASSERT(t, document->GetCursor().position.x <= (int)document->ActiveLine()->Length());
    TR_ASSERT(t, (size_t)document->GetSelection().GetRawStart().y < numLines);
    TR_ASSERT(t, (size_t)document->GetSelection().GetRawEnd().y < numLines);
    EditorAction stepRight = {.uiAction = gedit::kUIAction::kUIActionLineRight};
    TR_ASSERT(t, document->OnAction(stepRight));
    return kTR_Pass;
}

DLL_EXPORT int test_session_workspace_enumerate(ITesting *t) {
    Workspace workspace;

    auto docA = std::make_shared<Document>();
    docA->SetPath("a.cpp");
    docA->GetLineCursor().cursor.position = gedit::Point(1, 2);

    auto docB = std::make_shared<Document>();
    docB->SetPath("b.cpp");
    docB->GetLineCursor().cursor.position = gedit::Point(3, 4);

    workspace.AddOpenDocument(docA);
    workspace.AddOpenDocument(docB);
    workspace.SetActiveDocument(docB);

    RootSession session;
    workspace.ToSession(session);

    TR_ASSERT(t, session.documents.size() == 2);
    TR_ASSERT(t, session.documents[0].path == "a.cpp");
    TR_ASSERT(t, session.documents[0].cursorX == 1);
    TR_ASSERT(t, session.documents[1].path == "b.cpp");
    TR_ASSERT(t, session.documents[1].cursorY == 4);
    TR_ASSERT(t, session.activeDocumentIndex == 1);

    // An empty workspace reports no active document.
    Workspace empty;
    RootSession emptySession;
    empty.ToSession(emptySession);
    TR_ASSERT(t, emptySession.documents.empty());
    TR_ASSERT(t, emptySession.activeDocumentIndex == -1);
    return kTR_Pass;
}

// A saved document whose file is gone on disk is skipped, and the rest of the restore continues.
DLL_EXPORT int test_session_workspace_reopen_skips_missing(ITesting *t) {
    Workspace workspace;

    DocumentSession gone;
    gone.path = "this/path/does/not/exist-xyz.cpp";
    TR_ASSERT(t, workspace.ReopenDocument(gone) == nullptr);
    TR_ASSERT(t, workspace.GetOpenDocuments().empty());

    // FromSession over a list of only-missing docs must not throw or abort - it just opens nothing.
    RootSession session;
    session.documents.push_back(gone);
    session.activeDocumentIndex = 0;
    workspace.FromSession(session);
    TR_ASSERT(t, workspace.GetOpenDocuments().empty());
    return kTR_Pass;
}

// Reproduces open-bugs.md #4: restoring a session after OpenFolder must reuse the node OpenFolder
// already scanned for that path, not create a second one. Before the fix, ReopenDocument ->
// NewDocumentWithFileRef always parented under the (separate) default workspace root, so the restored
// document ended up on a brand-new node/root disconnected from the one the WorkspaceView displays -
// selecting that displayed (still doc-less) node from the UI would then open a second Document for the
// same file.
DLL_EXPORT int test_session_workspace_reopen_reuses_scanned_node(ITesting *t) {
    Workspace workspace;
    TR_ASSERT(t, workspace.OpenFolder("."));
    TR_ASSERT(t, workspace.GetProjectRoots().size() == 1);

    // With max_scan_depth=1 (FS-6 W6 default), "testfiles/" is a frontier dir after OpenFolder.
    // ScanNode it first so ConvertUTF.cpp is in the model tree — this exercises the lazy-expansion
    // path that a real user would trigger by expanding the folder in the UI.
    auto rootNode = workspace.GetProjectRoots()[0]->GetRootNode();
    auto testfilesNode = rootNode->FindNodeWithPath(std::filesystem::current_path() / "testfiles");
    TR_ASSERT(t, testfilesNode != nullptr);
    workspace.ScanNode(testfilesNode);

    // Find the scanned (path-only, no document yet) node for a known fixture file.
    std::function<Workspace::Node::Ref(Workspace::Node::Ref)> findConvertUTF = [&](Workspace::Node::Ref node) -> Workspace::Node::Ref {
        if (node->GetNodePath().filename() == "ConvertUTF.cpp") {
            return node;
        }
        std::vector<Workspace::Node::Ref> children;
        node->FlattenChilds(children);
        for (auto &child : children) {
            if (auto found = findConvertUTF(child); found != nullptr) {
                return found;
            }
        }
        return nullptr;
    };
    auto scannedNode = findConvertUTF(rootNode);
    TR_ASSERT(t, scannedNode != nullptr);
    TR_ASSERT(t, scannedNode->GetDocument() == nullptr);

    // Restore a session that references that same file by its (relative) path, as ReopenDocument does.
    DocumentSession docSession;
    docSession.path = "testfiles/ConvertUTF.cpp";
    auto document = workspace.ReopenDocument(docSession);
    TR_ASSERT(t, document != nullptr);

    // No duplicate root/node was created - the restored document landed on the SAME node OpenFolder
    // scanned, and there's exactly one open document for this file.
    TR_ASSERT(t, workspace.GetProjectRoots().size() == 1);
    TR_ASSERT(t, scannedNode->GetDocument() == document);
    TR_ASSERT(t, workspace.GetOpenDocuments().size() == 1);

    return kTR_Pass;
}

// Reproduces open-bugs.md #8: restoring a session that references a file BELOW the initial
// max_scan_depth frontier. OpenFolder scans only to the depth bound, so the deep file is absent from
// the model tree; ReopenDocument -> NewDocumentWithFileRef -> FindNodeForPath then misses, and (before
// the fix) the file is parented under a separate 'default' root instead of its real location. The fix
// scans just the path-to-the-file into its owning project root, so the restored document lands on a
// node reachable from the real root at its true path.
DLL_EXPORT int test_session_workspace_reopen_scans_deep_file(ITesting *t) {
    // Force the shallow frontier: testfiles/ is entered at depth 0 but NOT descended (depth+1 == 1 ==
    // maxDepth), so testfiles/ConvertUTF.cpp is below the frontier and not in the tree after OpenFolder.
    int prevDepth = Config::Instance()["workspace"].GetInt("max_scan_depth", 6);
    Config::Instance()["workspace"].SetInt("max_scan_depth", 1);

    Workspace workspace;
    bool opened = workspace.OpenFolder(".");

    auto rootNode = workspace.GetProjectRoots().empty() ? nullptr
                                                        : workspace.GetProjectRoots()[0]->GetRootNode();
    auto absFile = std::filesystem::current_path() / "testfiles" / "ConvertUTF.cpp";
    // Precondition: the frontier was NOT descended, so the deep file really is absent right now.
    bool absentBefore = (rootNode != nullptr) && (rootNode->FindNodeWithPath(absFile) == nullptr);

    // Restore a session entry for that deep file (relative path, exactly as a saved session carries it).
    DocumentSession docSession;
    docSession.path = "testfiles/ConvertUTF.cpp";
    auto document = workspace.ReopenDocument(docSession);

    // The restored document must be reachable from the REAL project root at its true path - not dumped
    // under a separate 'default' root.
    auto placedNode = (rootNode != nullptr) ? rootNode->FindNodeWithPath(absFile) : nullptr;
    size_t rootCount = workspace.GetProjectRoots().size();

    // Restore config BEFORE asserting so an assert-abort can't leak the setting to other tests.
    Config::Instance()["workspace"].SetInt("max_scan_depth", prevDepth);

    TR_ASSERT(t, opened);
    TR_ASSERT(t, rootNode != nullptr);
    TR_ASSERT(t, absentBefore);                       // deep file genuinely below the frontier
    TR_ASSERT(t, document != nullptr);
    TR_ASSERT(t, placedNode != nullptr);              // FAILS pre-fix: file lands under 'default' root
    TR_ASSERT(t, placedNode->GetDocument() == document);
    TR_ASSERT(t, rootCount == 1);                     // no separate 'default' root was spun up
    return kTR_Pass;
}

// Tagged splitters serialise their position into LayoutSession and restore it (by ratio). Covers both
// axes: VSplitView (width) and HSplitView (height; HSplitViewStatus inherits this).
DLL_EXPORT int test_session_splitter_roundtrip(ITesting *t) {
    LayoutSession layout;

    LayoutSessionSink sink(layout);

    VSplitView vsplit;
    vsplit.SetWidth(100);
    vsplit.SetHeight(40);
    vsplit.SetSessionId("split.workspace");
    vsplit.SetSplitterPos(30);
    vsplit.ToSession(sink);
    TR_ASSERT(t, layout.splitters.size() == 1);
    TR_ASSERT(t, layout.splitters[0].id == "split.workspace");
    TR_ASSERT(t, layout.splitters[0].absolute == 30);

    HSplitView hsplit;
    hsplit.SetWidth(80);
    hsplit.SetHeight(100);
    hsplit.SetSessionId("split.terminal");
    hsplit.SetSplitterPos(60);
    hsplit.ToSession(sink);          // appends under its own id
    TR_ASSERT(t, layout.splitters.size() == 2);

    VSplitView vrestored;
    vrestored.SetWidth(100);
    vrestored.SetHeight(40);
    vrestored.SetSessionId("split.workspace");
    vrestored.FromSession(sink);
    TR_ASSERT(t, (vrestored.GetSplitterPos() >= 29) && (vrestored.GetSplitterPos() <= 31));

    HSplitView hrestored;
    hrestored.SetWidth(80);
    hrestored.SetHeight(100);
    hrestored.SetSessionId("split.terminal");
    hrestored.FromSession(sink);
    TR_ASSERT(t, (hrestored.GetSplitterPos() >= 59) && (hrestored.GetSplitterPos() <= 61));
    return kTR_Pass;
}

// An untagged splitter (no session id) is invisible to the session: writes nothing, restores nothing.
DLL_EXPORT int test_session_splitter_untagged_noop(ITesting *t) {
    VSplitView vsplit;
    vsplit.SetWidth(100);
    vsplit.SetSplitterPos(30);

    LayoutSession layout;
    LayoutSessionSink sink(layout);
    vsplit.ToSession(sink);
    TR_ASSERT(t, layout.splitters.empty());

    vsplit.FromSession(sink);        // no id, no matching entry -> no-op, no crash
    TR_ASSERT(t, layout.splitters.empty());
    return kTR_Pass;
}

// CollectLayout/ApplyLayout recurse the whole view subtree, so one call at the root persists every
// tagged splitter regardless of depth. Mirrors the real shape: outer HSplitView (terminal) holds the
// inner VSplitView (workspace) as its upper panel.
DLL_EXPORT int test_session_layout_walk_roundtrip(ITesting *t) {
    HSplitView outer;
    outer.SetWidth(120);
    outer.SetHeight(60);
    outer.SetSessionId("split.terminal");

    VSplitView inner;
    inner.SetSessionId("split.workspace");
    outer.SetUpper(&inner);            // nests inner; AddView initialises it within outer's rect
    inner.SetSplitterPos(40);
    outer.SetSplitterPos(45);

    // One CollectLayout at the outer view must pull BOTH splitters out of the subtree.
    LayoutSession layout;
    LayoutSessionSink sink(layout);
    outer.CollectLayout(sink);
    TR_ASSERT(t, layout.splitters.size() == 2);
    bool sawTerminal = false;
    bool sawWorkspace = false;
    for (const auto &s : layout.splitters) {
        if (s.id == "split.terminal") { sawTerminal = true; }
        if (s.id == "split.workspace") { sawWorkspace = true; }
    }
    TR_ASSERT(t, sawTerminal && sawWorkspace);

    // Move both, then ApplyLayout at the root restores each by id (within the ratio tolerance).
    int outerBefore = outer.GetSplitterPos();
    int innerBefore = inner.GetSplitterPos();
    outer.SetSplitterPos(20);
    inner.SetSplitterPos(15);
    outer.ApplyLayout(sink);
    TR_ASSERT(t, std::abs(outer.GetSplitterPos() - outerBefore) <= 1);
    TR_ASSERT(t, std::abs(inner.GetSplitterPos() - innerBefore) <= 1);
    return kTR_Pass;
}

// WorkspaceView snapshots the tree expand/collapse state and re-applies a restored seed on rebuild.
DLL_EXPORT int test_session_workspaceview_expandcollapse(ITesting *t) {
    // Build a real tree over the 'testfiles' fixture with the folder monitor off (no side effects).
    bool prevMonitor = Config::Instance()["foldermonitor"].GetBool("enabled", true);
    Config::Instance()["foldermonitor"].SetBool("enabled", false);

    auto testPath = std::filesystem::current_path() / "testfiles";
    Editor::Instance().GetWorkspace()->OpenFolder(testPath.string());

    SessionTestWorkspaceView wv;
    wv.BuildTree();
    std::unordered_map<std::string, bool> saved;
    wv.SaveExpandCollapseState(saved);

    // Fresh view: seed the saved state BEFORE building, then build -> the one-shot seed is applied.
    SessionTestWorkspaceView wv2;
    wv2.RestoreExpandCollapseState(saved);   // no tree yet -> just stores the seed
    wv2.BuildTree();
    std::unordered_map<std::string, bool> restored;
    wv2.SaveExpandCollapseState(restored);

    // Restore config BEFORE asserting, so an assert-abort can't leak the disabled monitor to other tests.
    Config::Instance()["foldermonitor"].SetBool("enabled", prevMonitor);

    TR_ASSERT(t, !saved.empty());          // the auto-expanded root is recorded
    TR_ASSERT(t, restored == saved);       // one-shot seed re-applied -> identical expanded set
    return kTR_Pass;
}

// Full RootSession survives a YAML emit -> parse round-trip (selection + view-mode + geometry + splitters
// + tree state). The float splitter ratio is compared with tolerance (text encoding is lossy).
DLL_EXPORT int test_session_yaml_roundtrip(ITesting *t) {
    RootSession s;
    s.primaryRoot = "/home/u/proj";
    s.extraRoots = {"/home/u/lib"};
    s.activeDocumentIndex = 1;

    DocumentSession d0;
    d0.path = "a.cpp";
    d0.cursorX = 3; d0.cursorY = 9; d0.wantedColumn = 5;
    d0.idxActiveLine = 9; d0.viewTopLine = 4; d0.viewBottomLine = 30;
    d0.viewMode = DocumentViewMode::kText;
    d0.selection.isActive = true;
    d0.selection.startX = 1; d0.selection.startY = 2; d0.selection.endX = 7; d0.selection.endY = 8;

    DocumentSession d1;
    d1.path = "b.bin";
    d1.cursorX = 0; d1.cursorY = 100;
    d1.viewMode = DocumentViewMode::kHex;

    s.documents = {d0, d1};
    s.expandCollapse["/home/u/proj/src"] = true;

    s.layout.window = {120, 40, 1280, 800};
    s.layout.focusedTopView = "editor";
    s.layout.splitters.push_back(SplitterSession{"split.workspace", 30, 0.3f});
    s.layout.splitters.push_back(SplitterSession{"split.terminal", 18, 0.75f});

    std::string yaml = SessionSerializer::ToYaml(s);
    TR_ASSERT(t, !yaml.empty());

    RootSession r;
    TR_ASSERT(t, SessionSerializer::FromYaml(yaml, r));

    TR_ASSERT(t, r.version == RootSession::kVersion);
    TR_ASSERT(t, r.primaryRoot == s.primaryRoot);
    TR_ASSERT(t, r.extraRoots.size() == 1);
    TR_ASSERT(t, r.extraRoots[0] == "/home/u/lib");
    TR_ASSERT(t, r.activeDocumentIndex == 1);

    TR_ASSERT(t, r.documents.size() == 2);
    TR_ASSERT(t, r.documents[0].path == "a.cpp");
    TR_ASSERT(t, r.documents[0].cursorX == 3);
    TR_ASSERT(t, r.documents[0].cursorY == 9);
    TR_ASSERT(t, r.documents[0].wantedColumn == 5);
    TR_ASSERT(t, r.documents[0].idxActiveLine == 9);
    TR_ASSERT(t, r.documents[0].viewTopLine == 4);
    TR_ASSERT(t, r.documents[0].viewBottomLine == 30);
    TR_ASSERT(t, r.documents[0].viewMode == DocumentViewMode::kText);
    TR_ASSERT(t, r.documents[0].selection.isActive);
    TR_ASSERT(t, r.documents[0].selection.startX == 1);
    TR_ASSERT(t, r.documents[0].selection.endY == 8);
    TR_ASSERT(t, r.documents[1].path == "b.bin");
    TR_ASSERT(t, r.documents[1].cursorY == 100);
    TR_ASSERT(t, r.documents[1].viewMode == DocumentViewMode::kHex);

    TR_ASSERT(t, r.expandCollapse.size() == 1);
    TR_ASSERT(t, r.expandCollapse.count("/home/u/proj/src") == 1);

    TR_ASSERT(t, r.layout.window.x == 120);
    TR_ASSERT(t, r.layout.window.width == 1280);
    TR_ASSERT(t, r.layout.window.height == 800);
    TR_ASSERT(t, r.layout.focusedTopView == "editor");
    TR_ASSERT(t, r.layout.splitters.size() == 2);
    TR_ASSERT(t, r.layout.splitters[0].id == "split.workspace");
    TR_ASSERT(t, r.layout.splitters[0].absolute == 30);
    TR_ASSERT(t, (r.layout.splitters[1].relative > 0.74f) && (r.layout.splitters[1].relative < 0.76f));
    return kTR_Pass;
}

// A newer/unknown version is ignored (caller starts clean) rather than mis-parsed.
DLL_EXPORT int test_session_yaml_bad_version(ITesting *t) {
    RootSession s;
    s.version = RootSession::kVersion + 99;
    std::string yaml = SessionSerializer::ToYaml(s);

    RootSession r;
    TR_ASSERT(t, !SessionSerializer::FromYaml(yaml, r));
    return kTR_Pass;
}

// Malformed YAML never throws; it returns false so startup can proceed clean.
DLL_EXPORT int test_session_yaml_corrupt(ITesting *t) {
    RootSession r;
    TR_ASSERT(t, !SessionSerializer::FromYaml("{ this: is: not: valid", r));
    TR_ASSERT(t, !SessionSerializer::FromYaml("", r));
    return kTR_Pass;
}

// SessionManager Save -> Load round-trips through a real session.yml resolved via AssetLoader kProject,
// written atomically (no leftover .tmp).
DLL_EXPORT int test_session_save_load_roundtrip(ITesting *t) {
    auto &assetLoader = RuntimeConfig::Instance().GetAssetLoader();

    auto testRoot = std::filesystem::temp_directory_path() / "goatedit_sess_test";
    auto projDir = testRoot / ".goatedit";
    std::error_code ec;
    std::filesystem::remove_all(testRoot, ec);
    std::filesystem::create_directories(projDir);
    // ReplaceSearchPath (as production EstablishProjectDir does) so this is the SOLE kProject path —
    // hermetic regardless of any kProject path the editor registered at init (e.g. a .goatedit under
    // the test's cwd left by a real run).
    assetLoader.ReplaceSearchPath(projDir, AssetLoaderBase::kLocationType::kProject);

    auto writePath = assetLoader.ResolveWritePath("session.yml", AssetLoaderBase::kLocationType::kProject);
    TR_ASSERT(t, writePath == (projDir / "session.yml"));

    auto &mgr = SessionManager::Instance();
    mgr.Clear();
    mgr.CurrentSession().activeDocumentIndex = 2;
    DocumentSession d;
    d.path = "x.cpp";
    d.cursorY = 42;
    d.viewMode = DocumentViewMode::kHex;
    mgr.CurrentSession().documents.push_back(d);

    TR_ASSERT(t, mgr.Save());
    TR_ASSERT(t, std::filesystem::exists(writePath));
    TR_ASSERT(t, !std::filesystem::exists(writePath.string() + ".tmp"));   // atomic: no leftover temp

    mgr.Clear();
    TR_ASSERT(t, mgr.CurrentSession().documents.empty());
    TR_ASSERT(t, mgr.Load());
    TR_ASSERT(t, mgr.CurrentSession().activeDocumentIndex == 2);
    TR_ASSERT(t, mgr.CurrentSession().documents.size() == 1);
    TR_ASSERT(t, mgr.CurrentSession().documents[0].path == "x.cpp");
    TR_ASSERT(t, mgr.CurrentSession().documents[0].cursorY == 42);
    TR_ASSERT(t, mgr.CurrentSession().documents[0].viewMode == DocumentViewMode::kHex);

    mgr.Clear();
    std::filesystem::remove_all(testRoot, ec);
    return kTR_Pass;
}

// ReplaceSearchPath gives a single, current kProject write-path (re-pointing a project root must not
// stack duplicate paths that make ResolveWritePath ambiguous).
DLL_EXPORT int test_session_assetloader_replace_kproject(ITesting *t) {
    AssetLoaderBase loader;
    auto a = std::filesystem::temp_directory_path() / "goat_rp_a";
    auto b = std::filesystem::temp_directory_path() / "goat_rp_b";
    std::error_code ec;
    std::filesystem::create_directories(a);
    std::filesystem::create_directories(b);

    loader.AddSearchPath(a, AssetLoaderBase::kLocationType::kProject);
    TR_ASSERT(t, loader.ResolveWritePath("session.yml", AssetLoaderBase::kLocationType::kProject) == (a / "session.yml"));

    loader.ReplaceSearchPath(b, AssetLoaderBase::kLocationType::kProject);
    TR_ASSERT(t, loader.ResolveWritePath("session.yml", AssetLoaderBase::kLocationType::kProject) == (b / "session.yml"));

    std::filesystem::remove_all(a, ec);
    std::filesystem::remove_all(b, ec);
    return kTR_Pass;
}

// ScreenBase::ResolveStartupGeometry (docs/session-cache.md §4.2): with no request it centres a fraction
// of the display; a requested geometry that fits is preserved; an off-display/oversize request is clamped
// fully inside the display bounds. Pure graphics math — no session. Asserts the SAFETY PROPERTY
// (inside-bounds), not magic numbers.
DLL_EXPORT int test_session_geometry_resolve(ITesting *t) {
    GeometryTestScreen screen;
    screen.bx = 100; screen.by = 50; screen.bw = 1600; screen.bh = 900;
    int x = 0, y = 0, w = 0, h = 0;

    // (a) No request: centred, sized to a fraction, fully inside the display.
    screen.Resolve(x, y, w, h);
    TR_ASSERT(t, (w > 0) && (h > 0));
    TR_ASSERT(t, w < screen.bw);
    TR_ASSERT(t, h < screen.bh);
    TR_ASSERT(t, IsInsideBounds(x, y, w, h, screen.bx, screen.by, screen.bw, screen.bh));

    // (b) Requested geometry that already fits is returned untouched.
    screen.SetRequestedWindowGeometry(300, 200, 800, 600);
    screen.Resolve(x, y, w, h);
    TR_ASSERT(t, (x == 300) && (y == 200) && (w == 800) && (h == 600));

    // (c) Off-display / oversize request is clamped fully inside the bounds (monitor changed).
    screen.SetRequestedWindowGeometry(5000, 5000, 4000, 3000);
    screen.Resolve(x, y, w, h);
    TR_ASSERT(t, IsInsideBounds(x, y, w, h, screen.bx, screen.by, screen.bw, screen.bh));

    // (d) No display bounds + no request -> still a valid (fallback) size, never zero.
    screen.SetRequestedWindowGeometry(0, 0, 0, 0);   // clears the request
    screen.hasBounds = false;
    screen.Resolve(x, y, w, h);
    TR_ASSERT(t, (w > 0) && (h > 0));
    return kTR_Pass;
}

// NotifyWindowGeometryChanged forwards live geometry to the registered handler (the glue layer's hook
// that persists it); with no handler set it must be a safe no-op.
DLL_EXPORT int test_session_geometry_callback(ITesting *t) {
    int gx = 0, gy = 0, gw = 0, gh = 0;
    bool called = false;

    GeometryTestScreen screen;
    screen.SetWindowGeometryChangedHandler([&](int x, int y, int width, int height) {
        called = true;
        gx = x; gy = y; gw = width; gh = height;
    });
    screen.EmitGeometry(12, 34, 1024, 768);
    TR_ASSERT(t, called);
    TR_ASSERT(t, (gx == 12) && (gy == 34) && (gw == 1024) && (gh == 768));

    // No handler -> no crash.
    GeometryTestScreen unwired;
    unwired.EmitGeometry(1, 2, 3, 4);
    return kTR_Pass;
}

// --- TS-5b: TerminalSession round-trips through YAML (terminal-scrollback.md §8.1) ---------

DLL_EXPORT int test_session_terminal_roundtrip(ITesting *t) {
    RootSession s;
    s.primaryRoot = "/home/u/proj";
    s.terminal.scrollbackFile = "terminal_scrollback.bin";

    std::string yaml = SessionSerializer::ToYaml(s);
    TR_ASSERT(t, !yaml.empty());

    RootSession r;
    TR_ASSERT(t, SessionSerializer::FromYaml(yaml, r));
    TR_ASSERT(t, r.terminal.scrollbackFile == "terminal_scrollback.bin");
    TR_ASSERT(t, r.terminal.tabs.empty());

    // The lower panel's tabs (hitlist #53): every one, in order, and the shown one
    s.terminal.tabs = {{"", "Shell", "terminal_scrollback.bin"}, {"2", "build", ""}, {"3", "Claude", "terminal_scrollback.3.bin", "terminal", "ai_agent"}};
    s.terminal.activeTab = 2;
    RootSession withTabs;
    TR_ASSERT(t, SessionSerializer::FromYaml(SessionSerializer::ToYaml(s), withTabs));
    TR_ASSERT(t, withTabs.terminal.tabs.size() == 3);
    TR_ASSERT(t, withTabs.terminal.tabs[0].id.empty() && (withTabs.terminal.tabs[0].name == "Shell"));
    TR_ASSERT(t, (withTabs.terminal.tabs[1].id == "2") && (withTabs.terminal.tabs[1].name == "build"));
    TR_ASSERT(t, withTabs.terminal.tabs[1].scrollbackFile.empty());
    TR_ASSERT(t, withTabs.terminal.tabs[2].scrollbackFile == "terminal_scrollback.3.bin");
    // Each tab's kind and section (#53 step 4) - empty in a session from before
    TR_ASSERT(t, (withTabs.terminal.tabs[2].view == "terminal") && (withTabs.terminal.tabs[2].config == "ai_agent"));
    TR_ASSERT(t, withTabs.terminal.tabs[1].view.empty() && withTabs.terminal.tabs[1].config.empty());
    TR_ASSERT(t, withTabs.terminal.activeTab == 2);
    // No home (a session from before #77): the bottom panel's; no shown tab by id - the index then
    TR_ASSERT(t, withTabs.terminal.tabs[2].home.empty());
    TR_ASSERT(t, !withTabs.terminal.activeTabId.has_value() && !withTabs.terminal.activeTabIdRight.has_value());

    // Two panels (hitlist #77): each tab's home, each panel's shown tab by id - "" is an id (the first tab's)
    s.terminal.tabs[2].home = "right";
    s.terminal.activeTabId = "";
    s.terminal.activeTabIdRight = "3";
    RootSession twoPanels;
    TR_ASSERT(t, SessionSerializer::FromYaml(SessionSerializer::ToYaml(s), twoPanels));
    TR_ASSERT(t, twoPanels.terminal.tabs[2].home == "right");
    TR_ASSERT(t, twoPanels.terminal.tabs[0].home.empty());
    TR_ASSERT(t, twoPanels.terminal.activeTabId == std::optional<std::string>(""));
    TR_ASSERT(t, twoPanels.terminal.activeTabIdRight == std::optional<std::string>("3"));
    return kTR_Pass;
}

// A session.yml with no `terminal:` key restores "nothing saved"; one from when command blocks were persisted
// still loads, its blocks ignored
DLL_EXPORT int test_session_terminal_backcompat(ITesting *t) {
    const std::string legacyYaml =
        "version: 1\n"
        "primaryRoot: /home/u/proj\n"
        "documents: []\n";
    RootSession r;
    TR_ASSERT(t, SessionSerializer::FromYaml(legacyYaml, r));
    TR_ASSERT(t, r.terminal.scrollbackFile.empty());

    const std::string blocksYaml =
        "version: 1\n"
        "primaryRoot: /home/u/proj\n"
        "documents: []\n"
        "terminal:\n"
        "  scrollbackFile: terminal_scrollback.bin\n"
        "  blocks:\n"
        "    - id: 1\n"
        "      command: ls\n"
        "      startLine: 0\n"
        "      endLine: 3\n";
    RootSession withBlocks;
    TR_ASSERT(t, SessionSerializer::FromYaml(blocksYaml, withBlocks));
    TR_ASSERT(t, withBlocks.terminal.scrollbackFile == "terminal_scrollback.bin");
    return kTR_Pass;
}

// A tree rebuild (the folder monitor found a new file) keeps the user's selection - it used to jump to the
// active buffer's node (expanding its folder) or, with no buffer open, keep a row index that now points
// elsewhere. A selected node gone from disk leaves the selection on its folder.
DLL_EXPORT int test_session_workspaceview_keepselection(ITesting *t) {
    namespace fs = std::filesystem;
    auto root = pathutil::CanonicalPath(fs::temp_directory_path() / "goat_wsv_keepsel");
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root / "core");
    fs::create_directories(root / "docs");
    fs::create_directories(root / "tools");
    { std::ofstream(root / "core" / "x.cpp") << "x\n"; }
    { std::ofstream(root / "tools" / "t.sh") << "x\n"; }
    { std::ofstream(root / "docs" / "open.md") << "x\n"; }
    { std::ofstream(root / "zz.md") << "x\n"; }

    auto workspace = Editor::Instance().GetWorkspace();
    TR_ASSERT(t, workspace->OpenFolder(root.string()));
    Workspace::Node::Ref rootNode = nullptr;
    for (auto &projectRoot : workspace->GetProjectRoots()) {
        if (projectRoot->GetRootPath() == root) {
            rootNode = projectRoot->GetRootNode();
        }
    }
    TR_ASSERT(t, rootNode != nullptr);
    auto zzNode = rootNode->FindNodeWithPath(root / "zz.md");
    auto xNode = rootNode->FindNodeWithPath(root / "core" / "x.cpp");
    auto coreNode = rootNode->FindNodeWithPath(root / "core");
    // The active buffer lives in 'docs/'
    auto openNode = workspace->NewDocumentWithFileRef(root / "docs" / "open.md");
    workspace->AddOpenDocument(openNode->GetDocument());
    workspace->SetActiveDocument(openNode->GetDocument());

    SessionTestWorkspaceView wv;
    wv.BuildTree();
    // 'core/' expanded, the cursor on a root file below it
    wv.Select(xNode);
    bool isSelected = wv.Select(zzNode);

    // 'touch core/some.file' - a row appears above the selection
    { std::ofstream(root / "core" / "some.file") << "x\n"; }
    workspace->ReconcileFolder(coreNode);
    wv.Rebuild();
    auto afterAdd = wv.Selected();
    // Nothing else opened up - the root's 'expand' used to hit whatever row the old index pointed at now
    std::unordered_map<std::string, bool> expanded;
    wv.SaveExpandCollapseState(expanded);
    // 'tools/' is the last folder - the row right above 'zz.md'
    bool isToolsExpanded = expanded.contains((root / "tools").string());

    // The selected file itself is removed - the selection falls back to its folder
    wv.Select(xNode);
    fs::remove(root / "core" / "x.cpp");
    workspace->ReconcileFolder(coreNode);
    wv.Rebuild();
    auto afterRemove = wv.Selected();

    workspace->RemoveOpenDocument(openNode->GetDocument());
    fs::remove_all(root, ec);

    TR_ASSERT(t, isSelected);
    TR_ASSERT(t, afterAdd == zzNode);
    TR_ASSERT(t, !isToolsExpanded);
    TR_ASSERT(t, afterRemove == coreNode);
    return kTR_Pass;
}

// --- Double-click / Enter on a folder toggles it (docs/usability-round.md §10) ---
namespace {
    // Drives the real input paths: a press on the row of a node (OnMousePressedEvent) and Enter (OnAction).
    // Stands in for the run loop's handler: what a click dispatches is counted, and - as the root view does in the app -
    // handed to the focused view, unless 'isForwarding' is off
    struct ClickActionHook : KeypressAndActionHandler {
        ViewBase *view = nullptr;
        bool isForwarding = true;
        std::vector<EditorAction> actions;
        bool HandleAction(const EditorAction &action) override {
            actions.push_back(action);
            return isForwarding ? view->OnAction(action) : true;
        }
    };

    struct ClickTestWorkspaceView : public SessionTestWorkspaceView {
        ClickActionHook hook;

        void Press(const Workspace::Node::Ref &node, int clicks) {
            Select(node);
            auto tree = GetTreeView();
            int row = tree->GetLineCursor().idxActiveLine - tree->GetLineCursor().viewTopLine;
            // Start from another row, so the press itself has to pick the node
            tree->SetSelectionAtRow(0);
            MouseEvent ev;
            ev.kind = MouseEvent::kMouseEventKind_Press;
            ev.button = MouseEvent::kButtonLeft;
            ev.y = tree->GetContentRect().TopLeft().y + row;
            ev.clicks = clicks;
            hook.view = this;
            Runloop::SetKeypressAndActionHook(&hook);
            OnMousePressedEvent(ev);
            Runloop::SetKeypressAndActionHook(nullptr);
        }
        // A double-click arrives as two presses: clicks 1, then clicks 2
        void DoubleClick(const Workspace::Node::Ref &node) {
            Press(node, 1);
            Press(node, 2);
        }
        bool Enter(const Workspace::Node::Ref &node) {
            Select(node);
            EditorAction action;
            action.uiAction = kUIAction::kUIActionCommitLine;
            return OnAction(action);
        }
        bool IsExpanded(const std::filesystem::path &path) {
            std::unordered_map<std::string, bool> state;
            SaveExpandCollapseState(state);
            auto it = state.find(path.string());
            return (it != state.end()) && it->second;
        }
    };

    // root/{core/x.cpp, core/inner/y.cpp, build/out.o (git-ignored: unscanned until expanded), zz.md}
    struct ClickTestTree {
        std::filesystem::path root;
        Workspace::Node::Ref rootNode = nullptr;
        bool prevMonitor = true;
        bool prevSwitch = true;

        explicit ClickTestTree(const char *name) {
            namespace fs = std::filesystem;
            prevMonitor = Config::Instance()["foldermonitor"].GetBool("enabled", true);
            Config::Instance()["foldermonitor"].SetBool("enabled", false);
            // No RootView in the tests - opening a file must not switch views
            prevSwitch = Config::Instance()["workspaceview"].GetBool("switch_to_editor_on_openfile", true);
            Config::Instance()["workspaceview"].SetBool("switch_to_editor_on_openfile", false);

            root = pathutil::CanonicalPath(fs::temp_directory_path() / name);
            std::error_code ec;
            fs::remove_all(root, ec);
            fs::create_directories(root / "core" / "inner");
            fs::create_directories(root / "build");
            { std::ofstream(root / "core" / "x.cpp") << "x\n"; }
            { std::ofstream(root / "core" / "inner" / "y.cpp") << "y\n"; }
            { std::ofstream(root / "build" / "out.o") << "o\n"; }
            { std::ofstream(root / ".gitignore") << "build/\n"; }
            { std::ofstream(root / "zz.md") << "z\n"; }

            auto workspace = Editor::Instance().GetWorkspace();
            workspace->OpenFolder(root.string());
            for (auto &projectRoot : workspace->GetProjectRoots()) {
                if (projectRoot->GetRootPath() == root) {
                    rootNode = projectRoot->GetRootNode();
                }
            }
        }
        ~ClickTestTree() {
            Config::Instance()["foldermonitor"].SetBool("enabled", prevMonitor);
            Config::Instance()["workspaceview"].SetBool("switch_to_editor_on_openfile", prevSwitch);
            std::error_code ec;
            std::filesystem::remove_all(root, ec);
        }
        Workspace::Node::Ref Node(const std::filesystem::path &rel) {
            return rootNode->FindNodeWithPath(root / rel);
        }
    };
}

// A double-click on a collapsed folder expands it; a second double-click collapses it again
DLL_EXPORT int test_session_workspaceview_dblclick_folder(ITesting *t) {
    ClickTestTree fx("goat_wsv_dblclick_folder");
    TR_ASSERT(t, fx.rootNode != nullptr);
    ClickTestWorkspaceView wv;
    wv.BuildTree();
    auto coreNode = fx.Node("core");
    TR_ASSERT(t, coreNode != nullptr);
    bool wasExpanded = wv.IsExpanded(fx.root / "core");

    wv.DoubleClick(coreNode);
    bool afterFirst = wv.IsExpanded(fx.root / "core");
    wv.DoubleClick(coreNode);
    bool afterSecond = wv.IsExpanded(fx.root / "core");

    TR_ASSERT(t, !wasExpanded);
    TR_ASSERT(t, afterFirst);
    TR_ASSERT(t, !afterSecond);
    TR_ASSERT(t, wv.Selected() == coreNode);
    return kTR_Pass;
}

// An unscanned folder (git-ignored: a frontier until expanded) gets its children on the double-click - the lazy path
DLL_EXPORT int test_session_workspaceview_dblclick_unscanned(ITesting *t) {
    ClickTestTree fx("goat_wsv_dblclick_unscanned");
    TR_ASSERT(t, fx.rootNode != nullptr);
    ClickTestWorkspaceView wv;
    wv.BuildTree();
    auto buildNode = fx.Node("build");
    TR_ASSERT(t, buildNode != nullptr);
    bool wasScanned = buildNode->IsScanned();

    wv.DoubleClick(buildNode);

    TR_ASSERT(t, !wasScanned);
    TR_ASSERT(t, wv.IsExpanded(fx.root / "build"));
    TR_ASSERT(t, fx.Node("build/out.o") != nullptr);
    return kTR_Pass;
}

// Enter shares the open path with the double-click: on a folder it toggles too
DLL_EXPORT int test_session_workspaceview_enter_folder(ITesting *t) {
    ClickTestTree fx("goat_wsv_enter_folder");
    TR_ASSERT(t, fx.rootNode != nullptr);
    ClickTestWorkspaceView wv;
    wv.BuildTree();
    auto coreNode = fx.Node("core");
    TR_ASSERT(t, coreNode != nullptr);

    bool isHandled = wv.Enter(coreNode);
    bool afterFirst = wv.IsExpanded(fx.root / "core");
    wv.Enter(coreNode);
    bool afterSecond = wv.IsExpanded(fx.root / "core");

    TR_ASSERT(t, isHandled);
    TR_ASSERT(t, afterFirst);
    TR_ASSERT(t, !afterSecond);
    return kTR_Pass;
}

// SDL keeps counting (clicks 3, 4, ...): a triple-click toggles once, it doesn't end where it started
DLL_EXPORT int test_session_workspaceview_tripleclick(ITesting *t) {
    ClickTestTree fx("goat_wsv_tripleclick");
    TR_ASSERT(t, fx.rootNode != nullptr);
    ClickTestWorkspaceView wv;
    wv.BuildTree();
    auto coreNode = fx.Node("core");
    TR_ASSERT(t, coreNode != nullptr);

    wv.Press(coreNode, 1);
    wv.Press(coreNode, 2);
    wv.Press(coreNode, 3);
    bool afterTriple = wv.IsExpanded(fx.root / "core");
    wv.Press(coreNode, 4);
    bool afterFour = wv.IsExpanded(fx.root / "core");

    TR_ASSERT(t, afterTriple);
    TR_ASSERT(t, afterFour);
    return kTR_Pass;
}

// A double-click on a file still opens it, and leaves the folders as they were
DLL_EXPORT int test_session_workspaceview_dblclick_file(ITesting *t) {
    ClickTestTree fx("goat_wsv_dblclick_file");
    TR_ASSERT(t, fx.rootNode != nullptr);
    ClickTestWorkspaceView wv;
    wv.BuildTree();
    auto zzNode = fx.Node("zz.md");
    TR_ASSERT(t, zzNode != nullptr);

    wv.DoubleClick(zzNode);
    auto document = zzNode->GetDocument();
    bool isOpen = (document != nullptr) && Editor::Instance().IsDocumentOpen(document);
    bool isCoreExpanded = wv.IsExpanded(fx.root / "core");
    if (document != nullptr) {
        Editor::Instance().GetWorkspace()->RemoveOpenDocument(document);
    }

    TR_ASSERT(t, isOpen);
    TR_ASSERT(t, !isCoreExpanded);
    return kTR_Pass;
}

// The double-click's action has one path, the keymap's 'mouse:' binding (docs/usability-round.md §13): exactly one
// CommitLine is dispatched, and the view doesn't open or toggle anything itself - with nobody taking the action,
// the folder stays as it was
DLL_EXPORT int test_session_workspaceview_dblclick_once(ITesting *t) {
    ClickTestTree fx("goat_wsv_dblclick_once");
    TR_ASSERT(t, fx.rootNode != nullptr);
    ClickTestWorkspaceView wv;
    wv.BuildTree();
    auto coreNode = fx.Node("core");
    TR_ASSERT(t, coreNode != nullptr);

    wv.hook.isForwarding = false;
    wv.DoubleClick(coreNode);

    TR_ASSERT(t, wv.hook.actions.size() == 1);
    TR_ASSERT(t, wv.hook.actions[0].uiAction == kUIAction::kUIActionCommitLine);
    TR_ASSERT(t, !wv.IsExpanded(fx.root / "core"));
    TR_ASSERT(t, wv.Selected() == coreNode);
    // Forwarded, as the app does: toggled once
    wv.hook.isForwarding = true;
    wv.hook.actions.clear();
    wv.DoubleClick(coreNode);
    TR_ASSERT(t, wv.hook.actions.size() == 1);
    TR_ASSERT(t, wv.IsExpanded(fx.root / "core"));
    return kTR_Pass;
}

// A drawn document's place (hitlist #109) goes through the view state and the session's text; a picture at fit writes
// nothing, so a text file's entry stays as it was
DLL_EXPORT int test_session_picture_roundtrip(ITesting *t) {
    DocumentViewState vs;
    vs.pictureView = {2.5f, {120.0f, -4.25f}};
    DocumentViewState restored;
    restored.FromSession(vs.ToSession());
    TR_ASSERT(t, restored.pictureView.zoom == 2.5f);
    TR_ASSERT(t, restored.pictureView.centre.x == 120.0f);
    TR_ASSERT(t, restored.pictureView.centre.y == -4.25f);

    RootSession s;
    s.documents = {vs.ToSession(), DocumentViewState().ToSession()};
    s.documents[0].path = "graphdiff.svg";
    s.documents[1].path = "a.cpp";
    auto yaml = SessionSerializer::ToYaml(s);
    RootSession r;
    TR_ASSERT(t, SessionSerializer::FromYaml(yaml, r));
    TR_ASSERT(t, r.documents.size() == 2);
    TR_ASSERT(t, r.documents[0].pictureZoom == 2.5f);
    TR_ASSERT(t, r.documents[0].pictureCentreX == 120.0f);
    TR_ASSERT(t, r.documents[0].pictureCentreY == -4.25f);
    TR_ASSERT(t, r.documents[1].pictureZoom == 0.0f);
    // Written once - for the zoomed one only
    TR_ASSERT(t, yaml.find("picture") != std::string::npos);
    TR_ASSERT(t, yaml.find("picture", yaml.find("picture") + 1) == std::string::npos);
    return kTR_Pass;
}

// The session file is hand-editable: a picture entry that says nothing drawable is fit, and an old session without one
// opens at fit
DLL_EXPORT int test_session_picture_handedited(ITesting *t) {
    auto Read = [](const std::string &picture) {
        RootSession s;
        DocumentSession d;
        d.path = "g.svg";
        s.documents = {d};
        auto yaml = SessionSerializer::ToYaml(s);
        if (!picture.empty()) {
            auto node = YAML::Load(yaml);
            node["documents"][0]["picture"] = YAML::Load(picture);
            YAML::Emitter out;
            out << node;
            yaml = out.c_str();
        }
        RootSession r;
        SessionSerializer::FromYaml(yaml, r);
        return r.documents.empty() ? DocumentSession() : r.documents[0];
    };
    TR_ASSERT(t, Read("").pictureZoom == 0.0f);
    TR_ASSERT(t, Read("{zoom: -2, centreX: 1, centreY: 1}").pictureZoom == 0.0f);
    TR_ASSERT(t, Read("{zoom: .nan}").pictureZoom == 0.0f);
    TR_ASSERT(t, Read("{zoom: .inf}").pictureZoom == 0.0f);
    TR_ASSERT(t, Read("{zoom: lots}").pictureZoom == 0.0f);
    auto centre = Read("{zoom: 2, centreX: .nan, centreY: 3}");
    TR_ASSERT(t, (centre.pictureZoom == 2.0f) && (centre.pictureCentreX == 0.0f) && (centre.pictureCentreY == 3.0f));
    return kTR_Pass;
}

// The diff view's base (hitlist #68) comes back with the session; HEAD - the default - writes nothing
DLL_EXPORT int test_session_diffbase_roundtrip(ITesting *t) {
    DocumentViewState vs;
    vs.diffBase = "HEAD~40";
    DocumentViewState restored;
    restored.FromSession(vs.ToSession());
    TR_ASSERT(t, restored.diffBase == "HEAD~40");

    RootSession s;
    s.documents = {vs.ToSession(), DocumentViewState().ToSession()};
    s.documents[0].path = "a.cpp";
    s.documents[1].path = "b.cpp";
    auto yaml = SessionSerializer::ToYaml(s);
    TR_ASSERT(t, yaml.find("diffBase") != std::string::npos);
    TR_ASSERT(t, yaml.find("diffBase", yaml.find("diffBase") + 1) == std::string::npos);
    RootSession r;
    TR_ASSERT(t, SessionSerializer::FromYaml(yaml, r));
    TR_ASSERT(t, r.documents[0].diffBase == "HEAD~40");
    TR_ASSERT(t, r.documents[1].diffBase == "HEAD");
    // 'BP' was the branch point's keyword for a day - a session from then reads as 'bp', not a branch named BP
    s.documents[0].diffBase = "BP";
    RootSession old;
    TR_ASSERT(t, SessionSerializer::FromYaml(SessionSerializer::ToYaml(s), old));
    TR_ASSERT(t, old.documents[0].diffBase == "bp");
    return kTR_Pass;
}
