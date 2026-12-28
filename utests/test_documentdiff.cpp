//
// DocumentDiff (hitlist #68): an open document against a base revision - HEAD, the branch point, a revision - on a temp
// git repository: the base looked up, its rows, unsaved edits seen, a file new since the base, what fails.
//
#include <testinterface.h>

#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "Core/Diff/DocumentDiff.h"
#include "Core/Git/GitRevision.h"
#include "Core/Editor.h"
#include "Core/Process.h"

using namespace gedit;
namespace fs = std::filesystem;
using kState = DocumentDiff::kState;

extern "C" {
    DLL_EXPORT int test_documentdiff(ITesting *t);
    DLL_EXPORT int test_documentdiff_head(ITesting *t);
    DLL_EXPORT int test_documentdiff_unsaved(ITesting *t);
    DLL_EXPORT int test_documentdiff_revision(ITesting *t);
    DLL_EXPORT int test_documentdiff_branchpoint(ITesting *t);
    DLL_EXPORT int test_documentdiff_newfile(ITesting *t);
    DLL_EXPORT int test_documentdiff_failed(ITesting *t);
    DLL_EXPORT int test_documentdiff_context(ITesting *t);
    DLL_EXPORT int test_documentdiff_closed(ITesting *t);
}

namespace {
    fs::path MakeRoot(const std::string &name) {
        auto root = fs::canonical(fs::temp_directory_path()) / ("goatedit_documentdiff_" + name);
        fs::remove_all(root);
        fs::create_directories(root);
        return root;
    }

    void WriteFile(const fs::path &path, const std::string &text) {
        fs::create_directories(path.parent_path());
        std::ofstream file(path, std::ios::binary);
        file << text;
    }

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

    std::string Lines(int count, const std::string &prefix = "line ") {
        std::string text;
        for (int i = 0; i < count; i++) {
            text += prefix + std::to_string(i) + "\n";
        }
        return text;
    }

    // a.cpp committed twice: 30 lines, then line 5 changed
    bool MakeHistory(const fs::path &root) {
        WriteFile(root / "a.cpp", Lines(30));
        if (!Git(root, "init -q -b main") || !Git(root, "add -A") || !Git(root, "commit -q -m first")) {
            return false;
        }
        auto text = Lines(30);
        text.replace(text.find("line 5\n"), 7, "line five\n");
        WriteFile(root / "a.cpp", text);
        return Git(root, "commit -q -a -m second");
    }

    Document::Ref Open(const fs::path &path) {
        auto node = Editor::Instance().GetWorkspace()->NewDocumentWithFileRef(path);
        if ((node == nullptr) || !node->LoadData()) {
            return nullptr;
        }
        return node->GetDocument();
    }
}

DLL_EXPORT int test_documentdiff(ITesting *t) {
    return kTR_Pass;
}

// Against HEAD with nothing changed: ready, no hunks, everything folded
DLL_EXPORT int test_documentdiff_head(ITesting *t) {
    auto root = MakeRoot("head");
    TR_ASSERT(t, MakeHistory(root));
    auto document = Open(root / "a.cpp");
    TR_ASSERT(t, document != nullptr);
    auto diff = DocumentDiff::Create(document, "");
    TR_ASSERT(t, diff->Base() == "HEAD");
    diff->LoadAndWait();
    TR_ASSERT(t, diff->State() == kState::kReady);
    TR_ASSERT(t, diff->GetCounts().hunks == 0);
    TR_ASSERT(t, (diff->Rows().size() == 1) && (diff->Rows()[0].kind == DiffProjection::kKind::kFold));
    TR_ASSERT(t, diff->BaseBuffer() != nullptr);
    TR_ASSERT(t, diff->BaseBuffer()->IsReadOnly());
    return kTR_Pass;
}

// The buffer, not the file: an unsaved edit is in the diff
DLL_EXPORT int test_documentdiff_unsaved(ITesting *t) {
    auto root = MakeRoot("unsaved");
    TR_ASSERT(t, MakeHistory(root));
    auto document = Open(root / "a.cpp");
    auto diff = DocumentDiff::Create(document, "HEAD");
    diff->LoadAndWait();
    TR_ASSERT(t, diff->GetCounts().hunks == 0);
    document->GetTextBuffer()->Insert(10, U"a new line");
    auto counts = diff->GetCounts();
    TR_ASSERT(t, (counts.hunks == 1) && (counts.added == 1) && (counts.removed == 0));
    // The file on disk is as it was
    TR_ASSERT(t, Git(root, "diff --quiet"));
    return kTR_Pass;
}

