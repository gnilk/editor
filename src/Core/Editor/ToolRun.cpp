//
// See ToolRun.h
//

#include <algorithm>
#include <set>
#include <sstream>

#include <fmt/format.h>

#include "ToolRun.h"
#include "CaretValues.h"
#include "Core/Editor.h"
#include "Core/InstallPaths.h"
#include "Core/Platform.h"
#include "Core/RuntimeConfig.h"
#include "Core/UI/Views/RootView.h"
#include "Core/UnicodeHelper.h"

using namespace gedit;
namespace fs = std::filesystem;

static std::vector<std::string> Words(const std::string &text) {
    return ToolCommand::SplitOnSpaces(text);
}

static void ShowStatus(const std::string &text) {
    Editor::Instance().ShowStatusMessage(UnicodeHelper::utf8to32(text));
}

// The console '.run' was typed in - what lasts after the status line's few seconds
static void WriteToConsole(const std::string &text) {
    auto console = RuntimeConfig::Instance().OutputConsole();
    if (console != nullptr) {
        console->WriteLine(UnicodeHelper::utf8to32(text));
    }
}

// The status line for a moment, the console to keep - a tool's end comes long after the command was typed
static void Report(const std::string &statusText, const std::string &consoleText) {
    ShowStatus(statusText);
    WriteToConsole(consoleText);
}

// At most 'maxLines' lines of what a tool said, each indented - a long one (a list of candidates) cut with '...'
static std::string Excerpt(const std::string &text, size_t maxLines, size_t maxChars) {
    std::string result;
    std::istringstream in(text);
    std::string line;
    size_t numLines = 0;
    while (std::getline(in, line)) {
        if (numLines == maxLines) {
            result += "\n  ...";
            break;
        }
        if (line.size() > maxChars) {
            line = line.substr(0, maxChars) + " ...";
        }
        result += (result.empty() ? "  " : "\n  ") + line;
        numLines++;
    }
    return result;
}

std::vector<std::string> ToolRun::Run(const std::string &text) {
    auto words = Words(text);
    if (words.empty()) {
        return {"Usage: .run <recipe> [args] | .run list | .run stop - run a tool and open what it writes"};
    }
    if ((words.size() == 1) && (words.front() == "list")) {
        return ListRecipes();
    }
    if ((words.size() == 1) && (words.front() == "stop")) {
        return {Stop()};
    }
    std::vector<std::string> errors;
    auto recipes = LoadRecipes(errors);
    auto recipe = RunRecipe::Find(recipes, words.front());
    if (recipe == nullptr) {
        return {"No recipe '" + words.front() + "' - .run list"};
    }
    return {Start(recipe, std::vector<std::string>(words.begin() + 1, words.end()))};
}

// System 'Runs/', then the user's 'runs/' - never the project's: a recipe runs commands
std::vector<RunRecipe::Ref> ToolRun::LoadRecipes(std::vector<std::string> &outErrors) const {
    auto &assetLoader = RuntimeConfig::Instance().GetAssetLoader();
    auto folders = assetLoader.ResolveExistingDirectories("Runs", AssetLoaderBase::kLocationType::kSystem);
    auto userFolders = assetLoader.ResolveExistingDirectories("runs", AssetLoaderBase::kLocationType::kUser);
    folders.insert(folders.end(), userFolders.rbegin(), userFolders.rend());
    return RunRecipe::LoadAll(folders, outErrors);
}

std::vector<std::string> ToolRun::ListRecipes() const {
    std::vector<std::string> errors;
    auto recipes = LoadRecipes(errors);
    std::vector<std::string> lines;
    if (recipes.empty()) {
        lines.emplace_back("No run recipes (Runs/ in the system assets, runs/ in your user config)");
    }
    for (auto &recipe : recipes) {
        lines.push_back(fmt::format("  {:<12} {}", recipe->Name(), recipe->Title()));
        lines.push_back(fmt::format("  {:<12}   .run {} {}", "", recipe->Name(), recipe->Usage()));
    }
    for (auto &error : errors) {
        lines.push_back("  not a recipe - " + error);
    }
    return lines;
}

