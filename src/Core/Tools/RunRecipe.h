//
// A run recipe (hitlist #75): how '.run <name> [args]' runs a tool and what it opens after - a YAML file,
//
//     name: types
//     title: The classes around a type
//     args: [type, "depth?"]           # words after '.run types', in order; a '?' at the end: may be left out
//     defaults:
//       type: "{class}"                # an arg left out takes this - filled like the command
//     needs: [file]                    # caret values that must be there (file, line, symbol, class, function)
//     tool: typegraph.py --goatedit {goatedit} {type} -o {output}
//     output: types_{type}.png         # a file name in <root>/.goatedit/runs/
//     stdout: false                    # true: what the tool prints is written to the output file
//     focus: "--focus={node} --context={steps}"   # what a view adds to run it again around one node (#72, optional)
//     commit: "--head {head}"          # what a view adds to draw one commit alone (#117, optional; needs an arg 'revision')
//
// Placeholders: the args, {file} {line} {symbol} {class} {function} (the active document's caret, empty without one -
// 'needs' makes one a must; Editor/CaretValues says what each is), {root}, {goatedit} (the running editor) and {output} (the output file's path; not in 'output' itself). An
// unknown one is an error when the recipe is read. The command is split and filled as a question template's tool is
// (Core/Tools/ToolCommand). In 'output' each value is made a safe file name part ('gedit::Node' -> 'gedit__Node'), and
// 'output' can't name a folder - a recipe writes only into the runs folder.
//
// Focus (the graph view's Enter, docs/graph-view.md): a recipe with 'focus' can be run again with these words added,
// {node} the node's name (from the drawing - data, so each filled word stays one argument) and {steps} how far around
// it; the output is the recipe's own with '.focus-<node>' in it (FocusOutputName).
//
// A commit (the graph view's C / N / P / B, #117): a recipe with 'commit' can draw a range up to one of its commits -
// the arg 'revision' kept (the base), these words added with {head} the commit's sha, the output the recipe's own with
// '.upto-<sha>' in it - or that commit alone: 'revision' set to '<sha>^', '.commit-<sha>' (CommitOutputName). The sha
// comes from git, never from a file.
//
// Recipes live in the system 'Runs/' and the user's 'runs/' - never a project's: they run commands. Plain data -
// running the tool and opening its output is the caller's (ToolRun).
//

#ifndef GEDIT_RUNRECIPE_H
#define GEDIT_RUNRECIPE_H

#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "Core/Tools/ToolCommand.h"

namespace gedit {
    class RunRecipe {
    public:
        using Ref = std::shared_ptr<RunRecipe>;
        using Values = ToolCommand::Values;

        struct Arg {
            std::string name;
            bool isOptional = false;
        };

    public:
        RunRecipe() = default;
        virtual ~RunRecipe() = default;

        // nullptr and 'outError' when the text isn't a recipe
        static Ref FromText(const std::string &text, std::string &outError);
        static Ref FromFile(const std::filesystem::path &path, std::string &outError);
        // Every '*.yml' in the folders, by name; a later folder's recipe replaces an earlier one's (system, then
        // user). A file that isn't a recipe is left out, with a line in 'outErrors'.
        static std::vector<Ref> LoadAll(const std::vector<std::filesystem::path> &folders, std::vector<std::string> &outErrors);
        static Ref Find(const std::vector<Ref> &recipes, const std::string &name);

        // 'gedit::Node' -> 'gedit__Node': letters, digits, '.', '-' and '_' kept, anything else a '_'; no leading '.'
        static std::string SafeFileNamePart(const std::string &text);

        const std::string &Name() const { return name; }
        const std::string &Title() const { return title; }
        const std::vector<Arg> &Args() const { return args; }
        // What '.run list' shows after the name: '<type>' for a must, '[depth]' for one that may be left out
        std::string Usage() const;
        bool IsStdOut() const { return isStdOut; }
        const std::filesystem::path &Origin() const { return origin; }

        // The values for a run: 'inOutValues' comes with the caret's and root / goatedit, gets the args (from 'words',
        // else their defaults) and {output} - a path in 'runsFolder'. An error for the user, or empty.
        std::string Prepare(const std::vector<std::string> &words, const std::filesystem::path &runsFolder, Values &inOutValues) const;
        // The tool's name (a file in the tool folders) and its arguments, filled
        const std::string &ToolName() const { return command.front(); }
        std::vector<std::string> ToolArguments(const Values &values) const;
        // 'The classes around a type (type TerminalView)'
        std::string Describe(const Values &values) const;
        // Has a 'focus'; the words it adds, filled ({node}, {steps} among the values)
        bool CanFocus() const {
            return !focusCommand.empty();
        }
        std::vector<std::string> FocusArguments(const Values &values) const;
        // The arg a commit drawn alone sets to '<sha>^' (up to a commit keeps it - the base)
        static constexpr const char *COMMIT_BASE_ARG = "revision";
        // Has a 'commit'; the words it adds, filled ({head} among the values)
        bool CanDrawCommit() const {
            return !commitCommand.empty();
        }
        std::vector<std::string> CommitArguments(const Values &values) const;
        // 'featurediff.svg' (or one of its focus / commit drawings) for commit 1c0ba20c04... -> 'featurediff.commit-1c0ba20c04.svg'
        // alone, 'featurediff.upto-1c0ba20c04.svg' up to it
        static std::string CommitOutputName(const std::string &output, const std::string &sha, bool isAlone = true);
        // 'graphdiff.svg' around 'gedit::Document' one step -> 'graphdiff.focus-gedit__Document.svg'; two: '...-2.svg'
        static std::string FocusOutputName(const std::string &output, const std::string &node, int steps);

    private:
        bool IsKnownPlaceholder(const std::string &placeholderName, bool isInOutput) const;

    private:
        std::string name;
        std::string title;
        std::vector<Arg> args;
        Values defaults;
        std::vector<std::string> needs;
        std::vector<std::string> command;
        std::vector<std::string> focusCommand;
        std::vector<std::string> commitCommand;
        std::string output;
        bool isStdOut = false;
        std::filesystem::path origin;
    };
}

#endif //GEDIT_RUNRECIPE_H
