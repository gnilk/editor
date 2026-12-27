//
// StructureDump (hitlist #74, docs/index-export.md): the export's JSON lines from a scanned file, and the sources it
// reads - the work tree with the exclusion rules, a git revision.
//
#include <testinterface.h>
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "Core/Editor.h"
#include "Core/Process.h"
#include "Core/UnicodeHelper.h"
#include "Core/FileSystem/ExclusionRules.h"
#include "Core/Index/CPPStructureScanner.h"
#include "Core/Index/StructureDump.h"

using namespace gedit;
namespace fs = std::filesystem;

extern "C" {
    DLL_EXPORT int test_structuredump(ITesting *t);
    DLL_EXPORT int test_structuredump_header(ITesting *t);
    DLL_EXPORT int test_structuredump_records(ITesting *t);
    DLL_EXPORT int test_structuredump_escaped(ITesting *t);
    DLL_EXPORT int test_structuredump_worktree(ITesting *t);
    DLL_EXPORT int test_structuredump_worktree_file(ITesting *t);
    DLL_EXPORT int test_structuredump_revision(ITesting *t);
    DLL_EXPORT int test_structuredump_revision_many(ITesting *t);
    DLL_EXPORT int test_structuredump_revision_bad(ITesting *t);
    DLL_EXPORT int test_structuredump_missing(ITesting *t);
}

namespace {
    FileStructure ScanCPP(const std::string &text) {
        CPPStructureScanner scanner(Editor::Instance().GetLanguageForExtension(".cpp")->Tokenizer());
        return scanner.Scan(UnicodeHelper::utf8to32(text));
    }

    std::vector<std::string> Lines(const std::string &text) {
        std::vector<std::string> lines;
        size_t start = 0;
        while (start < text.size()) {
            auto end = text.find('\n', start);
            lines.push_back(text.substr(start, end - start));
            start = end + 1;
        }
        return lines;
    }

    bool Contains(const std::vector<std::string> &lines, const std::string &line) {
        return std::find(lines.begin(), lines.end(), line) != lines.end();
    }

    fs::path MakeRoot(const std::string &name) {
        auto root = fs::canonical(fs::temp_directory_path()) / ("goatedit_structuredump_" + name);
        fs::remove_all(root);
        fs::create_directories(root);
        return root;
    }

    void WriteFile(const fs::path &path, const std::string &text) {
        fs::create_directories(path.parent_path());
        std::ofstream file(path, std::ios::binary);
        file << text;
    }

    bool Git(const fs::path &root, std::vector<std::string> arguments) {
        std::vector<std::string> argv = {"-C", root.string(), "-c", "user.name=test", "-c", "user.email=test@test",
                                         "-c", "commit.gpgsign=false"};
        argv.insert(argv.end(), arguments.begin(), arguments.end());
        return Process::Create("git", argv)->Run().IsSuccess();
    }

    std::vector<std::string> Names(const std::vector<StructureDump::Source> &sources) {
        std::vector<std::string> names;
        for (auto &source : sources) {
            names.push_back(source.name);
        }
        return names;
    }
}

DLL_EXPORT int test_structuredump(ITesting *t) {
    return kTR_Pass;
}

// The first line says the format's version and what was read
DLL_EXPORT int test_structuredump_header(ITesting *t) {
    TR_ASSERT(t, StructureDump::ExportHeader("") == "{\"kind\":\"export\",\"version\":1,\"at\":null}\n");
    TR_ASSERT(t, StructureDump::ExportHeader("main~2") == "{\"kind\":\"export\",\"version\":1,\"at\":\"main~2\"}\n");
    return kTR_Pass;
}