std::string ToolRun::Start(const RunRecipe::Ref &recipe, const std::vector<std::string> &words) {
    if (running != nullptr) {
        return "Not run - '" + running->recipe->Name() + "' still runs (.run stop ends it)";
    }
    if (!RuntimeConfig::Instance().HasRootView()) {
        return "Not run - no window";
    }
    auto root = Editor::Instance().GetProjectRootPath();
    RunRecipe::Values values;
    values["root"] = root.string();
    values["goatedit"] = InstallPaths::ExecutablePath().string();
    CaretValues::Add(Editor::Instance().GetActiveDocument(), root, values);
    auto runsFolder = root / RUNS_FOLDER;
    if (auto error = recipe->Prepare(words, runsFolder, values); !error.empty()) {
        return "Not run - " + error;
    }
    std::string message;
    Launch(recipe, values, recipe->ToolArguments(values), message);
    return message;
}

// The tool started with 'arguments' in the project root, writing values["output"]
bool ToolRun::Launch(const RunRecipe::Ref &recipe, const RunRecipe::Values &values, const std::vector<std::string> &arguments,
                     std::string &outMessage, bool isLive) {
    if (running != nullptr) {
        outMessage = "Not run - '" + running->recipe->Name() + "' still runs (.run stop ends it)";
        return false;
    }
    auto root = Editor::Instance().GetProjectRootPath();
    auto toolFile = ToolCommand::Find(ToolCommand::Folders(RuntimeConfig::Instance().GetAssetLoader()), recipe->ToolName());
    if (toolFile.empty()) {
        outMessage = "Not run - no tool '" + recipe->ToolName() + "' in Tools/ (system) or tools/ (user config)";
        return false;
    }
    auto runsFolder = fs::path(values.at("output")).parent_path();
    std::error_code ec;
    fs::create_directories(runsFolder, ec);
    if (ec) {
        outMessage = "Not run - can't make " + runsFolder.string() + ": " + ec.message();
        return false;
    }

    auto newRunning = std::make_shared<Running>();
    newRunning->recipe = recipe;
    newRunning->values = values;
    newRunning->outputFile = values.at("output");
    newRunning->arguments = arguments;
    newRunning->isLive = isLive;
    newRunning->started = std::chrono::steady_clock::now();
    auto command = ToolCommand::ForFile(toolFile, arguments);
    newRunning->process = Process::Create(command.program, command.arguments);
    newRunning->process->SetWorkingDirectory(root);
    // On the process's reader - each stream only appends to its own string, read after the exit
    newRunning->process->SetOnStdOut([newRunning](const std::string &data) {
        newRunning->stdOut += data;
    });
    newRunning->process->SetOnStdErr([newRunning](const std::string &data) {
        newRunning->stdErr += data;
    });
    newRunning->process->SetOnExit([newRunning](const Process::Result &result) {
        if (!RuntimeConfig::Instance().HasRootView()) {
            return;
        }
        RuntimeConfig::Instance().GetRootView().PostMessage([newRunning, result]() {
            Editor::Instance().GetToolRun().OnExit(newRunning, result);
        });
    });
    running = newRunning;
    // A failed start calls the exit callback here - posted, so 'running' is cleared after this returns
    newRunning->process->Start();
    auto description = recipe->Describe(values);
    if (auto head = values.find("head"); (head != values.end()) && recipe->CanDrawCommit()) {
        auto base = values.find(RunRecipe::COMMIT_BASE_ARG);
        auto isAlone = (base != values.end()) && (base->second == head->second + "^");
        description = (recipe->Title().empty() ? recipe->Name() : recipe->Title()) + (isAlone ? ", commit " : ", up to ") +
                      head->second.substr(0, 7) + (isAlone ? " alone" : "");
    }
    if (auto node = values.find("node"); (node != values.end()) && recipe->CanFocus()) {
        description += " around " + node->second;
    }
    ShowStatus("Running " + description);
    outMessage = "Running " + description + " - opens " + newRunning->outputFile.filename().string() + " when it is done";
    return true;
}

