//
// Created by gnilk on 17.03.23.
//

// On Linux setup asset loader search-paths according to XDG stuff
// see: https://specifications.freedesktop.org/basedir-spec/basedir-spec-latest.html


#include <algorithm>
#include <vector>
#include <string>
#include <filesystem>
#include <fstream>

#include "Core/Editor/HealthReport.h"
#include "Editor.h"
#include "Core/RuntimeConfig.h"
#include "Core/Runloop.h"
#include "Core/UI/UIHost.h"
#include "Core/Config/Config.h"
#include "Core/Session/SessionManager.h"
#include "Core/Session/LayoutSessionSink.h"
#include "Core/KeyMapping.h"
#include "Core/KeyMappingCache.h"
#include "Core/StrUtil.h"
#include "Core/ActionHelper.h"

#include "Core/Language/LanguageBase.h"
#include "Core/Language/LanguageSupport/CPPLanguage.h"
#include "Core/Language/Data/DataLanguage.h"
#include "Core/Language/Data/LanguageFileSet.h"
#include "Core/Language/IndentCache.h"
#include "Core/Language/AutoPairCache.h"
#include "Core/Language/LanguageSupport/MarkdownLanguage.h"
#include "Core/Language/LanguageSupport/YAMLLanguage.h"
#include "Core/Language/LanguageSupport/DefaultLanguage.h"
#include "Core/Plugins/PluginExecutor.h"
#include "Core/UI/Views/RootView.h"
#include "Core/Editor/Views/WorkspaceView.h"
#include "Core/Editor/Views/PanelView.h"
#include "Core/Agent/AgentIntegrations.h"
#include "Core/Agent/NoAgent.h"
#include "Core/Index/StructureDump.h"


// SDL3 backend
#ifdef GEDIT_USE_SDL3
#include "Core/Graphics/SDL3/SDLScreen.h"
#include "Core/Graphics/SDL3/SDLKeyboardDriver.h"
#endif

#ifdef GEDIT_USE_SDL2
#include "Core/Graphics/SDL2/SDLScreen.h"
#include "Core/Graphics/SDL2/SDLKeyboardDriver.h"
#endif

#ifdef GEDIT_USE_ANSI
#include "Core/Graphics/Gansi/GansiScreen.h"
#include "Core/Graphics/Gansi/GansiKeyboardDriver.h"
#endif

#include "Core/XDGEnvironment.h"
#include "Core/InstallPaths.h"
#include "Core/UnicodeHelper.h"
#include "Core/PathUtil.h"
// API stuff
#include "Core/API/EditorAPI.h"
#include "Core/API/TerminalAPI.h"
#include "Core/API/ConfigAPI.h"
#include "Core/API/ThemesAPI.h"
#include "Core/Git/GitBase.h"
#include "Core/Graphics/Headless/HLScreen.h"
#include "Core/Platform.h"

#if defined(GEDIT_MACOS)
    #include "CoreFoundation/CoreFoundation.h"
    #include <unistd.h>
    #include <libgen.h>
    #include <mach-o/dyld.h>
#endif


using namespace gedit;

#include "Version.h"
#include "Core/UserDirs.h"

#define xstr(a) str(a)
#define str(a) #a
static const std::string glbApplicationName = xstr(GEDIT_APP_NAME);
#undef str
#undef xstr

static const std::string glbVersionString = GEDIT_VERSION_STR;
static std::u32string glbApplicationNameU32 = U"";
static std::u32string glbVersionStringU32 = U"";



Editor &Editor::Instance() {
    static Editor glbSystem;
    return glbSystem;
}

// A document's parse thread asks the code index (its names source, its structure handler) - it has to end before the
// index does, and members go in reverse order: the index and indexer before the workspace and its documents. A clean
// quit closed the documents already (Close); a process that ends without it - the unit tests, all modules in one
// process - had a parse thread read the freed indexer at exit.
Editor::~Editor() {
    if (workspace == nullptr) {
        return;
    }
    for (auto &document : workspace->GetOpenDocuments()) {
        document->GetBuffer()->Close();
    }
}

static std::filesystem::path AbsoluteArg(const std::string &arg, const std::filesystem::path &cwd) {
    std::filesystem::path argPath(arg);
    return (argPath.is_absolute() ? argPath : (cwd / argPath)).lexically_normal();
}

// Only a clean single-folder launch ('goatedit <folder>') is a project (hitlist #23). A file, a second folder or no
// argument at all is not: with two folders their project settings could disagree, and a file next to a folder is a
// one-off. Keeps the config, the session and the project dir to one unambiguous root.
bool Editor::IsProjectLaunch(const std::vector<std::string> &args, const std::filesystem::path &cwd) {
    return (args.size() == 1) && std::filesystem::is_directory(AbsoluteArg(args.front(), cwd));
}

// The project dir ('<root>/.goatedit') for this launch, or nullopt. The root is the one folder argument of a project
// launch (IsProjectLaunch). Only where ProjectFolders allows one - a real sub-folder of home (or, on Windows, of a
// project folder), so '/', '$HOME' itself and /var/log never become a project - the same guard as EstablishProjectDir. Resolving never creates anything: the
// dir must already exist (the folder open may still auto-create it later).
std::optional<std::filesystem::path> Editor::ResolveProjectDir(const std::vector<std::string> &args,
                                                               const std::filesystem::path &cwd,
                                                               const ProjectFolders &projectFolders) {
    if (!IsProjectLaunch(args, cwd)) {
        return {};
    }
    auto root = AbsoluteArg(args.front(), cwd);
    auto projectDir = root / ".goatedit";
    if (!projectFolders.CanHoldProject(root) || !std::filesystem::is_directory(projectDir)) {
        return {};
    }
    return projectDir;
}

std::vector<std::filesystem::path> Editor::UnusedProjectDirs(const std::vector<std::string> &args,
                                                             const std::filesystem::path &cwd,
                                                             const ProjectFolders &projectFolders) {
    std::vector<std::filesystem::path> unused;
    if (IsProjectLaunch(args, cwd)) {
        return unused;
    }
    for (auto &arg : args) {
        auto root = AbsoluteArg(arg, cwd);
        auto projectDir = root / ".goatedit";
        if (std::filesystem::is_directory(root) && projectFolders.CanHoldProject(root) && std::filesystem::is_directory(projectDir)) {
            unused.push_back(projectDir);
        }
    }
    return unused;
}

// Where new user files (config, imported themes) are written - see docs/install-layout.md
std::filesystem::path Editor::GetDefaultUserConfigDir() {
    auto &assetDirs = UserDirs::Current().assetDirs;
    return assetDirs.empty() ? std::filesystem::path() : assetDirs.front();
}

bool Editor::Initialize(int argc, const char **argv) {
    if (isInitialized) {
        return true;
    }
    // First - before anything starts a child process (the shell, git) that would inherit it
    isStartedFromUI = TakeStartedFromUI();
    ParseArguments(argc, argv);

    // Default should be that the logger is completely disabled but if --enable-logging or similar is given we enable it...
    ConfigurePreInitLogger();

    // Makes it easier to detect starting in file-appending log-file...
    logger->Debug("*************** EDITOR STARTING ***************");

    auto pathHome = UserDirs::Home();
    auto &assetLoader = RuntimeConfig::Instance().GetAssetLoader();

    ConfigureAssetSearchPaths();

    // System + user config first: where a project may live is the user's to say (windows.project_folders), and the
    // project root - so the project config - depends on it
    if (!TryLoadConfig("config.yml")) {
        logger->Error("Configuration file missing - please reinstall!!");
        return false;
    }
    auto projectFolders = ProjectFolders::Current();

    // When started from the UI (someone clicking the icon) there is no meaningful CWD
    // pointing at a project - notably macOS Finder launches start at filesystem root.
    // Relative-path operations (open/save, default workspace) would then resolve under
    // '/' where nothing useful lives, so relocate to $HOME when CWD is outside the home tree
    // (and, on Windows, outside every project folder).
    auto cwd = std::filesystem::current_path();
    auto cwdBeforeRelocation = cwd;
    if (!projectFolders.IsWithin(cwd) && !isUnitTest) {
        std::filesystem::current_path(pathHome);
        cwd = std::filesystem::current_path();
    }

    // A '.goatedit' directory in the project (mirroring '~/.goatedit') is the opt-in
    // marker for project-local assets/config/history. Resolved from the arguments BEFORE anything is
    // opened; the project config is merged on top of the system + user config.
    isProjectLaunch = IsProjectLaunch(pendingFiles, cwd);
    auto projectDir = ResolveProjectDir(pendingFiles, cwd, projectFolders);
    if (projectDir.has_value()) {
        assetLoader.AddSearchPath(projectDir.value(), AssetLoaderBase::kLocationType::kProject);
        if (loadUserConfig) {
            Config::Instance().TryMergeProjectConfig("config.yml");
        }
    }
    logger->Debug("Configuration loaded, proceeding with rest of startup");

    ConfigureLogger();
    ConfigureLogFilter();

    // From this point on we have proper logging to files....
    logger->Debug("*********** Config file was loaded, pre-boot completed **************");

    // Windows: code often lives outside home ('C:\src') - say how to make such a folder a project (windows-port.md §3.2)
    bool isProjectFolderHinted = (UserDirs::CurrentPlatform() == UserDirs::kPlatform::kWindows);
    auto userConfigFile = GetDefaultUserConfigDir() / "config.yml";
    if (cwd != cwdBeforeRelocation) {
        logger->Warning("Working Directory (%s) outside of home directory, changed to home-root (%s)", cwdBeforeRelocation.string().c_str(), pathHome.string().c_str());
        auto hint = isProjectFolderHinted ? projectFolders.StartedOutsideHint(cwdBeforeRelocation, userConfigFile) : std::string();
        Notice(!hint.empty() ? hint : fmt::format("started outside your home directory ('{}') - working in '{}'", cwdBeforeRelocation.string(), pathHome.string()));
    }
    if (isProjectFolderHinted && isProjectLaunch && !projectDir.has_value()) {
        auto hint = projectFolders.NotAProjectHint(pathutil::CanonicalPath(AbsoluteArg(pendingFiles.front(), cwd)), userConfigFile);
        if (!hint.empty()) {
            logger->Warning("%s", hint.c_str());
            Notice(hint);
        }
    }
    logger->Debug("CWD is: %s", cwd.string().c_str());
    if (projectDir.has_value()) {
        logger->Debug("Project dir: %s", projectDir->string().c_str());
    }
    for (auto &unusedDir : UnusedProjectDirs(pendingFiles, cwd, projectFolders)) {
        logger->Warning("Not a single-folder launch - project settings in '%s' not used", unusedDir.string().c_str());
        Notice(fmt::format("not a single-folder launch - project settings in '{}' not used", unusedDir.string()));
    }

    // Load and configure theme related details..
    if (!ConfigureTheme()) {
        return false;
    }

    // Language configuration must currently be done before we load editor documents
    ConfigureLanguages();
    libraryNames = LibraryNames::Load(projectDir);

    // Create workspace
    workspace = Workspace::Create();
    WireFolderMonitor();
    WireRepoMonitor();
    WireCodeIndex();

    bool createDefaultWorkspace = true;
    for (auto &file : pendingFiles) {
        if (OpenDocumentOrFolder(file)) {
            createDefaultWorkspace = false;
        } else {
            logger->Error("Error: No such file '%s'", file.c_str());
            Notice(fmt::format("can't open '{}'", file));
        }
    }

    // Restore the per-root session (open files + cursors) if a folder/project was opened above. A no-op
    // when there is no project or no saved session - leaves createDefaultWorkspace to handle the rest.
    RestoreSession();
    // After the session - the active document's folder is indexed first
    IndexProjectRoots();

    // Glue for the ILayoutSink seam (docs/ui-refactor.md AI-5): the toolkit's ViewBase calls
    // NotifySessionChanged() (e.g. after a splitter move) through this injected handler rather than
    // including Core/Session/SessionManager.h itself.
    ViewBase::SetLayoutChangedHandler([]() {
        SessionManager::Instance().NotifyChanged();
    });

    // Glue for AI-6's quick-command leave policy: RootView::LeaveQuickCommand() (a UI event - cycling
    // the active top view) just invokes this hook; the actual policy (the quickmode config flag +
    // Editor::LeaveCommandMode()) stays app-side.
    UIHost::Instance().SetOnLeaveQuickCommand([]() {
        auto bAutoLeave = Config::Instance()["quickmode"].GetBool("leave_when_switching_view", true);
        if ((Editor::Instance().GetState() == Editor::State::QuickCommandState) && bAutoLeave) {
            Editor::Instance().LeaveCommandMode();
        }
    });

    // Glue for the modal host: RootView says a modal is up or gone and which keymap its top one names, the swap is ours
    UIHost::Instance().SetOnModalActive([](bool hasModal, const std::string &keymapName) {
        Editor::Instance().SetModalActive(hasModal, keymapName);
    });

    // Wire the debounced autosave: meaningful events call SessionManager::NotifyChanged(), which (once
    // a project is open and the view tree exists) posts this handler to the main thread. SaveSession is
    // idempotent + guarded, so an early/spurious schedule is harmless.
    SessionManager::Instance().SetAutoSaveHandler([]() {
        Editor::Instance().SaveSession();
    });

    ConfigureAgent();
    ConfigureGlobalAPIObjects();

    // create a document if cmd-line didn't specify any
    // this will cause editor to start with at least one new file...
    if (createDefaultWorkspace) {
        // Default workspace will be created if not already..
        workspace->GetDefaultWorkspace();
        int counter = 0;
        char tmpName[32];
        do {
            snprintf(tmpName, 32, "newfile_%d", counter);
            counter++;
        } while(std::filesystem::exists(tmpName));
        auto node = workspace->NewDocument(tmpName);
        workspace->AddOpenDocument(node->GetDocument());
    }
    // Did we open any documents during the argument parsing?
    auto &openDocuments = workspace->GetOpenDocuments();
    if ((GetActiveDocument() == nullptr) && (openDocuments.size() != 0)) {
        // Just set the first as the active document.. (a restored session may already have set one)
        SetActiveDocument(openDocuments[0]);
    }



    auto editKeyMap = GetKeyMapForState(Editor::State::ViewState);
    if (editKeyMap == nullptr) {
        return false;
    }
    isInitialized = true;

    // This is a problem - we really don't handle a 'no-file' scenario - the EditorView expects a document!!
    if (openDocuments.size() == 0) {
    }

    return true;
}

