//
// Reloading a file changed on disk (docs/usability-round.md §0b): an open document on a temp folder, the file rewritten
// behind it - as an agent or 'git checkout' would - and the folder monitor's flush stood in for by a direct call.
//
#include <testinterface.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <set>
#include <string>
#include <vector>

#include "Core/Config/Config.h"
#include "Core/Workspace.h"
#include "Core/ActionHelper.h"
#include "Core/Editor/DiskChangeNotice.h"

using namespace gedit;
namespace fs = std::filesystem;

extern "C" {
    DLL_EXPORT int test_reload(ITesting *t);
    DLL_EXPORT int test_reload_clean(ITesting *t);
    DLL_EXPORT int test_reload_keepsunchanged(ITesting *t);
    DLL_EXPORT int test_reload_undo(ITesting *t);
    DLL_EXPORT int test_reload_edges(ITesting *t);
    DLL_EXPORT int test_reload_shorter(ITesting *t);
    DLL_EXPORT int test_reload_dirty(ITesting *t);
    DLL_EXPORT int test_reload_ownsave(ITesting *t);
    DLL_EXPORT int test_reload_cleansave(ITesting *t);
    DLL_EXPORT int test_reload_autosave(ITesting *t);
    DLL_EXPORT int test_reload_otherfolder(ITesting *t);
    DLL_EXPORT int test_reload_undoclean(ITesting *t);
    DLL_EXPORT int test_reload_retypeclean(ITesting *t);
    DLL_EXPORT int test_reload_savedbaseline(ITesting *t);
    DLL_EXPORT int test_reload_gotoline(ITesting *t);
    DLL_EXPORT int test_reload_lines(ITesting *t);
    DLL_EXPORT int test_reload_notice(ITesting *t);
    DLL_EXPORT int test_reload_merge_apart(ITesting *t);
    DLL_EXPORT int test_reload_merge_undo(ITesting *t);
    DLL_EXPORT int test_reload_merge_cursor(ITesting *t);
    DLL_EXPORT int test_reload_merge_same(ITesting *t);
    DLL_EXPORT int test_reload_merge_conflict(ITesting *t);
    DLL_EXPORT int test_reload_merge_keepmine(ITesting *t);
    DLL_EXPORT int test_reload_merge_again(ITesting *t);
    DLL_EXPORT int test_reload_merge_resolved(ITesting *t);
    DLL_EXPORT int test_reload_merge_trimmed(ITesting *t);
    DLL_EXPORT int test_reload_merge_notice(ITesting *t);
}

namespace {
    fs::path MakeRoot(const std::string &name) {
        auto root = fs::canonical(fs::temp_directory_path()) / ("goatedit_reload_" + name);
        fs::remove_all(root);
        fs::create_directories(root);
        return root;
    }

    // Written as another program would, a second later by the clock - a rewrite within the same tick of the file
    // system's clock with the same size would otherwise look unchanged
    void WriteLines(const fs::path &path, const std::vector<std::string> &lines) {
        {
            std::ofstream file(path, std::ios::binary | std::ios::trunc);
            for (auto &line : lines) {
                file << line << "\n";
            }
        }
        static int numWrites = 0;
        numWrites++;
        fs::last_write_time(path, fs::file_time_type::clock::now() + std::chrono::seconds(numWrites));
    }

    std::vector<std::string> ReadBack(const fs::path &path) {
        std::vector<std::string> lines;
        std::ifstream file(path);
        std::string line;
        while (std::getline(file, line)) {
            lines.push_back(line);
        }
        return lines;
    }

    std::vector<std::string> BufferLines(const Document::Ref &document) {
        std::vector<std::string> lines;
        for (auto &line : document->Lines()) {
            lines.push_back(UnicodeHelper::utf32to8(line->Buffer()));
        }
        return lines;
    }

    // One open document on a file in its own folder
    struct Fixture {
        fs::path root;
        fs::path path;
        Workspace workspace;
        Workspace::Node::Ref node = nullptr;
        Document::Ref document = nullptr;

