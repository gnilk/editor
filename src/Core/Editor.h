//
// Created by gnilk on 17.03.23.
//

#ifndef EDITOR_EDITOR_H
#define EDITOR_EDITOR_H

#include <vector>
#include <optional>
#include <filesystem>

#include "logger.h"

#include "Core/JSEngine/JSPluginEngine.h"
#include "Core/Language/LanguageBase.h"
#include "Core/RuntimeConfig.h"
#include "Core/UI/Graphics/KeyboardDriverBase.h"
#include "Core/Workspace.h"
#include "Core/ProjectFolders.h"
#include "Core/Index/CodeIndex.h"
#include "Core/Index/Indexer.h"
#include "Core/FileSystem/FileFinder.h"
#include <chrono>

#include "Core/Index/LibraryNames.h"
#include "Core/Index/GoToResolver.h"
#include "Core/Index/NavigationStack.h"
#include "Core/Document.h"
#include "Core/Workspace.h"
#include "Core/TypeUtil.h"
#include "Core/Editor/Controllers/QuickCommandController.h"
#include "Core/Editor/Views/PanelHost.h"
#include "Core/Agent/AgentIntegration.h"
#include "Core/Editor/AgentAsk.h"
#include "Core/Editor/ToolRun.h"
#include "Core/Editor/DiskChangeNotice.h"
#include "Core/KeyMapping.h"
#include "Core/Theme/Theme.h"
#include "ClipBoard.h"
#include "Core/StartupNotices.h"
#include "Core/Build/BuildMessages.h"
#include "Core/Timer.h"
namespace gedit {
    //
    // Global class names for top-views in the view hierarchy...
    //
    static inline const std::string glbWorkSpaceView = "WorkspaceView";
    static inline const std::string glbTerminalView = "TerminalView";          // the bottom panel
    static inline const std::string glbTerminalRightView = "TerminalViewRight"; // the right panel (landscape, hitlist #77)
    static inline const std::string glbEditorView = "EditorView";

    //
// This class represents the 'application'
//

    class Editor {
    public:
        typedef enum {
            ViewState,
            QuickCommandState,
        } State;
        using KeymapUpdateDelegate = std::function<void(KeyMapping::Ref newKeymap)>;
    public:
        static Editor &Instance();
        // The backend to start: an explicit --backend always wins; then a desktop launch gets a window ('sdl'); then a
        // terminal session gets 'ansi'; else the configured one. Lowercase. Unknown names are the caller's to reject.
        static std::string ResolveBackend(const std::string &argBackend, bool isStartedFromUI, bool isTerminal,
                                          const std::string &configBackend);
        // Read the desktop-launch marker (GEDIT_MACOS_STARTED_FROM_UI, set by Info.plist's LSEnvironment - macOS only)
        // and remove it from the environment, so the editor's shell and everything run from it don't inherit it.
        static bool TakeStartedFromUI();
        bool Initialize(int argc, const char **argv);
        bool OpenScreen();
        // Second session-restore pass: re-apply the saved layout (splitters / focused view / tree
        // expand-collapse) once the view tree exists. Called from main.cpp after rootView.Initialize().
        void RestoreLayout();
        void Close();

        // Runs the bootstrap scripts (the banner), then shows the start-up notices held so far in the terminal panel
        void RunPostInitalizationScript();
        // '.theme use': switch to the theme in 'themeFile', live; false (current theme kept) + 'outProblem' on failure
        bool UseTheme(const std::string &themeFile, std::string &outProblem);
        // The theme's colours changed: pushed to the UI and syntax colours, the terminal's palette, a full redraw
        void ApplyTheme();
        // Something the user should know about how the editor started: stderr at once, the terminal panel once it is
        // up (hitlist #50 - a launch through 'goat' / a launcher has no stderr anyone reads). One line, no prefix.
        void Notice(const std::string &text) {
            startupNotices.Add(text);
        }

        bool HandleGlobalAction(const EditorAction &kpAction);