// One system asset directory, found relative to the executable; the user layer is the preferred XDG config
// dir plus legacy dirs that are still read. See docs/install-layout.md.
void Editor::ConfigureAssetSearchPaths() {
    auto &userDirs = UserDirs::Current();
    auto &assetLoader = RuntimeConfig::Instance().GetAssetLoader();

    std::optional<std::filesystem::path> systemDir;
    if (!argAssetDir.empty()) {
        systemDir = argAssetDir;
    } else {
        auto exeDir = InstallPaths::ExecutableDir();
        logger->Debug("Executable dir: %s", exeDir.string().c_str());
        systemDir = InstallPaths::FindSystemAssetDir(InstallPaths::SystemAssetCandidates(exeDir, userDirs.systemDataDirs));
    }
    if (systemDir.has_value()) {
        logger->Debug("System assets: %s", systemDir->string().c_str());
        assetLoader.AddSearchPath(*systemDir, AssetLoaderBase::kLocationType::kSystem);
    } else {
        logger->Error("No system assets found next to the executable or in $XDG_DATA_DIRS");
    }

    auto &assetDirs = userDirs.assetDirs;
    for (size_t i = 0; i < assetDirs.size(); i++) {
        if (!assetLoader.AddSearchPath(assetDirs[i], AssetLoaderBase::kLocationType::kUser)) {
            continue;
        }
        if (i > 0) {
            logger->Warning("Legacy user dir '%s' is still read - move its files to '%s'",
                            assetDirs[i].string().c_str(), assetDirs.front().string().c_str());
            Notice(fmt::format("the old user dir '{}' is still read - move its files to '{}'", assetDirs[i].string(), assetDirs.front().string()));
        }
    }
}

// Grab stuff which controls initialization
void Editor::ParseArguments(int argc, const char **argv) {
    pendingFiles.clear();
    for (int i = 1; i < argc; i++) {
        std::string arg(argv[i]);
        if (strutil::startsWith(arg, "--")) {
            std::string cmdSwitch = arg.substr(2);
            if (cmdSwitch == "console-logging") {
                keepConsoleLogger = true;
            } else if (cmdSwitch == "skip-user-config") {
                loadUserConfig = false;
            } else if (cmdSwitch == "unit-test") {
                isUnitTest = true;
            } else if (cmdSwitch == "backend") {
                if (i + 1 < argc) {
                    argBackend = argv[++i];
                    std::transform(argBackend.begin(), argBackend.end(), argBackend.begin(), ::tolower);
                }
            } else if (cmdSwitch == "asset-dir") {
                // Absolute now, like the file args - Initialize may move cwd to $HOME
                if (i + 1 < argc) {
                    std::error_code ec;
                    argAssetDir = std::filesystem::absolute(std::filesystem::path(argv[++i]), ec).lexically_normal();
                }
            } else if (cmdSwitch == "cwd") {
                // Set the launch working directory - used by the macOS 'goat' wrapper, which launches
                // through LaunchServices ('open'), where the process always starts in '/'. Applied
                // immediately so positional args that FOLLOW it resolve against this directory.
                if (i + 1 < argc) {
                    std::error_code ec;
                    std::filesystem::current_path(argv[++i], ec);
                    if (ec) {
                        fprintf(stderr, "--cwd '%s' failed: %s\n", argv[i], ec.message().c_str());
                    }
                }
            } else if (cmdSwitch == "import-theme") {
                // Absolute now, like the file args - Initialize may move cwd to $HOME
                if (i + 1 < argc) {
                    std::error_code ec;
                    auto absPath = std::filesystem::absolute(std::filesystem::path(argv[++i]), ec).lexically_normal();
                    importThemeFile = ec ? std::string(argv[i]) : absPath.string();
                }
            } else if (cmdSwitch == "name") {
                if (i + 1 < argc) {
                    importThemeName = argv[++i];
                }
            } else if ((cmdSwitch == "dump") || (cmdSwitch == "export")) {
                // Absolute now, like the file args - Initialize may move cwd to $HOME
                if (i + 1 < argc) {
                    std::error_code ec;
                    dumpPath = std::filesystem::absolute(std::filesystem::path(argv[++i]), ec).lexically_normal();
                    isDumpExport = (cmdSwitch == "export");
                }
            } else if (cmdSwitch == "at") {
                if (i + 1 < argc) {
                    dumpRevision = argv[++i];
                }
            } else if (cmdSwitch == "force") {
                isImportThemeForced = true;
            } else if (cmdSwitch == "help") {
                PrintHelpToConsole();
                exit(1);
            }
        } else if ((arg == "-h") || (arg == "-H") || (arg == "-?")) {
            PrintHelpToConsole();
            exit(1);
        } else {
            // Resolve positional file/folder args to absolute paths NOW, against the launch cwd.
            // Initialize() may relocate cwd to $HOME later (for UI/Finder launches with no useful
            // cwd); capturing the argument first means `goatedit .` opens the directory it was
            // launched from, not whatever cwd becomes afterwards.
            std::error_code ec;
            auto absPath = std::filesystem::absolute(std::filesystem::path(arg), ec).lexically_normal();
            pendingFiles.push_back(ec ? arg : absPath.string());
        }
    }
}

void Editor::PrintHelpToConsole() {
    printf("%s - v%s, cmdline startup options\n", glbApplicationName.c_str(), glbVersionString.c_str());
    printf("use: %s <options> [files...]\n", glbApplicationName.c_str());
    printf("Options:\n");
    printf("  --console-logging, enables console logging to console, this is needed to get pre-initalization logging (before config has been loaded)\n");
    printf("  --skip-user-config, won't load user or project specific config (starts with defaults)\n");
    printf("  --backend <sdl | ansi | headless>, override the configuration file backend\n");
    printf("  --asset-dir <dir>, use <dir> for the system assets (config.yml, themes, keymaps) instead of looking next to the executable\n");
    printf("  --cwd <dir>, set the working directory (project root) before resolving file arguments\n");
    printf("  --import-theme <file> [--name <name>] [--force], convert a VS Code theme (.json) or Sublime color scheme\n");
    printf("      (.sublime-color-scheme) into <name>.theme.yml + <name>.colors.json in themes/ next to the user config, then quit\n");
    printf("  --dump <file-or-folder>, print the C/C++ structure (symbols + edges) of the files, then quit\n");
    printf("  --export <file-or-folder>, the same as JSON lines, one fact per line (docs/index-export.md), then quit\n");
    printf("      both: '.gitignore' and workspace.exclude honoured; --at <rev> reads the files git tracks at <rev> instead\n");
}


bool Editor::OpenScreen() {
    ConfigureSubSystems();
    return true;
}

void Editor::Close() {
    logger->Debug("Closing editor");
    if (indexer != nullptr) {
        indexer->Stop();
    }
    // Their threads post to the runloop and wake the screen - not left to the statics' destruction, after both are gone
    workspace->StopMonitors();
    // Capture + persist the session while the documents are still open (clean-exit save).
    SaveSession();
    for(auto &document : workspace->GetOpenDocuments()) {
        document->Close();
    }
    RuntimeConfig::Instance().GetKeyboard()->Close();
}

// --- Session cache (docs/session-cache.md) ---------------------------------------------------------

bool Editor::EstablishProjectDir() {
    if (!Config::Instance()["session"].GetBool("enabled", true)) {
        return false;
    }
    auto cwd = std::filesystem::current_path();
    // Same guard as init-time kProject registration: only where ProjectFolders allows a project.
    if (!ProjectFolders::Current().CanHoldProject(cwd)) {
        return false;
    }
    auto projectDir = cwd / ".goatedit";
    if (!std::filesystem::is_directory(projectDir)) {
        if (!Config::Instance()["session"].GetBool("auto_create_project_dir", true)) {
            return false;
        }
        std::error_code ec;
        std::filesystem::create_directories(projectDir, ec);
        if (ec) {
            logger->Error("Failed to create project dir '%s': %s", projectDir.string().c_str(), ec.message().c_str());
            return false;
        }
        logger->Debug("Created project dir '%s'", projectDir.string().c_str());
    }
    // Make this the single kProject write-path (replace, don't stack) - <cwd>/.goatedit/session.yml.
    RuntimeConfig::Instance().GetAssetLoader().ReplaceSearchPath(projectDir, AssetLoaderBase::kLocationType::kProject);
    return true;
}