        Fixture(ITesting *t, const std::string &name, const std::vector<std::string> &lines) {
            Config::Instance()["main"].SetBool("threaded_syntaxparser", false);
            root = MakeRoot(name);
            path = root / "file.txt";
            WriteLines(path, lines);
            node = workspace.NewDocumentWithFileRef(path);
            TR_ASSERT(t, node != nullptr);
            TR_ASSERT(t, node->LoadData());
            document = node->GetDocument();
            document->OnViewInit(gedit::Rect(80, 20));
            if (!workspace.IsDocumentOpen(document)) {
                workspace.AddOpenDocument(document);
            }
        }

        // What the folder monitor's flush does for the file's folder
        void Flush() {
            workspace.CheckOpenDocumentsOnDisk({root}, false);
        }
    };

    std::vector<std::string> Numbered(int count, const std::string &prefix = "line ") {
        std::vector<std::string> lines;
        for (int i = 0; i < count; i++) {
            lines.push_back(prefix + std::to_string(i));
        }
        return lines;
    }
}

DLL_EXPORT int test_reload(ITesting *t) {
    return kTR_Pass;
}

DLL_EXPORT int test_reload_clean(ITesting *t) {
    Fixture fixture(t, "clean", {"one", "two", "three"});
    TR_ASSERT(t, !fixture.document->IsChangedOnDisk());

    WriteLines(fixture.path, {"one", "TWO", "three", "four"});
    TR_ASSERT(t, fixture.document->IsChangedOnDisk());
    fixture.Flush();
    TR_ASSERT(t, (BufferLines(fixture.document) == std::vector<std::string>{"one", "TWO", "three", "four"}));
    // In step with the file: nothing to save, nothing changed on disk any more
    TR_ASSERT(t, !fixture.document->IsModified());
    TR_ASSERT(t, !fixture.document->IsChangedOnDisk());
    TR_ASSERT(t, !fixture.document->HasConflictOnDisk());
    return kTR_Pass;
}

DLL_EXPORT int test_reload_keepsunchanged(ITesting *t) {
    // Only what differs is replaced: the lines before and after are the same objects, colours and all
    Fixture fixture(t, "keepsunchanged", Numbered(10));
    auto first = fixture.document->LineAt(0);
    auto last = fixture.document->LineAt(9);
    auto middle = fixture.document->LineAt(5);
    auto lines = Numbered(10);
    lines[5] = "changed";
    WriteLines(fixture.path, lines);
    fixture.Flush();
    TR_ASSERT(t, BufferLines(fixture.document) == lines);
    TR_ASSERT(t, fixture.document->LineAt(0) == first);
    TR_ASSERT(t, fixture.document->LineAt(9) == last);
    TR_ASSERT(t, fixture.document->LineAt(5) != middle);
    return kTR_Pass;
}

DLL_EXPORT int test_reload_undo(ITesting *t) {
    // A reload is one undo step: what another program wrote can be stepped back
    Fixture fixture(t, "undo", {"a", "b", "c"});
    WriteLines(fixture.path, {"a", "x", "y", "c"});
    fixture.Flush();
    TR_ASSERT(t, (BufferLines(fixture.document) == std::vector<std::string>{"a", "x", "y", "c"}));
    size_t idxActiveLine = 0;
    fixture.document->Undo(fixture.document->GetCursor(), idxActiveLine);
    TR_ASSERT(t, (BufferLines(fixture.document) == std::vector<std::string>{"a", "b", "c"}));
    return kTR_Pass;
}

DLL_EXPORT int test_reload_edges(ITesting *t) {
    // Lines only added, at the start and at the end; lines only removed; everything replaced; emptied
    struct Case {
        std::vector<std::string> before;
        std::vector<std::string> after;
    };
    std::vector<Case> cases = {
        {{"a", "b"}, {"new", "a", "b"}},
        {{"a", "b"}, {"a", "b", "new"}},
        {{"a", "b", "c"}, {"a", "c"}},
        {{"a", "b", "c"}, {"c"}},
        {{"a", "b", "c"}, {"a"}},
        {{"a", "b"}, {"x", "y", "z"}},
        {{"a", "b"}, {}},
        {{"a"}, {"a", "a", "a"}},
    };
    int idxCase = 0;
    for (auto &testCase : cases) {
        Fixture fixture(t, "edges" + std::to_string(idxCase++), testCase.before);
        WriteLines(fixture.path, testCase.after);
        fixture.Flush();
        // An empty file is one empty line, as a load gives it
        auto expected = testCase.after.empty() ? std::vector<std::string>{""} : testCase.after;
        TR_ASSERT(t, BufferLines(fixture.document) == expected);
    }
    return kTR_Pass;
}

