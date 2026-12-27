//
// The structure of C/C++ files as text, in two forms over the same sources:
//
//  - Print:  for a person - one line per symbol (indented by nesting), then the edges. What 'goatedit --dump' and
//            'gedit-bench --dump' print.
//  - Export: for a tool - JSON lines, one fact per line (hitlist #74, the "X" of agentic-features.md Status). What the
//            shipped tools read (typegraph, structdiff - and typediff / graphdiff over it).
//            'goatedit --export' / 'gedit-bench --export'. Format in docs/index-export.md.
//
// The sources are the C/C++ files below a root (or the root itself, a file), from the work tree - '.gitignore' and
// 'workspace.exclude' honoured when rules are given - or from a git revision ('--at <rev>': the files git tracks there,
// their text from 'git show').
//

#ifndef GEDIT_STRUCTUREDUMP_H
#define GEDIT_STRUCTUREDUMP_H

#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

#include "Core/FileSystem/ExclusionRules.h"
#include "Core/Index/FileStructure.h"
#include "Core/Language/LangLineTokenizer.h"

namespace gedit {
    class StructureDump {
    public:
        struct Source {
            std::string name;               // relative to the root, '/' separated; a root that is a file: its file name
            std::filesystem::path path;     // where it was read - on disk, or 'name' for a revision
            std::string text;               // UTF-8
        };
    public:
        static constexpr int EXPORT_VERSION = 1;
    public:
        // The C/C++ files of 'root', sorted by name. 'revision' empty: the work tree, 'rules' (may be null) leave out
        // what they don't include. Otherwise the files git tracks below 'root' at 'revision'. False + 'outError' when
        // the root is missing or git fails.
        static bool Collect(const std::filesystem::path &root, const std::string &revision, const ExclusionRules::Ref &rules,
                            std::vector<Source> &outSources, std::string &outError);

        static void Print(FILE *out, const std::vector<Source> &sources, const LangLineTokenizer &tokenizer);
        // 'revision' goes in the header line, empty: the work tree
        static void Export(FILE *out, const std::vector<Source> &sources, const LangLineTokenizer &tokenizer, const std::string &revision);

        // The export's lines, each ending in '\n' - pure, for the tests
        static std::string ExportHeader(const std::string &revision);
        static std::string ExportFile(const std::string &name, const FileStructure &structure);

        // The work tree's C/C++ files below 'root' (or 'root' itself), sorted - every one, no rules (gedit-bench)
        static std::vector<std::filesystem::path> SourceFiles(const std::filesystem::path &root);
        static bool IsSource(const std::filesystem::path &path);
    };
}

#endif //GEDIT_STRUCTUREDUMP_H
