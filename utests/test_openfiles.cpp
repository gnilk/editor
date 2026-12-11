//
// The open files (docs/usability-round.md §1): which ones the header shows when they don't all fit, and the list's
// filter and folders - the parts that need no screen.
//
#include <testinterface.h>

#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "Core/Editor.h"
#include "Core/Graphics/Headless/HLScreen.h"
#include "Core/UI/Views/RootView.h"
#include "Core/RuntimeConfig.h"
#include "Core/KeyMapping.h"

#include "Core/Editor/Modals/OpenFilesModal.h"
#include "Core/Editor/Views/EditorHeaderView.h"

using namespace gedit;
namespace fs = std::filesystem;
using Span = EditorHeaderView::Span;

extern "C" {
    DLL_EXPORT int test_openfiles(ITesting *t);
    DLL_EXPORT int test_openfiles_layout_fits(ITesting *t);
    DLL_EXPORT int test_openfiles_layout_cut(ITesting *t);
    DLL_EXPORT int test_openfiles_layout_active(ITesting *t);
    DLL_EXPORT int test_openfiles_drawn(ITesting *t);
    DLL_EXPORT int test_openfiles_filter(ITesting *t);
    DLL_EXPORT int test_openfiles_folder(ITesting *t);
    DLL_EXPORT int test_openfiles_closeother(ITesting *t);
    DLL_EXPORT int test_openfiles_closefromlist(ITesting *t);
    DLL_EXPORT int test_openfiles_closeunsaved(ITesting *t);
}

namespace {
    // What the header draws for a span: the entries, ' | ' between, '...' and ' | ' for each cut end
    int DrawnWidth(const std::vector<int> &widths, const Span &span) {
        int total = 0;
        for (size_t i = span.idxFirst; i < span.idxEnd; i++) {
            total += widths[i] + ((i > span.idxFirst) ? 3 : 0);
        }
        total += span.isCutBefore ? 6 : 0;
        total += span.isCutAfter ? 6 : 0;
        return total;
    }

    std::vector<OpenFilesModal::Entry> Entries(std::initializer_list<std::u32string> names) {
        std::vector<OpenFilesModal::Entry> entries;
        for (auto &name : names) {
            OpenFilesModal::Entry entry;
            entry.name = name;
            entries.push_back(entry);
        }
        return entries;
    }
}

DLL_EXPORT int test_openfiles(ITesting *t) {
    // The drawn case reads the headless screen's grid
    Editor::Instance().OpenScreen();
    return kTR_Pass;
}

DLL_EXPORT int test_openfiles_layout_fits(ITesting *t) {
    auto all = EditorHeaderView::LayoutEntries({5, 5, 5}, 1, 40);
    TR_ASSERT(t, (all.idxFirst == 0) && (all.idxEnd == 3));
    TR_ASSERT(t, !all.isCutBefore && !all.isCutAfter);
    // Exactly: 5 + 3 + 5 + 3 + 5
    auto exact = EditorHeaderView::LayoutEntries({5, 5, 5}, 0, 21);
    TR_ASSERT(t, (exact.idxEnd == 3) && !exact.isCutAfter);
    TR_ASSERT(t, EditorHeaderView::LayoutEntries({}, 0, 40).idxEnd == 0);
    return kTR_Pass;
}

DLL_EXPORT int test_openfiles_layout_cut(ITesting *t) {
    std::vector<int> widths = {5, 5, 5, 5, 5, 5};
    // The first active: the end is cut
    auto start = EditorHeaderView::LayoutEntries(widths, 0, 20);
    TR_ASSERT(t, (start.idxFirst == 0) && (start.idxEnd == 2));
    TR_ASSERT(t, !start.isCutBefore && start.isCutAfter);
    // The last active: the row starts later, the start is cut
    auto end = EditorHeaderView::LayoutEntries(widths, 5, 20);
    TR_ASSERT(t, (end.idxFirst == 4) && (end.idxEnd == 6));
    TR_ASSERT(t, end.isCutBefore && !end.isCutAfter);
    // One in the middle: both
    auto middle = EditorHeaderView::LayoutEntries(widths, 3, 25);
    TR_ASSERT(t, (middle.idxFirst == 2) && (middle.idxEnd == 4));
    TR_ASSERT(t, middle.isCutBefore && middle.isCutAfter);
    // Wider than the row on its own: still the one shown
    auto wide = EditorHeaderView::LayoutEntries({50, 5}, 0, 10);
    TR_ASSERT(t, (wide.idxFirst == 0) && (wide.idxEnd == 1) && wide.isCutAfter);
    // ...and after others: no '...' in front of it, it starts the row
    auto wideLater = EditorHeaderView::LayoutEntries({5, 50, 5}, 1, 10);
    TR_ASSERT(t, (wideLater.idxFirst == 1) && (wideLater.idxEnd == 2));
    TR_ASSERT(t, !wideLater.isCutBefore && wideLater.isCutAfter);
    // Room for the '... | ' and the name: kept
    auto fitsLater = EditorHeaderView::LayoutEntries({5, 8, 5}, 1, 14);
    TR_ASSERT(t, (fitsLater.idxFirst == 1) && fitsLater.isCutBefore);
    return kTR_Pass;
}

