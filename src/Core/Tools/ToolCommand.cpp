//
// See ToolCommand.h
//

#include <algorithm>
#include <sstream>

#include "ToolCommand.h"
#include "Core/Platform.h"

using namespace gedit;
namespace fs = std::filesystem;

std::vector<fs::path> ToolCommand::Folders(const AssetLoaderBase &assetLoader) {
    auto folders = assetLoader.ResolveExistingDirectories("Tools", AssetLoaderBase::kLocationType::kSystem);
    auto userFolders = assetLoader.ResolveExistingDirectories("tools", AssetLoaderBase::kLocationType::kUser);
    folders.insert(folders.end(), userFolders.rbegin(), userFolders.rend());
    return folders;
}

fs::path ToolCommand::Find(const std::vector<fs::path> &folders, const std::string &name) {
    // '\\' is a separator on Windows
    if (name.empty() || (name.find_first_of("/\\") != std::string::npos) || (name == "..") || (name == ".")) {
        return {};
    }
    for (auto it = folders.rbegin(); it != folders.rend(); ++it) {
        std::error_code ec;
        auto candidate = *it / name;
        if (fs::is_regular_file(candidate, ec)) {
            return candidate;
        }
    }
    return {};
}

ToolCommand::Command ToolCommand::ForFile(const fs::path &toolFile, const std::vector<std::string> &arguments) {
    Command command;
    if (toolFile.extension() == ".py") {
        auto python = Platform::PythonCommand();
        command.program = python.front();
        command.arguments.assign(python.begin() + 1, python.end());
        command.arguments.push_back(toolFile.string());
    } else {
        command.program = toolFile.string();
    }
    command.arguments.insert(command.arguments.end(), arguments.begin(), arguments.end());
    return command;
}

std::vector<std::string> ToolCommand::SplitOnSpaces(const std::string &text) {
    std::vector<std::string> words;
    std::istringstream in(text);
    std::string word;
    while (in >> word) {
        words.push_back(word);
    }
    return words;
}

std::vector<std::string> ToolCommand::FillArguments(const std::vector<std::string> &command, const Values &values) {
    std::vector<std::string> arguments;
    for (size_t i = 1; i < command.size(); i++) {
        auto filled = Fill(command[i], values);
        if (!filled.empty()) {
            arguments.push_back(filled);
        }
    }
    return arguments;
}

std::string ToolCommand::Fill(const std::string &text, const Values &values) {
    std::string result;
    size_t pos = 0;
    while (pos < text.size()) {
        auto brace = text.find('{', pos);
        if (brace == std::string::npos) {
            result += text.substr(pos);
            break;
        }
        result += text.substr(pos, brace - pos);
        if ((brace + 1 < text.size()) && (text[brace + 1] == '{')) {
            result += '{';
            pos = brace + 2;
            continue;
        }
        auto placeholder = PlaceholderAt(text, brace);
        if (!placeholder.has_value()) {
            result += '{';
            pos = brace + 1;
            continue;
        }
        auto it = values.find(placeholder->first);
        result += (it != values.end()) ? it->second : "";
        pos = brace + placeholder->second;
    }
    return result;
}

std::optional<std::string> ToolCommand::UnknownPlaceholder(const std::string &text, const std::function<bool(const std::string &)> &isKnown) {
    for (size_t pos = text.find('{'); pos != std::string::npos; pos = text.find('{', pos + 1)) {
        if ((pos + 1 < text.size()) && (text[pos + 1] == '{')) {
            pos++;
            continue;
        }
        auto placeholder = PlaceholderAt(text, pos);
        if (placeholder.has_value() && !isKnown(placeholder->first)) {
            return placeholder->first;
        }
    }
    return std::nullopt;
}

bool ToolCommand::IsNameChar(char ch) {
    return ((ch >= 'a') && (ch <= 'z')) || ((ch >= '0') && (ch <= '9')) || (ch == '_');
}

bool ToolCommand::IsName(const std::string &text) {
    return !text.empty() && std::all_of(text.begin(), text.end(), IsNameChar);
}

// Braces holding something else ('{ return x; }' in a code block) aren't one
std::optional<std::pair<std::string, size_t>> ToolCommand::PlaceholderAt(const std::string &text, size_t pos) {
    size_t idx = pos + 1;
    bool hasColon = false;
    while ((idx < text.size()) && (IsNameChar(text[idx]) || ((text[idx] == ':') && !hasColon && (idx > pos + 1)))) {
        hasColon = hasColon || (text[idx] == ':');
        idx++;
    }
    if ((idx == pos + 1) || (idx >= text.size()) || (text[idx] != '}') || (text[idx - 1] == ':')) {
        return std::nullopt;
    }
    return std::make_pair(text.substr(pos + 1, idx - pos - 1), idx - pos + 1);
}