// Helper: the WorkspaceView top-view, or nullptr (not yet built / no root view). The expand/collapse
// state is owned by that view but persisted on RootSession, so the orchestrator reaches it here.
static WorkspaceView *GetWorkspaceView() {
    if (!RuntimeConfig::Instance().HasRootView()) {
        return nullptr;
    }
    auto *rootView = RuntimeConfig::Instance().GetRootViewAs<RootView>();
    if (rootView == nullptr) {
        return nullptr;
    }
    auto ref = rootView->GetTopViewByName(glbWorkSpaceView);
    return dynamic_cast<WorkspaceView *>(ref.get());
}

// Helper: a panel - terminals in tabs (docs/panel-tabs.md) - by its top view name, or nullptr (not built / no root view
// / headless / no right panel in this layout). Scrollback persistence (terminal-scrollback.md §8) is driven through it
// from SaveSession.
static PanelView *GetPanelView(const std::string &topViewName = glbTerminalView) {
    if (!RuntimeConfig::Instance().HasRootView()) {
        return nullptr;
    }
    auto *rootView = RuntimeConfig::Instance().GetRootViewAs<RootView>();
    if (rootView == nullptr) {
        return nullptr;
    }
    return dynamic_cast<PanelView *>(rootView->GetTopViewByName(topViewName).get());
}

// The panels there are: the right one first (an agent's tab lives there - promote looks there first), then the bottom
static std::vector<PanelView *> GetPanelViews() {
    std::vector<PanelView *> panels;
    for (auto &name : {glbTerminalRightView, glbTerminalView}) {
        if (auto *panelView = GetPanelView(name)) {
            panels.push_back(panelView);
        }
    }
    return panels;
}

bool Editor::ShowMessagesTab() {
    // The bottom panel's first - the build lives there
    for (auto &name : {glbTerminalView, glbTerminalRightView}) {
        auto *panelView = GetPanelView(name);
        if ((panelView != nullptr) && panelView->ShowMessages()) {
            ActionHelper::SwitchToNamedView(name);
            TriggerUIRedraw();
            return true;
        }
    }
    return false;
}

bool Editor::PromoteToTerminal(const std::u32string &text) {
    // An agent's tab when one is the promote target (panel-tabs.md §7) - the right panel's first - else the bottom
    // panel's shown terminal
    TerminalView *terminalView = nullptr;
    for (auto *panelView : GetPanelViews()) {
        if ((terminalView = panelView->FindPromoteTarget()) != nullptr) {
            break;
        }
    }
    if (terminalView == nullptr) {
        auto *panelView = GetPanelView();
        terminalView = (panelView != nullptr) ? panelView->ActiveTerminal() : nullptr;
    }
    if ((terminalView == nullptr) || text.empty()) {
        return false;
    }
    // The terminal's own setting - an agent's tab can differ from the shell's
    auto isSubmit = terminalView->GetController().Settings().GetBool("promote_sends_enter", true);
    terminalView->GetController().Promote(text, isSubmit);
    TriggerUIRedraw();
    return true;
}

std::string Editor::PanelToFocus() {
    if (GetPanelView(glbTerminalRightView) == nullptr) {
        return glbTerminalView;
    }
    auto *rootView = RuntimeConfig::Instance().GetRootViewAs<RootView>();
    auto current = (rootView != nullptr) ? rootView->GetTopViewName() : std::nullopt;
    if (current == glbTerminalView) {
        return glbTerminalRightView;
    }
    if (current == glbTerminalRightView) {
        return glbTerminalView;
    }
    return lastFocusedPanel;
}

bool Editor::SetPanelLayout(const std::string &setting) {
    if ((panelHost == nullptr) || !panelHost->SetLayoutSetting(setting)) {
        return false;
    }
    TriggerUIRedraw();
    return true;
}

std::string Editor::GetPanelLayout() {
    if (panelHost == nullptr) {
        return {};
    }
    auto now = (panelHost->Layout() == PanelLayout::kLayout::kLandscape) ? std::string("landscape") : std::string("portrait");
    return (panelHost->LayoutSetting() == now) ? now : panelHost->LayoutSetting() + " (" + now + ")";
}

std::string Editor::MovePanelTab() {
    if (panelHost == nullptr) {
        return "No panels";
    }
    auto *rootView = RuntimeConfig::Instance().GetRootViewAs<RootView>();
    auto focused = (rootView != nullptr) ? rootView->GetTopViewName().value_or("") : std::string();
    // A dot-command typed in a panel's terminal runs with that panel focused; from quick mode, the panel used last
    if ((focused != glbTerminalView) && (focused != glbTerminalRightView)) {
        focused = lastFocusedPanel;
    }
    auto message = panelHost->MoveShownTab(focused);
    TriggerUIRedraw();
    return message;
}

void Editor::ConfigureAgent() {
    auto name = Config::Instance()["main"].GetStr("ai_integration", NoAgent::NAME);
    agent = AgentIntegrations::Create(name);
    if (agent == nullptr) {
        std::string names;
        for (auto &known : AgentIntegrations::Names()) {
            names += (names.empty() ? "" : ", ") + known;
        }
        Notice(fmt::format("main.ai_integration: no agent '{}' - using none (there are: {})", name, names));
        agent = NoAgent::Create();
    }
    logger->Debug("Agent integration: %s", agent->Status().c_str());
}

std::vector<std::string> Editor::DescribeAgent() {
    auto join = [](const std::vector<std::string> &words) {
        std::string line;
        for (auto &word : words) {
            line += (line.empty() ? "" : " ") + word;
        }
        return line;
    };
    std::vector<std::string> lines;
    lines.push_back("Agent: " + agent->Status());
    if (agent->Name() == NoAgent::NAME) {
        lines.push_back("Set 'main.ai_integration' in your user config to use one (none | claude): '.cfg set main.ai_integration claude'");
        return lines;
    }
    auto root = GetProjectRootPath();
    lines.push_back("Project:        " + root.string());
    lines.push_back("Working agent:  " + join(agent->WorkingAgentCommand(root)));
    lines.push_back("Question agent: " + join(agent->QuestionAgentCommand(root, "<session id>", agentAsk.Model())) + " (reads, writes only its answers)");
    auto transcripts = agent->TranscriptDir(root);
    if (transcripts.has_value()) {
        std::error_code ec;
        auto isThere = std::filesystem::is_directory(transcripts.value(), ec);
        lines.push_back("Transcripts:    " + transcripts->string() + (isThere ? "" : " (none yet)"));
    }
    return lines;
}

std::string Editor::StartEditorAgent() {
    return agentAsk.StartAgent();
}

std::vector<std::string> Editor::SetEditorAgentModel(const std::string &name) {
    return agentAsk.SetModel(name);
}

std::vector<std::string> Editor::RunTool(const std::string &text) {
    return toolRun.Run(text);
}

std::vector<std::string> Editor::ProcessStatus() {
    return HealthReport::Format(HealthReport::Take(), HealthReport::Clock::now());
}

std::vector<std::string> Editor::AskEditorAgent(const std::string &text) {
    return agentAsk.Ask(text);
}

TerminalView *Editor::GetEditorAgentView() {
    for (auto *panelView : GetPanelViews()) {
        if (auto *running = panelView->EditorAgent()) {
            return running;
        }
    }
    return nullptr;
}

TerminalView *Editor::AddEditorAgentTab(const ConfigNode &settings, const std::string &banner, bool isShown) {
    auto *bottom = GetPanelView(glbTerminalView);
    if (bottom == nullptr) {
        return nullptr;
    }
    auto *view = bottom->AddEditorAgent(settings, banner, isShown);
    if (isShown) {
        ActionHelper::SwitchToNamedView(glbTerminalView);
    }
    TriggerUIRedraw();
    return view;
}

bool Editor::RemoveEditorAgentTab() {
    bool wasShown = false;
    for (auto *panelView : GetPanelViews()) {
        wasShown = panelView->RemoveEditorAgent() || wasShown;
    }
    TriggerUIRedraw();
    return wasShown;
}

void Editor::RaiseEditorAgentTab() {
    for (auto *panelView : GetPanelViews()) {
        if (auto idxTab = panelView->IndexOf(panelView->EditorAgent())) {
            panelView->SetActiveTab(idxTab.value());
        }
    }
    TriggerUIRedraw();
}

void Editor::ShowEditorAgentTab() {
    for (auto *panelView : GetPanelViews()) {
        if (auto *running = panelView->EditorAgent()) {
            if (auto idxTab = panelView->IndexOf(running)) {
                panelView->SetActiveTab(idxTab.value());
            }
            ActionHelper::SwitchToNamedView(panelView->TopViewName());
            TriggerUIRedraw();
            return;
        }
    }
}

void Editor::SetEditorAgentInfoLine(const std::u32string &line) {
    for (auto *panelView : GetPanelViews()) {
        if (auto *running = panelView->EditorAgent()) {
            if (auto idxTab = panelView->IndexOf(running)) {
                panelView->SetTabInfoLine(idxTab.value(), line);
            }
            TriggerUIRedraw();
            return;
        }
    }
}

std::filesystem::path Editor::ResolveCommandPath(const std::filesystem::path &path) const {
    if (path.empty() || path.is_absolute() || commandDirectory.empty()) {
        return path;
    }
    return (commandDirectory / path).lexically_normal();
}

std::filesystem::path Editor::GetProjectRootPath() {
    if (workspace != nullptr) {
        for (auto &root : workspace->GetProjectRoots()) {
            if (IsProjectRoot(root)) {
                return pathutil::CanonicalPath(root->GetRootPath());
            }
        }
    }
    std::error_code ec;
    return std::filesystem::current_path(ec);
}

void Editor::RegisterPanelOutputConsole() {
    auto *panelView = GetPanelView();
    auto *terminalView = (panelView != nullptr) ? panelView->ActiveTerminal() : nullptr;
    if (terminalView != nullptr) {
        terminalView->GetController().RegisterAsOutputConsole();
    }
}

// Load the session once (data model only — documents). Layout is applied later by RestoreLayout, once
// the view tree exists. The loaded session lingers in SessionManager::CurrentSession for that second pass.
void Editor::RestoreSession() {
    auto sessionCfg = Config::Instance()["session"];
    if (!sessionCfg.GetBool("enabled", true)) {
        return;
    }
    if (!SessionManager::Instance().Load()) {
        return;     // no session file, or unparseable/newer - start clean
    }
    if (sessionCfg.GetBool("restore_open_files", true)) {
        workspace->FromSession(SessionManager::Instance().CurrentSession());
        logger->Debug("Restored session: %zu document(s)", workspace->GetOpenDocuments().size());
    }
    navigationStack.FromSession(SessionManager::Instance().CurrentSession().navigation);
}

// Second restore pass — runs from main.cpp AFTER the view tree is built+initialized (the splitters /
// focused top-view / tree expand-collapse need live views). Reads the session already loaded by
// RestoreSession; a no-op (empty layout) when there was none.
void Editor::RestoreLayout() {
    auto sessionCfg = Config::Instance()["session"];
    if (!sessionCfg.GetBool("enabled", true) || !sessionCfg.GetBool("restore_layout", true)) {
        return;
    }
    if (!RuntimeConfig::Instance().HasRootView()) {
        return;
    }
    auto &session = SessionManager::Instance().CurrentSession();
    // Walk the tree: each persistable view pulls its own state out of the layout by session id, via
    // the ILayoutSink seam (docs/ui-refactor.md AI-5) - the view tree never sees LayoutSession directly.
    LayoutSessionSink sink(session.layout);
    RuntimeConfig::Instance().GetRootView().ApplyLayout(sink);
    // Tree expand/collapse is on RootSession (not LayoutSession), so seed it directly.
    auto *workspaceView = GetWorkspaceView();
    if (workspaceView != nullptr) {
        workspaceView->RestoreExpandCollapseState(session.expandCollapse);
    }
}