DLL_EXPORT int test_openfiles_layout_active(ITesting *t) {
    // Whatever the widths, the row and the active file: the active one is shown, and what is drawn fits - unless the
    // active one alone doesn't
    for (size_t numEntries = 1; numEntries <= 8; numEntries++) {
        std::vector<int> widths;
        for (size_t i = 0; i < numEntries; i++) {
            widths.push_back(3 + (int)((i * 7) % 11));
        }
        for (size_t idxActive = 0; idxActive < numEntries; idxActive++) {
            for (int width = 8; width <= 70; width++) {
                auto span = EditorHeaderView::LayoutEntries(widths, idxActive, width);
                TR_ASSERT(t, (span.idxFirst <= idxActive) && (idxActive < span.idxEnd));
                // A cut start shows '...' - unless the active one alone has no room for it, then it starts the row
                bool isActiveAloneTooWide = (span.idxEnd - span.idxFirst == 1) && ((widths[idxActive] + 6) > width);
                TR_ASSERT(t, span.isCutBefore == ((span.idxFirst > 0) && !isActiveAloneTooWide));
                TR_ASSERT(t, span.isCutAfter == (span.idxEnd < numEntries));
                TR_ASSERT(t, (DrawnWidth(widths, span) <= width) || (span.idxEnd - span.idxFirst == 1));
            }
        }
    }
    return kTR_Pass;
}

namespace {
    // Open files in the editor's own workspace, the first active - closed again when it goes out of scope
    struct OpenFiles {
        std::vector<Document::Ref> documents;
        std::vector<std::string> names;
        Document::Ref prevActive;

        OpenFiles(ITesting *t, const std::vector<std::string> &fileNames) {
            auto workspace = Editor::Instance().GetWorkspace();
            prevActive = Editor::Instance().GetActiveDocument();
            auto root = fs::canonical(fs::temp_directory_path()) / "goatedit_openfiles_drawn";
            fs::create_directories(root);
            for (auto &name : fileNames) {
                std::ofstream(root / name) << "x\n";
                auto node = workspace->NewDocumentWithFileRef(root / name);
                TR_ASSERT(t, node != nullptr);
                workspace->AddOpenDocument(node->GetDocument());
                documents.push_back(node->GetDocument());
                names.push_back(node->GetDisplayName());
            }
        }
        ~OpenFiles() {
            auto workspace = Editor::Instance().GetWorkspace();
            for (auto &document : documents) {
                workspace->RemoveOpenDocument(document);
            }
            Editor::Instance().SetActiveDocument(prevActive);
        }
    };
}

