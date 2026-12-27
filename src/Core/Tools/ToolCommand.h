//
// A tool's command line, as the editor writes one down in a file of its own - a question template's 'tools:'
// (Core/Agent/AgentQuestionTemplate) and a run recipe's 'tool:' (RunRecipe). What they share: a command is split on
// spaces first and filled after, so a value with a space stays one argument and one that fills to empty is dropped -
// no shell; placeholders are '{name}' ('{{' is a '{'); the tool is a file NAME found in the tool folders (the system's
// 'Tools/', then the user's 'tools/' - never a project's, a tool runs code); a '.py' is started with Python.
//
// Plain functions over plain data - running the tool is the caller's (Process).
//

#ifndef GEDIT_TOOLCOMMAND_H
#define GEDIT_TOOLCOMMAND_H

#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "Core/AssetLoaderBase.h"

namespace gedit {
    class ToolCommand {
    public:
        using Values = std::map<std::string, std::string>;

        // How a tool is started: the program and its arguments
        struct Command {
            std::string program;
            std::vector<std::string> arguments;
        };

    public:
        // The folders a tool is looked up in, in order - a later one wins: the system 'Tools/', then the user's
        // 'tools/' (the preferred user dir last of all)
        static std::vector<std::filesystem::path> Folders(const AssetLoaderBase &assetLoader);
        // A tool's file in the folders - the last folder that has it wins - or empty. A name, not a path: nothing
        // outside the folders is reached.
        static std::filesystem::path Find(const std::vector<std::filesystem::path> &folders, const std::string &name);
        // How to start a tool's file: a '.py' with Python (Platform::PythonCommand), anything else as is
        static Command ForFile(const std::filesystem::path &toolFile, const std::vector<std::string> &arguments);

        static std::vector<std::string> SplitOnSpaces(const std::string &text);
        // Each word after the first (the tool's name) filled; a word that fills to empty is left out
        static std::vector<std::string> FillArguments(const std::vector<std::string> &command, const Values &values);
        // A placeholder without a value fills to empty; braces around anything else stay ('{ return x; }')
        static std::string Fill(const std::string &text, const Values &values);
        // The first placeholder 'isKnown' says no to, or nothing when all are known
        static std::optional<std::string> UnknownPlaceholder(const std::string &text, const std::function<bool(const std::string &)> &isKnown);

        // Lower case letters, digits and '_' - a name in a template, a recipe, a placeholder
        static bool IsNameChar(char ch);
        static bool IsName(const std::string &text);

    private:
        // A placeholder at 'pos' ('{' there): its name and its length with the braces
        static std::optional<std::pair<std::string, size_t>> PlaceholderAt(const std::string &text, size_t pos);
    };
}

#endif //GEDIT_TOOLCOMMAND_H