void Editor::SaveSession() {
    if (!Config::Instance()["session"].GetBool("enabled", true)) {
        return;
    }
    auto &session = SessionManager::Instance().CurrentSession();
    // Documents (tabs + cursors) — ToSession clears+repopulates, so this is idempotent for autosave.
    workspace->ToSession(session);
    session.navigation = navigationStack.ToSession();
    // Layout: walk the live view tree so each persistable view (splitters + focused top-view) writes
    // itself; plus the workspace tree expand/collapse (kept on RootSession). Clear first so a repeated
    // save doesn't accumulate. Guarded — at Close the views are still alive, but a headless path is not.
    if (RuntimeConfig::Instance().HasRootView()) {
        session.layout.splitters.clear();
        LayoutSessionSink sink(session.layout);
        RuntimeConfig::Instance().GetRootView().CollectLayout(sink);
        auto *workspaceView = GetWorkspaceView();
        if (workspaceView != nullptr) {
            session.expandCollapse.clear();
            workspaceView->SaveExpandCollapseState(session.expandCollapse);
        }
        // Terminal scrollback (terminal-scrollback.md §8) - clean-exit only (SaveSession runs from
        // Close()). ToSession resets session.terminal and refills it (or leaves it empty when there's
        // nothing to persist / the feature is off), so a repeated save stays idempotent.
        if (panelHost != nullptr) {
            panelHost->SaveTabs(session.terminal);
        }
    }
    SessionManager::Instance().Save();
}

//
void Editor::RunPostInitalizationScript() {

    auto scriptFiles = Config::Instance()["main"].GetSequenceOfStr("bootstrap_scripts");
    for(auto &scriptFile : scriptFiles) {
        auto strScript = pathutil::ExpandUser(scriptFile, UserDirs::Home()).string();
        logger->Debug("Trying: %s", strScript);

        // A file of that name (absolute, or relative to the cwd) - else a system asset
        std::error_code ec;
        if (std::filesystem::exists(strScript, ec)) {
            logger->Debug("Script '%s' is absolute - executing", strScript.c_str());
            std::ifstream f(strScript);
            ExecutePostScript(f);
        } else {
            auto &assetLoader = RuntimeConfig::Instance().GetAssetLoader();
            auto scriptAsset = assetLoader.LoadTextAsset(strScript, AssetLoaderBase::kLocationType::kSystem);
            if (scriptAsset != nullptr) {
                logger->Debug("System Script '%s' found by asset loader, executing", strScript.c_str());
                std::stringstream f(scriptAsset->GetPtrAs<const char *>());
                ExecutePostScript(f);
            }
            scriptAsset = assetLoader.LoadTextAsset(strScript, AssetLoaderBase::kLocationType::kUser);
            if (scriptAsset != nullptr) {
                logger->Debug("User defined script '%s' found by asset loader, executing", strScript.c_str());
                std::stringstream f(scriptAsset->GetPtrAs<const char *>());
                ExecutePostScript(f);
            }

        }
    }
    // After the banner: what the user should know about this start (hitlist #50)
    startupNotices.Attach(RuntimeConfig::Instance().OutputConsole());
}

void Editor::ExecutePostScript(std::istream &stream) {
    auto comment = Config::Instance()["main"].GetStr("bootstrap_script_comment", "//");
    auto comment32 = UnicodeHelper::utf8to32(comment);

    while(!stream.eof()) {
        char buffer[128];
        stream.getline(buffer, 128);
        auto strcmd = UnicodeHelper::utf8to32(buffer);
        if (!strcmd.empty()) {
            if (!strutil::startsWith(strcmd, comment32)) {
                PluginExecutor::ParseAndExecuteWithCmdPrefix(strcmd);
            }
        }
    }
}


// True when it took the action - '.ea' says so when nothing did (#111)
bool Editor::HandleGlobalAction(const EditorAction &kpAction) {
    logger->Debug("Handling global actions!!");
    if (state == ViewState) {
        if (kpAction.action == kAction::kActionEnterCommandMode) {
            logger->Debug("Entering command mode!");
            state = QuickCommandState;
            UIHost::Instance().SetQuickCommandActive(true);
            quickCommandController.Enter();
       } else if (kpAction.action == kAction::kActionSwitchToTerminal) {
            logger->Debug("Should switch to terminal view");
            ActionHelper::SwitchToNamedView(PanelToFocus());
        } else if (kpAction.action == kAction::kActionSwitchToEditor) {
            logger->Debug("Should switch to editor view");
            ActionHelper::SwitchToNamedView(glbEditorView);
            // maximize?
        } else if (kpAction.action == kAction::kActionSwitchToProject) {
            logger->Debug("Should switch to editor view");
            ActionHelper::SwitchToNamedView(glbWorkSpaceView);
        } else if (kpAction.action == kAction::kActionSwitchToBuffer) {
            // The digit that was pressed is the tab number
            auto key = kpAction.keyPress.key;
            if ((key >= '1') && (key <= '9')) {
                ActionHelper::SwitchToBufferNumber(key - '0');
            }
        } else if (kpAction.action == kAction::kActionSave) {
            // The '.s' path, so a file changed on disk still asks first (hitlist #58)
            PluginExecutor::Execute("save");
        } else if (kpAction.action == kAction::kActionCloseFile) {
            // The '.cb' path: unsaved changes ask Save / Discard / Cancel, as the open-files list does
            PluginExecutor::Execute("closeactive");
        } else if (kpAction.action == kAction::kActionFind) {
            ActionHelper::ShowFind();
        } else if (kpAction.action == kAction::kActionGotoSymbol) {
            ActionHelper::ShowGotoSymbol();
        } else if (kpAction.action == kAction::kActionQuickOpen) {
            ActionHelper::ShowQuickOpen();
        } else if (kpAction.action == kAction::kActionGotoImplementation) {
            ActionHelper::GoToRelatedAtCursor(GoToResolver::kRelated::kImplementation);
        } else if (kpAction.action == kAction::kActionGotoBase) {
            ActionHelper::GoToRelatedAtCursor(GoToResolver::kRelated::kBase);
        } else if (kpAction.action == kAction::kActionGotoType) {
            ActionHelper::GoToTypeAtCursor();
        } else if (kpAction.action == kAction::kActionShowRelationships) {
            ActionHelper::ShowRelationships();
        } else if (kpAction.action == kAction::kActionShowOpenFiles) {
            ActionHelper::ShowOpenFiles();
        } else if (kpAction.action == kAction::kActionGotoDefinition) {
            ActionHelper::GoToNameAtCursor(GoToResolver::kMode::kDefinition);
        } else if (kpAction.action == kAction::kActionGotoDeclaration) {
            ActionHelper::GoToNameAtCursor(GoToResolver::kMode::kDeclaration);
        } else if (kpAction.action == kAction::kActionGotoToggle) {
            ActionHelper::GoToNameAtCursor(GoToResolver::kMode::kToggle);
        } else if (kpAction.action == kAction::kActionJumpBack) {
            ActionHelper::JumpBack();
        } else if (kpAction.action == kAction::kActionJumpForward) {
            ActionHelper::JumpForward();
        } else if (kpAction.action == kAction::kActionNextBuildMessage) {
            ActionHelper::StepBuildMessage(1);
        } else if (kpAction.action == kAction::kActionPreviousBuildMessage) {
            ActionHelper::StepBuildMessage(-1);
        } else if (kpAction.action == kAction::kActionShowBuildMessages) {
            ActionHelper::ShowBuildMessages();
        } else if (kpAction.action == kAction::kActionShowAllActions) {
            ActionHelper::ShowAllActions({});
        } else {
            return false;
        }
        return true;
    }
    if ((state == QuickCommandState) && (kpAction.action == kAction::kActionLeaveCommandMode)) {
        LeaveCommandMode();
        RestoreViewStateKeymapping();
        return true;
    }
    return false;
}

static const auto STATUS_MESSAGE_DURATION = std::chrono::seconds(4);

// Shown on the status line for a while; when it runs out the line is drawn again without it - nothing else may redraw
// meanwhile (#86)
void Editor::ShowStatusMessage(const std::u32string &message) {
    statusMessage = message;
    timeStatusMessageEnds = std::chrono::steady_clock::now() + STATUS_MESSAGE_DURATION;
    TriggerUIRedraw();
    if (!Runloop::IsRunning()) {
        return;
    }
    // A little past the end, so the redraw finds it over
    Timer::DurationMS untilGone = std::chrono::duration_cast<Timer::DurationMS>(STATUS_MESSAGE_DURATION) + Timer::DurationMS(50);
    if (statusMessageTimer != nullptr) {
        statusMessageTimer->Restart(untilGone);
        return;
    }
    statusMessageTimer = Timer::Create(untilGone, []() {
        Editor::Instance().TriggerUIRedraw();
    });
}

std::u32string Editor::GetStatusMessage() const {
    return (std::chrono::steady_clock::now() < timeStatusMessageEnds) ? statusMessage : std::u32string{};
}

// The bar's row comes and goes with what it says - the stack asks DiskChangeBarView::IsVisible at a relayout
void Editor::OnDiskStateChanged() {
    if (!RuntimeConfig::Instance().HasRootView()) {
        return;
    }
    RuntimeConfig::Instance().GetRootView().Initialize();
    RuntimeConfig::Instance().GetRootView().InvalidateAll();
    TriggerUIRedraw();
}

void Editor::NoteReloaded(const Document::Ref &document, DiskChangeNotice::Lines lines, bool isMerged) {
    // The notice ends on the timer's thread - the bar goes on the UI thread
    diskChangeNotice.NoteReloaded(document, lines, []() {
        Runloop::PostMessage(0x00, [](uint32_t) {
            Editor::Instance().OnDiskStateChanged();
        });
    }, isMerged);
    OnDiskStateChanged();
}

// Can come twice for one action: a view switch leaves by policy, then the action finishing leaves too. Each leave takes
// a handler off the run loop, so a second one would take the root view and crash on the next key.
void Editor::LeaveCommandMode() {
    if (state != QuickCommandState) {
        return;
    }
    logger->Debug("Leaving command mode!");
    quickCommandController.Leave();
    state = ViewState;
    UIHost::Instance().SetQuickCommandActive(false);
}

// This is the log-path before config file has been loaded - it will only be the console..
void Editor::ConfigurePreInitLogger() {

    // Need to have pipe here in order for shell-fork to work as expected...
    gnilk::Logger::UseIPCMechanism(gnilk::IPCMechanism::kPipe);

    gnilk::Logger::Initialize();
    logger = gnilk::Logger::GetLogger("System");
    if (!keepConsoleLogger) {
        gnilk::Logger::RemoveSink("console");
    }
/*
    // Keep this to hold logging during pre-initalization
    auto cfgLogging = Config::Instance().GetNode("logging");
    auto logFileName = "preinitlog.log";
    auto sinkName = "filesink";
    auto logPath = UserDirs::Current().stateDir;
    if (!CheckCreateDirectory(logPath)) {
        return;
    }

    logPath /= logFileName;
    auto fileSink = new gnilk::LogFileSink();
    const char *sinkArgv[]={"autoflush", "file", logPath.c_str()};
    gnilk::Logger::AddSink(fileSink, sinkName, 3, sinkArgv);
*/
}

