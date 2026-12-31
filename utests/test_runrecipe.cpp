//
// Run recipes (hitlist #75, '.run'): a recipe reads or says why not, its args fill from the words or their defaults,
// the output stays a file in the runs folder whatever the values hold, and the shipped recipes read and name shipped
// tools.
//
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <testinterface.h>

#include "Core/AssetLoaderBase.h"
#include "Core/Editor.h"
#include "Core/Editor/CaretValues.h"
#include "Core/Index/CodeIndex.h"
#include "Core/Index/CPPStructureScanner.h"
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
DLL_EXPORT int test_runrecipe_caret_index(ITesting *t);
DLL_EXPORT int test_runrecipe_focus(ITesting *t);
DLL_EXPORT int test_runrecipe_focus_errors(ITesting *t);
DLL_EXPORT int test_runrecipe_focus_output(ITesting *t);
DLL_EXPORT int test_runrecipe_commit(ITesting *t);
DLL_EXPORT int test_runrecipe_commit_errors(ITesting *t);
DLL_EXPORT int test_runrecipe_commit_output(ITesting *t);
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
    TR_ASSERT(t, RunRecipe::Find(recipes, "graphdiff") != nullptr);
    for (auto &recipe : recipes) {
        TR_ASSERT(t, !ToolCommand::Find(toolFolders, recipe->ToolName()).empty());
    }
    return kTR_Pass;
}

// {class} / {function} from the index (hitlist #107): on 'Update' in 'Item::Update' the class is Item, not 'Update';
// past the body nothing; without an index for the file the word under the caret stands in, as before
DLL_EXPORT int test_runrecipe_caret_index(ITesting *t) {
    CPPStructureScanner scanner(Editor::Instance().GetLanguageForExtension(".cpp")->Tokenizer());
    auto index = CodeIndex::Create();
    index->ReplaceFile("/p/item.h", scanner.Scan(U"namespace app {\n    class Item {\n        void Update();\n    };\n"
                                                 U"    class Node { };\n}\nnamespace other { class Node { }; }\n"));
    std::u32string line = U"void Item::Update() {";
    auto source = scanner.Scan(U"using namespace app;\n" + line + U"\n    int count = 0;\n}\n\n");
    index->ReplaceFile("/p/item.cpp", source);
    auto update = std::find_if(source.symbols.begin(), source.symbols.end(), [](const CodeSymbol &symbol) { return symbol.name == U"Update"; });
    TR_ASSERT(t, update != source.symbols.end());
    GoToResolver::Enclosing inUpdate;
    inUpdate.function = *update;

    RunRecipe::Values values = {{"symbol", "Update"}};
    CaretValues::AddFromIndex(index.get(), line, line.find(U"Update"), 1, "/p/item.cpp", {}, {}, values);
    // On the name, before the body: the function's class
    TR_ASSERT(t, values["class"] == "app::Item");
    TR_ASSERT(t, values["function"] == "app::Item::Update");
    // In the body
    RunRecipe::Values body = {{"symbol", "count"}};
    CaretValues::AddFromIndex(index.get(), U"    int count = 0;", 8, 2, "/p/item.cpp", inUpdate, {}, body);
    TR_ASSERT(t, body["class"] == "app::Item");
    TR_ASSERT(t, body["function"] == "app::Item::Update");
    // Past the body (the user's blank line, 12-27): in nothing
    RunRecipe::Values past = {{"symbol", ""}};
    CaretValues::AddFromIndex(index.get(), U"", 0, 4, "/p/item.cpp", {}, {}, past);
    TR_ASSERT(t, past["class"].empty());
    TR_ASSERT(t, past["function"].empty());

    // A name that is two types: the name, for the tool to take both
    std::u32string nodeLine = U"    class Node { };";
    RunRecipe::Values node = {{"symbol", "Node"}};
    CaretValues::AddFromIndex(index.get(), nodeLine, nodeLine.find(U"Node"), 4, "/p/item.h", {}, {}, node);
    TR_ASSERT(t, node["class"] == "Node");
    TR_ASSERT(t, node["function"].empty());

    // The header not indexed (a file opened alone): the class as the out-of-line method writes it
    auto alone = CodeIndex::Create();
    alone->ReplaceFile("/q/item.cpp", source);
    RunRecipe::Values unindexed = {{"symbol", ""}};
    CaretValues::AddFromIndex(alone.get(), U"    int count = 0;", 0, 2, "/q/item.cpp", inUpdate, {}, unindexed);
    TR_ASSERT(t, unindexed["function"] == "Item::Update");
    TR_ASSERT(t, unindexed["class"] == "Item");
    // A free function in a namespace: the namespace is no class
    auto free = CodeIndex::Create();
    auto freeSource = scanner.Scan(U"namespace app {\n    void Free() {\n        int z = 0;\n    }\n}\n");
    free->ReplaceFile("/r/free.cpp", freeSource);
    GoToResolver::Enclosing inFree;
    inFree.function = *std::find_if(freeSource.symbols.begin(), freeSource.symbols.end(), [](const CodeSymbol &symbol) { return symbol.name == U"Free"; });
    RunRecipe::Values freeValues = {{"symbol", ""}};
    CaretValues::AddFromIndex(free.get(), U"        int z = 0;", 0, 2, "/r/free.cpp", inFree, {}, freeValues);
    TR_ASSERT(t, freeValues["function"] == "app::Free");
    TR_ASSERT(t, freeValues["class"].empty());

    // A file the index doesn't have, and no index at all: the word
    RunRecipe::Values unknown = {{"symbol", "Thing"}};
    CaretValues::AddFromIndex(index.get(), U"Thing", 0, 0, "/p/notes.txt", {}, {}, unknown);
    TR_ASSERT(t, (unknown["class"] == "Thing") && (unknown["function"] == "Thing"));
    RunRecipe::Values noIndex = {{"symbol", "Thing"}};
    CaretValues::AddFromIndex(nullptr, U"Thing", 0, 0, "/p/item.cpp", {}, {}, noIndex);
    TR_ASSERT(t, noIndex["class"] == "Thing");

    // The shipped types recipe takes {class}: in Update's body it draws Item
    std::string error;
    auto recipe = RunRecipe::FromText("name: types\nargs: [type]\ndefaults:\n  type: \"{class}\"\ntool: t.py {type}\noutput: types_{type}.png\n", error);
    TR_ASSERT(t, recipe != nullptr);
    TR_ASSERT(t, recipe->Prepare({}, "/p/.goatedit/runs", body).empty());
    TR_ASSERT(t, body["type"] == "app::Item");
    TR_ASSERT(t, std::filesystem::path(body["output"]).filename() == "types_app__Item.png");
    // In no type and no word: said
    TR_ASSERT(t, recipe->Prepare({}, "/p/.goatedit/runs", past).find("the caret gives none") != std::string::npos);
    return kTR_Pass;
}

