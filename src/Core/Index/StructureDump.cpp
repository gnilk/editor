//
// See StructureDump.h
//

#include <algorithm>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>
#include <unordered_map>

#include "StructureDump.h"
#include "CPPStructureScanner.h"
#include "Core/Process.h"
#include "Core/UnicodeHelper.h"

using namespace gedit;
namespace fs = std::filesystem;

namespace {
    std::string ReadFile(const fs::path &path) {
        std::ifstream file(path, std::ios::binary);
        std::stringstream data;
        data << file.rdbuf();
        return data.str();
    }

    // A source file of a revision: its name, its blob, the blob's size
    struct RevisionBlob {
        std::string name;
        std::string object;
        size_t size = 0;
    };
    // Objects per 'git show' - well inside any command line limit (41 bytes each)
    constexpr size_t kBlobsPerShow = 256;

    bool ReadBlobs(const fs::path &folder, const std::string &revision, const std::vector<RevisionBlob> &blobs, size_t idxBegin,
                   size_t idxEnd, std::unordered_map<std::string, std::string> &texts, std::string &outError);

    std::string Utf8(const std::u32string &text) {
        return UnicodeHelper::utf32to8(text);
    }

    // 'git <arguments>' in 'folder', its stdout - false when it didn't run or failed
    bool RunGit(const fs::path &folder, std::vector<std::string> arguments, std::string &outText, std::string &outError) {
        arguments.insert(arguments.begin(), {"--no-optional-locks", "-C", folder.string()});
        auto out = std::make_shared<std::string>();
        auto err = std::make_shared<std::string>();
        auto process = Process::Create("git", arguments);
        process->SetOnStdOut([out](const std::string &data) {
            *out += data;
        });
        process->SetOnStdErr([err](const std::string &data) {
            *err += data;
        });
        auto result = process->Run();
        if (!result.IsSuccess()) {
            outError = !result.error.empty() ? result.error : *err;
            while (!outError.empty() && ((outError.back() == '\n') || (outError.back() == '\r'))) {
                outError.pop_back();
            }
            return false;
        }
        outText = std::move(*out);
        return true;
    }

    bool CollectWorkTree(const fs::path &root, const ExclusionRules::Ref &rules, std::vector<StructureDump::Source> &outSources) {
        if (fs::is_regular_file(root)) {
            outSources.push_back({root.filename().generic_string(), root, ReadFile(root)});
            return true;
        }
        // Canonical, so the rules (which compare against their canonical root) see the same spelling
        std::error_code error;
        auto canonicalRoot = fs::canonical(root, error);
        if (error) {
            canonicalRoot = root;
        }
        auto it = fs::recursive_directory_iterator(canonicalRoot, fs::directory_options::skip_permission_denied, error);
        for (; !error && (it != fs::recursive_directory_iterator()); it.increment(error)) {
            bool isDirectory = it->is_directory(error) && !it->is_symlink(error);
            if ((rules != nullptr) && !rules->IsIncluded(it->path(), isDirectory)) {
                if (isDirectory) {
                    it.disable_recursion_pending();
                }
                continue;
            }
            if (!isDirectory && it->is_regular_file(error) && StructureDump::IsSource(it->path())) {
                outSources.push_back({it->path().lexically_relative(canonicalRoot).generic_string(), it->path(), ReadFile(it->path())});
            }
        }
        return true;
    }

    // A revision's sources in a few git calls, not one per file: 'ls-tree -l' names each blob and its size, 'git show'
    // of many blobs writes them back to back, so the sizes split them. A batch that doesn't add up (it shouldn't) is
    // read a file at a time. (hitlist #73: one 'git show' per file was ~8 s of a ~9 s export.)
    bool CollectRevision(const fs::path &root, const std::string &revision, std::vector<StructureDump::Source> &outSources, std::string &outError) {
        bool isFile = fs::is_regular_file(root);
        auto folder = isFile ? root.parent_path() : root;
        auto pathSpec = isFile ? root.filename().string() : std::string(".");

        // '<mode> <type> <object> <size>\t<name>', NUL separated; names relative to 'folder' (git's cwd)
        std::string listing;
        if (!RunGit(folder, {"ls-tree", "-r", "-l", "-z", revision, "--", pathSpec}, listing, outError)) {
            return false;
        }
        std::vector<RevisionBlob> blobs;
        std::stringstream entries(listing);
        std::string entry;
        while (std::getline(entries, entry, '\0')) {
            auto idxTab = entry.find('\t');
            if (idxTab == std::string::npos) {
                continue;
            }
            std::stringstream fields(entry.substr(0, idxTab));
            std::string mode, type, object, size;
            fields >> mode >> type >> object >> size;
            auto name = entry.substr(idxTab + 1);
            if ((type != "blob") || !StructureDump::IsSource(name)) {
                continue;
            }
            blobs.push_back({name, object, static_cast<size_t>(std::strtoull(size.c_str(), nullptr, 10))});
        }

        std::unordered_map<std::string, std::string> texts;     // object -> its text
        for (size_t idxBegin = 0; idxBegin < blobs.size(); idxBegin += kBlobsPerShow) {
            auto idxEnd = std::min(blobs.size(), idxBegin + kBlobsPerShow);
            if (!ReadBlobs(folder, revision, blobs, idxBegin, idxEnd, texts, outError)) {
                return false;
            }
        }
        for (auto &blob : blobs) {
            outSources.push_back({blob.name, blob.name, texts[blob.object]});
        }
        return true;
    }

