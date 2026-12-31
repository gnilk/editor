//
// All Actions (hitlist #111, JetBrains' Find Action): every action, its keys, filtered as you type - Enter runs the
// selected one, Esc closes. The view's own actions (its keymap's, short of default_keymap) first, in bold. Cmd+Shift+A / Ctrl+Shift+A for the view in focus; '.ea' (typed in the terminal) for the
// editor area. The keys shown are the target view's keymap's, never the list's own. The list and filter are
// ActionCatalog's; running is ActionHelper::RunAction, after the list has closed - so the action reaches the view
// the list was opened for, not the list.
//
#ifndef GOATEDIT_ALLACTIONSMODAL_H
#define GOATEDIT_ALLACTIONSMODAL_H

#include <memory>
#include <string>
#include <vector>

#include "Core/Editor/ActionCatalog.h"
#include "Core/UI/Modals/QueryListModal.h"

namespace gedit {
    class AllActionsModal : public QueryListModal {
    public:
        using Ptr = std::unique_ptr<AllActionsModal>;
    public:
        // 'targetTopView': the top view the action is for - empty: the one in focus
        AllActionsModal(std::vector<ActionCatalog::Entry> newEntries, std::string newTargetTopView, const std::string &caption);
        virtual ~AllActionsModal() = default;

        // The actions with the target view's keys
        static Ptr Create(const std::string &targetTopView);

        // The entries listed now, in list order - for tests
        std::vector<std::string> ListedNames() const;
    protected:
        std::vector<std::u32string> OnQuery(const std::u32string &query) override;
        std::u32string OnRowDetail(int idxRow) override;
        bool IsRowEmphasised(int idxRow) override;
        void OnCommit(int idxRow) override;
        std::u32string OnStatusRow() override;
    private:
        std::vector<ActionCatalog::Entry> entries;
        std::string targetTopView;
        std::vector<size_t> rowEntries;     // the entry behind each row of the last query
    };
}

#endif //GOATEDIT_ALLACTIONSMODAL_H
