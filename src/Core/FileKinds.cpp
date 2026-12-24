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
    // One kind with a buffer of its own today; a new one is a name here and its buffer
    if (section.HasKey("image")) {
        auto node = section.GetNode("image");
        Entry entry;
        for (auto &extension : node.GetSequenceOfStr("extensions")) {
            if (extension.empty()) {
                continue;
            }
            auto lower = ToLower(extension);
            entry.extensions.push_back((lower.front() == '.') ? lower : ("." + lower));
        }
        if (!entry.extensions.empty()) {
            entry.kind = ImageKind(node);
            kinds.entries.push_back(entry);
        }
    }
    return kinds;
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