// Called after config has been loaded
void Editor::ConfigureLogger() {
    gnilk::Logger::Initialize();

    auto cfgLogging = Config::Instance().GetNode("logging");
    auto logFileName = cfgLogging.GetStr("logfile","goatedit.log");
    auto sinkName = cfgLogging.GetStr("logsink","filesink");

    auto logPath = UserDirs::Current().logDir;
    if (!CheckCreateDirectory(logPath)) {
        logger->Error("Unable to create log output directory '%s'", logPath.string().c_str());
        return;
    }

    logPath /= logFileName;
    if (sinkName == "filesink") {
        auto fileSink = gnilk::LogFileSink::Create();
        auto logFile = logPath.string();
        const std::vector<std::string_view> sinkArgv={"autoflush", "file", logFile};

        logger->Info("Logger filesink with logfile; %s", logPath.string().c_str());

        gnilk::Logger::AddSink(fileSink, sinkName, sinkArgv);
        // Remove the console sink (it is auto-created in debug-mode)
        if (!keepConsoleLogger) {
            gnilk::Logger::RemoveSink("console");
        }
    } else if (sinkName == "console") {
        // Console is already the default sink, no need to add it again
    } else {
        logger->Error("Unknown sink: %s", sinkName);
        exit(1);
    }
}

bool Editor::CheckCreateDirectory(const std::filesystem::path &path) {
    if (!std::filesystem::exists(path)) {
        logger->Debug("LogPath root '%s' invalid, trying to create..", path.string());
        if (!std::filesystem::create_directories(path)) {
            logger->Error("Logpath '%s' invalid, keeping console logging...", path.string());
            return false;
        }
    }
    return true;
}

// This must be called after 'LoadConfig' - part of initialization process
void Editor::ConfigureLogFilter() {
    if (Config::Instance()["logging"].GetBool("disable_all", false)) {
        gnilk::Logger::DisableAllLoggers();
    }

    auto loggersEnabled = Config::Instance()["logging"].GetSequenceOfStr("enable_modules");
    for(auto &logName : loggersEnabled) {
        gnilk::Logger::EnableLogger(logName.c_str());
    }
}


bool Editor::TryLoadConfig(const char *configFile) {
    auto isMainConfOk =  Config::Instance().LoadSystemConfig(configFile);

    // Merge with user conf, then project conf (system -> user -> project; last one wins)..
    if (loadUserConfig) {
        Config::Instance().TryMergeUserConfig(configFile, true);
    } else {
        logger->Debug("User + project config loading disabled, skipping!");
    }

    return isMainConfOk;
}

void Editor::ConfigureLanguages() {
    logger->Debug("Configuring language parser(s)");
    auto cppLanguage = CPPLanguage::Create();
    cppLanguage->Initialize();
    RegisterLanguage(".cpp|.h|.c|.hpp", cppLanguage);

    {
        auto language = MarkdownLanguage::Create();
        language->Initialize();
        RegisterLanguage(".md|.markdown", language);
    }

    {
        auto language = YAMLLanguage::Create();
        language->Initialize();
        RegisterLanguage(".yml|.yaml", language);
    }

    {
        auto language = DefaultLanguage::Create();
        language->Initialize();
        RegisterLanguage("default", language);
        SetDefaultLanguage(language);
    }

    RegisterDataLanguages();
}

// The language files (docs/support-languages.md): every '*.yml' in the 'Languages' asset folder. A built-in C++
// language wins over a file that claims one of its extensions, unless the file says 'override: yes'. A file with a
// problem is rejected whole and named, with its line, on the console and in the log.
void Editor::RegisterDataLanguages() {
    auto fileSet = LanguageFileSet::Create();
    auto &assetLoader = RuntimeConfig::Instance().GetAssetLoader();
    for (auto &directory : assetLoader.ResolveExistingDirectories("Languages", AssetLoaderBase::kLocationType::kSystem)) {
        fileSet->AddFromDirectory(directory);
    }
    if (Config::Instance().HasKey("languages")) {
        auto languagesNode = Config::Instance().GetNode("languages");
        if (languagesNode.HasKey("default")) {
            fileSet->SetDefaultOverrides(languagesNode.GetNode("default").GetDataNode());
        }
    }

    auto reportProblem = [this](const std::string &origin, int line, const std::string &reason) {
        auto where = (line > 0) ? fmt::format("{}:{}", origin, line) : origin;
        logger->Error("Language file %s: %s", where.c_str(), reason.c_str());
        Notice(fmt::format("language file {}: {}", where, reason));
    };

    for (auto &name : fileSet->Names()) {
        auto origin = fileSet->OriginOf(name);
        auto root = fileSet->Resolve(name);
        if (!root.IsDefined()) {
            continue;   // a broken chain - reported with the file set's problems below
        }
        std::vector<LanguageDefinition::Problem> problems;
        auto definition = LanguageDefinition::Parse(root, problems);
        if (!definition.has_value()) {
            for (auto &problem : problems) {
                reportProblem(origin, problem.line, problem.reason);
            }
            continue;
        }
        // A base ('default', a family's middle file) or a built-in's file (phase 4) - nothing to register
        if ((definition->extensions.empty() && definition->fileNames.empty()) ||
            (definition->engine != LanguageDefinition::kEngine::kData)) {
            continue;
        }

        std::string extensions;
        bool isClaimed = false;
        for (auto &extension : definition->extensions) {
            if (extToLanguages.find(extension) != extToLanguages.end()) {
                isClaimed = true;
            }
            extensions += extensions.empty() ? extension : "|" + extension;
        }
        if (isClaimed && !definition->isOverride) {
            logger->Warning("Language file %s: a built-in language has one of its extensions - skipped (override: yes takes them)", origin.c_str());
            Notice(fmt::format("language file {}: a built-in language has one of its extensions - skipped (override: yes takes them)", origin));
            continue;
        }

        if (definition->indent.IsDefined()) {
            IndentCache::Instance().SetLanguageFileSection(name, ConfigNode(definition->indent));
        }
        if (definition->autoPairs.IsDefined()) {
            AutoPairCache::Instance().SetLanguageFileSection(name, ConfigNode(definition->autoPairs));
        }
        auto fileNames = definition->fileNames;
        auto language = DataLanguage::Create(std::move(*definition));
        language->SetOrigin(origin);
        language->Initialize();
        if (!extensions.empty()) {
            RegisterLanguage(extensions, language);
        }
        for (auto &fileName : fileNames) {
            fileNameToLanguages[fileName] = language;
        }
        logger->Debug("Language '%s' from %s", name.c_str(), origin.c_str());
    }
    for (auto &problem : fileSet->Problems()) {
        reportProblem(problem.origin, problem.line, problem.reason);
    }
}


// FIXME: This is more than a bit ugly - not really sure where to stuff it..
// Could put in the theme class but than I would depend on LanguageToken stuff - which I quite don't like..
// The configured theme; one that can't be loaded is named on the console and in the log, and the shipped default is
// used instead (open-bugs #29 was a segfault at the first parse). False only if the default can't be loaded either.
bool Editor::ConfigureTheme() {
    logger->Debug("Configuring colors and theme");

    auto mainNode = Config::Instance().GetNode("main");
    auto themeFile = mainNode.GetStr("theme", Theme::DEFAULT_THEME);

    std::string problem;
    auto loaded = Theme::LoadOrDefault(themeFile, problem);
    if (!problem.empty()) {
        logger->Error("%s", problem.c_str());
        Notice(problem);
    }
    if (loaded == nullptr) {
        fprintf(stderr, "goatedit: no theme can be loaded - is the installation complete?\n");
        return false;
    }
    theme = loaded;
    PushThemeColors();
    return true;
}

// '.theme use': the theme in 'themeFile' replaces the current one, live - the colours everywhere follow. On failure the
// current theme stays and 'outProblem' says why.
bool Editor::UseTheme(const std::string &themeFile, std::string &outProblem) {
    outProblem.clear();
    if (theme == nullptr) {
        outProblem = "no theme is loaded";
        return false;
    }
    if (!theme->Switch(themeFile)) {
        outProblem = theme->GetLoadError();
        return false;
    }
    ApplyTheme();
    return true;
}

// After the theme's colours changed (a switch, '.theme_reload'): pushed to the UI and the syntax colours, the open
// documents highlighted again, the terminal takes its palette again, everything is drawn again
void Editor::ApplyTheme() {
    PushThemeColors();
    // The highlighter writes the colours into each line's attributes - parse the open documents again so their text
    // takes the new ones (only the terminal and the UI read the theme as they draw)
    if (workspace != nullptr) {
        for (auto &document : workspace->GetOpenDocuments()) {
            if (auto textBuffer = document->GetTextBuffer()) {
                textBuffer->Reparse();
            }
        }
    }
    // Every tab's terminal, not only the shown one
    for (auto *panelView : GetPanelViews()) {
        for (auto *terminalView : panelView->Terminals()) {
            terminalView->GetController().RefreshThemeColors();
        }
    }
    if (auto *rootView = RuntimeConfig::Instance().GetRootViewAs<ViewBase>()) {
        rootView->InvalidateAll();
    }
    TriggerUIRedraw();
}

void Editor::PushThemeColors() {
    // AI-6 (docs/ui-refactor.md §8): push copies of the theme's color tables into the UI toolkit's
    // UIHost - the toolkit reads colors through UIHost, never Editor/Theme directly. Re-pushed after
    // a runtime reload or switch too (ApplyTheme).
    UIHost::Instance().SetUIColors(theme->GetUIColors());
    UIHost::Instance().SetGlobalColors(theme->GetGlobalColors());

    // This map's the various content colors to tokenizer classes for syntax highlighting

    auto &colorConfig = theme->GetContentColors();
    for(int i=0;IsLanguageTokenClass(i);i++) {
        auto langClass = gedit::LanguageTokenClassToString(static_cast<kLanguageTokenClass>(i));
        // A theme that predates a class (e.g. the semantic ones) shows it as the closest class it has
        auto themeKey = ThemeKeyForTokenClass(static_cast<kLanguageTokenClass>(i), [&colorConfig](const std::string &key) {
            return colorConfig.HasColor(key);
        });
        if (themeKey != langClass) {
            logger->Warning("Missing color configuration for: %s - using '%s'", langClass.c_str(), themeKey.c_str());
            langClass = themeKey;
        }
        auto &fg = colorConfig.GetColor(langClass);
        auto &bg = colorConfig.GetColor("background");

        // Store this..
        languageColorConfig[static_cast<kLanguageTokenClass>(i)] = std::make_pair(fg, bg);
        languageFontStyles[static_cast<kLanguageTokenClass>(i)] = theme->GetContentFontStyle(langClass);

        logger->Debug("  %d:%s - fg=(%d,%d,%d) bg=(%d,%d,%d)",i,langClass.c_str(),
                      fg.RedAsInt(255),fg.GreenAsInt(255),fg.BlueAsInt(255),
                      bg.RedAsInt(255),bg.GreenAsInt(255),bg.BlueAsInt(255));
    }
}

// '--import-theme': the same import as '.theme --import' (ThemesAPI), printed to the console
bool Editor::ImportTheme() {
    ThemesAPI themesApi;
    auto result = themesApi.Import(importThemeFile, importThemeName, isImportThemeForced);
    for (auto &line : result.lines) {
        fprintf(result.isOk ? stdout : stderr, "%s\n", line.c_str());
    }
    return result.isOk;
}