std::string ToolRun::RunKey(const fs::path &output) {
    std::error_code ec;
    auto absolute = fs::absolute(output, ec);
    return (ec ? output : absolute).lexically_normal().string();
}

bool ToolRun::CanFocus(const fs::path &output) const {
    auto it = runs.find(RunKey(output));
    return (it != runs.end()) && it->second.recipe->CanFocus();
}

std::optional<ToolRun::FocusPlace> ToolRun::FocusOf(const fs::path &output) const {
    auto it = runs.find(RunKey(output));
    if (it == runs.end()) {
        return std::nullopt;
    }
    auto node = it->second.values.find("node");
    if ((node == it->second.values.end()) || node->second.empty()) {
        return std::nullopt;
    }
    FocusPlace place;
    place.node = node->second;
    auto steps = it->second.values.find("steps");
    place.steps = (steps != it->second.values.end()) ? std::max(1, std::atoi(steps->second.c_str())) : 1;
    return place;
}

bool ToolRun::Focus(const fs::path &output, const std::string &node, int steps, std::string &outMessage) {
    auto it = runs.find(RunKey(output));
    if (it == runs.end()) {
        outMessage = "Can't focus - this editor didn't run what wrote " + output.filename().string() + " (.run it again)";
        return false;
    }
    auto &ran = it->second;
    if (!ran.recipe->CanFocus()) {
        outMessage = "Can't focus - the recipe '" + ran.recipe->Name() + "' has no 'focus'";
        return false;
    }
    auto values = ran.values;
    values["node"] = node;
    values["steps"] = std::to_string(std::max(1, steps));
    auto origin = fs::path(ran.values.at("output"));
    values["output"] = (origin.parent_path() / RunRecipe::FocusOutputName(origin.filename().string(), node, std::max(1, steps))).string();
    auto arguments = ran.recipe->ToolArguments(values);
    auto focusArguments = ran.recipe->FocusArguments(values);
    arguments.insert(arguments.end(), focusArguments.begin(), focusArguments.end());
    // Copied: a focus run's record replaces this one's when it is done
    auto recipe = ran.recipe;
    return Launch(recipe, values, arguments, outMessage);
}

ToolRun::Status ToolRun::GetStatus() const {
    Status status;
    if (running != nullptr) {
        status.running = running->recipe->Name();
        for (auto &arg : running->recipe->Args()) {
            if (auto it = running->values.find(arg.name); (it != running->values.end()) && !it->second.empty()) {
                status.running += " " + it->second;
            }
        }
        status.started = running->started;
        status.isLiveRun = running->isLive;
    }
    for (auto &key : liveOutputs) {
        status.live.emplace_back(key);
    }
    status.isLivePending = isLivePending;
    return status;
}

bool ToolRun::CanDrawCommit(const fs::path &output) const {
    auto it = runs.find(RunKey(output));
    return (it != runs.end()) && it->second.recipe->CanDrawCommit();
}

std::optional<ToolRun::CommitPlace> ToolRun::CommitOf(const fs::path &output) const {
    auto it = runs.find(RunKey(output));
    if ((it == runs.end()) || (it->second.range == nullptr)) {
        return std::nullopt;
    }
    return CommitPlace{it->second.range->commits, it->second.commitIndex, it->second.isCommitAlone, it->second.range->whole};
}

