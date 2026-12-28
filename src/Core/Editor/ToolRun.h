//
// '.run' - run a tool from the editor and open what it writes (hitlist #75): '.run <recipe> [args]' fills the recipe
// (Core/Tools/RunRecipe), runs its tool in the project root, and opens its output file from <root>/.goatedit/runs/ -
// a picture in the image view, text as a document. Run it again and the open file is reloaded where it is. One run at
// a time; '.run stop' ends it, '.run list' names the recipes.
//
// Focus (the graph view's Enter, docs/graph-view.md): a run that wrote a file is remembered by that file - its recipe
// and values - so a view can have it run again around one node (the recipe's 'focus'). Only what this editor ran: a
// file never says what to run.
//
// Runs on the UI thread; the tool's exit is posted back to it (Process calls back on its own thread).
//

#ifndef GEDIT_TOOLRUN_H
#define GEDIT_TOOLRUN_H

#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "Core/Process.h"
#include "Core/Tools/RunRecipe.h"

namespace gedit {
    class ToolRun {
    public:
        // The folder in a project root where the runs' output goes
        static constexpr const char *RUNS_FOLDER = ".goatedit/runs";

    public:
        ToolRun() = default;
        virtual ~ToolRun() = default;

        // '.run <recipe> [args]', '.run list', '.run stop' - lines for the user
        std::vector<std::string> Run(const std::string &text);
        bool IsRunning() const {
            return running != nullptr;
        }

        // Where a focus run stands: the node and how many steps around it
        struct FocusPlace {
            std::string node;
            int steps = 1;
        };
        // Can 'output' (a file a run of this editor wrote) be run again around a node
        bool CanFocus(const std::filesystem::path &output) const;
        // The node and steps 'output' was written around; none when it wasn't a focus run
        std::optional<FocusPlace> FocusOf(const std::filesystem::path &output) const;
        // Runs the recipe that wrote 'output' again around 'node', 'steps' out; its own file opens when it is done.
        // True when it started; 'outMessage' says what happens, or why not
        bool Focus(const std::filesystem::path &output, const std::string &node, int steps, std::string &outMessage);

    private:
        struct Running {
            using Ref = std::shared_ptr<Running>;
            RunRecipe::Ref recipe;
            RunRecipe::Values values;
            std::filesystem::path outputFile;
            Process::Ref process;
            std::string stdOut;
            std::string stdErr;
        };

    private:
        std::vector<RunRecipe::Ref> LoadRecipes(std::vector<std::string> &outErrors) const;
        std::vector<std::string> ListRecipes() const;
        std::string Start(const RunRecipe::Ref &recipe, const std::vector<std::string> &words);
        bool Launch(const RunRecipe::Ref &recipe, const RunRecipe::Values &values, const std::vector<std::string> &arguments,
                    std::string &outMessage);
        static std::string RunKey(const std::filesystem::path &output);
        std::string Stop();
        void OnExit(const Running::Ref &done, const Process::Result &result);
        void OpenOutput(const Running::Ref &done);

    private:
        // What wrote each output file - its recipe and values (RunKey)
        struct Ran {
            RunRecipe::Ref recipe;
            RunRecipe::Values values;
        };

    private:
        Running::Ref running = nullptr;
        std::map<std::string, Ran> runs;
    };
}

#endif //GEDIT_TOOLRUN_H
