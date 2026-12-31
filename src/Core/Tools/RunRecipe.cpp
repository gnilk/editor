//
// See RunRecipe.h
//

#include <algorithm>
#include <fstream>
#include <map>
#include <set>
#include <sstream>

#include <yaml-cpp/yaml.h>

#include "RunRecipe.h"

using namespace gedit;
namespace fs = std::filesystem;

// Filled from the active document's caret - empty without one
static const std::set<std::string> CARET_VALUES = {"file", "line", "symbol", "class", "function"};
// Always there
static const std::set<std::string> ALWAYS_FILLED = {"root", "goatedit"};

static std::vector<std::string> StringList(const YAML::Node &node) {
    std::vector<std::string> list;
    if (node.IsSequence()) {
        for (auto item : node) {
            list.push_back(item.as<std::string>());
        }
    } else if (node.IsScalar()) {
        list.push_back(node.as<std::string>());
    }
    return list;
}

RunRecipe::Ref RunRecipe::FromText(const std::string &text, std::string &outError) {
    auto result = std::make_shared<RunRecipe>();
    std::string toolText;
    try {
        auto node = YAML::Load(text);
        if (!node.IsMap()) {
            outError = "not a map";
            return nullptr;
        }
        result->name = node["name"] ? node["name"].as<std::string>() : "";
        result->title = node["title"] ? node["title"].as<std::string>() : "";
        for (auto &argText : StringList(node["args"])) {
            Arg arg;
            arg.isOptional = !argText.empty() && (argText.back() == '?');
            arg.name = arg.isOptional ? argText.substr(0, argText.size() - 1) : argText;
            result->args.push_back(arg);
        }
        if (auto defaults = node["defaults"]; defaults) {
            if (!defaults.IsMap()) {
                outError = "'defaults' is not a map of arg: value";
                return nullptr;
            }
            for (auto item : defaults) {
                result->defaults[item.first.as<std::string>()] = item.second.as<std::string>();
            }
        }
        result->needs = StringList(node["needs"]);
        toolText = node["tool"] ? node["tool"].as<std::string>() : "";
        result->output = node["output"] ? node["output"].as<std::string>() : "";
        result->isStdOut = node["stdout"] ? node["stdout"].as<bool>() : false;
        result->focusCommand = ToolCommand::SplitOnSpaces(node["focus"] ? node["focus"].as<std::string>() : "");
        result->commitCommand = ToolCommand::SplitOnSpaces(node["commit"] ? node["commit"].as<std::string>() : "");
    } catch (const YAML::Exception &ex) {
        outError = ex.what();
        return nullptr;
    }
    if (!ToolCommand::IsName(result->name)) {
        outError = "'name' is missing, or not lower case letters, digits and '_'";
        return nullptr;
    }
    for (auto &arg : result->args) {
        if (!ToolCommand::IsName(arg.name) || (CARET_VALUES.count(arg.name) > 0) || (ALWAYS_FILLED.count(arg.name) > 0) || (arg.name == "output")) {
            outError = "the arg '" + arg.name + "' - lower case letters, digits and '_', and not a name the editor fills";
            return nullptr;
        }
    }
    for (auto &[argName, value] : result->defaults) {
        if (std::none_of(result->args.begin(), result->args.end(), [&argName](const Arg &arg) { return arg.name == argName; })) {
            outError = "'defaults' names '" + argName + "' - not in args";
            return nullptr;
        }
    }
    for (auto &need : result->needs) {
        if (CARET_VALUES.count(need) == 0) {
            outError = "'needs' names '" + need + "' - it can be file, line, symbol, class, function";
            return nullptr;
        }
    }
    result->command = ToolCommand::SplitOnSpaces(toolText);
    if (result->command.empty()) {
        outError = "no 'tool' - the command to run";
        return nullptr;
    }
    if (result->output.empty()) {
        outError = "no 'output' - the file the tool writes";
        return nullptr;
    }
    if (result->output.find_first_of("/\\") != std::string::npos) {
        outError = "'output' is a file name, not a path - it goes in .goatedit/runs/";
        return nullptr;
    }
    // Where each placeholder may be: the command takes {output}, 'output' and the defaults don't
    auto check = [&result, &outError](const std::string &where, const std::string &checked, bool isInOutput) {
        auto unknown = ToolCommand::UnknownPlaceholder(checked, [&result, isInOutput](const std::string &placeholderName) {
            return result->IsKnownPlaceholder(placeholderName, isInOutput);
        });
        if (unknown.has_value()) {
            outError = where + ": unknown placeholder {" + unknown.value() + "} - not an arg, file, line, symbol, class, function, root, goatedit" +
                       (isInOutput ? "" : ", output");
            return false;
        }
        return true;
    };
    for (size_t i = 1; i < result->command.size(); i++) {
        if (!check("'tool'", result->command[i], false)) {
            return nullptr;
        }
    }
    if (!check("'output'", result->output, true)) {
        return nullptr;
    }
    // 'focus' takes {node} and {steps} too - so no arg may be called that
    for (auto &arg : result->args) {
        if (!result->focusCommand.empty() && ((arg.name == "node") || (arg.name == "steps"))) {
            outError = "the arg '" + arg.name + "' - 'focus' fills {node} and {steps} itself";
            return nullptr;
        }
    }
    for (auto &word : result->focusCommand) {
        auto unknown = ToolCommand::UnknownPlaceholder(word, [&result](const std::string &placeholderName) {
            return (placeholderName == "node") || (placeholderName == "steps") || result->IsKnownPlaceholder(placeholderName, false);
        });
        if (unknown.has_value()) {
            outError = "'focus': unknown placeholder {" + unknown.value() + "} - not node, steps, an arg or a value the editor fills";
            return nullptr;
        }
    }
    // 'commit' sets the arg 'revision' and takes {head} - so the recipe has the one and no arg is called the other
    if (!result->commitCommand.empty()) {
        auto hasArg = [&result](const std::string &argName) {
            return std::any_of(result->args.begin(), result->args.end(), [&argName](const Arg &arg) { return arg.name == argName; });
        };
        if (!hasArg(COMMIT_BASE_ARG) || hasArg("head")) {
            outError = std::string("'commit' needs an arg '") + COMMIT_BASE_ARG + "' (the base it sets) and none called 'head' (it fills that)";
            return nullptr;
        }
        for (auto &word : result->commitCommand) {
            auto unknown = ToolCommand::UnknownPlaceholder(word, [&result](const std::string &placeholderName) {
                return (placeholderName == "head") || result->IsKnownPlaceholder(placeholderName, false);
            });
            if (unknown.has_value()) {
                outError = "'commit': unknown placeholder {" + unknown.value() + "} - not head, an arg or a value the editor fills";
                return nullptr;
            }
        }
    }
    for (auto &[argName, value] : result->defaults) {
        if (!check("the default of '" + argName + "'", value, true)) {
            return nullptr;
        }
    }
    return result;
}