DLL_EXPORT int test_reload_shorter(ITesting *t) {
    Fixture fixture(t, "shorter", Numbered(10, "a long line number "));
    fixture.document->SetCursorPosition(8, 15);
    WriteLines(fixture.path, {"x", "yy", "zzz"});
    fixture.Flush();
    TR_ASSERT(t, fixture.document->Lines().size() == 3);
    // On what is left: the last line, within it
    TR_ASSERT(t, fixture.document->GetLineCursor().idxActiveLine == 2);
    TR_ASSERT(t, fixture.document->GetCursor().position.x <= 3);
    return kTR_Pass;
}

DLL_EXPORT int test_reload_dirty(ITesting *t) {
    // Unsaved edits are never thrown away: kept, marked, and the file on disk isn't touched
    Fixture fixture(t, "dirty", {"one", "two"});
    fixture.document->ReplaceLineRange(0, 0, {U"my edit"});
    TR_ASSERT(t, fixture.document->IsModified());
    WriteLines(fixture.path, {"theirs"});
    fixture.Flush();
    TR_ASSERT(t, (BufferLines(fixture.document) == std::vector<std::string>{"my edit", "two"}));
    TR_ASSERT(t, fixture.document->HasConflictOnDisk());
    TR_ASSERT(t, (ReadBack(fixture.path) == std::vector<std::string>{"theirs"}));
    return kTR_Pass;
}

DLL_EXPORT int test_reload_ownsave(ITesting *t) {
    // Our own save is not a change on disk
    Fixture fixture(t, "ownsave", {"one"});
    fixture.document->ReplaceLineRange(0, 0, {U"saved"});
    TR_ASSERT(t, fixture.node->SaveData());
    TR_ASSERT(t, !fixture.document->IsChangedOnDisk());
    fixture.Flush();
    TR_ASSERT(t, (BufferLines(fixture.document) == std::vector<std::string>{"saved"}));
    TR_ASSERT(t, !fixture.document->HasConflictOnDisk());
    return kTR_Pass;
}

DLL_EXPORT int test_reload_cleansave(ITesting *t) {
    // A save of an unchanged buffer writes nothing - it mustn't take the rewritten file as ours, or it never reloads
    Fixture fixture(t, "cleansave", {"one"});
    WriteLines(fixture.path, {"theirs"});
    TR_ASSERT(t, fixture.node->SaveData());
    TR_ASSERT(t, fixture.document->IsChangedOnDisk());
    fixture.Flush();
    TR_ASSERT(t, (BufferLines(fixture.document) == std::vector<std::string>{"theirs"}));
    return kTR_Pass;
}

DLL_EXPORT int test_reload_autosave(ITesting *t) {
    // The autosave comes seconds after the last key: it must not write over a file rewritten meanwhile, even before
    // the folder monitor has said so
    Fixture fixture(t, "autosave", {"one"});
    fixture.document->ReplaceLineRange(0, 0, {U"my edit"});
    WriteLines(fixture.path, {"theirs"});
    TR_ASSERT(t, !fixture.node->AutoSaveData());
    TR_ASSERT(t, (ReadBack(fixture.path) == std::vector<std::string>{"theirs"}));
    TR_ASSERT(t, fixture.document->HasConflictOnDisk());
    TR_ASSERT(t, fixture.document->IsModified());

    // With nothing rewritten, the autosave saves as before
    Fixture other(t, "autosave_plain", {"one"});
    other.document->ReplaceLineRange(0, 0, {U"my edit"});
    TR_ASSERT(t, other.node->AutoSaveData());
    TR_ASSERT(t, (ReadBack(other.path) == std::vector<std::string>{"my edit"}));
    return kTR_Pass;
}

