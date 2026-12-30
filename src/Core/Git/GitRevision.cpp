//
// GitRevision - see GitRevision.h
//
#include <algorithm>
#include <future>
#include <memory>

#include "GitCommand.h"
#include "GitRevision.h"

using namespace gedit;
namespace fs = std::filesystem;

namespace {
    // A revision is handed to git as an argument: one starting with '-' would be read as an option
    bool IsRevisionSafe(const std::string &revision) {
        return !revision.empty() && (revision.front() != '-') && (revision.find('\0') == std::string::npos);
    }

    GitRevision::FileText ErrorText(const std::string &error) {
        GitRevision::FileText fileText;
        fileText.kind = GitRevision::kKind::kError;
        fileText.error = error;
        return fileText;
    }

    // 'git show' of 'object' ran in 'dir'; when it failed, whether the revision is there says missing or error
    void ShowObject(const std::string &dir, const std::string &revision, const std::string &object, GitRevision::FileDelegate onDone) {
        GitCommand::Run(dir, {"show", "--no-textconv", object}, [dir, revision, onDone](bool isSuccess, const std::string &out) {
            if (isSuccess) {
                GitRevision::FileText fileText;
                if (out.find('\0') != std::string::npos) {
                    fileText.kind = GitRevision::kKind::kBinary;
                    fileText.error = "binary";
                } else {
                    fileText.kind = GitRevision::kKind::kText;
                    fileText.text = out;
                }
                onDone(fileText);
                return;
            }
            GitCommand::Run(dir, {"rev-parse", "--verify", "--quiet", revision + "^{commit}"}, [revision, onDone](bool isRevision, const std::string &) {
                if (!isRevision) {
                    onDone(ErrorText("no revision '" + revision + "' (or not in a git repository)"));
                    return;
                }
                GitRevision::FileText fileText;
                fileText.kind = GitRevision::kKind::kMissing;
                fileText.error = "not in " + revision;
                onDone(fileText);
            });
        });
    }

    // Splits NUL-separated output; a last field without its NUL counts too
    std::vector<std::string_view> Fields(std::string_view text) {
        std::vector<std::string_view> fields;
        size_t start = 0;
        while (start < text.size()) {
            auto end = text.find('\0', start);
            if (end == std::string_view::npos) {
                end = text.size();
            }
            fields.push_back(text.substr(start, end - start));
            start = end + 1;
        }
        return fields;
    }

    template<typename T>
    T Wait(std::function<void(std::function<void(const T &)>)> start) {
        auto promise = std::make_shared<std::promise<T>>();
        auto future = promise->get_future();
        start([promise](const T &value) {
            promise->set_value(value);
        });
        return future.get();
    }
}

void GitRevision::Show(const fs::path &file, const std::string &revision, FileDelegate onDone) {
    if (!IsRevisionSafe(revision)) {
        onDone(ErrorText("no revision given"));
        return;
    }
    auto dir = file.parent_path().string();
    ShowObject(dir, revision, revision + ":./" + file.filename().string(), onDone);
}

void GitRevision::ShowPath(const fs::path &topLevel, const std::string &path, const std::string &revision, FileDelegate onDone) {
    if (!IsRevisionSafe(revision)) {
        onDone(ErrorText("no revision given"));
        return;
    }
    // 'rev:path' without './' is from the top level, wherever git runs
    ShowObject(topLevel.string(), revision, revision + ":" + path, onDone);
}

void GitRevision::Changed(const fs::path &root, const std::string &from, const std::string &to, ChangedDelegate onDone) {
    if (!IsRevisionSafe(from) || (!to.empty() && !IsRevisionSafe(to))) {
        ChangedFiles changed;
        changed.error = "no revision given";
        onDone(changed);
        return;
    }
    auto dir = root.string();
    GitCommand::Run(dir, {"rev-parse", "--show-toplevel"}, [dir, from, to, onDone](bool isRepository, const std::string &topOut) {
        ChangedFiles changed;
        if (!isRepository) {
            changed.error = "not in a git repository";
            onDone(changed);
            return;
        }
        auto topLevel = topOut;
        while (!topLevel.empty() && ((topLevel.back() == '\n') || (topLevel.back() == '\r'))) {
            topLevel.pop_back();
        }
        changed.topLevel = fs::path(topLevel);
        // Renames found whatever diff.renames says; no external diff tool; only what is under 'root'
        std::vector<std::string> arguments = {"diff", "--no-ext-diff", "--name-status", "-z", "-M", from};
        if (!to.empty()) {
            arguments.push_back(to);
        }
        arguments.push_back("--");
        arguments.push_back(".");
        GitCommand::Run(dir, arguments, [dir, to, changed, onDone](bool isSuccess, const std::string &diffOut) mutable {
            if (!isSuccess) {
                changed.error = "git diff failed (is the revision there?)";
                onDone(changed);
                return;
            }
            changed.changes = GitRevision::ParseNameStatus(diffOut);
            if (!to.empty()) {
                changed.isOk = true;
                onDone(changed);
                return;
            }
            GitCommand::Run(dir, {"ls-files", "--others", "--exclude-standard", "--full-name", "-z", "--", "."},
                            [changed, onDone](bool isListed, const std::string &lsOut) mutable {
                if (isListed) {
                    auto untracked = GitRevision::ParseUntracked(lsOut);
                    changed.changes.insert(changed.changes.end(), untracked.begin(), untracked.end());
                    std::stable_sort(changed.changes.begin(), changed.changes.end(), [](const GitStatus::Change &a, const GitStatus::Change &b) {
                        return a.path < b.path;
                    });
                }
                changed.isOk = true;
                onDone(changed);
            });
        });
    });
}