        // Open-document accessors. The Workspace owns the open list + active document; these delegate.
        const std::vector<Document::Ref> &GetDocuments() {
            return workspace->GetOpenDocuments();
        }

        void SetActiveDocument(Document::Ref document);
        void SetActiveDocumentFromIndex(size_t idxDocument);
        size_t GetActiveDocumentIndex() {
            return workspace->GetActiveDocumentIndex();
        }
        Document::Ref GetActiveDocument() {
            return workspace->GetActiveDocument();
        }
        Workspace::Node::Ref GetWorkspaceNodeForActiveDocument();
        Workspace::Node::Ref GetWorkspaceNodeForDocument(Document::Ref document);
        Document::Ref GetDocumentFromIndex(size_t idxDocument) {
            return workspace->GetDocumentFromIndex(idxDocument);
        }

        bool IsDocumentOpen(Document::Ref document) {
            return workspace->IsDocumentOpen(document);
        }
        Document::Ref GetDocumentFromTextBuffer(TextBuffer::Ref textBuffer) {
            return workspace->GetDocumentFromTextBuffer(textBuffer);
        }

        size_t NextDocumentIndex(size_t idxCurrent) {
            return workspace->NextDocumentIndex(idxCurrent);
        }

        size_t PreviousDocumentIndex(size_t idxCurrent) {
            return workspace->PreviousDocumentIndex(idxCurrent);
        }

        // FIXME: should return a PluginCommand instead
        JSPluginEngine &GetJSEngine() {
            return jsEngine;
        }

        KeyMapping::Ref GetActiveKeyMap();
        KeyMapping::Ref GetKeyMapForState(State state);
        KeyMapping::Ref GetKeyMapping(const std::string &name);
        // A press the view under it has handled, looked up in that view's keymap's 'mouse:' section; a binding is
        // dispatched as a key's action is (docs/usability-round.md §13). The one path a click's action takes - the
        // view never runs it itself. True: an action was dispatched.
        bool DispatchMouseBinding(const std::string &keymapName, const MouseEvent &mouseEvent);
        bool HasKeyMapping(const std::string &name);
        void SetActiveKeyMapping(const std::string &name);
        // A view's own keymap (its OnActivate): remembered as the view's whatever the state - quick mode puts it back
        // when it ends - and in use at once outside quick mode. A view becoming active from a quick-mode command ('.diff')
        // gets its keys, not the keymap of the view before it.
        void SetViewKeyMapping(const std::string &name);
        void SetKeymapUpdateDelegate(KeymapUpdateDelegate newKeymapDelegate) {
            cbKeymapUpdate = newKeymapDelegate;
        }
        void RestoreViewStateKeymapping();
        // A modal is up: the keymap its top one names (modal_keymap unless it has keys of its own) wins over the
        // state's keymap until it closes
        void SetModalActive(bool newIsModalActive, const std::string &keymapName);


        void LeaveCommandMode();

        std::pair<ColorRGBA, ColorRGBA> ColorFromLanguageToken(kLanguageTokenClass tokenClass) {
            if (languageColorConfig.find(tokenClass) == languageColorConfig.end()) {
                return {};
            }
            return languageColorConfig[tokenClass];
        }
        // Bold / italic / ... a token class is drawn with besides its colour (the theme's 'font_styles')
        kTextAttributes FontStyleFromLanguageToken(kLanguageTokenClass tokenClass) const {
            auto it = languageFontStyles.find(tokenClass);
            return (it == languageFontStyles.end()) ? kTextAttributes::kNormal : it->second;
        }

        // API Object Handling for static/global objects
        // Specific instances (like TextBufferAPI) should be aquired through one of the global API objects
        // Example: auto currentTextBuffer = GetGlobalAPIObject<EditorAPI>()->GetActiveTextBuffer();
        template<class T>
        void RegisterGlobalAPIObject(void *apiObject) {
            auto typeName = gedit::type_name<T>();
            editorApiObjects.insert({typeName, apiObject});
        }
        template<class T>
        T *GetGlobalAPIObject() {
            auto typeName = gedit::type_name<T>();
            auto apiObject = editorApiObjects[typeName];
            return static_cast<T *>(apiObject);
        }

