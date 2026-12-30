//
// GitRevision (hitlist #67): the name-status parser on fixed output, then real git on temp repositories - a file at
// any revision, what changed between two revisions or against the work tree, the branch point; and a read-only buffer
// from a revision's text, diffed against the file.
//
#include <testinterface.h>

#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "Core/Git/GitRevision.h"
#include "Core/Line.h"
#include "Core/LineDiff.h"
#include "Core/Process.h"
#include "Core/TextBuffer.h"

using namespace gedit;
namespace fs = std::filesystem;
using kChange = GitStatus::kChange;
using kKind = GitRevision::kKind;

extern "C" {
    DLL_EXPORT int test_gitrevision(ITesting *t);
    DLL_EXPORT int test_gitrevision_parse(ITesting *t);
    DLL_EXPORT int test_gitrevision_parse_untracked(ITesting *t);
    DLL_EXPORT int test_gitrevision_show(ITesting *t);
    DLL_EXPORT int test_gitrevision_show_errors(ITesting *t);
    DLL_EXPORT int test_gitrevision_changed(ITesting *t);
    DLL_EXPORT int test_gitrevision_changed_worktree(ITesting *t);
    DLL_EXPORT int test_gitrevision_changed_subfolder(ITesting *t);
    DLL_EXPORT int test_gitrevision_mergebase(ITesting *t);
    DLL_EXPORT int test_gitrevision_readonlybuffer(ITesting *t);
    DLL_EXPORT int test_gitrevision_diff_against_file(ITesting *t);
    DLL_EXPORT int test_gitrevision_parselog(ITesting *t);
    DLL_EXPORT int test_gitrevision_log(ITesting *t);
    DLL_EXPORT int test_gitrevision_range(ITesting *t);
}

namespace {
    std::string Z(std::initializer_list<std::string> fields) {
        std::string text;
        for (auto &field : fields) {
            text += field;
            text.push_back('\0');
        }
        return text;
    }

    fs::path MakeRoot(const std::string &name) {
        auto root = fs::canonical(fs::temp_directory_path()) / ("goatedit_gitrevision_" + name);
        fs::remove_all(root);
        fs::create_directories(root);
        return root;
    }

    void WriteFile(const fs::path &path, const std::string &text) {
        fs::create_directories(path.parent_path());
        std::ofstream file(path, std::ios::binary);
        file << text;
    }

    // Through Process, no shell; the arguments are split on spaces - none of the calls has a space inside one
    bool Git(const fs::path &root, const std::string &arguments) {
        std::vector<std::string> argv = {"-C", root.string(), "-c", "user.name=test", "-c", "user.email=test@test",
                                         "-c", "commit.gpgsign=false"};
        size_t start = 0;
        while (start < arguments.size()) {
            auto end = arguments.find(' ', start);
            if (end == std::string::npos) {
                end = arguments.size();
            }
            if (end > start) {
                argv.push_back(arguments.substr(start, end - start));
            }
            start = end + 1;
        }
        return Process::Create("git", argv)->Run().IsSuccess();
    }

    // Two commits: the first has a.txt, c.txt, sub/s.txt; the second changes a.txt, adds b.txt, renames c.txt to
    // d.txt, deletes sub/s.txt
    bool MakeHistory(const fs::path &root) {
        if (!Git(root, "init -q -b main")) {
            return false;
        }
        WriteFile(root / "a.txt", "one\ntwo\nthree\n");
        WriteFile(root / "c.txt", "a file that is renamed\nwith a few lines\nso git sees the rename\n");
        WriteFile(root / "sub" / "s.txt", "in a folder\n");
        WriteFile(root / ".gitignore", "*.log\n");
        if (!Git(root, "add -A") || !Git(root, "commit -q -m first")) {
            return false;
        }
        WriteFile(root / "a.txt", "one\nTWO\nthree\nfour\n");
        WriteFile(root / "b.txt", "new\n");
        fs::remove(root / "sub" / "s.txt");
        return Git(root, "mv c.txt d.txt") && Git(root, "add -A") && Git(root, "commit -q -m second");
    }

