//
// Revisions for a diff (hitlist #67): a file's text at any revision, the files changed between two revisions or
// between one and the work tree, and the branch point of two. Plain data out, built on GitCommand; knows nothing of
// buffers or views. GitBase stays the gutter's (the last commit, and why a file has no base).
//
// A revision is anything git takes ('HEAD', 'HEAD~3', a SHA, a branch, a tag). Paths in a change list are relative to
// the repository's top level, '/' separated - as GitStatus gives them, with the same kChange kinds.
//
#ifndef GOATEDIT_GITREVISION_H
#define GOATEDIT_GITREVISION_H

#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "GitStatus.h"

namespace gedit {
    class GitRevision {
    public:
        enum class kKind {
            kText,          // 'text' is the file at the revision
            kMissing,       // the revision has no such file (added since, or not tracked)
            kBinary,        // there, but not lines to compare
            kError,         // no such revision, not in a repository, no git - 'error' says which
        };

        struct FileText {
            kKind kind = kKind::kError;
            std::string text;
            std::string error;
        };

        struct ChangedFiles {
            bool isOk = false;
            std::filesystem::path topLevel;         // what the paths are relative to
            std::vector<GitStatus::Change> changes; // in git's order (by path)
            std::string error;
        };

        // One commit as a list shows it
        struct Commit {
            std::string sha;
            std::string shortSha;
            std::string date;       // the author's, YYYY-MM-DD
            std::string subject;
        };

        using FileDelegate = std::function<void(const FileText &fileText)>;
        using LogDelegate = std::function<void(const std::vector<Commit> &commits, const std::string &error)>;
        using ChangedDelegate = std::function<void(const ChangedFiles &changed)>;
        using RevisionDelegate = std::function<void(const std::string &sha, const std::string &error)>;

        static constexpr const char *kWorkTree = "";
    public:
        // In the background; the delegate on git's thread - the caller posts to the main thread

        // 'file' (a path on disk) as 'revision' has it - looked up by the file's name in its folder
        static void Show(const std::filesystem::path &file, const std::string &revision, FileDelegate onDone);
        // The same by a path from the top level - for a file the revision had under another name (a rename's fromPath)
        static void ShowPath(const std::filesystem::path &topLevel, const std::string &path, const std::string &revision,
                             FileDelegate onDone);
        // What differs from 'from' to 'to' under 'root' (renames found); 'to' = kWorkTree: the files on disk, staged or
        // not, and untracked ones not ignored
        static void Changed(const std::filesystem::path &root, const std::string &from, const std::string &to,
                            ChangedDelegate onDone);
        // Where two lines of history meet ('git merge-base') - the base for reviewing a branch
        static void MergeBase(const std::filesystem::path &root, const std::string &a, const std::string &b,
                              RevisionDelegate onDone);

        // The branch a branch point is taken from: 'preferred' when given (diff.base_branch), else what origin's HEAD
        // names ('origin/main'), else 'main', else 'master'; empty when none is there
        static void DefaultBranch(const std::filesystem::path &root, const std::string &preferred, RevisionDelegate onDone);

        // The last 'count' commits that changed 'file' (renames followed), newest first
        static void Log(const std::filesystem::path &file, size_t count, LogDelegate onDone);
        // The commits after 'base' up to 'head' ('git log base..head' under 'root', first parents only), newest first, at
        // most 'count' - the commits a branch made since it left its trunk (#117)
        static void Range(const std::filesystem::path &root, const std::string &base, const std::string &head, size_t count,
                          LogDelegate onDone);

        // The same, waiting - for a caller already off the main thread, and tests
        static FileText ShowAndWait(const std::filesystem::path &file, const std::string &revision);
        static FileText ShowPathAndWait(const std::filesystem::path &topLevel, const std::string &path, const std::string &revision);
        static ChangedFiles ChangedAndWait(const std::filesystem::path &root, const std::string &from, const std::string &to);
        static std::vector<Commit> LogAndWait(const std::filesystem::path &file, size_t count, std::string *outError = nullptr);
        static std::vector<Commit> RangeAndWait(const std::filesystem::path &root, const std::string &base, const std::string &head,
                                                size_t count, std::string *outError = nullptr);
        static std::string DefaultBranchAndWait(const std::filesystem::path &root, const std::string &preferred);
        static std::string MergeBaseAndWait(const std::filesystem::path &root, const std::string &a, const std::string &b,
                                            std::string *outError = nullptr);

        // 'git diff --name-status -z' output. Plain text in, plain data out.
        static std::vector<GitStatus::Change> ParseNameStatus(std::string_view nameStatus);
        // 'git log' output in Log's format: fields split by 0x1f, commits by 0x1e
        static std::vector<Commit> ParseLog(std::string_view log);
        // 'git ls-files -z' output, each an untracked change
        static std::vector<GitStatus::Change> ParseUntracked(std::string_view lsFiles);
    };
}

#endif //GOATEDIT_GITREVISION_H