bool ToolRun::DrawCommit(const fs::path &output, const std::vector<GitRevision::Commit> &commits, int index, bool isAlone,
                         std::string &outMessage) {
    auto it = runs.find(RunKey(output));
    if (it == runs.end()) {
        outMessage = "Can't draw a commit - this editor didn't run what wrote " + output.filename().string() + " (.run it again)";
        return false;
    }
    auto &ran = it->second;
    if (!ran.recipe->CanDrawCommit()) {
        outMessage = "Can't draw a commit - the recipe '" + ran.recipe->Name() + "' has no 'commit'";
        return false;
    }
    auto range = ran.range;
    if (range == nullptr) {
        auto wholeValues = ran.values;
        // The whole range as it was asked for - a commit is never drawn around a node
        wholeValues.erase("node");
        wholeValues.erase("steps");
        range = std::make_shared<const CommitRange>(CommitRange{commits, wholeValues, output});
    }
    if ((index < 0) || ((size_t)index >= range->commits.size())) {
        outMessage = "No such commit in the range";
        return false;
    }
    auto &commit = range->commits[(size_t)index];
    auto values = range->values;
    // Up to the commit: the range's own base (its 'revision', or the tool's default - the branch point), the commit as head
    if (isAlone) {
        values[RunRecipe::COMMIT_BASE_ARG] = commit.sha + "^";
    }
    values["head"] = commit.sha;
    auto origin = fs::path(range->values.at("output"));
    values["output"] = (origin.parent_path() / RunRecipe::CommitOutputName(origin.filename().string(), commit.sha, isAlone)).string();
    auto arguments = ran.recipe->ToolArguments(values);
    auto commitArguments = ran.recipe->CommitArguments(values);
    arguments.insert(arguments.end(), commitArguments.begin(), commitArguments.end());
    auto recipe = ran.recipe;
    if (!Launch(recipe, values, arguments, outMessage)) {
        return false;
    }
    running->range = range;
    running->commitIndex = index;
    running->isCommitAlone = isAlone;
    return true;
}

std::string ToolRun::Stop() {
    if (running == nullptr) {
        return "Nothing runs";
    }
    auto name = running->recipe->Name();
    running->process->Kill();
    return "Stopping '" + name + "'";
}

void ToolRun::OnExit(const Running::Ref &done, const Process::Result &result) {
    if (done != running) {
        return;
    }
    running = nullptr;
    auto &name = done->recipe->Name();
    if (!result.IsSuccess()) {
        auto firstLine = done->stdErr.substr(0, done->stdErr.find('\n'));
        std::string why;
        if (result.state == Process::kState::kFailedToStart) {
            why = "didn't start: " + result.error;
        } else if (result.state == Process::kState::kSignalled) {
            why = "stopped";
        } else {
            why = fmt::format("failed (exit {})", result.exitCode) + (firstLine.empty() ? "" : ": " + firstLine);
        }
        auto said = Excerpt(done->stdErr, 10, 300);
        Report(name + " " + why, ".run " + name + " " + why.substr(0, why.find(':')) + (said.empty() ? "" : ":\n" + said));
        return;
    }
    if (done->recipe->IsStdOut() && !Platform::WriteFileAtomic(done->outputFile, done->stdOut)) {
        Report(name + " - can't write " + done->outputFile.filename().string(), ".run " + name + " - can't write " + done->outputFile.string());
        return;
    }
    std::error_code ec;
    if (!fs::is_regular_file(done->outputFile, ec)) {
        Report(name + " ran, but wrote no " + done->outputFile.filename().string(),
               ".run " + name + " ran, but wrote no " + done->outputFile.string());
        return;
    }
    runs[RunKey(done->outputFile)] = {done->recipe, done->values, done->arguments, done->range, done->commitIndex, done->isCommitAlone};
    if (done->isLive) {
        // Reloaded where it is; the file the user is in stays the active one
        if (auto workspace = Editor::Instance().GetWorkspace(); workspace != nullptr) {
            workspace->CheckOpenDocumentsOnDisk({done->outputFile.parent_path()}, false);
        }
        ShowStatus(name + " - " + done->outputFile.filename().string() + " updated (live)");
    } else {
        OpenOutput(done);
    }
    if (isLivePending) {
        isLivePending = false;
        RunLive();
    }
}

bool ToolRun::SetLive(const fs::path &output, bool isLive) {
    auto key = RunKey(output);
    if (!isLive) {
        liveOutputs.erase(key);
        return true;
    }
    if (runs.count(key) == 0) {
        return false;
    }
    liveOutputs.insert(key);
    return true;
}