        void SetDefaultLanguage(LanguageBase::Ref newDefaultLanguage) {
            defaultLanguage = newDefaultLanguage;
        }
        LanguageBase::Ref GetDefaultLanguage() {
            return defaultLanguage;
        }
        void RegisterLanguage(const std::string &extension, LanguageBase::Ref languageBase);
        LanguageBase::Ref GetLanguageForExtension(const std::string &extension);
        // By the exact file name first (a language file's 'filenames:', CMake's 'CMakeLists.txt'), then the extension
        LanguageBase::Ref GetLanguageForFile(const std::filesystem::path &path);
        std::vector<std::string> GetRegisteredLanguages();
        // One line per language for '.ll': name, extensions, and for a language file its version, author and file
        std::vector<std::string> GetLanguageDescriptions();


        // nullptr when 'codeindex.enabled' is off
        // The code index's feeder; null when the index is off
        Indexer::Ref GetIndexer() {
            return indexer;
        }
        CodeIndex::Ref GetCodeIndex() {
            return codeIndex;
        }
        // Never nullptr. Set before any document is, parse threads read it without a lock
        LibraryNames::Ref GetLibraryNames() {
            return libraryNames;
        }
        NavigationStack &GetNavigationStack() {
            return navigationStack;
        }
        // A word from the editor on the status line, for a few seconds
        void ShowStatusMessage(const std::u32string &message);
        // Empty when there is none
        std::u32string GetStatusMessage() const;
        // The shown file and the disk (hitlist #85): what the bar above the text says
        const DiskChangeNotice &GetDiskChangeNotice() const {
            return diskChangeNotice;
        }
        // A conflict came or went, or a reload notice did: the bar shows or goes - a relayout (UI thread)
        void OnDiskStateChanged();
        // The shown file was reloaded behind the user's back - the bar says so, and which lines, for a few seconds
        void NoteReloaded(const Document::Ref &document, DiskChangeNotice::Lines lines, bool isMerged = false);
        // For testing - with no parse running
        void SetLibraryNames(LibraryNames::Ref newLibraryNames) {
            libraryNames = std::move(newLibraryNames);
        }
        const std::vector<std::filesystem::path> &GetIndexedRoots() {
            return indexedRoots;
        }
        // Every file of the project roots, for opening one by name (docs/usability-round.md §3 b). Never nullptr.
        FileFinder::Ref GetFileFinder() {
            return fileFinder;
        }
        // Walk the project roots again, in the background - a redraw when the new list is in
        void RefreshFileFinder();
        const Workspace::Ref GetWorkspace() {
            return workspace;
        }

        ClipBoard &GetClipBoard() {
            return clipboard;
        }
        // The last build's errors and warnings, read from the terminal (hitlist #52)
        BuildMessages &GetBuildMessages() {
            return buildMessages;
        }
        // Text into the terminal as a paste - not via the clipboard - and Enter after it unless
        // terminal.promote_sends_enter is off (hitlist #47). Focus stays where it is. False with no terminal or no text.
        // Cmd/Ctrl+F8 with a Messages tab in the lower panel (panel-tabs.md step 5): shows it, focused; false when there is none
        bool ShowMessagesTab();
        bool PromoteToTerminal(const std::u32string &text);
        // The panel that had focus last (a top view name) - Option/Alt+T goes back to it from outside the panels
        void NotePanelFocused(const std::string &topViewName) {
            lastFocusedPanel = topViewName;
        }
        // Dot-command output and the JS console to the bottom panel's terminal ("the terminal")
        void RegisterPanelOutputConsole();
        // The panels and their layout (hitlist #77) - set by main.cpp; nullptr headless
        void SetPanelHost(PanelHost *newPanelHost) {
            panelHost = newPanelHost;
        }
        // '.layout': 'portrait' | 'landscape' | 'auto' - laid out now (not saved: main.layout is); false for anything else
        bool SetPanelLayout(const std::string &setting);
        // The setting, and what it is now ('auto (landscape)')
        std::string GetPanelLayout();
        // '.panel move': the focused panel's shown tab to the other panel - a line for the user
        std::string MovePanelTab();

