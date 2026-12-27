//
// Run recipes (hitlist #75, '.run'): a recipe reads or says why not, its args fill from the words or their defaults,
// the output stays a file in the runs folder whatever the values hold, and the shipped recipes read and name shipped
// tools.
//
#include <filesystem>
#include <fstream>
#include <testinterface.h>

#include "Core/AssetLoaderBase.h"
#include "Core/RuntimeConfig.h"
#include "Core/Tools/RunRecipe.h"
#include "Core/Tools/ToolCommand.h"

using namespace gedit;

extern "C" {
DLL_EXPORT int test_runrecipe(ITesting *t);
DLL_EXPORT int test_runrecipe_read(ITesting *t);
DLL_EXPORT int test_runrecipe_errors(ITesting *t);
DLL_EXPORT int test_runrecipe_prepare(ITesting *t);
DLL_EXPORT int test_runrecipe_output_safe(ITesting *t);
DLL_EXPORT int test_runrecipe_loadall(ITesting *t);
DLL_EXPORT int test_runrecipe_shipped(ITesting *t);
}

DLL_EXPORT int test_runrecipe(ITesting *t) {
    return kTR_Pass;
}

static const char *TYPES_RECIPE =
    "name: types\n"
    "title: The classes around a type\n"
    "args: [type, \"depth?\"]\n"
    "defaults:\n"
    "  type: \"{symbol}\"\n"
    "tool: typegraph.py --goatedit {goatedit} {type} --out {depth} -o {output}\n"
    "output: types_{type}.png\n";

DLL_EXPORT int test_runrecipe_read(ITesting *t) {
    std::string error;
    auto recipe = RunRecipe::FromText(TYPES_RECIPE, error);
    TR_ASSERT(t, recipe != nullptr);
    TR_ASSERT(t, recipe->Name() == "types");
    TR_ASSERT(t, recipe->ToolName() == "typegraph.py");
    TR_ASSERT(t, recipe->Args().size() == 2);
    TR_ASSERT(t, recipe->Args()[1].name == "depth");
    TR_ASSERT(t, recipe->Args()[1].isOptional);
    TR_ASSERT(t, !recipe->IsStdOut());
    // A default makes an arg one that may be left out
    TR_ASSERT(t, recipe->Usage() == "[type] [depth]");
    auto stdOut = RunRecipe::FromText("name: s\nargs: [rev]\ntool: typediff.py {rev}\noutput: s.txt\nstdout: true\n", error);
    TR_ASSERT(t, stdOut != nullptr);
    TR_ASSERT(t, stdOut->IsStdOut());
    TR_ASSERT(t, stdOut->Usage() == "<rev>");
    return kTR_Pass;
}

// What isn't a recipe says why - a typo never reaches a tool
DLL_EXPORT int test_runrecipe_errors(ITesting *t) {
    struct Case {
        const char *text;
        const char *saysWhat;
    };
    const Case cases[] = {
        {"name: Types\ntool: a.py\noutput: a.png\n", "'name'"},
        {"name: a\noutput: a.png\n", "'tool'"},
        {"name: a\ntool: a.py\n", "'output'"},
        {"name: a\ntool: a.py\noutput: ../a.png\n", "not a path"},
        {"name: a\ntool: a.py\noutput: sub/a.png\n", "not a path"},
        {"name: a\ntool: a.py {typo}\noutput: a.png\n", "{typo}"},
        // {output} is the command's, not the output name's
        {"name: a\ntool: a.py\noutput: a_{output}.png\n", "{output}"},
        {"name: a\nargs: [x]\ndefaults:\n  y: 1\ntool: a.py\noutput: a.png\n", "'y'"},
        {"name: a\nneeds: [cursor]\ntool: a.py\noutput: a.png\n", "'cursor'"},
        // An arg can't take a name the editor fills
        {"name: a\nargs: [file]\ntool: a.py\noutput: a.png\n", "'file'"},
        {"[1, 2]\n", "not a map"},
    };
    for (auto &testCase : cases) {
        std::string error;
        auto recipe = RunRecipe::FromText(testCase.text, error);
        TR_ASSERT(t, recipe == nullptr);
        if (error.find(testCase.saysWhat) == std::string::npos) {
            fprintf(stderr, "recipe '%s': error '%s' doesn't say '%s'\n", testCase.text, error.c_str(), testCase.saysWhat);
            TR_ASSERT(t, false);
        }
    }
    return kTR_Pass;
}

