//
// '.run' - run a tool from the editor and open what it writes (hitlist #75): '.run <recipe> [args]' fills the recipe
// (Core/Tools/RunRecipe), runs its tool in the project root, and opens its output file from <root>/.goatedit/runs/ -
// a picture in the image view, text as a document. Run it again and the open file is reloaded where it is. One run at
// a time; '.run stop' ends it, '.run list' names the recipes.
//
// Runs on the UI thread; the tool's exit is posted back to it (Process calls back on its own thread).
//

#ifndef GEDIT_TOOLRUN_H
#define GEDIT_TOOLRUN_H

#include <filesystem>
#include <memory>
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
        std::string Stop();
        void OnExit(const Running::Ref &done, const Process::Result &result);
        void OpenOutput(const Running::Ref &done);

    private:
        Running::Ref running = nullptr;
    };
}

#endif //GEDIT_TOOLRUN_H
