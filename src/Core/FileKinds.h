//
// FileKinds - what kind of file a path is, from a table (config.yml 'file_kinds:', docs/image-view.md §2.5), not code:
// the buffer it is read into, the view mode it opens in, the modes it allows. A file no kind lists is text (Text and
// Hex). An image kind is
//
//   file_kinds:
//     image: { extensions: [".png", ".jpg"], view: image, allow: [image, hex] }
//
// Text is refused for an image (§2.3): nothing ever runs an image through the text loader, so an edit and a save can't
// write mangled bytes over it.
//
// A graph kind (docs/graph-view.md, hitlist #72) is text drawn as a picture - an SVG: a text buffer, Graph by default,
// and Text always allowed (it is the file's own XML):
//
//   file_kinds:
//     graph: { extensions: [".svg"], view: graph, allow: [graph, text, hex] }
//
#ifndef GEDIT_FILEKINDS_H
#define GEDIT_FILEKINDS_H

#include <filesystem>
#include <string>
#include <vector>

#include "Core/BufferBase.h"
#include "Core/Config/ConfigNode.h"
#include "Core/DocumentViewMode.h"

namespace gedit {

    struct FileKind {
        BufferBase::kBufferKind bufferKind = BufferBase::kBufferKind::kText;
        DocumentViewMode defaultMode = DocumentViewMode::kText;
        std::vector<DocumentViewMode> allowedModes = {DocumentViewMode::kText, DocumentViewMode::kHex};

        bool Allows(DocumentViewMode mode) const;
    };

    class FileKinds {
    public:
        FileKinds() = default;

        // The table from its config section (the 'file_kinds' node); a kind that names no extension is left out
        static FileKinds FromConfig(const ConfigNode &section);
        // The running editor's (Config 'file_kinds')
        static FileKinds FromEditorConfig();

        // The kind of 'path' by its extension (any case); text when no kind lists it
        const FileKind &ForPath(const std::filesystem::path &path) const;

    private:
        struct Entry {
            std::vector<std::string> extensions;    // lower case, with the dot
            FileKind kind;
        };

        static FileKind ImageKind(const ConfigNode &node);
        static FileKind GraphKind(const ConfigNode &node);
        void AddKind(const ConfigNode &section, const std::string &name, FileKind (*makeKind)(const ConfigNode &));

    private:
        std::vector<Entry> entries;
        FileKind textKind;
    };

}

#endif //GEDIT_FILEKINDS_H