    const GitStatus::Change *Find(const std::vector<GitStatus::Change> &changes, const std::string &path) {
        for (auto &change : changes) {
            if (change.path == path) {
                return &change;
            }
        }
        return nullptr;
    }

    std::vector<uint64_t> Hashes(TextBuffer &buffer) {
        std::vector<uint64_t> hashes;
        for (size_t i = 0; i < buffer.NumLines(); i++) {
            hashes.push_back(Line::HashOf(buffer.LineAt(i)->Buffer()));
        }
        return hashes;
    }
}

DLL_EXPORT int test_gitrevision(ITesting *t) {
    return kTR_Pass;
}

DLL_EXPORT int test_gitrevision_parse(ITesting *t) {
    auto changes = GitRevision::ParseNameStatus(Z({"M", "src/a.cpp", "A", "b.h", "D", "gone.txt", "R087", "old name.txt",
                                                   "new name.txt", "T", "link", "U", "both.txt", "C100", "x", "y"}));
    TR_ASSERT(t, changes.size() == 7);
    TR_ASSERT(t, (changes[0].path == "src/a.cpp") && (changes[0].change == kChange::kModified));
    TR_ASSERT(t, (changes[1].path == "b.h") && (changes[1].change == kChange::kAdded));
    TR_ASSERT(t, (changes[2].path == "gone.txt") && (changes[2].change == kChange::kDeleted));
    TR_ASSERT(t, (changes[3].path == "new name.txt") && (changes[3].fromPath == "old name.txt"));
    TR_ASSERT(t, changes[3].change == kChange::kRenamed);
    TR_ASSERT(t, changes[4].change == kChange::kModified);
    TR_ASSERT(t, changes[5].change == kChange::kConflicted);
    TR_ASSERT(t, (changes[6].path == "y") && (changes[6].fromPath == "x"));
    // Cut short (a rename missing its new name) - what is whole is kept, nothing made up
    changes = GitRevision::ParseNameStatus(Z({"M", "a"}) + "R100" + std::string(1, '\0') + "only-old");
    TR_ASSERT(t, changes.size() == 1);
    TR_ASSERT(t, GitRevision::ParseNameStatus("").empty());
    return kTR_Pass;
}

DLL_EXPORT int test_gitrevision_parse_untracked(ITesting *t) {
    auto changes = GitRevision::ParseUntracked(Z({"e.txt", "sub/f g.txt"}));
    TR_ASSERT(t, changes.size() == 2);
    TR_ASSERT(t, (changes[1].path == "sub/f g.txt") && (changes[1].change == kChange::kUntracked));
    return kTR_Pass;
}

DLL_EXPORT int test_gitrevision_show(ITesting *t) {
    auto root = MakeRoot("show");
    TR_ASSERT(t, MakeHistory(root));
    WriteFile(root / "a.txt", "edited, not committed\n");

    auto now = GitRevision::ShowAndWait(root / "a.txt", "HEAD");
    TR_ASSERT(t, (now.kind == kKind::kText) && (now.text == "one\nTWO\nthree\nfour\n"));
    auto before = GitRevision::ShowAndWait(root / "a.txt", "HEAD~1");
    TR_ASSERT(t, (before.kind == kKind::kText) && (before.text == "one\ntwo\nthree\n"));
    // Added since: the revision has no such file - that is not an error
    auto added = GitRevision::ShowAndWait(root / "b.txt", "HEAD~1");
    TR_ASSERT(t, added.kind == kKind::kMissing);
    // Renamed: the old name, from the top level
    auto renamed = GitRevision::ShowPathAndWait(root, "c.txt", "HEAD~1");
    TR_ASSERT(t, (renamed.kind == kKind::kText) && (renamed.text.find("renamed") != std::string::npos));
    auto inFolder = GitRevision::ShowPathAndWait(root, "sub/s.txt", "HEAD~1");
    TR_ASSERT(t, (inFolder.kind == kKind::kText) && (inFolder.text == "in a folder\n"));
    // Binary
    WriteFile(root / "bin.dat", std::string("a\0b", 3));
    TR_ASSERT(t, Git(root, "add bin.dat") && Git(root, "commit -q -m bin"));
    TR_ASSERT(t, GitRevision::ShowAndWait(root / "bin.dat", "HEAD").kind == kKind::kBinary);
    return kTR_Pass;
}

