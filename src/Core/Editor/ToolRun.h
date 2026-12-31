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
// Live (the graph view's 'l', #72 step 5): a run's output can be kept up to date - when a folder of the project changes
// (the folder monitor: a save, an agent writing files), kLiveDelayMs after the last change the run that wrote it runs
// again, with the same words, and the open file reloads where it is - never made the active file. Changes under
// '.goatedit/' (the runs' own output) and '.git/' (what the tools' git commands touch) don't count. A change during a
// run gives one more run after it. Live ends when the file is no longer open.
//
// Commits (the graph view's C / N / P / B, #117): a recipe with 'commit' draws a range up to one of its commits (from the
// range's base - the build-up), or that commit alone (against the one before it) - the range
// (git's list of the commits since the drawing's base, newest first) is handed in once, from the whole range's
// output; each commit's run keeps it and its place in it, so the next / previous commit needs no git call. A commit's
// sha comes from git, never from the drawing.
//
// Runs on the UI thread; the tool's exit is posted back to it (Process calls back on its own thread).
//

#ifndef GEDIT_TOOLRUN_H
#define GEDIT_TOOLRUN_H

#include <chrono>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <set>

#include "Core/Git/GitRevision.h"
#include "Core/Process.h"
#include "Core/Timer.h"
#include "Core/Tools/RunRecipe.h"

namespace gedit {
    class ToolRun {
    public:
        // The folder in a project root where the runs' output goes
        static constexpr const char *RUNS_FOLDER = ".goatedit/runs";
        // Quiet this long after the last change before a live output's run starts again
        static constexpr int kLiveDelayMs = 800;

    public:
        ToolRun() = default;
        virtual ~ToolRun() = default;

        // '.run <recipe> [args]', '.run list', '.run stop' - lines for the user
        std::vector<std::string> Run(const std::string &text);
        bool IsRunning() const {
            return running != nullptr;
        }

        // What runs and what is live, for '.ps' (hitlist #119)
        struct Status {
            std::string running;                // '.run featurediff audit-base' - empty when nothing runs
            std::chrono::steady_clock::time_point started = {};
            bool isLiveRun = false;             // the one running is a live graph's
            std::vector<std::filesystem::path> live;
            bool isLivePending = false;         // a change came during a run: one more after it
        };
        Status GetStatus() const;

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

        // The commits of a range and which of them an output draws
        struct CommitPlace {
            std::vector<GitRevision::Commit> commits;   // newest first, as git lists them
            int index = -1;                             // into commits; -1: the whole range
            bool isAlone = false;                       // the commit alone, else the range up to it
            std::filesystem::path whole;                // the output that draws the whole range
        };
        // Can the recipe that wrote 'output' draw a commit alone
        bool CanDrawCommit(const std::filesystem::path &output) const;
        // The range and the commit 'output' draws; none when it draws no commit alone (the whole range, or not a run)
        std::optional<CommitPlace> CommitOf(const std::filesystem::path &output) const;
        // Runs the recipe that wrote 'output' again up to commits[index] (from the range's base), or for that commit
        // alone; 'commits' is used when 'output' draws the whole range, else the range it has. Its own file opens when
        // it is done. True when it started; 'outMessage' says what happens, or why not
        bool DrawCommit(const std::filesystem::path &output, const std::vector<GitRevision::Commit> &commits, int index,
                        bool isAlone, std::string &outMessage);

        // Keep 'output' up to date (live) or stop; false when this editor didn't run what wrote it
        bool SetLive(const std::filesystem::path &output, bool isLive);
        bool IsLive(const std::filesystem::path &output) const;
        // The folder monitor's changed folders (the workspace's dirty folders): a live output's run is due
        void OnFoldersChanged(const std::set<std::filesystem::path> &folders, const std::filesystem::path &root);
        // How a run's output is known: its absolute path, normalised
        static std::string RunKey(const std::filesystem::path &output);
        // Does a change in 'folder' count for a live output - not under '<root>/.goatedit' or '<root>/.git'
        static bool IsLiveTrigger(const std::filesystem::path &folder, const std::filesystem::path &root);

    private:
        // What every commit drawn from one range shares: the commits, the whole range's values and output
        struct CommitRange {
            using Ref = std::shared_ptr<const CommitRange>;
            std::vector<GitRevision::Commit> commits;
            RunRecipe::Values values;
            std::filesystem::path whole;
        };
        struct Running {
            using Ref = std::shared_ptr<Running>;
            RunRecipe::Ref recipe;
            RunRecipe::Values values;
            std::filesystem::path outputFile;
            std::vector<std::string> arguments;
            Process::Ref process;
            std::string stdOut;
            std::string stdErr;
            bool isLive = false;                // reloads its output quietly - never opens or activates it
            std::chrono::steady_clock::time_point started = {};
            CommitRange::Ref range = nullptr;   // a commit drawn: its range and place in it
            int commitIndex = -1;
            bool isCommitAlone = false;         // the commit alone, else the range up to it
        };

    private:
        std::vector<RunRecipe::Ref> LoadRecipes(std::vector<std::string> &outErrors) const;
        std::vector<std::string> ListRecipes() const;
        std::string Start(const RunRecipe::Ref &recipe, const std::vector<std::string> &words);
        bool Launch(const RunRecipe::Ref &recipe, const RunRecipe::Values &values, const std::vector<std::string> &arguments,
                    std::string &outMessage, bool isLive = false);
        void RunLive();
        static bool IsOpen(const std::filesystem::path &output);
        std::string Stop();
        void OnExit(const Running::Ref &done, const Process::Result &result);
        void OpenOutput(const Running::Ref &done);

    private:
        // What wrote each output file - its recipe and values (RunKey)
        struct Ran {
            RunRecipe::Ref recipe;
            RunRecipe::Values values;
            std::vector<std::string> arguments;     // as it ran - a live run runs it so again
            CommitRange::Ref range = nullptr;
            int commitIndex = -1;
            bool isCommitAlone = false;
        };

    private:
        Running::Ref running = nullptr;
        std::map<std::string, Ran> runs;
        std::set<std::string> liveOutputs;          // RunKey
        bool isLivePending = false;                 // a change came during a run
        Timer::Ref liveTimer = nullptr;
    };
}

#endif //GEDIT_TOOLRUN_H