DLL_EXPORT int test_reload_otherfolder(ITesting *t) {
    // A flush for another folder leaves the document alone; lost events check every open document
    Fixture fixture(t, "otherfolder", {"one"});
    WriteLines(fixture.path, {"theirs"});
    fixture.workspace.CheckOpenDocumentsOnDisk({fixture.root / "elsewhere"}, false);
    TR_ASSERT(t, (BufferLines(fixture.document) == std::vector<std::string>{"one"}));
    fixture.workspace.CheckOpenDocumentsOnDisk({}, true);
    TR_ASSERT(t, (BufferLines(fixture.document) == std::vector<std::string>{"theirs"}));
    return kTR_Pass;
}

// An edit undone is no edit: the hash sweep after the edit finds the lines as loaded and the buffer is clean again
DLL_EXPORT int test_reload_undoclean(ITesting *t) {
    Fixture fixture(t, "undoclean", {"one", "two", "three"});
    TR_ASSERT(t, !fixture.document->IsModified());
    EditorAction indent;
    indent.action = kAction::kActionIndent;
    TR_ASSERT(t, fixture.document->OnAction(indent));
    TR_ASSERT(t, fixture.document->IsModified());
    EditorAction undo;
    undo.action = kAction::kActionUndo;
    TR_ASSERT(t, fixture.document->OnAction(undo));
    TR_ASSERT(t, (BufferLines(fixture.document) == std::vector<std::string>{"one", "two", "three"}));
    TR_ASSERT(t, !fixture.document->IsModified());
    return kTR_Pass;
}

// Not only undo: typing a character and deleting it again
DLL_EXPORT int test_reload_retypeclean(ITesting *t) {
    Fixture fixture(t, "retypeclean", {"one", "two", "three"});
    auto line = fixture.document->LineAt(1);
    line->Append(U'x');
    fixture.document->UpdateSyntaxForRegion(1, 1);
    TR_ASSERT(t, fixture.document->IsModified());
    line->Delete((int)line->Length() - 1);
    fixture.document->UpdateSyntaxForRegion(1, 1);
    TR_ASSERT(t, !fixture.document->IsModified());
    // A different text stays modified
    line->Append(U'y');
    fixture.document->UpdateSyntaxForRegion(1, 1);
    TR_ASSERT(t, fixture.document->IsModified());
    return kTR_Pass;
}

// A save moves the baseline: undoing past it is a change again
DLL_EXPORT int test_reload_savedbaseline(ITesting *t) {
    Fixture fixture(t, "savedbaseline", {"one", "two", "three"});
    EditorAction indent;
    indent.action = kAction::kActionIndent;
    TR_ASSERT(t, fixture.document->OnAction(indent));
    TR_ASSERT(t, fixture.node->SaveData());
    TR_ASSERT(t, !fixture.document->IsModified());
    EditorAction undo;
    undo.action = kAction::kActionUndo;
    TR_ASSERT(t, fixture.document->OnAction(undo));
    TR_ASSERT(t, fixture.document->IsModified());
    return kTR_Pass;
}

// '.goto <line>' (ActionHelper::GotoLine): counts from 1, lands on the first non-blank, past the end is the last line
DLL_EXPORT int test_reload_gotoline(ITesting *t) {
    Fixture fixture(t, "gotoline", {"one", "    two", "\tthree", "", "last"});
    auto &lineCursor = fixture.document->GetLineCursor();
    TR_ASSERT(t, ActionHelper::GotoLine(fixture.document, 2));
    TR_ASSERT(t, lineCursor.idxActiveLine == 1);
    TR_ASSERT(t, fixture.document->GetCursor().position.x == 4);
    TR_ASSERT(t, ActionHelper::GotoLine(fixture.document, 3));
    TR_ASSERT(t, lineCursor.idxActiveLine == 2);
    TR_ASSERT(t, fixture.document->GetCursor().position.x == 1);
    // An empty line: column 0
    TR_ASSERT(t, ActionHelper::GotoLine(fixture.document, 4));
    TR_ASSERT(t, fixture.document->GetCursor().position.x == 0);
    TR_ASSERT(t, ActionHelper::GotoLine(fixture.document, 999));
    TR_ASSERT(t, lineCursor.idxActiveLine == 4);
    TR_ASSERT(t, ActionHelper::GotoLine(fixture.document, 1));
    TR_ASSERT(t, lineCursor.idxActiveLine == 0);
    TR_ASSERT(t, !ActionHelper::GotoLine(fixture.document, 0));
    TR_ASSERT(t, !ActionHelper::GotoLine(nullptr, 1));
    return kTR_Pass;
}