        // The user's agent (hitlist #78, main.ai_integration) - 'none' unless the user config names one; never null
        AgentIntegration::Ref GetAgent() {
            return agent;
        }
        // For '.agent': which one, found or not, and what would be started where - for the project root
        std::vector<std::string> DescribeAgent();
        // '.agent start' (agent-integration.md §6.2): the Editor Agent's tab in the bottom panel, running the agent's
        // read-only command - the user asked, so it may start. Shown and focused; when it runs already it is only shown.
        // A line for the user.
        std::string StartEditorAgent();
        // '.agent model [name]' (§6.4): the Editor Agent's model for this session - lines for the user
        std::vector<std::string> SetEditorAgentModel(const std::string &name);
        // '.ask <question>' (§6.3), '.ask <template> [args]' (§6.4), '.ask list': asks for consent, then puts it to the
        // Editor Agent - lines for the user
        std::vector<std::string> AskEditorAgent(const std::string &text);
        // '.run <recipe> [args]' / '.run list' / '.run stop' - a tool, and what it writes opened (hitlist #75)
        std::vector<std::string> RunTool(const std::string &text);
        // '.ps' (hitlist #119): what runs in the background and when it last did something - lines for the user
        std::vector<std::string> ProcessStatus();
        ToolRun &GetToolRun() {
            return toolRun;
        }
        AgentAsk &GetAgentAsk() {
            return agentAsk;
        }
        // The Editor Agent's tab, in whichever panel; nullptr when there is none
        TerminalView *GetEditorAgentView();
        // A new Editor Agent tab in the bottom panel; shown and focused only when 'isShown' (a question doesn't pull
        // the user there). nullptr without a bottom panel.
        TerminalView *AddEditorAgentTab(const ConfigNode &settings, const std::string &banner, bool isShown);
        // Its tab goes, the agent with it - nothing is asked. True when it was the shown tab.
        bool RemoveEditorAgentTab();
        // Its tab to front - the focus stays where it is
        void RaiseEditorAgentTab();
        // Its tab to front, its panel focused
        void ShowEditorAgentTab();
        // The line under its tab row (TabbedView's info line)
        void SetEditorAgentInfoLine(const std::u32string &line);
        // The project's root: the folder given at launch (a project), else the working directory
        std::filesystem::path GetProjectRootPath();
        // A relative file name a command was given ('.o out.txt'): from the folder the command was typed in - a
        // terminal's shell folder while its dot command runs (SetCommandDirectory) - else as given (the working directory)
        std::filesystem::path ResolveCommandPath(const std::filesystem::path &path) const;
        // Set by a terminal around the dot command it runs, empty after
        void SetCommandDirectory(const std::filesystem::path &directory) {
            commandDirectory = directory;
        }

        const Theme::Ref GetTheme() {
            return theme;
        }

        const std::u32string &GetAppName();
        const std::u32string &GetVersion();


        Document::Ref OpenDocumentFromWorkspace(Workspace::Node::Ref workspaceNode);
        Document::Ref LoadDocument(const std::string &filename);

        bool CloseDocument(Document::Ref document);

        State GetState() {
            return state;
        }

        const QuickCommandController &GetQuickCommandController() {
            return quickCommandController;
        }

        void TriggerUIRedraw();