// A recipe with 'focus' (#72): the words it adds are filled with {node} and {steps}, each word one argument whatever the
// node's name holds - a name from a drawing can't become two arguments or a flag of its own
DLL_EXPORT int test_runrecipe_focus(ITesting *t) {
    std::string error;
    auto recipe = RunRecipe::FromText("name: g\nargs: [\"revision?\"]\ntool: graphdiff.py {revision} -o {output}\n"
                                      "output: g.svg\nfocus: \"--focus={node} --context={steps}\"\n", error);
    TR_ASSERT(t, recipe != nullptr);
    TR_ASSERT(t, recipe->CanFocus());
    RunRecipe::Values values;
    values["node"] = "a b --evil";
    values["steps"] = "2";
    auto arguments = recipe->FocusArguments(values);
    TR_ASSERT(t, arguments.size() == 2);
    TR_ASSERT(t, arguments[0] == "--focus=a b --evil");
    TR_ASSERT(t, arguments[1] == "--context=2");
    auto plain = RunRecipe::FromText("name: p\ntool: a.py\noutput: a.png\n", error);
    TR_ASSERT(t, plain != nullptr && !plain->CanFocus());
    // The shipped graphdiff recipe can focus
    auto &assetLoader = RuntimeConfig::Instance().GetAssetLoader();
    auto folders = assetLoader.ResolveExistingDirectories("Runs", AssetLoaderBase::kLocationType::kSystem);
    std::vector<std::string> errors;
    auto shipped = RunRecipe::Find(RunRecipe::LoadAll(folders, errors), "graphdiff");
    TR_ASSERT(t, shipped != nullptr && shipped->CanFocus());
    return kTR_Pass;
}

DLL_EXPORT int test_runrecipe_focus_errors(ITesting *t) {
    std::string error;
    TR_ASSERT(t, RunRecipe::FromText("name: g\ntool: a.py\noutput: g.svg\nfocus: \"--x={typo}\"\n", error) == nullptr);
    TR_ASSERT(t, error.find("{typo}") != std::string::npos);
    // With a focus, an arg can't be called what it fills
    TR_ASSERT(t, RunRecipe::FromText("name: g\nargs: [node]\ntool: a.py {node}\noutput: g.svg\nfocus: \"--f={node}\"\n", error) == nullptr);
    TR_ASSERT(t, error.find("'node'") != std::string::npos);
    // Without one it may
    TR_ASSERT(t, RunRecipe::FromText("name: g\nargs: [node]\ntool: a.py {node}\noutput: g.svg\n", error) != nullptr);
    return kTR_Pass;
}

