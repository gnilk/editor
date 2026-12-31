//
// AllActionsModal - see AllActionsModal.h
//
#include "Core/ActionHelper.h"
#include "Core/Editor.h"
#include "Core/Runloop.h"
#include "Core/RuntimeConfig.h"
#include "Core/UI/Views/RootView.h"
#include "Core/UnicodeHelper.h"
#include "AllActionsModal.h"

using namespace gedit;

AllActionsModal::AllActionsModal(std::vector<ActionCatalog::Entry> newEntries, std::string newTargetTopView, const std::string &caption) :
    QueryListModal(caption, U"Action: "), entries(std::move(newEntries)), targetTopView(std::move(newTargetTopView)) {
}

AllActionsModal::Ptr AllActionsModal::Create(const std::string &targetTopView) {
    auto keymap = ActionHelper::KeymapOfTopView(targetTopView);
    auto where = ActionHelper::TopViewLabel(targetTopView);
    auto caption = where.empty() ? std::string("All actions") : "All actions - " + UnicodeHelper::utf32to8(where);
    return std::make_unique<AllActionsModal>(ActionCatalog::Entries(keymap), targetTopView, caption);
}

std::vector<std::string> AllActionsModal::ListedNames() const {
    std::vector<std::string> names;
    for (auto idx : rowEntries) {
        names.push_back(entries[idx].name);
    }
    return names;
}

std::vector<std::u32string> AllActionsModal::OnQuery(const std::u32string &query) {
    rowEntries = ActionCatalog::Filter(entries, query);
    std::vector<std::u32string> rows;
    for (auto idx : rowEntries) {
        rows.push_back(entries[idx].label);
    }
    return rows;
}

std::u32string AllActionsModal::OnRowDetail(int idxRow) {
    if ((idxRow < 0) || ((size_t)idxRow >= rowEntries.size())) {
        return {};
    }
    std::string keys;
    for (auto &key : entries[rowEntries[idxRow]].keys) {
        if (!keys.empty()) {
            keys += ", ";
        }
        keys += key;
    }
    return UnicodeHelper::utf8to32(keys);
}

bool AllActionsModal::IsRowEmphasised(int idxRow) {
    return (idxRow >= 0) && ((size_t)idxRow < rowEntries.size()) && entries[rowEntries[idxRow]].isViewOwn;
}

void AllActionsModal::OnCommit(int idxRow) {
    if ((idxRow < 0) || ((size_t)idxRow >= rowEntries.size())) {
        return;
    }
    auto entry = entries[rowEntries[idxRow]];
    auto target = targetTopView;
    // After the list is gone: the action is for the view behind it
    Runloop::PostMessage(0x00, [entry, target](uint32_t) {
        auto error = ActionHelper::RunAction(entry, target);
        if (!error.empty()) {
            Editor::Instance().ShowStatusMessage(error);
        }
    });
}

std::u32string AllActionsModal::OnStatusRow() {
    auto idxRow = GetSelectedRow();
    if ((idxRow < 0) || ((size_t)idxRow >= rowEntries.size())) {
        return U"Esc : Close";
    }
    // The name, as '.ea <name>' takes it
    return UnicodeHelper::utf8to32(entries[rowEntries[idxRow]].name) + U"  -  Enter : Run   Esc : Close";
}