        // A launch is a project only when its arguments are exactly one folder (hitlist #23).
        static bool IsProjectLaunch(const std::vector<std::string> &args, const std::filesystem::path &cwd);
        // '<root>/.goatedit' for a launch with these (absolute) file/folder args, or nullopt. Pure - no
        // cwd change, nothing created; startup uses it to register kProject before the config load.
        static std::optional<std::filesystem::path> ResolveProjectDir(const std::vector<std::string> &args,
                                                                      const std::filesystem::path &cwd,
                                                                      const ProjectFolders &projectFolders);
        // The '.goatedit' dirs of folder args that a launch which isn't a project leaves unused - startup warns.
        static std::vector<std::filesystem::path> UnusedProjectDirs(const std::vector<std::string> &args,
                                                                    const std::filesystem::path &cwd,
                                                                    const ProjectFolders &projectFolders);
        // Where a user config is created when none exists yet ('.cfg --user set/edit'): ~/.config/goatedit on
        // macOS, <XDG user data>/goatedit on Linux - the first-choice kUser search paths of each platform.
        static std::filesystem::path GetDefaultUserConfigDir();
        // False when started with --skip-user-config (then neither the user nor the project config is merged).
        bool IsUserConfigEnabled() const {
            return loadUserConfig;
        }
        // '--import-theme <file>': convert a VS Code / Sublime theme into a GoatEdit theme in the user config
        // dir and quit (docs/code-index.md §10.1, step 1c) - no screen is opened
        bool IsThemeImportRequested() const {
            return !importThemeFile.empty();
        }
        bool ImportTheme();
        // '--dump <file-or-folder>': print the C/C++ structure (symbols + edges) for a person and quit; '--export': the
        // same as JSON lines, what the shipped tools read (hitlist #74, index-export.md); '--at <rev>' for either. No
        // screen is opened
        bool IsStructureDumpRequested() const {
            return !dumpPath.empty();
        }
        bool DumpStructure();
    protected:
        bool OpenDocumentOrFolder(const std::string &fileOrFolder);

        // Session cache (docs/session-cache.md). EstablishProjectDir auto-creates <cwd>/.goatedit and
        // registers it as the kProject write-path (in-home folders only); called when a FOLDER is opened.
        // RestoreSession loads the per-root session and re-applies it (open files, ...); SaveSession
        // captures the live state and persists it. All gated on the `session:` config.
        bool EstablishProjectDir();
        void RestoreSession();
        void SaveSession();

        void ParseArguments(int argc, const char **argv);


        void ConfigureAssetSearchPaths();
        bool TryLoadConfig(const char *configFile);
        void ConfigurePreInitLogger();
        void ConfigureLogger();
        void ConfigureLanguages();
        void RegisterDataLanguages();
        bool ConfigureTheme();
        void PushThemeColors();
        void ConfigureSubSystems();
        void ConfigureGlobalAPIObjects();
        void ConfigureLogFilter();
        bool CheckCreateDirectory(const std::filesystem::path &path);

        void PrintHelpToConsole();

        // TEMP - backend configuration
        void SetupSDL2();
        void SetupSDL3();
        void SetupHeadless();
        void SetupAnsi();
        // Glue: feed the screen its startup geometry from the session and register the write-back/autosave
        // callback. Keeps the graphics backend free of any SessionManager dependency (data flows through
        // plain setters/callbacks). Called before the backend's Open().
        void WireScreenGeometry(const ScreenBase::Ref &screen);
        // Glue: the workspace makes its folder monitors through the platform FolderMonitor (when
        // 'foldermonitor.enabled') and has their flushes run on the runloop. Keeps Workspace free of both.
        void WireFolderMonitor();
        void WireRepoMonitor();
        // Glue: index the project roots not indexed yet, in the background (docs/code-index.md §4.4)
        void IndexProjectRoots();
        // A root worth walking: not the startup folder's own root, not one holding the whole home directory
        bool IsProjectRoot(const Workspace::ProjectRoot::Ref &root);
        Indexer::Languages IndexableLanguages();
        // Glue: open documents feed the index from their buffer, and folder changes reach the indexer
        void WireCodeIndex();
        void OnDocumentOpened(const Document::Ref &document);
        void OnDocumentClosed(const Document::Ref &document);
        void RefreshChangeBase(const Document::Ref &document);
        std::string IndexPathForDocument(const Document::Ref &document);