bool ToolRun::IsLive(const fs::path &output) const {
    return liveOutputs.count(RunKey(output)) > 0;
}

bool ToolRun::IsLiveTrigger(const fs::path &folder, const fs::path &root) {
    auto relative = folder.lexically_normal().lexically_relative(root.lexically_normal());
    if (relative.empty() || (relative.begin()->string() == "..")) {
        // Outside the project: not ours to follow; the root itself: a file in it changed
        return relative.empty() || (relative == ".");
    }
    auto first = relative.begin()->string();
    return (first != ".goatedit") && (first != ".git");
}

// Quiet kLiveDelayMs after the last change, then RunLive on the UI thread
void ToolRun::OnFoldersChanged(const std::set<fs::path> &folders, const fs::path &root) {
    if (liveOutputs.empty()) {
        return;
    }
    if (std::none_of(folders.begin(), folders.end(), [&root](const fs::path &folder) { return IsLiveTrigger(folder, root); })) {
        return;
    }
    if (!RuntimeConfig::Instance().HasRootView()) {
        return;
    }
    Timer::DurationMS delay(kLiveDelayMs);
    if (liveTimer != nullptr) {
        liveTimer->Restart(delay);
        return;
    }
    liveTimer = Timer::Create(delay, []() {
        if (!RuntimeConfig::Instance().HasRootView()) {
            return;
        }
        RuntimeConfig::Instance().GetRootView().PostMessage([]() {
            Editor::Instance().GetToolRun().RunLive();
        });
    });
}

// The live outputs still open, one run at a time - the next when this one is done (OnExit, isLivePending)
void ToolRun::RunLive() {
    if (running != nullptr) {
        isLivePending = true;
        return;
    }
    for (auto it = liveOutputs.begin(); it != liveOutputs.end();) {
        if (!IsOpen(*it) || (runs.count(*it) == 0)) {
            it = liveOutputs.erase(it);
            continue;
        }
        ++it;
    }
    if (liveOutputs.empty()) {
        return;
    }
    // More than one live output: the first now, the others after it
    auto key = *liveOutputs.begin();
    if (liveOutputs.size() > 1) {
        isLivePending = true;
        liveOutputs.erase(key);
        liveOutputs.insert(key);
    }
    auto &ran = runs.at(key);
    std::string message;
    if (Launch(ran.recipe, ran.values, ran.arguments, message, true)) {
        running->range = ran.range;
        running->commitIndex = ran.commitIndex;
        running->isCommitAlone = ran.isCommitAlone;
    }
}

bool ToolRun::IsOpen(const fs::path &output) {
    auto workspace = Editor::Instance().GetWorkspace();
    if (workspace == nullptr) {
        return false;
    }
    auto key = RunKey(output);
    auto &documents = workspace->GetOpenDocuments();
    return std::any_of(documents.begin(), documents.end(), [&key](const Document::Ref &document) {
        return (document != nullptr) && (RunKey(document->GetPath()) == key);
    });
}

void ToolRun::OpenOutput(const Running::Ref &done) {
    auto workspace = Editor::Instance().GetWorkspace();
    if (workspace == nullptr) {
        return;
    }
    // Open already: reloaded now, not when the folder monitor gets to it
    workspace->CheckOpenDocumentsOnDisk({done->outputFile.parent_path()}, false);
    auto node = workspace->NewDocumentWithFileRef(done->outputFile);
    if ((node == nullptr) || (Editor::Instance().OpenDocumentFromWorkspace(node) == nullptr)) {
        Report(done->recipe->Name() + " - can't open " + done->outputFile.filename().string(),
               ".run " + done->recipe->Name() + " - can't open " + done->outputFile.string());
        return;
    }
    Report(done->recipe->Name() + " - " + done->outputFile.filename().string(), ".run " + done->recipe->Name() + " - opened " + done->outputFile.filename().string());
}