RunRecipe::Ref RunRecipe::FromFile(const fs::path &path, std::string &outError) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        outError = "can't read it";
        return nullptr;
    }
    std::stringstream text;
    text << in.rdbuf();
    auto result = FromText(text.str(), outError);
    if (result != nullptr) {
        result->origin = path;
    }
    return result;
}

std::vector<RunRecipe::Ref> RunRecipe::LoadAll(const std::vector<fs::path> &folders, std::vector<std::string> &outErrors) {
    std::map<std::string, Ref> byName;
    for (auto &folder : folders) {
        std::error_code ec;
        std::vector<fs::path> files;
        for (auto &entry : fs::directory_iterator(folder, ec)) {
            if (entry.is_regular_file() && (entry.path().extension() == ".yml")) {
                files.push_back(entry.path());
            }
        }
        std::sort(files.begin(), files.end());
        for (auto &file : files) {
            std::string error;
            auto loaded = FromFile(file, error);
            if (loaded == nullptr) {
                outErrors.push_back(file.string() + ": " + error);
                continue;
            }
            byName[loaded->Name()] = loaded;
        }
    }
    std::vector<Ref> recipes;
    for (auto &[recipeName, loaded] : byName) {
        recipes.push_back(loaded);
    }
    return recipes;
}

RunRecipe::Ref RunRecipe::Find(const std::vector<Ref> &recipes, const std::string &name) {
    for (auto &candidate : recipes) {
        if (candidate->Name() == name) {
            return candidate;
        }
    }
    return nullptr;
}

std::string RunRecipe::SafeFileNamePart(const std::string &text) {
    std::string safe;
    for (auto ch : text) {
        bool isKept = ((ch >= 'a') && (ch <= 'z')) || ((ch >= 'A') && (ch <= 'Z')) || ((ch >= '0') && (ch <= '9')) ||
                      (ch == '.') || (ch == '-') || (ch == '_');
        safe += isKept ? ch : '_';
    }
    if (!safe.empty() && (safe.front() == '.')) {
        safe.front() = '_';
    }
    return safe;
}