        void ExecutePostScript(std::istream &stream);
    private:
        Editor() = default;
        ~Editor();
        // Option/Alt+T: from outside the panels the one focused last; in one, the other (when there are two)
        std::string PanelToFocus();
        // main.ai_integration -> the agent; an unknown name is 'none' and a start-up notice
        void ConfigureAgent();
    private:
        bool isInitialized = false;
        gnilk::ILogger *logger = nullptr;
        bool keepConsoleLogger = false;
        bool loadUserConfig = true;
        // '--unit-test' (test_main): the environment the tests need, where it differs from a launch - the working
        // directory stays (the fixtures are relative to it), also outside $HOME
        bool isUnitTest = false;
        std::string argBackend;
        bool isProjectLaunch = false;       // exactly one folder argument (IsProjectLaunch, at Initialize)
        bool isStartedFromUI = false;       // launched from the desktop (TakeStartedFromUI, at Initialize)
        std::string lastFocusedPanel = glbTerminalView;
        PanelHost *panelHost = nullptr;
        AgentIntegration::Ref agent = {};
        AgentAsk agentAsk;
        ToolRun toolRun;
        std::filesystem::path argAssetDir;  // '--asset-dir', replaces the system asset lookup when set
        std::filesystem::path commandDirectory;     // the shell folder of the terminal whose dot command runs, else empty
        std::vector<std::string> pendingFiles;
        std::string importThemeFile;
        std::string importThemeName;        // '--name', default: from the theme's own name
        bool isImportThemeForced = false;   // '--force' - overwrite an earlier import
        std::filesystem::path dumpPath;      // '--dump <file-or-folder>' / '--export <file-or-folder>'
        bool isDumpExport = false;           // '--export': JSON lines
        std::string dumpRevision;            // '--at <rev>', empty: the work tree

        Theme::Ref theme = nullptr;
        StartupNotices startupNotices;

        ClipBoard clipboard;
        BuildMessages buildMessages;
        Workspace::Ref workspace = nullptr;
        // Javascript API wrapper
        JSPluginEngine jsEngine;

        // This is probably not the correct place for this - consider moving
        std::unordered_map<kLanguageTokenClass, std::pair<ColorRGBA, ColorRGBA>> languageColorConfig;
        std::unordered_map<kLanguageTokenClass, kTextAttributes> languageFontStyles;
        LanguageBase::Ref defaultLanguage = {};
        std::unordered_map<std::string, LanguageBase::Ref> extToLanguages;
        std::unordered_map<std::string, LanguageBase::Ref> fileNameToLanguages;
        CodeIndex::Ref codeIndex = nullptr;
        LibraryNames::Ref libraryNames = std::make_shared<const LibraryNames>();
        NavigationStack navigationStack;
        std::u32string statusMessage;
        std::chrono::steady_clock::time_point timeStatusMessageEnds = {};
        Timer::Ref statusMessageTimer = nullptr;      // a redraw when the message runs out (#86)
        DiskChangeNotice diskChangeNotice;
        Indexer::Ref indexer = nullptr;
        std::vector<std::filesystem::path> indexedRoots;
        FileFinder::Ref fileFinder = FileFinder::Create();
        bool isChangeMarksEnabled = false;      // the gutter's change marks - on with 'repomonitor'

        State state = ViewState;
        std::string viewStateKeymapName = "default_keymap";  // This is the default key-map for any 'view' related activity
        KeymapUpdateDelegate cbKeymapUpdate = nullptr;
        bool isModalActive = false;
        std::string modalKeymapName = "modal_keymap";

//        KeyMapping::Ref mappingsForEditState = nullptr;
//        KeyMapping::Ref mappingsForCmdState = nullptr;
        QuickCommandController quickCommandController;  // Special - used when in 'QuickCommandState'

        // Hmm... this should perhaps be runtime config - or some kind of 'API' management code (which I don't have)
        std::unordered_map<std::string_view, void *> editorApiObjects;


    };

}
#endif //EDITOR_EDITOR_H