// The header drawn (docs/usability-round.md §5b): whatever the width and the active file, the active name is drawn
// whole and underlined, the row fits, and '...' is there exactly when a name is left out
DLL_EXPORT int test_openfiles_drawn(ITesting *t) {
    auto screen = HLScreen::FromRuntime();
    TR_ASSERT(t, screen != nullptr);
    OpenFiles files(t, {"alpha.cpp", "beta.h", "gamma_long_name.cpp", "delta.cpp", "epsilon.h", "zeta.cpp"});

    for (int width = 20; width <= 90; width += 7) {
        for (size_t idxActive = 0; idxActive < files.documents.size(); idxActive++) {
            Editor::Instance().SetActiveDocument(files.documents[idxActive]);
            RootView rootView;
            EditorHeaderView header;
            header.SetViewRect(gedit::Rect(gedit::Point(0, 0), width, 1));
            rootView.AddView(&header);
            rootView.Initialize();
            screen->ClearGrid();
            rootView.Draw();

            auto row = screen->Dump(gedit::Rect(gedit::Point(0, 0), width, 1));
            row.pop_back();     // the '\n'
            TR_ASSERT(t, row.rfind("[Files] ", 0) == 0);
            // Nothing past the header's width
            TR_ASSERT(t, screen->CellAt(width, 0).ch == U' ');

            // A name too wide for the row starts right after '[Files] ' - the screen cuts its end, never its start
            auto &active = files.names[idxActive];
            if ((8 + (int)active.length() + 1) > width) {
                auto shown = std::min(active.length(), (size_t)(width - 8));
                TR_ASSERT(t, row.substr(8, shown) == active.substr(0, shown));
                continue;
            }
            auto at = row.find(active);
            TR_ASSERT(t, at != std::string::npos);
            for (size_t x = at; x < at + active.length(); x++) {
                TR_ASSERT(t, gnilk::ansi::HasAttr(screen->CellAt((int)x, 0).attr, gnilk::ansi::Attr::Underline));
            }
            // A name left out shows as '...'; all in, none - every open document, not only these. Only with room for a
            // '... | ' on both sides: else the one after it may be past the edge
            if ((8 + 2 * 6 + (int)active.length() + 1) > width) {
                continue;
            }
            bool isAllShown = true;
            for (auto &document : Editor::Instance().GetDocuments()) {
                auto node = Editor::Instance().GetWorkspace()->GetNodeFromDocument(document);
                isAllShown = isAllShown && (row.find(node->GetDisplayName()) != std::string::npos);
            }
            TR_ASSERT(t, isAllShown == (row.find("...") == std::string::npos));
        }
    }
    return kTR_Pass;
}

DLL_EXPORT int test_openfiles_filter(ITesting *t) {
    auto entries = Entries({U"Workspace.cpp", U"Workspace.h", U"Editor.cpp", U"EditorView.cpp"});
    TR_ASSERT(t, (OpenFilesModal::Filter(entries, U"") == std::vector<size_t>{0, 1, 2, 3}));
    // Ties keep the header's order
    TR_ASSERT(t, (OpenFilesModal::Filter(entries, U"work") == std::vector<size_t>{0, 1}));
    // Case doesn't matter; a prefix ranks before a subsequence
    TR_ASSERT(t, (OpenFilesModal::Filter(entries, U"edit") == std::vector<size_t>{2, 3}));
    auto subsequence = OpenFilesModal::Filter(entries, U"wsh");
    TR_ASSERT(t, (subsequence.size() == 1) && (subsequence[0] == 1));
    TR_ASSERT(t, OpenFilesModal::Filter(entries, U"xyz").empty());
    return kTR_Pass;
}

DLL_EXPORT int test_openfiles_folder(ITesting *t) {
    auto root = fs::canonical(fs::temp_directory_path()) / "goatedit_openfiles";
    std::vector<fs::path> roots = {root};
    TR_ASSERT(t, OpenFilesModal::FolderOf(root / "src/Core/Workspace.cpp", roots) == U"src/Core");
    TR_ASSERT(t, OpenFilesModal::FolderOf(root / "main.cpp", roots).empty());
    // Outside every root: the folder as it is
    auto outside = fs::canonical(fs::temp_directory_path()) / "elsewhere" / "a.cpp";
    TR_ASSERT(t, OpenFilesModal::FolderOf(outside, roots) == UnicodeHelper::utf8to32(outside.parent_path().string()));
    return kTR_Pass;
}

