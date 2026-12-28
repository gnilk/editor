//
// '.diff LIST' (hitlist #68): the last commits that changed the file in front, newest first - typing filters (hash,
// date, subject, any order); Enter shows the file against the one picked in the diff view, Esc closes.
//
#ifndef GOATEDIT_COMMITLISTMODAL_H
#define GOATEDIT_COMMITLISTMODAL_H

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
        CommitListModal(Document::Ref newDocument, std::vector<GitRevision::Commit> newCommits);
        virtual ~CommitListModal() = default;

        // The commits that match 'query' (every word in the hash, date or subject, any case), in history order
        static std::vector<size_t> Filter(const std::vector<GitRevision::Commit> &commits, const std::u32string &query);
    protected:
        std::vector<std::u32string> OnQuery(const std::u32string &query) override;
        std::u32string OnRowDetail(int idxRow) override;
        void OnCommit(int idxRow) override;
        std::u32string OnStatusRow() override;
    private:
        Document::Ref document;
        std::vector<GitRevision::Commit> commits;
        std::vector<size_t> rowCommits;
    };
}

#endif //GOATEDIT_COMMITLISTMODAL_H
