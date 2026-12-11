//
// OpenFilesModal - the open files, filtered by name
//

#include <algorithm>
#include <system_error>

#include "OpenFilesModal.h"
#include "Core/ActionHelper.h"
#include "Core/Editor.h"
#include "Core/Index/CodeIndex.h"
#include "Core/RuntimeConfig.h"
#include "Core/UI/Modals/ConfirmModal.h"
#include "Core/UI/Views/RootView.h"
#include "Core/UnicodeHelper.h"

using namespace gedit;
namespace fs = std::filesystem;

OpenFilesModal::OpenFilesModal(std::vector<Entry> newEntries, Document::Ref newActiveDocument) :
    QueryListModal("Open files", U"File: "), entries(std::move(newEntries)), activeDocument(std::move(newActiveDocument)) {
}

OpenFilesModal::Ptr OpenFilesModal::Create() {
    auto &editor = Editor::Instance();
    auto workspace = editor.GetWorkspace();
    std::vector<Entry> entries;
    for (auto &document : workspace->GetOpenDocuments()) {
        auto node = workspace->GetNodeFromDocument(document);
        if (node == nullptr) {
            continue;
        }
        Entry entry;
        entry.document = document;
        entry.name = UnicodeHelper::utf8to32(node->GetDisplayName());
        entry.markers = UnicodeHelper::utf8to32(workspace->StatusMarkers(document));
        entry.folder = FolderOf(document->GetPath(), editor.GetIndexedRoots());
        entries.push_back(std::move(entry));
    }
    return std::make_unique<OpenFilesModal>(std::move(entries), workspace->GetActiveDocument());
}

std::vector<size_t> OpenFilesModal::Filter(const std::vector<Entry> &entries, const std::u32string &query) {
    std::vector<size_t> matches;
    std::vector<CodeIndex::kMatchQuality> qualities(entries.size(), CodeIndex::kMatchQuality::kNone);
    auto lowerQuery = CodeIndex::LowerCase(query);
    for (size_t i = 0; i < entries.size(); i++) {
        if (query.empty()) {
            matches.push_back(i);
            continue;
        }
        auto lowerName = CodeIndex::LowerCase(entries[i].name);
        qualities[i] = CodeIndex::MatchName(lowerQuery, entries[i].name, lowerName);
        if (qualities[i] != CodeIndex::kMatchQuality::kNone) {
            matches.push_back(i);
        }
    }
    std::stable_sort(matches.begin(), matches.end(), [&qualities](size_t a, size_t b) {
        return qualities[a] > qualities[b];
    });
    return matches;
}

// Inside a root: relative, with '/' on every platform (as Quick Open shows it); outside: the folder as it is
std::u32string OpenFilesModal::FolderOf(const fs::path &path, const std::vector<fs::path> &roots) {
    std::error_code error;
    auto folder = fs::weakly_canonical(path, error).parent_path();
    if (error) {
        folder = path.parent_path();
    }
    for (auto &root : roots) {
        auto relative = folder.lexically_relative(root);
        if (!relative.empty() && (*relative.begin() != "..")) {
            return (relative == ".") ? std::u32string{} : UnicodeHelper::utf8to32(relative.generic_string());
        }
    }
    return UnicodeHelper::utf8to32(folder.string());
}

std::vector<std::u32string> OpenFilesModal::OnQuery(const std::u32string &query) {
    rowEntries = Filter(entries, query);
    std::vector<std::u32string> listRows;
    for (auto idxEntry : rowEntries) {
        listRows.push_back(entries[idxEntry].markers + entries[idxEntry].name);
    }
    return listRows;
}

std::u32string OpenFilesModal::OnRowDetail(int idxRow) {
    return entries[rowEntries[(size_t)idxRow]].folder;
}

// Nothing typed: where you are. Something typed: the best match.
int OpenFilesModal::OnInitialRow(const std::u32string &query) {
    if (!query.empty()) {
        return 0;
    }
    for (size_t i = 0; i < rowEntries.size(); i++) {
        if (entries[rowEntries[i]].document == activeDocument) {
            return (int)i;
        }
    }
    return 0;
}

void OpenFilesModal::OnCommit(int idxRow) {
    auto document = entries[rowEntries[(size_t)idxRow]].document;
    Editor::Instance().SetActiveDocument(document);
    // From the terminal or the tree too: you asked for the file, so you get its editor
    ActionHelper::SwitchToNamedView(glbEditorView);
}

std::vector<Document::Ref> OpenFilesModal::ListedDocuments() const {
    std::vector<Document::Ref> documents;
    for (auto idxEntry : rowEntries) {
        documents.push_back(entries[idxEntry].document);
    }
    return documents;
}

bool OpenFilesModal::OnAction(const EditorAction &kpAction) {
    if (kpAction.action == kAction::kActionCloseFile) {
        CloseSelected();
        return true;
    }
    return QueryListModal::OnAction(kpAction);
}

// 'Cmd+W : Close file' - the key as openfiles_keymap binds it, so a user's own binding shows
std::u32string OpenFilesModal::OnStatusRow() {
    auto keymap = Editor::Instance().GetKeyMapping(KeymapName());
    if (keymap == nullptr) {
        return {};
    }
    auto key = keymap->KeyText(kAction::kActionCloseFile);
    if (!key.has_value()) {
        return {};
    }
    return UnicodeHelper::utf8to32(*key) + U" : Close file";
}

void OpenFilesModal::CloseSelected() {
    auto idxRow = GetSelectedRow();
    if (idxRow < 0) {
        return;
    }
    auto document = entries[rowEntries[(size_t)idxRow]].document;
    if (!document->IsModified() || !RuntimeConfig::Instance().HasRootView()) {
        CloseAndRelist(document, idxRow);
        return;
    }
    AskThenClose(document);
}

// As '.cb' asks: Save (then close), Discard (close, the changes dropped) or Cancel - on top of the list, which is
// still there when the answer comes (the question has the input until it closes)
void OpenFilesModal::AskThenClose(Document::Ref document) {
    auto idxRow = GetSelectedRow();
    auto name = entries[rowEntries[(size_t)idxRow]].name;
    auto question = ConfirmModal::Create("Confirm", U"'" + name + U"' has changes not yet saved", {U"Save", U"Discard", U"Cancel"});
    question->SetOnChoice([this, document, idxRow, name](int idxChoice) {
        if (idxChoice == 0) {
            if (!document->Save()) {
                Editor::Instance().ShowStatusMessage(U"Unable to save '" + name + U"' - not closed");
                return;
            }
            CloseAndRelist(document, idxRow);
        } else if (idxChoice == 1) {
            CloseAndRelist(document, idxRow);
        }
    });
    RuntimeConfig::Instance().GetRootViewAs<RootView>()->ShowModal(std::move(question));
}

// Closed, then the list again with the same filter: the row that took its place selected (the one before it at the
// end). The last open file closed closes the list.
void OpenFilesModal::CloseAndRelist(Document::Ref document, int idxRow) {
    Editor::Instance().CloseDocument(document);
    entries.erase(std::remove_if(entries.begin(), entries.end(), [&document](const Entry &entry) {
        return entry.document == document;
    }), entries.end());
    activeDocument = Editor::Instance().GetActiveDocument();
    if (entries.empty()) {
        Cancel();
        return;
    }
    Requery();
    if (GetNumRows() > 0) {
        SelectRow(std::min(idxRow, (int)GetNumRows() - 1));
    }
}