// '--dump' / '--export': the structure of C/C++ files as text or JSON lines (StructureDump), to stdout
bool Editor::DumpStructure() {
    const char *what = isDumpExport ? "--export" : "--dump";
    auto language = GetLanguageForExtension(".cpp");
    if (language == nullptr) {
        fprintf(stderr, "%s: no C/C++ language - are the assets there?\n", what);
        return false;
    }
    std::vector<StructureDump::Source> sources;
    std::string error;
    if (!StructureDump::Collect(dumpPath, dumpRevision, workspace->CreateExclusionRules(dumpPath), sources, error)) {
        fprintf(stderr, "%s: %s\n", what, error.c_str());
        return false;
    }
    if (isDumpExport) {
        StructureDump::Export(stdout, sources, language->Tokenizer(), dumpRevision);
    } else {
        StructureDump::Print(stdout, sources, language->Tokenizer());
    }
    return true;
}

// Configure global/static API objects..
void Editor::ConfigureGlobalAPIObjects() {
    static EditorAPI editorApi;
    static TerminalAPI terminalApi;
    static ConfigAPI configApi;

    RegisterGlobalAPIObject<EditorAPI>(&editorApi);
    RegisterGlobalAPIObject<TerminalAPI>(&terminalApi);
    RegisterGlobalAPIObject<ConfigAPI>(&configApi);

    // Initialize the Javascript wrapper engine...
    logger->Debug("Initialize JSEngine and Preload Plugins");
    jsEngine.Initialize();
}

static std::vector<std::string> glbSupportedBackends = {
#if defined(GEDIT_USE_SDL3) || defined(GEDIT_USE_SDL2)
        {"sdl"},
#endif
#if defined(GEDIT_USE_ANSI)
        {"ansi"},
#endif
    {"headless"}
};

bool Editor::TakeStartedFromUI() {
    static const char *kStartedFromUI = "GEDIT_MACOS_STARTED_FROM_UI";
    [[maybe_unused]] bool isSet = Platform::GetEnv(kStartedFromUI).has_value();
    Platform::UnsetEnv(kStartedFromUI);
#ifdef GEDIT_MACOS
    return isSet;
#else
    return false;
#endif
}

std::string Editor::ResolveBackend(const std::string &argBackend, bool isStartedFromUI, bool isTerminal,
                                   const std::string &configBackend) {
    std::string backend;
    if (!argBackend.empty()) {
        backend = argBackend;
    } else if (isStartedFromUI) {
        backend = "sdl";
    } else if (isTerminal) {
        backend = "ansi";
    } else {
        backend = configBackend;
    }
    std::transform(backend.begin(), backend.end(), backend.begin(), ::tolower);
    return backend;
}

void Editor::ConfigureSubSystems() {
    // Launch context decides the default backend: a desktop/Finder launch gets a window, a plain terminal
    // session the ANSI/TTY backend - unless --backend says otherwise.
    if (isStartedFromUI) {
        logger->Debug("Application started from desktop environment");
    }
    auto backend = ResolveBackend(argBackend, isStartedFromUI, XDGEnvironment::Instance().IsTerminalSession(),
                                  Config::Instance()["main"].GetStr("backend", "sdl"));
    // See if supported; if not, print the list and exit.
    if (std::find(glbSupportedBackends.begin(), glbSupportedBackends.end(), backend) == glbSupportedBackends.end()) {
        logger->Error("Unknown backend: '%s'", backend.c_str());
        fprintf(stderr, "Unknown backend: '%s'\n", backend.c_str());
        fprintf(stderr, "Supported backends:\n");
        for (auto &be : glbSupportedBackends) {
            fprintf(stderr, "  %s\n", be.c_str());
        }
        exit(1);
    }
    logger->Debug("Initialize Graphics Backend: %s", backend.c_str());

    if (backend == "ansi") {
        logger->Debug("Starting ANSI (gansi) backend");
#ifdef GEDIT_MACOS
        // A terminal never sends Cmd (Terminal.app, iTerm2) or takes it for itself (Ghostty's tabs): the terminal
        // version takes the Linux keymaps - Ctrl for functionality, Alt for the UI (hitlist #48, open-bugs #20)
        KeyMapping::SetConfigSection("linux");
        KeyMappingCache::Instance().Clear();
#endif
        SetupAnsi();
        return;
    }

    if (backend == "sdl") {
        // A window: a console made just for it (Windows, an Explorer start) goes
        Platform::ReleaseOwnConsole();
#ifdef GEDIT_USE_SDL3
        logger->Debug("Starting SDL3 backend");
        SetupSDL3();
        return;
#elif defined(GEDIT_USE_SDL2)
        logger->Warning("Starting the SDL2 backend - deprecated, to be removed (hitlist #87); build with SDL3");
        SetupSDL2();
        return;
#else
        logger->Error("Binary built without any SDL backend");
        exit(1);
#endif
    }

    // Headless mode - allows to run without a graphical interface
    // also no keyboard support - must inject!
    if (backend == "headless") {
        logger->Debug("Starting Headless backend");
        SetupHeadless();
        return;
    }

    // Should never reach here — the supported-backend check above catches unknown values.
    logger->Error("No suitable backend for '%s'", backend.c_str());
    exit(1);
}

// ANSI / modern-TTY backend (gansi). Renders to the controlling terminal via the gansi library.
void Editor::SetupAnsi() {
#ifdef GEDIT_USE_ANSI
    // The ANSI backend OWNS the controlling terminal — the console log sink would scribble log lines
    // straight onto the rendered grid (corrupting the display), so drop it regardless of
    // --console-logging. Logs still reach the file sink. Pre-init logs already flushed above alt-screen.
    gnilk::Logger::RemoveSink("console");

    auto screenDriver = Gansi::GansiScreen::Create();
    RuntimeConfig::Instance().SetScreen(screenDriver);
    UIHost::Instance().SetScreen(screenDriver);
    // No WireScreenGeometry: a TTY owns its own size (the terminal emulator), there is no window
    // geometry to restore/persist.
    if (!screenDriver->Open()) {
        logger->Error("Failed to open ANSI backend (no controlling terminal?)");
        fprintf(stderr, "Failed to open ANSI backend (no controlling terminal?)\n");
        exit(1);
    }
    screenDriver->Clear();

    auto keyDriver = Gansi::GansiKeyboardDriver::Create();
    if (keyDriver == nullptr) {
        logger->Error("Failed to initialize ANSI keyboard driver!");
        fprintf(stderr, "Failed to initialize ANSI keyboard driver!\n");
        exit(1);
    }
    keyDriver->Initialize();
    RuntimeConfig::Instance().SetKeyboard(keyDriver);
#else
    logger->Error("ANSI backend not compiled in!");
    exit(1);
#endif
}

// Glue between the session (app) and the graphics backend: the backend never references SessionManager,
// it only receives plain geometry + a write-back callback. The restore_window_geometry gate lives here.
void Editor::WireScreenGeometry(const ScreenBase::Ref &screen) {
    auto sessionCfg = Config::Instance()["session"];
    if (sessionCfg.GetBool("enabled", true) && sessionCfg.GetBool("restore_window_geometry", true)) {
        const auto &window = SessionManager::Instance().CurrentSession().layout.window;
        if (window.IsValid()) {
            screen->SetRequestedWindowGeometry(window.x, window.y, window.width, window.height);
        }
    }
    // Live geometry flows back here on create/move/resize → in-memory session + debounced autosave.
    screen->SetWindowGeometryChangedHandler([](int x, int y, int width, int height) {
        auto &window = SessionManager::Instance().CurrentSession().layout.window;
        window.x = x;
        window.y = y;
        window.width = width;
        window.height = height;
        SessionManager::Instance().NotifyChanged();
    });
}

void Editor::WireFolderMonitor() {
    auto factory = [](const std::filesystem::path &rootPath) -> FolderMonitor::MonitorPoint::Ref {
        auto &folderMonitor = RuntimeConfig::Instance().GetFolderMonitor();
        if (!folderMonitor.IsEnabled()) {
            return nullptr;
        }
        return folderMonitor.CreateMonitorPoint(rootPath);
    };
    // Called from the monitor's thread - the runloop queue is thread-safe and works before the screen opens
    auto postToMain = [](std::function<void()> callback) {
        Runloop::PostMessage(0x00, [callback](uint32_t) {
            callback();
        });
    };
    workspace->SetFolderMonitor(factory, postToMain);
}

// The change set in the workspace tree (docs/usability-round.md §0) - 'repomonitor' in the config
void Editor::WireRepoMonitor() {
    auto config = Config::Instance()["repomonitor"];
    if (!config.GetBool("enabled", true)) {
        return;
    }
    auto checkInterval = std::chrono::milliseconds(std::max(100, config.GetInt("check_interval_ms", 1000)));
    workspace->SetRepoMonitor([checkInterval](const std::filesystem::path &rootPath) -> RepoMonitor::Ref {
        // Called from git's thread - the runloop queue is thread-safe
        auto postToMain = [](std::function<void()> callback) {
            Runloop::PostMessage(0x00, [callback](uint32_t) {
                callback();
            });
        };
        return RepoMonitor::Create(rootPath, postToMain, checkInterval);
    });
    // The change marks (docs/usability-round.md §0c) ride the same switch: both run git on what is open
    isChangeMarksEnabled = true;
    workspace->SetChangeSetAppliedHandler([this]() {
        for (auto &document : workspace->GetOpenDocuments()) {
            RefreshChangeBase(document);
        }
        // The branch in the status line
        TriggerUIRedraw();
    });
}

// The file as the last commit has it, in the background; split and hashed there too, then handed to the document on
// the main thread. A document closed meanwhile is left alone.
void Editor::RefreshChangeBase(const Document::Ref &document) {
    if (!isChangeMarksEnabled) {
        return;
    }
    auto path = IndexPathForDocument(document);
    if (path.empty()) {
        return;
    }
    std::weak_ptr<Document> weakDocument = document;
    GitBase::Query(path, [weakDocument](const GitBase::Result &result) {
        auto kind = result.kind;
        auto hashes = (kind == GitBase::kKind::kBase) ? Document::HashLines(result.text) : nullptr;
        Runloop::PostMessage(0x00, [weakDocument, kind, hashes](uint32_t) {
            auto liveDocument = weakDocument.lock();
            if ((liveDocument == nullptr) || !Editor::Instance().GetWorkspace()->IsDocumentOpen(liveDocument)) {
                return;
            }
            if (kind == GitBase::kKind::kBase) {
                liveDocument->SetChangeBase(hashes);
            } else if (kind == GitBase::kKind::kAllAdded) {
                liveDocument->SetChangeBaseAllAdded();
            } else {
                liveDocument->ClearChangeBase();
            }
            Editor::Instance().TriggerUIRedraw();
        });
    });
}