// Which lines a reload changed, as the file is now - what the bar says after a silent reload (hitlist #85)
DLL_EXPORT int test_reload_lines(ITesting *t) {
    struct Case {
        std::vector<std::string> before;
        std::vector<std::string> after;
        size_t idxFirst;
        size_t idxLast;
    };
    std::vector<Case> cases = {
        {Numbered(10), {}, 5, 5},                               // one line in the middle (filled in below)
        {{"a", "b"}, {"a", "b", "new"}, 2, 2},                  // added at the end
        {{"a", "b"}, {"new", "a", "b"}, 0, 0},                  // added at the start
        {{"a", "b", "c"}, {"a", "c"}, 1, 1},                    // removed: said at the line after
        {{"a", "b"}, {"x", "y", "z"}, 0, 2},                    // all of it
        {{"a", "b", "c"}, {"a"}, 0, 0},                         // removed at the end: the last line there is
    };
    cases[0].after = Numbered(10);
    cases[0].after[5] = "changed";
    int idxCase = 0;
    for (auto &testCase : cases) {
        Fixture fixture(t, "lines" + std::to_string(idxCase++), testCase.before);
        WriteLines(fixture.path, testCase.after);
        fixture.Flush();
        auto lines = fixture.document->LastReloadedLines();
        TR_ASSERT(t, lines.has_value());
        TR_ASSERT(t, lines->first == testCase.idxFirst);
        TR_ASSERT(t, lines->second == testCase.idxLast);
    }
    return kTR_Pass;
}

DLL_EXPORT int test_reload_notice(ITesting *t) {
    using kKind = DiskChangeNotice::kKind;
    // The words: a conflict says what to do, and wins over a reload
    DiskChangeNotice::Lines lines = {39, 45};
    auto conflict = DiskChangeNotice::For(U"a.c", true, &lines);
    TR_ASSERT(t, conflict.kind == kKind::kConflict);
    TR_ASSERT(t, conflict.what.find(U"'a.c' changed on disk") != std::u32string::npos);
    TR_ASSERT(t, conflict.todo.find(U".rl!") != std::u32string::npos);
    TR_ASSERT(t, conflict.todo.find(U".s!") != std::u32string::npos);
    auto reloaded = DiskChangeNotice::For(U"a.c", false, &lines);
    TR_ASSERT(t, reloaded.kind == kKind::kReloaded);
    TR_ASSERT(t, reloaded.todo.find(U"lines 40-46") != std::u32string::npos);
    DiskChangeNotice::Lines one = {6, 6};
    TR_ASSERT(t, DiskChangeNotice::For(U"a.c", false, &one).todo.find(U"line 7 ") != std::u32string::npos);
    TR_ASSERT(t, DiskChangeNotice::For(U"a.c", false, nullptr).kind == kKind::kNone);

    // For the document it is about, while it lasts; a conflict on top of it, and back
    Fixture fixture(t, "notice", {"one"});
    Fixture other(t, "notice_other", {"two"});
    DiskChangeNotice notice;
    TR_ASSERT(t, notice.Current(fixture.document).kind == kKind::kNone);
    notice.NoteReloaded(fixture.document, {0, 0}, []() {});
    TR_ASSERT(t, notice.Current(fixture.document).kind == kKind::kReloaded);
    TR_ASSERT(t, notice.Current(other.document).kind == kKind::kNone);
    TR_ASSERT(t, notice.Current(nullptr).kind == kKind::kNone);
    fixture.document->SetConflictOnDisk(true);
    TR_ASSERT(t, notice.Current(fixture.document).kind == kKind::kConflict);
    fixture.document->SetConflictOnDisk(false);
    TR_ASSERT(t, notice.Current(fixture.document).kind == kKind::kReloaded);
    // A conflict needs no reload to be said
    other.document->SetConflictOnDisk(true);
    TR_ASSERT(t, notice.Current(other.document).kind == kKind::kConflict);
    return kTR_Pass;
}