void GitRevision::MergeBase(const fs::path &root, const std::string &a, const std::string &b, RevisionDelegate onDone) {
    if (!IsRevisionSafe(a) || !IsRevisionSafe(b)) {
        onDone("", "no revision given");
        return;
    }
    GitCommand::Run(root.string(), {"merge-base", a, b}, [a, b, onDone](bool isSuccess, const std::string &out) {
        if (!isSuccess) {
            onDone("", "no common base of '" + a + "' and '" + b + "'");
            return;
        }
        auto sha = out.substr(0, out.find_first_of("\r\n"));
        onDone(sha, "");
    });
}

// The first of 'candidates' that is a commit, one git call each
static void FirstCommit(const std::string &dir, std::vector<std::string> candidates, GitRevision::RevisionDelegate onDone) {
    while (!candidates.empty() && !IsRevisionSafe(candidates.front())) {
        candidates.erase(candidates.begin());
    }
    if (candidates.empty()) {
        onDone("", "no default branch (main / master, origin's HEAD) - diff.base_branch names one");
        return;
    }
    auto candidate = candidates.front();
    candidates.erase(candidates.begin());
    GitCommand::Run(dir, {"rev-parse", "--verify", "--quiet", candidate + "^{commit}"}, [dir, candidate, candidates, onDone](bool isThere, const std::string &) {
        if (isThere) {
            onDone(candidate, "");
            return;
        }
        FirstCommit(dir, candidates, onDone);
    });
}

void GitRevision::DefaultBranch(const fs::path &root, const std::string &preferred, RevisionDelegate onDone) {
    auto dir = root.string();
    if (!preferred.empty()) {
        FirstCommit(dir, {preferred}, onDone);
        return;
    }
    GitCommand::Run(dir, {"symbolic-ref", "--quiet", "--short", "refs/remotes/origin/HEAD"}, [dir, onDone](bool isSuccess, const std::string &out) {
        std::vector<std::string> candidates;
        auto originHead = out.substr(0, out.find_first_of("\r\n"));
        if (isSuccess && !originHead.empty()) {
            candidates.push_back(originHead);
        }
        candidates.push_back("main");
        candidates.push_back("master");
        FirstCommit(dir, candidates, onDone);
    });
}

void GitRevision::Log(const fs::path &file, size_t count, LogDelegate onDone) {
    auto dir = file.parent_path().string();
    // Unit and record separators: a subject can hold anything but those
    std::vector<std::string> arguments = {"log", "-n", std::to_string(std::max<size_t>(1, count)), "--follow", "--date=short",
                                          "--format=%H%x1f%h%x1f%ad%x1f%s%x1e", "--", file.filename().string()};
    GitCommand::Run(dir, arguments, [onDone](bool isSuccess, const std::string &out) {
        if (!isSuccess) {
            onDone({}, "no history (not in a git repository?)");
            return;
        }
        onDone(GitRevision::ParseLog(out), "");
    });
}

void GitRevision::Range(const fs::path &root, const std::string &base, const std::string &head, size_t count, LogDelegate onDone) {
    // A revision starting with '-' would be read as an option
    if (base.empty() || (base[0] == '-') || head.empty() || (head[0] == '-')) {
        onDone({}, "no range - '" + base + ".." + head + "'");
        return;
    }
    std::vector<std::string> arguments = {"log", "-n", std::to_string(std::max<size_t>(1, count)), "--first-parent", "--date=short",
                                          "--format=%H%x1f%h%x1f%ad%x1f%s%x1e", base + ".." + head, "--"};
    GitCommand::Run(root.string(), arguments, [onDone, base](bool isSuccess, const std::string &out) {
        if (!isSuccess) {
            onDone({}, "no history since " + base.substr(0, 10) + " (not in this repository?)");
            return;
        }
        onDone(GitRevision::ParseLog(out), "");
    });
}

std::vector<GitRevision::Commit> GitRevision::RangeAndWait(const fs::path &root, const std::string &base, const std::string &head,
                                                           size_t count, std::string *outError) {
    struct Answer {
        std::vector<Commit> commits;
        std::string error;
    };
    auto answer = Wait<Answer>([&](std::function<void(const Answer &)> done) {
        Range(root, base, head, count, [done](const std::vector<Commit> &commits, const std::string &error) {
            done({commits, error});
        });
    });
    if (outError != nullptr) {
        *outError = answer.error;
    }
    return answer.commits;
}