// No such revision, a revision that looks like an option, not a repository: an error, never a text
DLL_EXPORT int test_gitrevision_show_errors(ITesting *t) {
    auto root = MakeRoot("errors");
    TR_ASSERT(t, MakeHistory(root));
    auto bogus = GitRevision::ShowAndWait(root / "a.txt", "no-such-branch");
    TR_ASSERT(t, (bogus.kind == kKind::kError) && !bogus.error.empty());
    TR_ASSERT(t, GitRevision::ShowAndWait(root / "a.txt", "--output=/tmp/x").kind == kKind::kError);
    TR_ASSERT(t, GitRevision::ShowAndWait(root / "a.txt", "").kind == kKind::kError);
    auto plain = MakeRoot("errors_plain");
    WriteFile(plain / "a.txt", "x\n");
    TR_ASSERT(t, GitRevision::ShowAndWait(plain / "a.txt", "HEAD").kind == kKind::kError);
    TR_ASSERT(t, !GitRevision::ChangedAndWait(plain, "HEAD", GitRevision::kWorkTree).isOk);
    TR_ASSERT(t, !GitRevision::ChangedAndWait(root, "-p", "HEAD").isOk);
    return kTR_Pass;
}

DLL_EXPORT int test_gitrevision_changed(ITesting *t) {
    auto root = MakeRoot("changed");
    TR_ASSERT(t, MakeHistory(root));
    auto changed = GitRevision::ChangedAndWait(root, "HEAD~1", "HEAD");
    TR_ASSERT(t, changed.isOk);
    TR_ASSERT(t, fs::equivalent(changed.topLevel, root));
    TR_ASSERT(t, changed.changes.size() == 4);
    auto a = Find(changed.changes, "a.txt");
    TR_ASSERT(t, (a != nullptr) && (a->change == kChange::kModified));
    auto b = Find(changed.changes, "b.txt");
    TR_ASSERT(t, (b != nullptr) && (b->change == kChange::kAdded));
    auto d = Find(changed.changes, "d.txt");
    TR_ASSERT(t, (d != nullptr) && (d->change == kChange::kRenamed) && (d->fromPath == "c.txt"));
    auto s = Find(changed.changes, "sub/s.txt");
    TR_ASSERT(t, (s != nullptr) && (s->change == kChange::kDeleted));
    // The same revision twice: nothing
    auto none = GitRevision::ChangedAndWait(root, "HEAD", "HEAD");
    TR_ASSERT(t, none.isOk && none.changes.empty());
    return kTR_Pass;
}

// Against the work tree: edits staged or not, new files not ignored; an ignored one is left out
DLL_EXPORT int test_gitrevision_changed_worktree(ITesting *t) {
    auto root = MakeRoot("worktree");
    TR_ASSERT(t, MakeHistory(root));
    WriteFile(root / "b.txt", "new\nand edited\n");
    WriteFile(root / "a.txt", "staged\n");
    TR_ASSERT(t, Git(root, "add a.txt"));
    WriteFile(root / "e.txt", "untracked\n");
    WriteFile(root / "build.log", "ignored\n");
    auto changed = GitRevision::ChangedAndWait(root, "HEAD", GitRevision::kWorkTree);
    TR_ASSERT(t, changed.isOk);
    TR_ASSERT(t, changed.changes.size() == 3);
    TR_ASSERT(t, Find(changed.changes, "a.txt") != nullptr);
    TR_ASSERT(t, Find(changed.changes, "b.txt") != nullptr);
    auto e = Find(changed.changes, "e.txt");
    TR_ASSERT(t, (e != nullptr) && (e->change == kChange::kUntracked));
    TR_ASSERT(t, Find(changed.changes, "build.log") == nullptr);
    // In path order
    for (size_t i = 1; i < changed.changes.size(); i++) {
        TR_ASSERT(t, changed.changes[i - 1].path < changed.changes[i].path);
    }
    // From the first commit: the second's changes and the work tree's together
    auto fromFirst = GitRevision::ChangedAndWait(root, "HEAD~1", GitRevision::kWorkTree);
    TR_ASSERT(t, fromFirst.isOk);
    TR_ASSERT(t, Find(fromFirst.changes, "sub/s.txt") != nullptr);
    TR_ASSERT(t, Find(fromFirst.changes, "e.txt") != nullptr);
    return kTR_Pass;
}