    // The blobs [idxBegin, idxEnd) into 'texts', each object once
    bool ReadBlobs(const fs::path &folder, const std::string &revision, const std::vector<RevisionBlob> &blobs, size_t idxBegin,
                   size_t idxEnd, std::unordered_map<std::string, std::string> &texts, std::string &outError) {
        std::vector<std::string> arguments = {"show", "--no-textconv"};
        std::vector<const RevisionBlob *> asked;
        size_t expected = 0;
        for (size_t i = idxBegin; i < idxEnd; i++) {
            auto &blob = blobs[i];
            if (texts.contains(blob.object) || std::any_of(asked.begin(), asked.end(), [&blob](const RevisionBlob *other) {
                    return other->object == blob.object;
                })) {
                continue;
            }
            asked.push_back(&blob);
            arguments.push_back(blob.object);
            expected += blob.size;
        }
        if (asked.empty()) {
            return true;
        }
        std::string all;
        if (RunGit(folder, arguments, all, outError) && (all.size() == expected)) {
            size_t offset = 0;
            for (auto blob : asked) {
                texts[blob->object] = all.substr(offset, blob->size);
                offset += blob->size;
            }
            return true;
        }
        // One at a time, as before
        for (auto blob : asked) {
            std::string text;
            if (!RunGit(folder, {"show", revision + ":./" + blob->name}, text, outError)) {
                return false;
            }
            texts[blob->object] = std::move(text);
        }
        return true;
    }

    // A JSON string, quotes included
    std::string Quoted(const std::string &text) {
        std::string out = "\"";
        for (unsigned char ch : text) {
            if (ch == '"') {
                out += "\\\"";
            } else if (ch == '\\') {
                out += "\\\\";
            } else if (ch == '\n') {
                out += "\\n";
            } else if (ch == '\t') {
                out += "\\t";
            } else if (ch < 0x20) {
                char escaped[8];
                snprintf(escaped, sizeof(escaped), "\\u%04x", ch);
                out += escaped;
            } else {
                out += static_cast<char>(ch);
            }
        }
        return out + "\"";
    }

    // One record: fields in the order they are added, a '{...}' line
    class Record {
    public:
        explicit Record(const char *kind) {
            text = "{\"kind\":" + Quoted(kind);
        }
        Record &Str(const char *key, const std::string &value) {
            text += std::string(",\"") + key + "\":" + Quoted(value);
            return *this;
        }
        // Left out when empty
        Record &OptStr(const char *key, const std::string &value) {
            return value.empty() ? *this : Str(key, value);
        }
        Record &Num(const char *key, size_t value) {
            text += std::string(",\"") + key + "\":" + std::to_string(value);
            return *this;
        }
        // Left out when zero
        Record &OptNum(const char *key, size_t value) {
            return (value == 0) ? *this : Num(key, value);
        }
        Record &Bool(const char *key, bool value) {
            text += std::string(",\"") + key + "\":" + (value ? "true" : "false");
            return *this;
        }
        Record &Null(const char *key) {
            text += std::string(",\"") + key + "\":null";
            return *this;
        }
        std::string Line() const {
            return text + "}\n";
        }
    private:
        std::string text;
    };
}

bool StructureDump::Collect(const fs::path &root, const std::string &revision, const ExclusionRules::Ref &rules,
                            std::vector<Source> &outSources, std::string &outError) {
    std::error_code error;
    if (!fs::exists(root, error)) {
        outError = "no such file or folder '" + root.string() + "'";
        return false;
    }
    bool isOk = revision.empty() ? CollectWorkTree(root, rules, outSources) : CollectRevision(root, revision, outSources, outError);
    std::sort(outSources.begin(), outSources.end(), [](const Source &a, const Source &b) {
        return a.name < b.name;
    });
    return isOk;
}