void Editor::WireCodeIndex() {
    auto config = Config::Instance()["codeindex"];
    if (!config.GetBool("enabled", true)) {
        // No index to feed - a live graph (#72 step 5) still follows the changes
        workspace->SetDirtyFoldersHandler([this](const std::set<std::filesystem::path> &dirtyFolders, bool isLostEvents) {
            toolRun.OnFoldersChanged(isLostEvents ? std::set<std::filesystem::path>{GetProjectRootPath()} : dirtyFolders,
                                     GetProjectRootPath());
        });
        return;
    }
    // Here, before any document: parse threads read 'indexer' from now on. No threads until the first root.
    Indexer::Options options;
    options.maxFileSize = (uintmax_t)config.GetInt("max_file_size_kb", 4096) * 1024;
    codeIndex = CodeIndex::Create();
    indexer = Indexer::Create(codeIndex, IndexableLanguages(), options);

    workspace->SetDirtyFoldersHandler([this](const std::set<std::filesystem::path> &dirtyFolders, bool isLostEvents) {
        // A live graph (#72 step 5) follows the same changes - lost events count as one
        toolRun.OnFoldersChanged(isLostEvents ? std::set<std::filesystem::path>{GetProjectRootPath()} : dirtyFolders,
                                 GetProjectRootPath());
        if (isLostEvents) {
            indexer->RescanRoots();
            return;
        }
        for (auto &folder : dirtyFolders) {
            indexer->EnqueueFolder(folder);
        }
    });
    workspace->SetOpenDocumentHandlers([this](Document::Ref document) {
        OnDocumentOpened(document);
    }, [this](Document::Ref document) {
        OnDocumentClosed(document);
    });
}

// The path the indexer knows the file by. Empty for a document that has no place on disk yet.
std::string Editor::IndexPathForDocument(const Document::Ref &document) {
    auto node = workspace->GetNodeFromDocument(document);
    if (node == nullptr) {
        return {};
    }
    std::error_code error;
    auto path = std::filesystem::canonical(node->GetNodePath(), error);
    return error ? std::string{} : path.string();
}

void Editor::OnDocumentOpened(const Document::Ref &document) {
    RefreshChangeBase(document);
    // The code index is for text
    auto textBuffer = document->GetTextBuffer();
    if (textBuffer == nullptr) {
        return;
    }
    // Not while indexing: a name's meaning isn't settled until every file is in, and each answer recolours
    textBuffer->SetWorkspaceNamesSource([this]() -> WorkspaceNames::Ref {
        return indexer->GetProgress().isIdle ? codeIndex->GetWorkspaceNames() : nullptr;
    });
    auto path = IndexPathForDocument(document);
    if (path.empty()) {
        return;
    }
    textBuffer->SetStructureHandler([this, path](const FileStructure &structure) {
        indexer->ReplaceFromBuffer(path, structure);
    });
}

void Editor::OnDocumentClosed(const Document::Ref &document) {
    document->ClearChangeBase();
    auto textBuffer = document->GetTextBuffer();
    if (textBuffer == nullptr) {
        return;
    }
    textBuffer->SetWorkspaceNamesSource(nullptr);
    textBuffer->SetStructureHandler(nullptr);
    auto path = IndexPathForDocument(document);
    if (!path.empty()) {
        indexer->ReleaseFromBuffer(path);
    }
}

void Editor::IndexProjectRoots() {
    if (indexer == nullptr) {
        return;
    }
    for (auto &root : workspace->GetProjectRoots()) {
        auto rootPath = pathutil::CanonicalPath(root->GetRootPath());
        bool isIndexed = std::find(indexedRoots.begin(), indexedRoots.end(), rootPath) != indexedRoots.end();
        if (!IsProjectRoot(root) || isIndexed) {
            continue;
        }
        auto activeNode = (GetActiveDocument() != nullptr) ? workspace->GetNodeFromDocument(GetActiveDocument()) : nullptr;
        indexer->AddRoot(rootPath, root->GetExclusionRules(), (activeNode != nullptr) ? pathutil::CanonicalPath(activeNode->GetNodePath()) : std::filesystem::path{});
        indexedRoots.push_back(rootPath);
    }
}

// Not a project: the cwd root, home, a folder that holds it, a drive root or a system folder (ProjectFolders::IsTooWide)
bool Editor::IsProjectRoot(const Workspace::ProjectRoot::Ref &root) {
    auto rootPath = pathutil::CanonicalPath(root->GetRootPath());
    return !workspace->IsDefaultRoot(root) && !ProjectFolders::Current().IsTooWide(rootPath);
}

// The roots the code index walks, each with its rules; the walk's end only asks for a redraw - the open list takes the
// new files when it draws
void Editor::RefreshFileFinder() {
    std::vector<FileFinder::Root> roots;
    for (auto &root : workspace->GetProjectRoots()) {
        if (IsProjectRoot(root)) {
            roots.push_back({pathutil::CanonicalPath(root->GetRootPath()), root->GetExclusionRules()});
        }
    }
    fileFinder->SetDoneHandler([]() {
        Editor::Instance().TriggerUIRedraw();
    });
    fileFinder->Refresh(std::move(roots));
}

// The registered extensions whose language has a structure scanner
Indexer::Languages Editor::IndexableLanguages() {
    Indexer::Languages languages;
    for (auto &[extension, language] : extToLanguages) {
        if (StructureScanner::CreateForLanguage(*language) != nullptr) {
            languages[extension] = language;
        }
    }
    return languages;
}

#ifdef GEDIT_USE_SDL3
void Editor::SetupSDL3() {
    auto screenDriver = SDL3::SDLScreen::Create();
    RuntimeConfig::Instance().SetScreen(screenDriver);
    UIHost::Instance().SetScreen(screenDriver);
    WireScreenGeometry(screenDriver);
    if (!screenDriver->Open()) {
        // The reason is on stderr (SDLScreen::Open). No window - nothing to run in; '--backend ansi' runs in a terminal.
        fprintf(stderr, "goatedit: can't open a window (SDL3) - try '--backend ansi' in a terminal\n");
        exit(1);
    }
    screenDriver->Clear();

    auto keyDriver = SDL3::SDLKeyboardDriver::Create();
    if (keyDriver == nullptr) {
        logger->Error("Failed to initialize SDL3 Keyboard driver!");
        printf("Failed to initialize SDL3 Keyboard driver!\n");
        exit(1);
    }
    RuntimeConfig::Instance().SetKeyboard(keyDriver);
}
#else
void Editor::SetupSDL3() {
    logger->Error("SDL3 backend not compiled in!");
    exit(1);
}
#endif

#ifdef GEDIT_USE_SDL2
void Editor::SetupSDL2() {
    auto screenDriver = SDL2::SDLScreen::Create();
    RuntimeConfig::Instance().SetScreen(screenDriver);
    UIHost::Instance().SetScreen(screenDriver);
    WireScreenGeometry(screenDriver);
    if (!screenDriver->Open()) {
        // The reason is on stderr (SDLScreen::Open). No window - nothing to run in; '--backend ansi' runs in a terminal.
        fprintf(stderr, "goatedit: can't open a window (SDL2) - try '--backend ansi' in a terminal\n");
        exit(1);
    }
    screenDriver->Clear();

    auto keyDriver = SDL2::SDLKeyboardDriver::Create();
    if (keyDriver == nullptr) {
        logger->Error("Failed to initialize SDL2 Keyboard driver!");
        printf("Failed to initialize SDL2 Keyboard driver!\n");
        exit(1);
    }
    RuntimeConfig::Instance().SetKeyboard(keyDriver);
}
#else
void Editor::SetupSDL2() {
    logger->Error("SDL2 backend not compiled in!");
    exit(1);
}
#endif

void Editor::SetupHeadless() {
    auto screenDriver = HLScreen::Create();
    RuntimeConfig::Instance().SetScreen(screenDriver);
    UIHost::Instance().SetScreen(screenDriver);
    screenDriver->Open();
    screenDriver->Clear();

    auto keyDriver = HLKeyboardDriver::Create();
    if (keyDriver == nullptr) {
        logger->Error("Failed to initialize SDL3 Keyboard driver!");
        printf("Failed to initialize SDL3 Keyboard driver!\n");
        exit(1);
    }
    RuntimeConfig::Instance().SetKeyboard(keyDriver);
}


void Editor::RegisterLanguage(const std::string &extension, LanguageBase::Ref languageBase) {
    std::vector<std::string> extensionList;
    strutil::split(extensionList, extension.c_str(), '|');
    for(auto &ext : extensionList) {
        extToLanguages[ext] = languageBase;
    }
}



LanguageBase::Ref Editor::GetLanguageForExtension(const std::string &extension) {

    if (extToLanguages.find(extension) == extToLanguages.end()) {
        return defaultLanguage;
    }
    return extToLanguages[extension];
}

LanguageBase::Ref Editor::GetLanguageForFile(const std::filesystem::path &path) {
    auto it = fileNameToLanguages.find(path.filename().string());
    if (it != fileNameToLanguages.end()) {
        return it->second;
    }
    return GetLanguageForExtension(path.extension().string());
}

std::vector<std::string> Editor::GetRegisteredLanguages() {
    std::vector<std::string> keys;
    for(auto &[key,value] : extToLanguages) {
        keys.push_back(key);
    }
    return keys;
}

std::vector<std::string> Editor::GetLanguageDescriptions() {
    // Group the extensions by language - one language object can have several
    std::vector<LanguageBase::Ref> order;
    std::map<LanguageBase *, std::string> extensionsByLanguage;
    for (auto &[extension, language] : extToLanguages) {
        auto &extensions = extensionsByLanguage[language.get()];
        if (extensions.empty()) {
            order.push_back(language);
        }
        extensions += extensions.empty() ? extension : " " + extension;
    }
    for (auto &[fileName, language] : fileNameToLanguages) {
        auto &extensions = extensionsByLanguage[language.get()];
        if (extensions.empty()) {
            order.push_back(language);
        }
        extensions += extensions.empty() ? fileName : " " + fileName;
    }

    std::vector<std::string> lines;
    for (auto &language : order) {
        auto name = UnicodeHelper::utf32to8(language->Identifier());
        auto &extensions = extensionsByLanguage[language.get()];
        auto dataLanguage = std::dynamic_pointer_cast<DataLanguage>(language);
        if (dataLanguage == nullptr) {
            lines.push_back(fmt::format("{:<10} {:<24} built-in", name, extensions));
            continue;
        }
        auto &definition = dataLanguage->Definition();
        lines.push_back(fmt::format("{:<10} {:<24} v{} {} {}", name, extensions, definition.version,
                                    definition.author, dataLanguage->GetOrigin()));
    }
    std::sort(lines.begin(), lines.end());
    return lines;
}

// Sets the active document in the workspace, then relays out the UI to reflect it. The state lives
// in the Workspace; the UI side-effect (relayout) belongs here in the application layer.
void Editor::SetActiveDocument(Document::Ref document) {
    workspace->SetActiveDocument(document);
    if (workspace->GetActiveDocument() != document) {
        // Document wasn't open - nothing changed.
        return;
    }
    if (RuntimeConfig::Instance().HasRootView()) {
        RuntimeConfig::Instance().GetRootView().Initialize();
    }
}

void Editor::SetActiveDocumentFromIndex(size_t idxDocument) {
    auto document = GetDocumentFromIndex(idxDocument);
    if (document == nullptr) {
        return;
    }
    SetActiveDocument(document);
}

Workspace::Node::Ref Editor::GetWorkspaceNodeForActiveDocument() {
    auto document = GetActiveDocument();
    if (document == nullptr) {
        return nullptr;
    }
    return workspace->GetNodeFromDocument(document);
}
Workspace::Node::Ref Editor::GetWorkspaceNodeForDocument(Document::Ref document) {
    return workspace->GetNodeFromDocument(document);
}