// Only what is under the root asked about - paths still from the top level
DLL_EXPORT int test_gitrevision_changed_subfolder(ITesting *t) {
    auto root = MakeRoot("subfolder");
    TR_ASSERT(t, MakeHistory(root));
    WriteFile(root / "sub" / "new.txt", "x\n");
    WriteFile(root / "outside.txt", "x\n");
    auto changed = GitRevision::ChangedAndWait(root / "sub", "HEAD~1", GitRevision::kWorkTree);
    TR_ASSERT(t, changed.isOk);
    TR_ASSERT(t, changed.changes.size() == 2);
    TR_ASSERT(t, Find(changed.changes, "sub/s.txt") != nullptr);
    TR_ASSERT(t, Find(changed.changes, "sub/new.txt") != nullptr);
    return kTR_Pass;
}

DLL_EXPORT int test_gitrevision_mergebase(ITesting *t) {
    auto root = MakeRoot("mergebase");
    TR_ASSERT(t, MakeHistory(root));
    TR_ASSERT(t, Git(root, "checkout -q -b topic"));
    WriteFile(root / "t.txt", "topic\n");
    TR_ASSERT(t, Git(root, "add t.txt") && Git(root, "commit -q -m topic"));
    TR_ASSERT(t, Git(root, "checkout -q main"));
    WriteFile(root / "m.txt", "main\n");
    TR_ASSERT(t, Git(root, "add m.txt") && Git(root, "commit -q -m main"));

    auto base = GitRevision::MergeBaseAndWait(root, "main", "topic");
    TR_ASSERT(t, base.size() == 40);
    // The branch point is the second commit - main's parent
    auto parent = GitRevision::MergeBaseAndWait(root, "main~1", "main~1");
    TR_ASSERT(t, base == parent);
    std::string error;
    TR_ASSERT(t, GitRevision::MergeBaseAndWait(root, "main", "nowhere", &error).empty());
    TR_ASSERT(t, !error.empty());
    return kTR_Pass;
}

// A revision's text as a buffer: split as a file is, read-only, nothing to save
DLL_EXPORT int test_gitrevision_readonlybuffer(ITesting *t) {
    auto buffer = TextBuffer::CreateReadOnlyFromText("one\r\ntwo\nthree");
    TR_ASSERT(t, buffer != nullptr);
    TR_ASSERT(t, buffer->IsReadOnly());
    TR_ASSERT(t, buffer->NumLines() == 3);
    TR_ASSERT(t, buffer->LineAt(0)->Buffer() == U"one");
    TR_ASSERT(t, buffer->LineAt(2)->Buffer() == U"three");
    TR_ASSERT(t, buffer->GetBufferState() == BufferBase::kBuffer_Loaded);
    // Empty text: one empty line, as an empty file
    auto empty = TextBuffer::CreateReadOnlyFromText("");
    TR_ASSERT(t, empty->NumLines() == 1);
    return kTR_Pass;
}

// The pieces together: the file at HEAD~1 as a buffer, against the file on disk - the hunks say what changed
DLL_EXPORT int test_gitrevision_diff_against_file(ITesting *t) {
    auto root = MakeRoot("diff");
    TR_ASSERT(t, MakeHistory(root));
    auto before = GitRevision::ShowAndWait(root / "a.txt", "HEAD~1");
    TR_ASSERT(t, before.kind == kKind::kText);
    auto base = TextBuffer::CreateReadOnlyFromText(before.text);
    auto now = TextBuffer::CreateFileReferenceBuffer();
    TR_ASSERT(t, now->Load(root / "a.txt"));
    auto hunks = LineDiff::Hunks(Hashes(*base), Hashes(*now));
    // 'two' -> 'TWO', 'four' added
    TR_ASSERT(t, hunks.size() == 2);
    TR_ASSERT(t, (hunks[0] == LineDiff::Hunk{1, 1, 1, 1}));
    TR_ASSERT(t, (hunks[1] == LineDiff::Hunk{3, 0, 3, 1}));
    return kTR_Pass;
}