DLL_EXPORT int test_documentdiff_revision(ITesting *t) {
    auto root = MakeRoot("revision");
    TR_ASSERT(t, MakeHistory(root));
    auto document = Open(root / "a.cpp");
    auto diff = DocumentDiff::Create(document, "HEAD~1");
    diff->LoadAndWait();
    TR_ASSERT(t, diff->State() == kState::kReady);
    TR_ASSERT(t, diff->Label() == "HEAD~1");
    auto counts = diff->GetCounts();
    TR_ASSERT(t, (counts.hunks == 1) && (counts.changed == 1));
    // The changed row pairs base line 5 with current line 5
    bool isFound = false;
    for (auto &row : diff->Rows()) {
        if (row.IsChange()) {
            TR_ASSERT(t, (row.baseLine == 5) && (row.currentLine == 5));
            isFound = true;
        }
    }
    TR_ASSERT(t, isFound);
    return kTR_Pass;
}

// bp: where this branch left main - a commit on the branch and one on main after it; only the branch's own change shows
DLL_EXPORT int test_documentdiff_branchpoint(ITesting *t) {
    auto root = MakeRoot("branchpoint");
    TR_ASSERT(t, MakeHistory(root));
    TR_ASSERT(t, Git(root, "checkout -q -b topic"));
    auto text = Lines(30);
    text.replace(text.find("line 5\n"), 7, "line five\n");
    text.replace(text.find("line 20\n"), 8, "line twenty\n");
    WriteFile(root / "a.cpp", text);
    TR_ASSERT(t, Git(root, "commit -q -a -m topic"));
    TR_ASSERT(t, GitRevision::DefaultBranchAndWait(root, "") == "main");
    auto document = Open(root / "a.cpp");
    auto diff = DocumentDiff::Create(document, DocumentDiff::kBranchPoint);
    diff->LoadAndWait();
    TR_ASSERT(t, diff->State() == kState::kReady);
    TR_ASSERT(t, diff->Label().find("branch point: main ") == 0);
    auto counts = diff->GetCounts();
    TR_ASSERT(t, (counts.hunks == 1) && (counts.changed == 1));
    // A branch named in the settings wins; one that isn't there: no branch point
    TR_ASSERT(t, GitRevision::DefaultBranchAndWait(root, "topic") == "topic");
    TR_ASSERT(t, GitRevision::DefaultBranchAndWait(root, "nowhere").empty());
    return kTR_Pass;
}

// A file the base doesn't have: every line added
DLL_EXPORT int test_documentdiff_newfile(ITesting *t) {
    auto root = MakeRoot("newfile");
    TR_ASSERT(t, MakeHistory(root));
    WriteFile(root / "b.cpp", Lines(4));
    auto diff = DocumentDiff::Create(Open(root / "b.cpp"), "HEAD");
    diff->LoadAndWait();
    TR_ASSERT(t, (diff->State() == kState::kReady) && diff->IsMissing());
    auto counts = diff->GetCounts();
    TR_ASSERT(t, (counts.added == 4) && (counts.removed == 0) && (counts.hunks == 1));
    return kTR_Pass;
}

DLL_EXPORT int test_documentdiff_failed(ITesting *t) {
    auto root = MakeRoot("failed");
    TR_ASSERT(t, MakeHistory(root));
    auto document = Open(root / "a.cpp");
    auto diff = DocumentDiff::Create(document, "no-such-revision");
    diff->LoadAndWait();
    TR_ASSERT(t, (diff->State() == kState::kFailed) && !diff->Problem().empty());
    TR_ASSERT(t, diff->Rows().empty());
    auto plain = MakeRoot("failed_plain");
    WriteFile(plain / "x.txt", "x\n");
    auto outside = DocumentDiff::Create(Open(plain / "x.txt"), "HEAD");
    outside->LoadAndWait();
    TR_ASSERT(t, outside->State() == kState::kFailed);
    return kTR_Pass;
}

DLL_EXPORT int test_documentdiff_context(ITesting *t) {
    auto document = Open([] {
        auto root = MakeRoot("context");
        WriteFile(root / "c.txt", Lines(50));
        return root / "c.txt";
    }());
    auto diff = DocumentDiff::Create(document, "HEAD");
    auto base = Lines(50);
    base.replace(base.find("line 25\n"), 8, "line 25 was\n");
    diff->SetBaseText("given", base);
    TR_ASSERT(t, diff->Rows().size() == 9);          // F22 ===~=== F21
    diff->SetContext(DiffProjection::kAllLines);
    TR_ASSERT(t, diff->Rows().size() == 50);
    return kTR_Pass;
}

// A file closed in the diff view opens as text the next time, against HEAD (the user, 12-28: it came back as a diff)
DLL_EXPORT int test_documentdiff_closed(ITesting *t) {
    auto root = MakeRoot("closed");
    TR_ASSERT(t, MakeHistory(root));
    auto &editor = Editor::Instance();
    auto document = Open(root / "a.cpp");
    TR_ASSERT(t, document != nullptr);
    editor.GetWorkspace()->AddOpenDocument(document);
    document->SetDiffBase("HEAD~1");
    document->SetViewMode(DocumentViewMode::kDiff);
    TR_ASSERT(t, editor.CloseDocument(document));
    TR_ASSERT(t, document->GetViewMode() == DocumentViewMode::kText);
    TR_ASSERT(t, document->GetDiffBase() == "HEAD");
    return kTR_Pass;
}