std::vector<GitRevision::Commit> GitRevision::LogAndWait(const fs::path &file, size_t count, std::string *outError) {
    struct Answer {
        std::vector<Commit> commits;
        std::string error;
    };
    auto answer = Wait<Answer>([&](std::function<void(const Answer &)> done) {
        Log(file, count, [done](const std::vector<Commit> &commits, const std::string &error) {
            done({commits, error});
        });
    });
    if (outError != nullptr) {
        *outError = answer.error;
    }
    return answer.commits;
}

std::vector<GitRevision::Commit> GitRevision::ParseLog(std::string_view log) {
    std::vector<Commit> commits;
    size_t start = 0;
    while (start < log.size()) {
        auto end = log.find('\x1e', start);
        if (end == std::string_view::npos) {
            end = log.size();
        }
        auto record = log.substr(start, end - start);
        start = end + 1;
        // 'git log' puts a newline after each record's separator
        while (!record.empty() && ((record.front() == '\n') || (record.front() == '\r'))) {
            record.remove_prefix(1);
        }
        std::vector<std::string> fields;
        size_t fieldStart = 0;
        while (fieldStart <= record.size()) {
            auto fieldEnd = record.find('\x1f', fieldStart);
            if (fieldEnd == std::string_view::npos) {
                fieldEnd = record.size();
            }
            fields.emplace_back(record.substr(fieldStart, fieldEnd - fieldStart));
            fieldStart = fieldEnd + 1;
        }
        if ((fields.size() < 4) || fields[0].empty()) {
            continue;
        }
        commits.push_back({fields[0], fields[1], fields[2], fields[3]});
    }
    return commits;
}

std::string GitRevision::DefaultBranchAndWait(const fs::path &root, const std::string &preferred) {
    return Wait<std::string>([&](std::function<void(const std::string &)> done) {
        DefaultBranch(root, preferred, [done](const std::string &branch, const std::string &) {
            done(branch);
        });
    });
}

GitRevision::FileText GitRevision::ShowAndWait(const fs::path &file, const std::string &revision) {
    return Wait<FileText>([&](std::function<void(const FileText &)> done) {
        Show(file, revision, done);
    });
}

GitRevision::FileText GitRevision::ShowPathAndWait(const fs::path &topLevel, const std::string &path, const std::string &revision) {
    return Wait<FileText>([&](std::function<void(const FileText &)> done) {
        ShowPath(topLevel, path, revision, done);
    });
}

GitRevision::ChangedFiles GitRevision::ChangedAndWait(const fs::path &root, const std::string &from, const std::string &to) {
    return Wait<ChangedFiles>([&](std::function<void(const ChangedFiles &)> done) {
        Changed(root, from, to, done);
    });
}

std::string GitRevision::MergeBaseAndWait(const fs::path &root, const std::string &a, const std::string &b, std::string *outError) {
    struct Answer {
        std::string sha;
        std::string error;
    };
    auto answer = Wait<Answer>([&](std::function<void(const Answer &)> done) {
        MergeBase(root, a, b, [done](const std::string &sha, const std::string &error) {
            done({sha, error});
        });
    });
    if (outError != nullptr) {
        *outError = answer.error;
    }
    return answer.sha;
}

std::vector<GitStatus::Change> GitRevision::ParseNameStatus(std::string_view nameStatus) {
    std::vector<GitStatus::Change> changes;
    auto fields = Fields(nameStatus);
    size_t idx = 0;
    while (idx < fields.size()) {
        auto status = fields[idx++];
        if (status.empty()) {
            continue;
        }
        GitStatus::Change change;
        change.index = status.front();
        // 'R<score>' / 'C<score>': the old name, then the new
        if ((change.index == 'R') || (change.index == 'C')) {
            if (idx + 1 >= fields.size()) {
                break;
            }
            change.change = GitStatus::kChange::kRenamed;
            change.fromPath = std::string(fields[idx++]);
            change.path = std::string(fields[idx++]);
            changes.push_back(change);
            continue;
        }
        if (idx >= fields.size()) {
            break;
        }
        change.path = std::string(fields[idx++]);
        switch (change.index) {
            case 'A':
                change.change = GitStatus::kChange::kAdded;
                break;
            case 'D':
                change.change = GitStatus::kChange::kDeleted;
                break;
            case 'U':
                change.change = GitStatus::kChange::kConflicted;
                break;
            default:        // 'M', 'T' (type changed), 'X'
                change.change = GitStatus::kChange::kModified;
                break;
        }
        changes.push_back(change);
    }
    return changes;
}

std::vector<GitStatus::Change> GitRevision::ParseUntracked(std::string_view lsFiles) {
    std::vector<GitStatus::Change> changes;
    for (auto field : Fields(lsFiles)) {
        if (field.empty()) {
            continue;
        }
        GitStatus::Change change;
        change.path = std::string(field);
        change.change = GitStatus::kChange::kUntracked;
        change.index = '?';
        change.workTree = '?';
        changes.push_back(change);
    }
    return changes;
}
