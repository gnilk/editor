//
// FileKinds - the file_kinds table
//
#include <algorithm>
#include <cctype>

#include "Core/Config/Config.h"
#include "FileKinds.h"

using namespace gedit;

static std::string ToLower(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char ch) {
        return (char)std::tolower(ch);
    });
    return text;
}

bool FileKind::Allows(DocumentViewMode mode) const {
    return std::find(allowedModes.begin(), allowedModes.end(), mode) != allowedModes.end();
}

FileKinds FileKinds::FromConfig(const ConfigNode &section) {
    FileKinds kinds;
    // The kinds this build knows; a new one is a name here and how its FileKind is made
    kinds.AddKind(section, "image", &FileKinds::ImageKind);
    kinds.AddKind(section, "graph", &FileKinds::GraphKind);
    return kinds;
}

void FileKinds::AddKind(const ConfigNode &section, const std::string &name, FileKind (*makeKind)(const ConfigNode &)) {
    if (!section.HasKey(name)) {
        return;
    }
    auto node = section.GetNode(name);
    Entry entry;
    for (auto &extension : node.GetSequenceOfStr("extensions")) {
        if (extension.empty()) {
            continue;
        }
        auto lower = ToLower(extension);
        entry.extensions.push_back((lower.front() == '.') ? lower : ("." + lower));
    }
    if (!entry.extensions.empty()) {
        entry.kind = makeKind(node);
        entries.push_back(entry);
    }
}

FileKinds FileKinds::FromEditorConfig() {
    return FromConfig(Config::Instance()["file_kinds"]);
}

// 'view' and 'allow' by their mode names; the default mode is always allowed, Text never is (§2.3)
FileKind FileKinds::ImageKind(const ConfigNode &node) {
    FileKind kind;
    kind.bufferKind = BufferBase::kBufferKind::kImage;
    kind.defaultMode = DocumentViewModeFromName(node.GetStr("view", "image"));
    if (kind.defaultMode == DocumentViewMode::kText) {
        kind.defaultMode = DocumentViewMode::kImage;
    }
    kind.allowedModes = {kind.defaultMode};
    auto allow = node.GetSequenceOfStr("allow");
    if (allow.empty()) {
        allow = {"image", "hex"};
    }
    for (auto &name : allow) {
        auto mode = DocumentViewModeFromName(name);
        if ((mode != DocumentViewMode::kText) && !kind.Allows(mode)) {
            kind.allowedModes.push_back(mode);
        }
    }
    return kind;
}

// A text buffer drawn as a picture: Graph by default, Text always allowed (the XML is the file), Hex unless 'allow' leaves
// it out
FileKind FileKinds::GraphKind(const ConfigNode &node) {
    FileKind kind;
    kind.bufferKind = BufferBase::kBufferKind::kText;
    kind.defaultMode = DocumentViewModeFromName(node.GetStr("view", "graph"));
    if (kind.defaultMode == DocumentViewMode::kImage) {
        kind.defaultMode = DocumentViewMode::kGraph;
    }
    kind.allowedModes = {kind.defaultMode};
    auto allow = node.GetSequenceOfStr("allow");
    if (allow.empty()) {
        allow = {"graph", "text", "hex"};
    }
    allow.push_back("text");
    for (auto &name : allow) {
        auto mode = DocumentViewModeFromName(name);
        if ((mode != DocumentViewMode::kImage) && !kind.Allows(mode)) {
            kind.allowedModes.push_back(mode);
        }
    }
    return kind;
}

const FileKind &FileKinds::ForPath(const std::filesystem::path &path) const {
    auto extension = ToLower(path.extension().string());
    if (extension.empty()) {
        return textKind;
    }
    for (auto &entry : entries) {
        if (std::find(entry.extensions.begin(), entry.extensions.end(), extension) != entry.extensions.end()) {
            return entry.kind;
        }
    }
    return textKind;
}