// Way C (hitlist #85): unsaved edits and the file rewritten are merged - base = the file as last read / written

DLL_EXPORT int test_reload_merge_apart(ITesting *t) {
    // Yours on line 2, theirs on line 7: both kept, nothing to ask; the file isn't written, the edits stay unsaved
    Fixture fixture(t, "merge_apart", Numbered(10));
    fixture.document->ReplaceLineRange(2, 2, {U"mine 2"});
    auto theirs = Numbered(10);
    theirs[7] = "theirs 7";
    WriteLines(fixture.path, theirs);
    fixture.Flush();
    auto want = Numbered(10);
    want[2] = "mine 2";
    want[7] = "theirs 7";
    TR_ASSERT(t, BufferLines(fixture.document) == want);
    TR_ASSERT(t, !fixture.document->HasConflictOnDisk());
    TR_ASSERT(t, fixture.document->IsModified());
    TR_ASSERT(t, !fixture.document->IsChangedOnDisk());
    TR_ASSERT(t, ReadBack(fixture.path) == theirs);
    auto &merge = fixture.document->LastDiskMerge();
    TR_ASSERT(t, merge.taken.has_value() && (merge.taken->first == 7) && (merge.taken->second == 7));
    // The autosave goes on as before: the merged text
    TR_ASSERT(t, fixture.node->AutoSaveData());
    TR_ASSERT(t, ReadBack(fixture.path) == want);
    return kTR_Pass;
}

DLL_EXPORT int test_reload_merge_undo(ITesting *t) {
    // Their lines come in as one undo step - stepped back, yours are as they were
    Fixture fixture(t, "merge_undo", Numbered(10));
    fixture.document->ReplaceLineRange(5, 5, {U"mine 5"});
    auto mine = BufferLines(fixture.document);
    auto theirs = Numbered(10);
    theirs[0] = "theirs 0";
    theirs[9] = "theirs 9";
    WriteLines(fixture.path, theirs);
    fixture.Flush();
    TR_ASSERT(t, BufferLines(fixture.document)[0] == "theirs 0");
    TR_ASSERT(t, BufferLines(fixture.document)[9] == "theirs 9");
    size_t idxActiveLine = 0;
    fixture.document->Undo(fixture.document->GetCursor(), idxActiveLine);
    TR_ASSERT(t, BufferLines(fixture.document) == mine);
    return kTR_Pass;
}

DLL_EXPORT int test_reload_merge_cursor(ITesting *t) {
    // Lines added above the caret move it with its text - the line being typed on doesn't change under it
    Fixture fixture(t, "merge_cursor", Numbered(10));
    fixture.document->ReplaceLineRange(8, 8, {U"typing here"});
    fixture.document->SetCursorPosition(8, 4);
    // Built in one pass - an insert into a vector here trips trun's ASan (container-overflow, CLAUDE.md)
    std::vector<std::string> theirs = {"line 0", "new a", "new b", "new c"};
    for (auto &line : Numbered(10)) {
        if (line != "line 0") {
            theirs.push_back(line);
        }
    }
    WriteLines(fixture.path, theirs);
    fixture.Flush();
    auto idxLine = (size_t)fixture.document->GetLineCursor().idxActiveLine;
    TR_ASSERT(t, idxLine == 11);
    TR_ASSERT(t, BufferLines(fixture.document)[idxLine] == "typing here");
    TR_ASSERT(t, fixture.document->GetCursor().position.x == 4);
    return kTR_Pass;
}

DLL_EXPORT int test_reload_merge_same(ITesting *t) {
    // They wrote what you typed: no conflict, and the buffer is the file - clean
    Fixture fixture(t, "merge_same", Numbered(5));
    fixture.document->ReplaceLineRange(1, 1, {U"the same"});
    auto theirs = Numbered(5);
    theirs[1] = "the same";
    WriteLines(fixture.path, theirs);
    fixture.Flush();
    TR_ASSERT(t, !fixture.document->HasConflictOnDisk());
    TR_ASSERT(t, !fixture.document->IsModified());
    return kTR_Pass;
}