void StructureDump::Print(FILE *out, const std::vector<Source> &sources, const LangLineTokenizer &tokenizer) {
    CPPStructureScanner scanner(tokenizer);
    for (auto &source : sources) {
        auto structure = scanner.Scan(UnicodeHelper::utf8to32(source.text));
        fprintf(out, "== %s (%zu lines, %zu symbols, %zu edges)\n", source.path.string().c_str(), structure.numLines, structure.symbols.size(), structure.edges.size());
        for (auto &symbol : structure.symbols) {
            int depth = 0;
            for (auto idx = symbol.idxParent; idx >= 0; idx = structure.symbols[idx].idxParent) {
                depth++;
            }
            std::string extent = (symbol.endLine != symbol.beginLine) ? " " + std::to_string(symbol.beginLine + 1) + "-" + std::to_string(symbol.endLine + 1) : "";
            std::string type = symbol.type.empty() ? "" : "  : " + Utf8(symbol.type);
            fprintf(out, "  %5u %*s%-10s %s%s%s%s\n", symbol.line + 1, depth * 2, "", SymbolKindName(symbol.kind),
                    Utf8(symbol.qualifiedName).c_str(), type.c_str(), symbol.isDefinition ? "" : "  [decl]", extent.c_str());
        }
        for (auto &edge : structure.edges) {
            auto from = edge.fromName.empty() ? std::string("<file>") : Utf8(edge.fromName);
            std::string how = (edge.ownership != kOwnership::kNone) ? std::string("(") + OwnershipName(edge.ownership) + ")" : (edge.isSystemInclude ? "<sys>" : "");
            fprintf(out, "  %5u %s %s%s %s\n", edge.line + 1, from.c_str(), EdgeKindName(edge.kind), how.c_str(), Utf8(edge.toName).c_str());
        }
    }
}

void StructureDump::Export(FILE *out, const std::vector<Source> &sources, const LangLineTokenizer &tokenizer, const std::string &revision) {
    CPPStructureScanner scanner(tokenizer);
    fputs(ExportHeader(revision).c_str(), out);
    for (auto &source : sources) {
        fputs(ExportFile(source.name, scanner.Scan(UnicodeHelper::utf8to32(source.text))).c_str(), out);
    }
}

std::string StructureDump::ExportHeader(const std::string &revision) {
    Record header("export");
    header.Num("version", EXPORT_VERSION);
    if (revision.empty()) {
        header.Null("at");
    } else {
        header.Str("at", revision);
    }
    return header.Line();
}

// The file, its symbols in source order, then its edges in source order. Lines and columns are 1-based.
std::string StructureDump::ExportFile(const std::string &name, const FileStructure &structure) {
    std::string lines = Record("file").Str("file", name).Num("lines", structure.numLines)
        .Num("symbols", structure.symbols.size()).Num("edges", structure.edges.size())
        .OptNum("unclosed_braces", structure.numUnclosedBraces).OptNum("first_unclosed", structure.numUnclosedBraces ? structure.lineFirstUnclosed + 1 : 0)
        .OptNum("stray_close_braces", structure.numStrayCloseBraces).OptNum("first_stray_close", structure.numStrayCloseBraces ? structure.lineFirstStrayClose + 1 : 0)
        .Line();

    for (auto &symbol : structure.symbols) {
        auto parent = (symbol.idxParent >= 0) ? Utf8(structure.symbols[symbol.idxParent].qualifiedName) : std::string();
        lines += Record("symbol").Str("file", name).Str("symbol", SymbolKindName(symbol.kind)).Str("name", Utf8(symbol.qualifiedName))
            .OptStr("parent", parent).OptStr("type", Utf8(symbol.type)).Bool("def", symbol.isDefinition)
            .Num("line", symbol.line + 1).Num("col", symbol.column + 1).Num("begin", symbol.beginLine + 1).Num("end", symbol.endLine + 1)
            .Line();
    }
    for (auto &edge : structure.edges) {
        Record record("edge");
        record.Str("file", name).Str("edge", EdgeKindName(edge.kind)).OptStr("from", Utf8(edge.fromName)).Str("to", Utf8(edge.toName));
        if (edge.ownership != kOwnership::kNone) {
            record.Str("own", OwnershipName(edge.ownership));
        }
        if (edge.isSystemInclude) {
            record.Bool("sys", true);
        }
        lines += record.Num("line", edge.line + 1).Line();
    }
    return lines;
}

std::vector<fs::path> StructureDump::SourceFiles(const fs::path &root) {
    std::vector<fs::path> paths;
    if (fs::is_regular_file(root)) {
        paths.push_back(root);
    } else if (fs::is_directory(root)) {
        for (auto &entry : fs::recursive_directory_iterator(root, fs::directory_options::skip_permission_denied)) {
            if (entry.is_regular_file() && IsSource(entry.path())) {
                paths.push_back(entry.path());
            }
        }
        std::sort(paths.begin(), paths.end());
    }
    return paths;
}

bool StructureDump::IsSource(const fs::path &path) {
    auto ext = path.extension().string();
    return (ext == ".c") || (ext == ".cpp") || (ext == ".cc") || (ext == ".h") || (ext == ".hpp");
}