// One fact per line, 1-based lines and columns: the file, then its symbols (parent and type by name), then its edges -
// an include has no 'from', ownership and '<...>' only where they apply
DLL_EXPORT int test_structuredump_records(ITesting *t) {
    auto structure = ScanCPP("#include <memory>\n"
                             "namespace app {\n"
                             "    class Panel : public View {\n"
                             "        std::unique_ptr<Tab> tab;\n"
                             "    };\n"
                             "}\n");
    auto lines = Lines(StructureDump::ExportFile("src/Panel.h", structure));
    TR_ASSERT(t, lines.size() == 1 + structure.symbols.size() + structure.edges.size());
    TR_ASSERT(t, lines[0] == "{\"kind\":\"file\",\"file\":\"src/Panel.h\",\"lines\":6,\"symbols\":3,\"edges\":3}");
    TR_ASSERT(t, Contains(lines, "{\"kind\":\"symbol\",\"file\":\"src/Panel.h\",\"symbol\":\"namespace\",\"name\":\"app\",\"def\":true,\"line\":2,\"col\":11,\"begin\":2,\"end\":6}"));
    TR_ASSERT(t, Contains(lines, "{\"kind\":\"symbol\",\"file\":\"src/Panel.h\",\"symbol\":\"class\",\"name\":\"app::Panel\",\"parent\":\"app\",\"def\":true,\"line\":3,\"col\":11,\"begin\":3,\"end\":5}"));
    TR_ASSERT(t, Contains(lines, "{\"kind\":\"symbol\",\"file\":\"src/Panel.h\",\"symbol\":\"member\",\"name\":\"app::Panel::tab\",\"parent\":\"app::Panel\",\"type\":\"std::unique_ptr<Tab>\",\"def\":true,\"line\":4,\"col\":30,\"begin\":4,\"end\":4}"));
    TR_ASSERT(t, Contains(lines, "{\"kind\":\"edge\",\"file\":\"src/Panel.h\",\"edge\":\"includes\",\"to\":\"memory\",\"sys\":true,\"line\":1}"));
    TR_ASSERT(t, Contains(lines, "{\"kind\":\"edge\",\"file\":\"src/Panel.h\",\"edge\":\"inherits\",\"from\":\"app::Panel\",\"to\":\"View\",\"line\":3}"));
    TR_ASSERT(t, Contains(lines, "{\"kind\":\"edge\",\"file\":\"src/Panel.h\",\"edge\":\"holds\",\"from\":\"app::Panel\",\"to\":\"Tab\",\"own\":\"owns\",\"line\":4}"));
    return kTR_Pass;
}

// What JSON can't hold as is gets escaped; braces that don't balance are said
DLL_EXPORT int test_structuredump_escaped(ITesting *t) {
    auto lines = Lines(StructureDump::ExportFile("a\"b\\c\td.h", ScanCPP("class A {\n")));
    TR_ASSERT(t, lines[0].find("\"file\":\"a\\\"b\\\\c\\td.h\"") != std::string::npos);
    TR_ASSERT(t, lines[0].find("\"unclosed_braces\":1,\"first_unclosed\":1") != std::string::npos);
    return kTR_Pass;
}

// The work tree: C/C++ files only, sorted by their name below the root; what the rules ignore is left out (and not
// walked into), and without rules everything is read
DLL_EXPORT int test_structuredump_worktree(ITesting *t) {
    auto root = MakeRoot("worktree");
    WriteFile(root / ".gitignore", "build/\n*.gen.h\n");
    WriteFile(root / "z.h", "class Z {};\n");
    WriteFile(root / "sub/b.cpp", "void b() {}\n");
    WriteFile(root / "a.c", "int a;\n");
    WriteFile(root / "notes.txt", "class Not {};\n");
    WriteFile(root / "build/out.cpp", "class Out {};\n");
    WriteFile(root / "x.gen.h", "class Gen {};\n");

    std::vector<StructureDump::Source> sources;
    std::string error;
    auto rules = ExclusionRules::Create(root, {".git"}, true);
    TR_ASSERT(t, StructureDump::Collect(root, "", rules, sources, error));
    TR_ASSERT(t, Names(sources) == std::vector<std::string>({"a.c", "sub/b.cpp", "z.h"}));
    TR_ASSERT(t, sources[2].text == "class Z {};\n");

    sources.clear();
    TR_ASSERT(t, StructureDump::Collect(root, "", nullptr, sources, error));
    TR_ASSERT(t, Names(sources) == std::vector<std::string>({"a.c", "build/out.cpp", "sub/b.cpp", "x.gen.h", "z.h"}));
    fs::remove_all(root);
    return kTR_Pass;
}

// A root that is a file: that file, named by its file name
DLL_EXPORT int test_structuredump_worktree_file(ITesting *t) {
    auto root = MakeRoot("worktree_file");
    WriteFile(root / "sub/one.h", "class One {};\n");
    std::vector<StructureDump::Source> sources;
    std::string error;
    TR_ASSERT(t, StructureDump::Collect(root / "sub/one.h", "", nullptr, sources, error));
    TR_ASSERT(t, Names(sources) == std::vector<std::string>({"one.h"}));
    fs::remove_all(root);
    return kTR_Pass;
}

