//
// '.diff list' (hitlist #68): the last commits that changed the file in front, newest first - typing filters (hash,
// date, subject, any order); Enter shows the file against the one picked in the diff view, Esc closes.
//
// A graph's commits (#117, the graph view's C): the commits since the drawing's base, newest first, under a first row
// for the whole range; the one drawn now is selected. Enter hands the pick to the caller (-1: the whole range).
//
#ifndef GOATEDIT_COMMITLISTMODAL_H
#define GOATEDIT_COMMITLISTMODAL_H

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "Core/Document.h"
#include "Core/Git/GitRevision.h"
#include "Core/UI/Modals/QueryListModal.h"

namespace gedit {
    class CommitListModal : public QueryListModal {
    public:
        using Ptr = std::unique_ptr<CommitListModal>;
    public:
        // A pick: an index into the commits, -1 for the first row (the whole range)
        using PickDelegate = std::function<void(int idxCommit)>;
    public:
        CommitListModal(Document::Ref newDocument, std::vector<GitRevision::Commit> newCommits);
        // The commits under 'newWholeRow' (always the first row, whatever is typed); 'newCurrent' selected (-1: the first row)
        CommitListModal(const std::string &newCaption, const std::u32string &newWholeRow, std::vector<GitRevision::Commit> newCommits,
                        int newCurrent, PickDelegate newOnPick);
        virtual ~CommitListModal() = default;

        // The commits that match 'query' (every word in the hash, date or subject, any case), in history order
        static std::vector<size_t> Filter(const std::vector<GitRevision::Commit> &list, const std::u32string &query);
    protected:
        std::vector<std::u32string> OnQuery(const std::u32string &query) override;
        std::u32string OnRowDetail(int idxRow) override;
        int OnInitialRow(const std::u32string &query) override;
        void OnCommit(int idxRow) override;
        std::u32string OnStatusRow() override;
    private:
        Document::Ref document;
        std::vector<GitRevision::Commit> commits;
        std::vector<size_t> rowCommits;             // per row the commit; kWholeRow for the first row
        std::u32string wholeRow;
        int current = -1;
        PickDelegate onPick = nullptr;
        static constexpr size_t kWholeRow = static_cast<size_t>(-1);
    };
}

#endif //GOATEDIT_COMMITLISTMODAL_H
