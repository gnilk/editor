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

std::vector<size_t> CommitListModal::Filter(const std::vector<GitRevision::Commit> &commits, const std::u32string &query) {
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
    for (size_t idx = 0; idx < commits.size(); idx++) {
        auto &commit = commits[idx];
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
    for (auto idx : rowCommits) {
        rows.push_back(UnicodeHelper::utf8to32(commits[idx].shortSha + "  " + commits[idx].subject));
    }
    return rows;
}

std::u32string CommitListModal::OnRowDetail(int idxRow) {
    if ((idxRow < 0) || ((size_t)idxRow >= rowCommits.size())) {
        return {};
    }
    return UnicodeHelper::utf8to32(commits[rowCommits[idxRow]].date);
}

void CommitListModal::OnCommit(int idxRow) {
    if ((idxRow < 0) || ((size_t)idxRow >= rowCommits.size()) || (document == nullptr)) {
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
    return U"Enter : Diff against it   Esc : Close";
}