// '--at <rev>': the files git tracks below the root at that revision, as they were there - not the work tree's edits,
// not its untracked files. The names are relative to the root, also when the root is a folder inside the repository
DLL_EXPORT int test_structuredump_revision(ITesting *t) {
    auto root = MakeRoot("revision");
    WriteFile(root / "lib/a.h", "class Before {};\n");
    WriteFile(root / "lib/deep/b.cpp", "void b() {}\n");
    WriteFile(root / "other.h", "class Other {};\n");
    TR_ASSERT(t, Git(root, {"init", "-q"}));
    TR_ASSERT(t, Git(root, {"add", "."}));
    TR_ASSERT(t, Git(root, {"commit", "-q", "-m", "first"}));
    WriteFile(root / "lib/a.h", "class After {};\n");
    WriteFile(root / "lib/new.h", "class New {};\n");

    std::vector<StructureDump::Source> sources;
    std::string error;
    TR_ASSERT(t, StructureDump::Collect(root / "lib", "HEAD", nullptr, sources, error));
    TR_ASSERT(t, Names(sources) == std::vector<std::string>({"a.h", "deep/b.cpp"}));
    TR_ASSERT(t, sources[0].text == "class Before {};\n");

    sources.clear();
    TR_ASSERT(t, StructureDump::Collect(root / "lib/a.h", "HEAD", nullptr, sources, error));
    TR_ASSERT(t, Names(sources) == std::vector<std::string>({"a.h"}));
    TR_ASSERT(t, sources[0].text == "class Before {};\n");
    fs::remove_all(root);
    return kTR_Pass;
}

// A revision's files are read a batch of blobs at a time and split by their sizes (#73): more files than one batch, files
// with the same text (one blob), an empty file and a name git would quote - each file gets exactly its own text
DLL_EXPORT int test_structuredump_revision_many(ITesting *t) {
    auto root = MakeRoot("revision_many");
    const int count = 300;
    for (int i = 0; i < count; i++) {
        auto text = (i % 3 == 0) ? std::string("class Same {};\n") : "class C" + std::to_string(i) + " {};\n";
        WriteFile(root / ("f" + std::to_string(1000 + i) + ".h"), text);
    }
    WriteFile(root / "empty.h", "");
    WriteFile(root / "with space \xc3\xa5.h", "class Odd {};\n");
    TR_ASSERT(t, Git(root, {"init", "-q"}));
    TR_ASSERT(t, Git(root, {"add", "."}));
    TR_ASSERT(t, Git(root, {"commit", "-q", "-m", "first"}));
    WriteFile(root / "f1001.h", "class Edited {};\n");

    std::vector<StructureDump::Source> sources;
    std::string error;
    TR_ASSERT(t, StructureDump::Collect(root, "HEAD", nullptr, sources, error));
    TR_ASSERT(t, sources.size() == count + 2);
    for (auto &source : sources) {
        if (source.name == "empty.h") {
            TR_ASSERT(t, source.text.empty());
        } else if (source.name == "with space \xc3\xa5.h") {
            TR_ASSERT(t, source.text == "class Odd {};\n");
        } else {
            int i = std::stoi(source.name.substr(1, 4)) - 1000;
            auto expected = (i % 3 == 0) ? std::string("class Same {};\n") : "class C" + std::to_string(i) + " {};\n";
            TR_ASSERT(t, source.text == expected);
        }
    }
    fs::remove_all(root);
    return kTR_Pass;
}

// A revision git doesn't know: false, and git's reason
DLL_EXPORT int test_structuredump_revision_bad(ITesting *t) {
    auto root = MakeRoot("revision_bad");
    WriteFile(root / "a.h", "class A {};\n");
    TR_ASSERT(t, Git(root, {"init", "-q"}));
    std::vector<StructureDump::Source> sources;
    std::string error;
    TR_ASSERT(t, !StructureDump::Collect(root, "no-such-revision", nullptr, sources, error));
    TR_ASSERT(t, !error.empty());
    fs::remove_all(root);
    return kTR_Pass;
}

DLL_EXPORT int test_structuredump_missing(ITesting *t) {
    std::vector<StructureDump::Source> sources;
    std::string error;
    TR_ASSERT(t, !StructureDump::Collect(fs::temp_directory_path() / "goatedit_structuredump_nothing_here", "", nullptr, sources, error));
    TR_ASSERT(t, error.find("no such file or folder") != std::string::npos);
    return kTR_Pass;
}