// Log's format: fields by 0x1f, commits by 0x1e - a subject with anything else in it is whole
DLL_EXPORT int test_gitrevision_parselog(ITesting *t) {
    std::string log = "aaa\x1f" "a\x1f" "2026-12-28\x1f" "fix: a | b, \"quoted\" \x1e\n"
                      "bbb\x1f" "b\x1f" "2026-12-27\x1f" "\x1e\n"
                      "broken\x1f" "only two\x1e\n";
    auto commits = GitRevision::ParseLog(log);
    TR_ASSERT(t, commits.size() == 2);
    TR_ASSERT(t, (commits[0].sha == "aaa") && (commits[0].date == "2026-12-28"));
    TR_ASSERT(t, commits[0].subject == "fix: a | b, \"quoted\" ");
    TR_ASSERT(t, (commits[1].sha == "bbb") && commits[1].subject.empty());
    TR_ASSERT(t, GitRevision::ParseLog("").empty());
    return kTR_Pass;
}

// The commits that changed the file, newest first - through a rename; another file's commit not among them
DLL_EXPORT int test_gitrevision_log(ITesting *t) {
    auto root = MakeRoot("log");
    TR_ASSERT(t, MakeHistory(root));        // first: a.txt, c.txt; second: a.txt changed, c.txt -> d.txt
    WriteFile(root / "b.txt", "another file\n");
    TR_ASSERT(t, Git(root, "add b.txt") && Git(root, "commit -q -m third"));
    auto commits = GitRevision::LogAndWait(root / "a.txt", 15);
    TR_ASSERT(t, commits.size() == 2);
    TR_ASSERT(t, (commits[0].subject == "second") && (commits[1].subject == "first"));
    TR_ASSERT(t, commits[0].sha.size() == 40);
    auto renamed = GitRevision::LogAndWait(root / "d.txt", 15);
    TR_ASSERT(t, renamed.size() == 2);       // the rename, and where it began as c.txt
    TR_ASSERT(t, GitRevision::LogAndWait(root / "a.txt", 1).size() == 1);
    auto plain = MakeRoot("log_plain");
    WriteFile(plain / "x.txt", "x\n");
    std::string error;
    TR_ASSERT(t, GitRevision::LogAndWait(plain / "x.txt", 15, &error).empty() && !error.empty());
    return kTR_Pass;
}

// #117: the commits since a base - newest first, the base itself left out; a revision that reads as an option refused
DLL_EXPORT int test_gitrevision_range(ITesting *t) {
    auto root = MakeRoot("range");
    TR_ASSERT(t, MakeHistory(root));        // first, second
    WriteFile(root / "b.txt", "another file\n");
    TR_ASSERT(t, Git(root, "add b.txt") && Git(root, "commit -q -m third"));
    auto all = GitRevision::RangeAndWait(root, "HEAD~2", "HEAD", 100);
    TR_ASSERT(t, all.size() == 2);
    TR_ASSERT(t, (all[0].subject == "third") && (all[1].subject == "second"));
    TR_ASSERT(t, GitRevision::RangeAndWait(root, "HEAD~2", "HEAD", 1).size() == 1);
    TR_ASSERT(t, GitRevision::RangeAndWait(root, "HEAD", "HEAD", 100).empty());
    std::string error;
    TR_ASSERT(t, GitRevision::RangeAndWait(root, "--all", "HEAD", 100, &error).empty() && !error.empty());
    TR_ASSERT(t, GitRevision::RangeAndWait(root, "nosuchrev", "HEAD", 100, &error).empty() && !error.empty());
    return kTR_Pass;
}