// Closing a file that isn't the one being edited (from the open-files list, hitlist #88; a file gone from disk) leaves
// the edited one where it is - it used to step to the edited file's neighbour, as if the edited one had been closed
DLL_EXPORT int test_openfiles_closeother(ITesting *t) {
    auto &editor = Editor::Instance();
    OpenFiles files(t, {"one.cpp", "two.cpp", "three.cpp"});
    editor.SetActiveDocument(files.documents[0]);

    // Not the edited one's neighbour: the step went to 'two'
    TR_ASSERT(t, editor.CloseDocument(files.documents[2]));
    TR_ASSERT(t, editor.GetActiveDocument() == files.documents[0]);
    TR_ASSERT(t, !editor.IsDocumentOpen(files.documents[2]));

    // Its neighbour: the step named the closed one, which the workspace then refused - right by luck
    TR_ASSERT(t, editor.CloseDocument(files.documents[1]));
    TR_ASSERT(t, editor.GetActiveDocument() == files.documents[0]);

    // The edited one closed: the editor goes to a neighbour, as before
    editor.SetActiveDocument(files.documents[0]);
    auto before = editor.GetDocuments().size();
    TR_ASSERT(t, editor.CloseDocument(files.documents[0]));
    TR_ASSERT(t, editor.GetDocuments().size() == before - 1);
    TR_ASSERT(t, editor.GetActiveDocument() != files.documents[0]);
    return kTR_Pass;
}

namespace {
    // A root of our own as the runtime's (a question is shown on it), the list on it over these files only, the first
    // file active; the runtime's root back when it goes out of scope
    struct ListFixture {
        RootView rootView;
        ViewBase underneath;
        ViewBase *previousRoot = nullptr;
        OpenFilesModal *list = nullptr;

        ListFixture(OpenFiles &files, const std::u32string &query) {
            Editor::Instance().SetActiveDocument(files.documents[0]);
            rootView.AddView(&underneath);
            rootView.AddTopView(&underneath, "underneath");
            rootView.Initialize();
            previousRoot = RuntimeConfig::Instance().HasRootView() ? &RuntimeConfig::Instance().GetRootView() : nullptr;
            RuntimeConfig::Instance().SetRootView(&rootView);

            std::vector<OpenFilesModal::Entry> entries;
            for (size_t i = 0; i < files.documents.size(); i++) {
                OpenFilesModal::Entry entry;
                entry.document = files.documents[i];
                entry.name = UnicodeHelper::utf8to32(files.names[i]);
                entries.push_back(entry);
            }
            auto modal = std::make_unique<OpenFilesModal>(std::move(entries), files.documents[0]);
            list = modal.get();
            rootView.ShowModal(std::move(modal));
            list->SetQuery(query);
        }
        ~ListFixture() {
            RuntimeConfig::Instance().SetRootView(previousRoot);
        }
        void Do(kAction action) {
            EditorAction editorAction;
            editorAction.action = action;
            rootView.OnAction(editorAction);
        }
        void Do(kUIAction uiAction) {
            EditorAction editorAction;
            editorAction.uiAction = uiAction;
            rootView.OnAction(editorAction);
        }
        std::vector<Document::Ref> Listed() {
            return list->ListedDocuments();
        }
    };
}

