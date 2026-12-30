//
// CommitListModal - see CommitListModal.h
//
#include <algorithm>
#include <cctype>

#include "Core/ActionHelper.h"
#include "Core/Editor.h"
#include "Core/Runloop.h"
#include "Core/UnicodeHelper.h"
#include "CommitListModal.h"

using namespace gedit;

namespace {
    std::string Lower(std::string text) {
        std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) {
            return (char)std::tolower(c);
        });
        return text;
    }
}

CommitListModal::CommitListModal(Document::Ref newDocument, std::vector<GitRevision::Commit> newCommits) :
    QueryListModal("Diff against a commit", U"Commit: "), document(std::move(newDocument)), commits(std::move(newCommits)) {
}

CommitListModal::CommitListModal(const std::string &newCaption, const std::u32string &newWholeRow,
                                 std::vector<GitRevision::Commit> newCommits, int newCurrent, PickDelegate newOnPick) :
    QueryListModal(newCaption, U"Commit: "), commits(std::move(newCommits)), wholeRow(newWholeRow), current(newCurrent),
    onPick(std::move(newOnPick)) {
}

std::vector<size_t> CommitListModal::Filter(const std::vector<GitRevision::Commit> &list, const std::u32string &query) {
    std::vector<std::string> words;
    std::string word;
    for (auto ch : Lower(UnicodeHelper::utf32to8(query)) + " ") {
        if (std::isspace((unsigned char)ch)) {
            if (!word.empty()) {
                words.push_back(word);
            }
            word.clear();
        } else {
            word.push_back(ch);
        }
    }
    std::vector<size_t> matches;
    for (size_t idx = 0; idx < list.size(); idx++) {
        auto &commit = list[idx];
        auto haystack = Lower(commit.sha + " " + commit.date + " " + commit.subject);
        bool isMatch = std::all_of(words.begin(), words.end(), [&haystack](const std::string &each) {
            return haystack.find(each) != std::string::npos;
        });
        if (isMatch) {
            matches.push_back(idx);
        }
    }
    return matches;
}

std::vector<std::u32string> CommitListModal::OnQuery(const std::u32string &query) {
    rowCommits = Filter(commits, query);
    std::vector<std::u32string> rows;
    if (!wholeRow.empty()) {
        rowCommits.insert(rowCommits.begin(), kWholeRow);
    }
    for (auto idx : rowCommits) {
        if (idx == kWholeRow) {
            rows.push_back(wholeRow);
            continue;
        }
        rows.push_back(UnicodeHelper::utf8to32(commits[idx].shortSha + "  " + commits[idx].subject));
    }
    return rows;
}

std::u32string CommitListModal::OnRowDetail(int idxRow) {
    if ((idxRow < 0) || ((size_t)idxRow >= rowCommits.size()) || (rowCommits[idxRow] == kWholeRow)) {
        return {};
    }
    auto idx = rowCommits[idxRow];
    // A graph's list counts them as they came, oldest first: '3/12'
    auto place = (onPick != nullptr) ? std::to_string(commits.size() - idx) + "/" + std::to_string(commits.size()) + "  " : std::string();
    return UnicodeHelper::utf8to32(place + commits[idx].date);
}

int CommitListModal::OnInitialRow(const std::u32string &query) {
    auto wanted = (current < 0) ? kWholeRow : (size_t)current;
    auto it = std::find(rowCommits.begin(), rowCommits.end(), wanted);
    return (query.empty() && (it != rowCommits.end())) ? (int)(it - rowCommits.begin()) : 0;
}

void CommitListModal::OnCommit(int idxRow) {
    if ((idxRow < 0) || ((size_t)idxRow >= rowCommits.size())) {
        return;
    }
    if (onPick != nullptr) {
        auto picked = rowCommits[idxRow];
        auto pick = onPick;
        // After the list is gone - the run is for the view behind it
        Runloop::PostMessage(0x00, [pick, picked](uint32_t) {
            pick((picked == kWholeRow) ? -1 : (int)picked);
        });
        return;
    }
    if (document == nullptr) {
        return;
    }
    auto sha = commits[rowCommits[idxRow]].sha;
    auto picked = document;
    // After the list is gone - the diff is for the editor area behind it
    Runloop::PostMessage(0x00, [picked, sha](uint32_t) {
        if (Editor::Instance().GetActiveDocument() != picked) {
            return;
        }
        for (auto &line : ActionHelper::ShowDiff(sha)) {
            Editor::Instance().ShowStatusMessage(UnicodeHelper::utf8to32(line));
        }
    });
}

std::u32string CommitListModal::OnStatusRow() {
    return (onPick != nullptr) ? U"Enter : Draw it   Esc : Close" : U"Enter : Diff against it   Esc : Close";
}