// A focus run's file: the recipe's own name with the node in it - from the recipe's name again when focused again
DLL_EXPORT int test_runrecipe_focus_output(ITesting *t) {
    TR_ASSERT(t, RunRecipe::FocusOutputName("graphdiff.svg", "gedit::Document", 1) == "graphdiff.focus-gedit__Document.svg");
    TR_ASSERT(t, RunRecipe::FocusOutputName("graphdiff.svg", "gedit::Document", 2) == "graphdiff.focus-gedit__Document-2.svg");
    TR_ASSERT(t, RunRecipe::FocusOutputName("graphdiff.focus-gedit__Document.svg", "gedit::BufferBase", 1) ==
                 "graphdiff.focus-gedit__BufferBase.svg");
    // Never a path out of the runs folder
    auto name = RunRecipe::FocusOutputName("g.svg", "../../etc/passwd", 1);
    TR_ASSERT(t, name.find('/') == std::string::npos);
    return kTR_Pass;
}

// A recipe with 'commit' (#117): the words it adds are filled with {head}; the shipped featurediff and graphdiff have it
DLL_EXPORT int test_runrecipe_commit(ITesting *t) {
    std::string error;
    auto recipe = RunRecipe::FromText("name: g\nargs: [\"revision?\"]\ntool: graphdiff.py {revision} -o {output}\n"
                                      "output: g.svg\ncommit: \"--head {head}\"\n", error);
    TR_ASSERT(t, recipe != nullptr);
    TR_ASSERT(t, recipe->CanDrawCommit());
    RunRecipe::Values values;
    values["revision"] = "1c0ba20^";
    values["head"] = "1c0ba20";
    values["output"] = "/p/g.svg";
    auto arguments = recipe->CommitArguments(values);
    TR_ASSERT(t, arguments.size() == 2);
    TR_ASSERT(t, arguments[0] == "--head");
    TR_ASSERT(t, arguments[1] == "1c0ba20");
    TR_ASSERT(t, recipe->ToolArguments(values)[0] == "1c0ba20^");
    auto plain = RunRecipe::FromText("name: p\ntool: a.py\noutput: a.png\n", error);
    TR_ASSERT(t, plain != nullptr && !plain->CanDrawCommit());
    auto &assetLoader = RuntimeConfig::Instance().GetAssetLoader();
    auto folders = assetLoader.ResolveExistingDirectories("Runs", AssetLoaderBase::kLocationType::kSystem);
    std::vector<std::string> errors;
    auto all = RunRecipe::LoadAll(folders, errors);
    for (auto name : {"featurediff", "graphdiff"}) {
        auto shipped = RunRecipe::Find(all, name);
        TR_ASSERT(t, shipped != nullptr && shipped->CanDrawCommit());
    }
    return kTR_Pass;
}

DLL_EXPORT int test_runrecipe_commit_errors(ITesting *t) {
    std::string error;
    // It sets 'revision' - the recipe must have it
    TR_ASSERT(t, RunRecipe::FromText("name: g\ntool: a.py\noutput: g.svg\ncommit: \"--head {head}\"\n", error) == nullptr);
    TR_ASSERT(t, error.find("'revision'") != std::string::npos);
    // ... and fills 'head'
    TR_ASSERT(t, RunRecipe::FromText("name: g\nargs: [revision, head]\ntool: a.py {revision} {head}\noutput: g.svg\n"
                                     "commit: \"--head {head}\"\n", error) == nullptr);
    TR_ASSERT(t, RunRecipe::FromText("name: g\nargs: [revision]\ntool: a.py {revision}\noutput: g.svg\n"
                                     "commit: \"--x={typo}\"\n", error) == nullptr);
    TR_ASSERT(t, error.find("{typo}") != std::string::npos);
    return kTR_Pass;
}

// A commit's file: the recipe's own name with the commit in it - from a focus or another commit's file too
DLL_EXPORT int test_runrecipe_commit_output(ITesting *t) {
    auto sha = std::string("1c0ba20c04dd734f487d2203b596c5c6740a3c36");
    TR_ASSERT(t, RunRecipe::CommitOutputName("featurediff.svg", sha) == "featurediff.commit-1c0ba20c04.svg");
    TR_ASSERT(t, RunRecipe::CommitOutputName("featurediff.commit-e6bf399cbb.svg", sha) == "featurediff.commit-1c0ba20c04.svg");
    TR_ASSERT(t, RunRecipe::CommitOutputName("featurediff.focus-gedit__Document.svg", sha) == "featurediff.commit-1c0ba20c04.svg");
    TR_ASSERT(t, RunRecipe::CommitOutputName("g.svg", "../../x").find('/') == std::string::npos);
    // Up to a commit: its own name, so the two drawings of one commit are both kept
    TR_ASSERT(t, RunRecipe::CommitOutputName("featurediff.svg", sha, false) == "featurediff.upto-1c0ba20c04.svg");
    TR_ASSERT(t, RunRecipe::CommitOutputName("featurediff.commit-e6bf399cbb.svg", sha, false) == "featurediff.upto-1c0ba20c04.svg");
    TR_ASSERT(t, RunRecipe::CommitOutputName("featurediff.upto-e6bf399cbb.svg", sha) == "featurediff.commit-1c0ba20c04.svg");
    return kTR_Pass;
}