// Cmd+W / Ctrl+W in the open-files list (hitlist #88, usability §22): the selected file closes, the list stays with its
// filter, the row that took its place selected (the one before at the end); the edited file stays the edited one;
// the last file closed closes the list. The list's keymap names the key on its status row.
DLL_EXPORT int test_openfiles_closefromlist(ITesting *t) {
    auto &editor = Editor::Instance();
    OpenFiles files(t, {"fa.cpp", "fb.cpp", "fc.cpp", "fd.cpp", "other.h"});
    auto &docs = files.documents;
    ListFixture fixture(files, U"f");
    TR_ASSERT(t, (fixture.Listed() == std::vector<Document::Ref>{docs[0], docs[1], docs[2], docs[3]}));

    // Its own keymap while it is on top, and the key on the status row
    TR_ASSERT(t, editor.GetActiveKeyMap() == editor.GetKeyMapping("openfiles_keymap"));
    auto key = editor.GetKeyMapping("openfiles_keymap")->KeyText(kAction::kActionCloseFile);
    TR_ASSERT(t, key.has_value());
#ifdef GEDIT_MACOS
    TR_ASSERT(t, *key == "Cmd+W");
#else
    TR_ASSERT(t, *key == "Ctrl+W");
#endif
    auto screen = HLScreen::FromRuntime();
    screen->ClearGrid();
    fixture.list->Draw();
    auto rect = fixture.list->GetViewRect();
    TR_ASSERT(t, screen->Dump(rect).find(*key + " : Close file") != std::string::npos);

    // fb: the row after it (fc) selected, the edited file (fa) still the edited one
    fixture.Do(kUIAction::kUIActionLineDown);
    TR_ASSERT(t, fixture.list->GetSelectedRow() == 1);
    fixture.Do(kAction::kActionCloseFile);
    TR_ASSERT(t, !editor.IsDocumentOpen(docs[1]));
    TR_ASSERT(t, fixture.rootView.HasModal());
    TR_ASSERT(t, fixture.list->GetQuery() == U"f");
    TR_ASSERT(t, (fixture.Listed() == std::vector<Document::Ref>{docs[0], docs[2], docs[3]}));
    TR_ASSERT(t, fixture.list->GetSelectedRow() == 1);
    TR_ASSERT(t, editor.GetActiveDocument() == docs[0]);

    // The last row (fd): the one before it selected
    fixture.Do(kUIAction::kUIActionLineDown);
    fixture.Do(kAction::kActionCloseFile);
    TR_ASSERT(t, (fixture.Listed() == std::vector<Document::Ref>{docs[0], docs[2]}));
    TR_ASSERT(t, fixture.list->GetSelectedRow() == 1);

    // The edited one (fa): the editor goes to another file, the list stays
    fixture.Do(kUIAction::kUIActionLineUp);
    fixture.Do(kAction::kActionCloseFile);
    TR_ASSERT(t, !editor.IsDocumentOpen(docs[0]));
    TR_ASSERT(t, editor.GetActiveDocument() != nullptr);
    TR_ASSERT(t, (fixture.Listed() == std::vector<Document::Ref>{docs[2]}));

    // Only filtered-out files left: the list stays ('no hits'); then the last one closed closes it
    fixture.Do(kAction::kActionCloseFile);
    TR_ASSERT(t, fixture.rootView.HasModal());
    TR_ASSERT(t, fixture.Listed().empty());
    fixture.Do(kAction::kActionCloseFile);      // nothing selected: nothing happens
    TR_ASSERT(t, editor.IsDocumentOpen(docs[4]));
    fixture.list->SetQuery(U"");
    fixture.Do(kAction::kActionCloseFile);
    TR_ASSERT(t, !editor.IsDocumentOpen(docs[4]));
    TR_ASSERT(t, !fixture.rootView.HasModal());     // closed inside the action's dispatch: reaped after it
    TR_ASSERT(t, editor.GetActiveKeyMap() != editor.GetKeyMapping("openfiles_keymap"));
    return kTR_Pass;
}

// A file with unsaved changes asks first, as '.cb' does - on top of the list, with the question's keys; Cancel keeps it,
// Discard closes it and the list is back with its own keys
DLL_EXPORT int test_openfiles_closeunsaved(ITesting *t) {
    auto &editor = Editor::Instance();
    OpenFiles files(t, {"ua.cpp", "ub.cpp"});
    auto &docs = files.documents;
    ListFixture fixture(files, U"");
    docs[1]->GetTextBuffer()->AddLineUTF8("not saved");
    TR_ASSERT(t, docs[1]->IsModified());

    fixture.Do(kUIAction::kUIActionLineDown);
    fixture.Do(kAction::kActionCloseFile);
    TR_ASSERT(t, editor.IsDocumentOpen(docs[1]));
    TR_ASSERT(t, fixture.rootView.TopModal() != fixture.list);
    TR_ASSERT(t, editor.GetActiveKeyMap() == editor.GetKeyMapping("modal_keymap"));

    KeyPress cancel;
    cancel.isKeyValid = true;
    cancel.key = 'c';
    fixture.rootView.HandleKeyPress(cancel);
    TR_ASSERT(t, fixture.rootView.TopModal() == fixture.list);
    TR_ASSERT(t, editor.IsDocumentOpen(docs[1]));
    TR_ASSERT(t, editor.GetActiveKeyMap() == editor.GetKeyMapping("openfiles_keymap"));

    fixture.Do(kAction::kActionCloseFile);
    KeyPress discard = cancel;
    discard.key = 'd';
    fixture.rootView.HandleKeyPress(discard);
    TR_ASSERT(t, !editor.IsDocumentOpen(docs[1]));
    TR_ASSERT(t, fixture.rootView.TopModal() == fixture.list);
    TR_ASSERT(t, (fixture.Listed() == std::vector<Document::Ref>{docs[0]}));
    TR_ASSERT(t, fixture.list->GetSelectedRow() == 0);
    TR_ASSERT(t, editor.GetActiveDocument() == docs[0]);

    return kTR_Pass;
}