KeyMapping::Ref Editor::GetActiveKeyMap() {
    if (isModalActive) {
        auto modalKeyMap = GetKeyMapping(modalKeymapName);
        if (modalKeyMap == nullptr) {
            logger->Error("keymap '%s' not found - using 'modal_keymap'", modalKeymapName.c_str());
            modalKeyMap = GetKeyMapping("modal_keymap");
        }
        if (modalKeyMap != nullptr) {
            return modalKeyMap;
        }
        logger->Error("keymap 'modal_keymap' not found - using the view keymap");
    }
    return GetKeyMapForState(state);
}

KeyMapping::Ref Editor::GetKeyMapForState(State paramState) {
    // We allow views to map keys differently (workspace view can have a different keymap from the regular edit-view)
    if (paramState == ViewState) {
        if (HasKeyMapping(viewStateKeymapName)) {
            //logger->Debug("Current ViewState keymap: %s", viewStateKeymapName.c_str());
            return GetKeyMapping(viewStateKeymapName);
        }
        logger->Error("keymap with name '%s' not found - reverting to default!", viewStateKeymapName.c_str());
        return GetKeyMapping("default_keymap");
    }

    // If we are not in the 'ViewState' we are in QuickCommandMode - it has a special keymap!
    return GetKeyMapping("quickmode_keymap");
}

// Return a keymapping based on name. The keymap cache (KeyMappingCache) owns loading, building and
// caching - including resolving the 'inherit' chain - so Editor is just a consumer here. Each named
// keymap is loaded exactly once and shared between Editor and inheritance resolution.
KeyMapping::Ref Editor::GetKeyMapping(const std::string &name) {
    return KeyMappingCache::Instance().GetOrLoad(name);
}

bool Editor::DispatchMouseBinding(const std::string &keymapName, const MouseEvent &mouseEvent) {
    auto keymap = GetKeyMapping(keymapName);
    if (keymap == nullptr) {
        return false;
    }
    auto action = keymap->ActionFromMouse(mouseEvent);
    if (!action.has_value()) {
        return false;
    }
    return Runloop::DispatchAction(*action);
}

// This checks if a keymapping is already loaded/cached - not if it can be loaded!
bool Editor::HasKeyMapping(const std::string &name) {
    return KeyMappingCache::Instance().Has(name);
}

void Editor::SetViewKeyMapping(const std::string &name) {
    if (GetKeyMapping(name) == nullptr) {
        logger->Error("No such keymapping '%s'", name.c_str());
        return;
    }
    viewStateKeymapName = name;
    if (state != ViewState) {
        return;
    }
    SetActiveKeyMapping(name);
}

void Editor::SetActiveKeyMapping(const std::string &name) {
    auto newKeyMap = GetKeyMapping(name);
    if (newKeyMap == nullptr) {
        logger->Error("No such keymapping '%s'", name.c_str());
        return;
    }

    // In case of view-state we save the active keymap - not quite sure if this is needed...
    if (state == ViewState) {
        //logger->Debug("ViewState Keymapping Changed: %s -> %s", viewStateKeymapName.c_str(), name.c_str());
        viewStateKeymapName = name;
    }

    // A modal keeps its keymap - the change applies when it closes (GetActiveKeyMap)
    if (isModalActive) {
        return;
    }
    if (cbKeymapUpdate != nullptr) {
        cbKeymapUpdate(newKeyMap);
    }
}

void Editor::SetModalActive(bool newIsModalActive, const std::string &keymapName) {
    isModalActive = newIsModalActive;
    modalKeymapName = keymapName.empty() ? std::string("modal_keymap") : keymapName;
    if (cbKeymapUpdate != nullptr) {
        cbKeymapUpdate(GetActiveKeyMap());
    }
}

void Editor::RestoreViewStateKeymapping() {
    if (viewStateKeymapName.empty()) {
        return;
    }
    SetActiveKeyMapping(viewStateKeymapName);
}

void Editor::TriggerUIRedraw() {
    // Trigger redraw by posting an empty message to the root view message queue
    if (Runloop::IsRunning()) {
        RuntimeConfig::Instance().GetRootView().PostMessage([]() {});
    }
}

const std::u32string &Editor::GetAppName() {
    if (glbApplicationNameU32.empty()) {
        UnicodeHelper::ConvertUTF8ToUTF32String(glbApplicationNameU32, glbApplicationName);
    }
    return glbApplicationNameU32;
}
const std::u32string &Editor::GetVersion() {
    if (glbVersionStringU32.empty()) {
        UnicodeHelper::ConvertUTF8ToUTF32String(glbVersionStringU32, glbVersionString);
    }
    return glbVersionStringU32;
}

//////////////////////
//
//
//

Document::Ref Editor::OpenDocumentFromWorkspace(Workspace::Node::Ref workspaceNode) {
    // Lazily build the document if this is a path-only (folder-scanned) node.
    auto document = workspace->EnsureDocumentForNode(workspaceNode);
    if (document == nullptr) {
        logger->Error("OpenDocumentFromWorkspace, node has no document (folder?): %s", workspaceNode->GetDisplayName().c_str());
        return nullptr;
    }
    if (IsDocumentOpen(document)) {
        SetActiveDocument(document);
        return document;
    }

    // Make sure we load it if not yet done...
    if (!workspaceNode->LoadData()) {
        logger->Error("OpenDocumentFromWorkspace, failed to load: %s", workspaceNode->GetDisplayName().c_str());
        return nullptr;
    }
    logger->Error("OpenDocumentFromWorkspace, loaded document: %s", workspaceNode->GetDisplayName().c_str());
    workspace->AddOpenDocument(document);
    logger->Debug("Activating new document");
    SetActiveDocument(document);

    return document;;
}

bool Editor::OpenDocumentOrFolder(const std::string &fileOrFolder) {
    auto pathName =std::filesystem::path(fileOrFolder);
    if (!std::filesystem::exists(pathName)) {
        // Create file here..
        logger->Debug("File doesn't exists, creating new");
        auto node = workspace->NewDocumentWithFileRef(pathName);
        if (node == nullptr) {
            logger->Error("Failed to create new file!");
            return false;
        }
        workspace->AddOpenDocument(node->GetDocument());
        return true;
    }
    if (std::filesystem::is_directory(pathName)) {
        logger->Debug("Opening folder: %s", fileOrFolder.c_str());
        if (!workspace->OpenFolder(pathName.string())) {
            logger->Error("Unable to open folder: %s", fileOrFolder.c_str());
            return false;
        }
        if (pathName.is_absolute()) {
            logger->Debug("Changing directory to: %s", pathName.string().c_str());
            std::filesystem::current_path(pathName);
        }

        // Opening the one folder of a project launch establishes the project root: create <cwd>/.goatedit
        // (in-home) and point kProject at it, so the per-root session can be loaded/saved. Any other launch has
        // no project (IsProjectLaunch) - its folders open as plain tree roots.
        if (isProjectLaunch) {
            EstablishProjectDir();
        }
        // During startup Initialize does this, once the session is restored
        if (isInitialized) {
            IndexProjectRoots();
        }

        return true;
    }

    auto document = LoadDocument(fileOrFolder);
    if (document == nullptr) {
        // errors dumped already...
        return false;
    }

    return true;

}

Document::Ref Editor::LoadDocument(const std::string &filename) {
    auto pathName =std::filesystem::path(filename);
    if (!std::filesystem::exists(pathName)) {
        logger->Error("File not found: %s", filename.c_str());
        return nullptr;
    }
    if (std::filesystem::is_directory(pathName)) {
        logger->Error("DO NOT CALL 'LoadDocument' with directories!!!");
        return nullptr;
    }
    // Spelled differently - the index's paths are canonical - a file already open must not open again: the second
    // document wouldn't have the first one's unsaved edits
    auto canonicalPath = pathutil::CanonicalPath(pathName);
    for (auto &document : workspace->GetOpenDocuments()) {
        auto openNode = workspace->GetNodeFromDocument(document);
        if ((openNode != nullptr) && (pathutil::CanonicalPath(openNode->GetNodePath()) == canonicalPath)) {
            SetActiveDocument(document);
            return document;
        }
    }
    auto node = workspace->NewDocumentWithFileRef(filename);
    if (node == nullptr) {
        logger->Error("Failed to create document");
        return nullptr;
    }

    // Already open (NewDocumentWithFileRef found the existing node) - just activate it, don't reload
    // over the top of a possibly-edited buffer.
    if (IsDocumentOpen(node->GetDocument())) {
        SetActiveDocument(node->GetDocument());
        return node->GetDocument();
    }

    node->LoadData();

    // Must be present

    bool bIsReadOnly = node->GetMeta<bool>(Workspace::Node::kMetaKey_ReadOnly, false);
    if (bIsReadOnly) {
        logger->Debug("File '%s' is readonly", filename.c_str());
        node->GetDocument()->GetBuffer()->SetReadOnly(true);
    }

    workspace->AddOpenDocument(node->GetDocument());

    return node->GetDocument();
}

// This will simply close the editing of the text-document
// NOTE: DO NOT add 'save confirmation' here - this is also called for external removal (such as someone doing rm on a file from the terminal)
bool Editor::CloseDocument(Document::Ref document) {
    auto node = workspace->GetNodeFromDocument(document);
    if (node == nullptr) {
        logger->Error("Document not part of workspace!!!!!");
        return false;
    }

    if (!IsDocumentOpen(document)) {
        logger->Error("Document '%s' not found in open documents", node->GetDisplayName().c_str());
        return false;
    }
    logger->Debug("Ok, removing document '%s' from open documents", node->GetDisplayName().c_str());

    // The edited one closed: its neighbour in the row takes over - right first, else left, none when it was the
    // last (computed against the pre-removal list). Another one closed (from the open-files list, a file gone from
    // disk): the edited one stays.
    bool isActive = (document == GetActiveDocument());
    Document::Ref nextActive = nullptr;
    if (isActive) {
        auto &documents = GetDocuments();
        auto idxClosed = (size_t)(std::find(documents.begin(), documents.end(), document) - documents.begin());
        auto idxNext = NextDocumentIndex(idxClosed);
        if (idxNext > idxClosed) {
            nextActive = GetDocumentFromIndex(idxNext);
        } else if (PreviousDocumentIndex(idxClosed) != idxClosed) {
            nextActive = GetDocumentFromIndex(PreviousDocumentIndex(idxClosed));
        }
    }

    workspace->RemoveOpenDocument(document);
    document->Close();
    // A diff is a look at an open file: opened again, it is the text (against HEAD when diffed again) - a restart
    // still brings a diff back, as the session left it
    if (document->GetViewMode() == DocumentViewMode::kDiff) {
        document->SetViewMode(DocumentViewMode::kText);
    }
    document->SetDiffBase("HEAD");

    // A buffer that never reached disk ('.nb' never saved) has nothing left to show in the tree
    workspace->RemoveNodeIfNotOnDisk(node);

    if (!isActive) {
        // The header still lists it
        if (RuntimeConfig::Instance().HasRootView()) {
            RuntimeConfig::Instance().GetRootView().InvalidateAll();
        }
    } else if (nextActive != nullptr) {
        // Re-initializes the view tree itself
        SetActiveDocument(nextActive);
    } else if (RuntimeConfig::Instance().HasRootView()) {
        RuntimeConfig::Instance().GetRootView().Initialize();
        // The last buffer is gone - focus the workspace view, as on a start without documents. Posted, so
        // it runs once the command that closed it (e.g. '.cb' from the terminal) is done.
        RuntimeConfig::Instance().GetRootView().PostMessage([]() {
            ActionHelper::SwitchToNamedView(glbWorkSpaceView);
        });
    }

    return true;
}