DLL_EXPORT int test_reload_merge_conflict(ITesting *t) {
    // Both changed line 3: yours kept there, theirs on line 8 taken; a conflict, the file not written - not even by
    // the autosave, though the stamp is the file's now
    Fixture fixture(t, "merge_conflict", Numbered(10));
    fixture.document->ReplaceLineRange(3, 3, {U"mine 3"});
    fixture.document->ReplaceLineRange(0, 0, {U"mine 0"});
    auto theirs = Numbered(10);
    theirs[3] = "theirs 3";
    theirs[8] = "theirs 8";
    WriteLines(fixture.path, theirs);
    fixture.Flush();
    auto lines = BufferLines(fixture.document);
    TR_ASSERT(t, lines[0] == "mine 0");
    TR_ASSERT(t, lines[3] == "mine 3");
    TR_ASSERT(t, lines[8] == "theirs 8");
    TR_ASSERT(t, fixture.document->HasConflictOnDisk());
    TR_ASSERT(t, fixture.document->NumDiskConflicts() == 1);
    auto &merge = fixture.document->LastDiskMerge();
    TR_ASSERT(t, (merge.conflicts.size() == 1) && (merge.conflicts[0].first == 3) && (merge.conflicts[0].second == 3));
    TR_ASSERT(t, !fixture.node->AutoSaveData());
    TR_ASSERT(t, ReadBack(fixture.path) == theirs);

    // Take theirs: line 3 is the file's, your line 0 stays - still unsaved, no longer in conflict
    TR_ASSERT(t, fixture.document->TakeTheirs());
    lines = BufferLines(fixture.document);
    TR_ASSERT(t, lines[0] == "mine 0");
    TR_ASSERT(t, lines[3] == "theirs 3");
    TR_ASSERT(t, lines[8] == "theirs 8");
    TR_ASSERT(t, !fixture.document->HasConflictOnDisk());
    TR_ASSERT(t, fixture.document->NumDiskConflicts() == 0);
    TR_ASSERT(t, fixture.document->IsModified());
    TR_ASSERT(t, !fixture.document->TakeTheirs());
    return kTR_Pass;
}

DLL_EXPORT int test_reload_merge_keepmine(ITesting *t) {
    // Keep yours: a save writes the merged text, yours where you both changed
    Fixture fixture(t, "merge_keepmine", Numbered(6));
    fixture.document->ReplaceLineRange(2, 2, {U"mine 2"});
    auto theirs = Numbered(6);
    theirs[2] = "theirs 2";
    theirs[5] = "theirs 5";
    WriteLines(fixture.path, theirs);
    fixture.Flush();
    TR_ASSERT(t, fixture.document->HasConflictOnDisk());
    TR_ASSERT(t, fixture.node->SaveData());
    TR_ASSERT(t, !fixture.document->HasConflictOnDisk());
    TR_ASSERT(t, fixture.document->NumDiskConflicts() == 0);
    auto want = Numbered(6);
    want[2] = "mine 2";
    want[5] = "theirs 5";
    TR_ASSERT(t, ReadBack(fixture.path) == want);
    return kTR_Pass;
}

DLL_EXPORT int test_reload_merge_again(ITesting *t) {
    // In conflict, the file rewritten once more elsewhere: merged again from the file as merged, the place kept
    // (moved with the lines added above it), and taking theirs then gives the newest file's lines there
    Fixture fixture(t, "merge_again", Numbered(10));
    fixture.document->ReplaceLineRange(4, 4, {U"mine 4"});
    auto theirs = Numbered(10);
    theirs[4] = "theirs 4";
    WriteLines(fixture.path, theirs);
    fixture.Flush();
    TR_ASSERT(t, fixture.document->NumDiskConflicts() == 1);

    std::vector<std::string> newer = {"top a", "top b"};
    for (auto &line : theirs) {
        newer.push_back(line);
    }
    theirs = newer;
    WriteLines(fixture.path, theirs);
    fixture.Flush();
    auto lines = BufferLines(fixture.document);
    TR_ASSERT(t, lines[0] == "top a");
    TR_ASSERT(t, lines[6] == "mine 4");
    TR_ASSERT(t, fixture.document->NumDiskConflicts() == 1);
    auto &merge = fixture.document->LastDiskMerge();
    TR_ASSERT(t, (merge.conflicts.size() == 1) && (merge.conflicts[0].first == 6));

    TR_ASSERT(t, fixture.document->TakeTheirs());
    TR_ASSERT(t, BufferLines(fixture.document) == theirs);
    // Nothing of yours left: the buffer is the file
    TR_ASSERT(t, !fixture.document->IsModified());
    return kTR_Pass;
}