std::string RunRecipe::Usage() const {
    std::string text;
    for (auto &arg : args) {
        bool mayBeLeftOut = arg.isOptional || (defaults.count(arg.name) > 0);
        text += (text.empty() ? "" : " ") + (mayBeLeftOut ? "[" + arg.name + "]" : "<" + arg.name + ">");
    }
    return text;
}

std::string RunRecipe::Prepare(const std::vector<std::string> &words, const fs::path &runsFolder, Values &inOutValues) const {
    if (words.size() > args.size()) {
        return "'" + name + "' takes " + (args.empty() ? std::string("no words") : Usage());
    }
    for (auto &need : needs) {
        if (inOutValues[need].empty()) {
            return "'" + name + "' needs the caret's " + need + " - " + (inOutValues["file"].empty() ? "no file is open" : "there is none");
        }
    }
    for (size_t i = 0; i < args.size(); i++) {
        auto &arg = args[i];
        auto value = (i < words.size()) ? words[i] : "";
        bool hasDefault = defaults.count(arg.name) > 0;
        if (value.empty() && hasDefault) {
            value = ToolCommand::Fill(defaults.at(arg.name), inOutValues);
        }
        if (value.empty() && !arg.isOptional) {
            return "'" + name + "' needs " + arg.name + (hasDefault ? " - the caret gives none" : "") + " - .run " + name + " <" + arg.name + ">";
        }
        inOutValues[arg.name] = value;
    }
    Values safeValues;
    for (auto &[valueName, value] : inOutValues) {
        safeValues[valueName] = SafeFileNamePart(value);
    }
    auto fileName = ToolCommand::Fill(output, safeValues);
    if (fileName.empty() || (fileName == "..")) {
        return "'" + name + "' names no output file";
    }
    inOutValues["output"] = (runsFolder / fileName).string();
    return {};
}

std::vector<std::string> RunRecipe::ToolArguments(const Values &values) const {
    return ToolCommand::FillArguments(command, values);
}

// Every word is an argument (FillArguments skips the first - a command's program); each filled word stays one argument
std::vector<std::string> RunRecipe::FocusArguments(const Values &values) const {
    std::vector<std::string> arguments;
    for (auto &word : focusCommand) {
        auto filled = ToolCommand::Fill(word, values);
        if (!filled.empty()) {
            arguments.push_back(filled);
        }
    }
    return arguments;
}

std::vector<std::string> RunRecipe::CommitArguments(const Values &values) const {
    std::vector<std::string> arguments;
    for (auto &word : commitCommand) {
        auto filled = ToolCommand::Fill(word, values);
        if (!filled.empty()) {
            arguments.push_back(filled);
        }
    }
    return arguments;
}

std::string RunRecipe::CommitOutputName(const std::string &output, const std::string &sha, bool isAlone) {
    auto path = fs::path(output);
    auto stem = path.stem().string();
    for (auto mark : {".commit-", ".upto-", ".focus-"}) {
        if (auto at = stem.find(mark); at != std::string::npos) {
            stem = stem.substr(0, at);
        }
    }
    return stem + (isAlone ? ".commit-" : ".upto-") + SafeFileNamePart(sha.substr(0, 10)) + path.extension().string();
}

std::string RunRecipe::FocusOutputName(const std::string &output, const std::string &node, int steps) {
    auto path = fs::path(output);
    auto stem = path.stem().string();
    // A focus run's output focused again: from the recipe's own name, not 'x.focus-a.focus-b'
    if (auto mark = stem.find(".focus-"); mark != std::string::npos) {
        stem = stem.substr(0, mark);
    }
    auto name = stem + ".focus-" + SafeFileNamePart(node) + ((steps != 1) ? "-" + std::to_string(steps) : "");
    return name + path.extension().string();
}

std::string RunRecipe::Describe(const Values &values) const {
    std::string what;
    for (auto &arg : args) {
        auto it = values.find(arg.name);
        if ((it != values.end()) && !it->second.empty()) {
            what += (what.empty() ? "" : " ") + arg.name + " " + it->second;
        }
    }
    auto text = title.empty() ? name : title;
    return what.empty() ? text : text + " (" + what + ")";
}

bool RunRecipe::IsKnownPlaceholder(const std::string &placeholderName, bool isInOutput) const {
    if ((CARET_VALUES.count(placeholderName) > 0) || (ALWAYS_FILLED.count(placeholderName) > 0)) {
        return true;
    }
    if (placeholderName == "output") {
        return !isInOutput;
    }
    return std::any_of(args.begin(), args.end(), [&placeholderName](const Arg &arg) { return arg.name == placeholderName; });
}