// The words fill the args in order; one left out takes its default (filled from the caret's values) or stays empty
// when optional - and its word drops out of the command; a must with neither is an error, so is a word too many
DLL_EXPORT int test_runrecipe_prepare(ITesting *t) {
    std::string error;
    auto recipe = RunRecipe::FromText(TYPES_RECIPE, error);
    TR_ASSERT(t, recipe != nullptr);
    std::filesystem::path runs = "/proj/.goatedit/runs";

    RunRecipe::Values values = {{"goatedit", "/Apps/My Editor/goatedit"}, {"symbol", "TerminalView"}, {"file", "a.cpp"}};
    TR_ASSERT(t, recipe->Prepare({}, runs, values).empty());
    TR_ASSERT(t, values["type"] == "TerminalView");
    TR_ASSERT(t, values["output"] == (runs / "types_TerminalView.png").string());
    auto arguments = recipe->ToolArguments(values);
    TR_ASSERT(t, (arguments == std::vector<std::string>{"--goatedit", "/Apps/My Editor/goatedit", "TerminalView", "--out", "-o",
                                                        (runs / "types_TerminalView.png").string()}));
    TR_ASSERT(t, recipe->Describe(values) == "The classes around a type (type TerminalView)");

    RunRecipe::Values given = {{"symbol", "TerminalView"}};
    TR_ASSERT(t, recipe->Prepare({"RootView", "3"}, runs, given).empty());
    TR_ASSERT(t, given["type"] == "RootView");
    TR_ASSERT(t, given["depth"] == "3");

    // No caret word and none given: the must has nothing
    RunRecipe::Values noCaret = {{"symbol", ""}};
    auto noType = recipe->Prepare({}, runs, noCaret);
    TR_ASSERT(t, noType.find("needs type") != std::string::npos);
    RunRecipe::Values tooMany;
    TR_ASSERT(t, !recipe->Prepare({"a", "b", "c"}, runs, tooMany).empty());

    auto needsFile = RunRecipe::FromText("name: w\nneeds: [file]\ntool: why.py {file}\noutput: w.txt\n", error);
    TR_ASSERT(t, needsFile != nullptr);
    RunRecipe::Values noFile = {{"file", ""}};
    TR_ASSERT(t, needsFile->Prepare({}, runs, noFile).find("no file is open") != std::string::npos);
    return kTR_Pass;
}

// A value in the output name can't climb out of the runs folder or hide the file - 'gedit::Node', '../x', '.x'
DLL_EXPORT int test_runrecipe_output_safe(ITesting *t) {
    TR_ASSERT(t, RunRecipe::SafeFileNamePart("gedit::Node") == "gedit__Node");
    TR_ASSERT(t, RunRecipe::SafeFileNamePart("../../etc/passwd") == "_._.._etc_passwd");
    TR_ASSERT(t, RunRecipe::SafeFileNamePart(".hidden") == "_hidden");
    TR_ASSERT(t, RunRecipe::SafeFileNamePart("src/Core/UI/") == "src_Core_UI_");
    TR_ASSERT(t, RunRecipe::SafeFileNamePart("a b-c.d") == "a_b-c.d");

    std::string error;
    auto recipe = RunRecipe::FromText(TYPES_RECIPE, error);
    TR_ASSERT(t, recipe != nullptr);
    std::filesystem::path runs = "/proj/.goatedit/runs";
    RunRecipe::Values values;
    TR_ASSERT(t, recipe->Prepare({"../../x"}, runs, values).empty());
    std::filesystem::path output = values["output"];
    TR_ASSERT(t, output.parent_path() == runs);
    // The tool still gets the type as given
    TR_ASSERT(t, values["type"] == "../../x");
    return kTR_Pass;
}

// The user's recipe replaces the system's of the same name; a broken file is named, the rest still load
DLL_EXPORT int test_runrecipe_loadall(ITesting *t) {
    auto folder = std::filesystem::temp_directory_path() / "goatedit_runrecipe_loadall";
    std::filesystem::remove_all(folder);
    std::filesystem::create_directories(folder / "system");
    std::filesystem::create_directories(folder / "user");
    std::ofstream(folder / "system" / "types.yml") << "name: types\ntitle: System\ntool: a.py\noutput: a.png\n";
    std::ofstream(folder / "system" / "other.yml") << "name: other\ntool: a.py\noutput: a.png\n";
    std::ofstream(folder / "user" / "types.yml") << "name: types\ntitle: Mine\ntool: a.py\noutput: a.png\n";
    std::ofstream(folder / "user" / "broken.yml") << "name: broken\n";
    std::ofstream(folder / "user" / "notes.txt") << "not a recipe\n";
    std::vector<std::string> errors;
    auto recipes = RunRecipe::LoadAll({folder / "system", folder / "user"}, errors);
    TR_ASSERT(t, recipes.size() == 2);
    auto types = RunRecipe::Find(recipes, "types");
    TR_ASSERT(t, types != nullptr);
    TR_ASSERT(t, types->Title() == "Mine");
    TR_ASSERT(t, types->Origin() == folder / "user" / "types.yml");
    TR_ASSERT(t, RunRecipe::Find(recipes, "broken") == nullptr);
    TR_ASSERT(t, errors.size() == 1);
    TR_ASSERT(t, errors[0].find("broken.yml") != std::string::npos);
    std::filesystem::remove_all(folder);
    return kTR_Pass;
}

// The shipped recipes read, and the tools they name are shipped too
DLL_EXPORT int test_runrecipe_shipped(ITesting *t) {
    auto &assetLoader = RuntimeConfig::Instance().GetAssetLoader();
    auto runFolders = assetLoader.ResolveExistingDirectories("Runs", AssetLoaderBase::kLocationType::kSystem);
    auto toolFolders = assetLoader.ResolveExistingDirectories("Tools", AssetLoaderBase::kLocationType::kSystem);
    TR_ASSERT(t, !runFolders.empty());
    std::vector<std::string> errors;
    auto recipes = RunRecipe::LoadAll(runFolders, errors);
    for (auto &error : errors) {
        fprintf(stderr, "%s\n", error.c_str());
    }
    TR_ASSERT(t, errors.empty());
    TR_ASSERT(t, RunRecipe::Find(recipes, "types") != nullptr);
    TR_ASSERT(t, RunRecipe::Find(recipes, "flow") != nullptr);
    TR_ASSERT(t, RunRecipe::Find(recipes, "structure") != nullptr);
    for (auto &recipe : recipes) {
        TR_ASSERT(t, !ToolCommand::Find(toolFolders, recipe->ToolName()).empty());
    }
    return kTR_Pass;
}