DLL_EXPORT int test_reload_merge_resolved(ITesting *t) {
    // You make the place what they wrote: no longer in conflict, by the next merge
    Fixture fixture(t, "merge_resolved", Numbered(6));
    fixture.document->ReplaceLineRange(1, 1, {U"mine 1"});
    auto theirs = Numbered(6);
    theirs[1] = "theirs 1";
    WriteLines(fixture.path, theirs);
    fixture.Flush();
    TR_ASSERT(t, fixture.document->NumDiskConflicts() == 1);
    fixture.document->ReplaceLineRange(1, 1, {U"theirs 1"});
    fixture.document->ReplaceLineRange(5, 5, {U"mine 5"});
    theirs[3] = "theirs 3";
    WriteLines(fixture.path, theirs);
    fixture.Flush();
    TR_ASSERT(t, fixture.document->NumDiskConflicts() == 0);
    TR_ASSERT(t, !fixture.document->HasConflictOnDisk());
    return kTR_Pass;
}

DLL_EXPORT int test_reload_merge_trimmed(ITesting *t) {
    // An autosave mid-word wrote 'word' for the buffer's 'word ' (trailing blanks trimmed on save, hitlist #83); you
    // type on. The base is what was written, so theirs - who kept 'word' - didn't change that line: no conflict.
    Config::Instance()["main"].SetStr("trim_trailing_whitespace", "edited");
    Fixture fixture(t, "merge_trimmed", Numbered(6));
    fixture.document->ReplaceLineRange(2, 2, {U"word "});
    TR_ASSERT(t, fixture.node->SaveData());
    TR_ASSERT(t, ReadBack(fixture.path)[2] == "word");
    fixture.document->ReplaceLineRange(2, 2, {U"word more"});
    auto theirs = ReadBack(fixture.path);
    theirs[4] = "theirs 4";
    WriteLines(fixture.path, theirs);
    fixture.Flush();
    TR_ASSERT(t, !fixture.document->HasConflictOnDisk());
    auto lines = BufferLines(fixture.document);
    TR_ASSERT(t, lines[2] == "word more");
    TR_ASSERT(t, lines[4] == "theirs 4");
    return kTR_Pass;
}

DLL_EXPORT int test_reload_merge_notice(ITesting *t) {
    using kKind = DiskChangeNotice::kKind;
    // A merge that went through: said calmly, with their lines
    DiskChangeNotice::Lines lines = {11, 29};
    auto merged = DiskChangeNotice::For(U"a.c", false, &lines, nullptr, true);
    TR_ASSERT(t, merged.kind == kKind::kMerged);
    TR_ASSERT(t, merged.what.find(U"Merged 'a.c'") != std::u32string::npos);
    TR_ASSERT(t, merged.todo.find(U"lines 12-30 theirs") != std::u32string::npos);
    // One with places in conflict: the places, '.take theirs'; a conflict without places is way A's
    std::vector<DiskChangeNotice::Lines> places = {{39, 43}, {79, 79}};
    auto conflict = DiskChangeNotice::For(U"a.c", true, &lines, &places, true);
    TR_ASSERT(t, conflict.kind == kKind::kConflict);
    TR_ASSERT(t, conflict.what.find(U"lines 40-44, 80") != std::u32string::npos);
    TR_ASSERT(t, conflict.todo.find(U".take theirs") != std::u32string::npos);
    std::vector<DiskChangeNotice::Lines> none;
    TR_ASSERT(t, DiskChangeNotice::For(U"a.c", true, nullptr, &none).todo.find(U".take") == std::u32string::npos);
    std::vector<DiskChangeNotice::Lines> many = {{1, 1}, {5, 5}, {9, 9}, {20, 22}, {30, 30}};
    TR_ASSERT(t, DiskChangeNotice::For(U"a.c", true, nullptr, &many).what.find(U"and 2 more") != std::u32string::npos);
    return kTR_Pass;
}
