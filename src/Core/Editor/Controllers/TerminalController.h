//
// Created by gnilk on 22.02.2024.
//

#ifndef GOATEDIT_TERMINALCONTROLLER_H
#define GOATEDIT_TERMINALCONTROLLER_H

#include <functional>
#include <vector>
#include <string>
#include <mutex>
#include <filesystem>
#include <optional>
#include <atomic>
#include <chrono>
#include <thread>
#include <condition_variable>

#include "logger.h"
#include "Core/UI/Controllers/BaseController.h"
#include "Core/RuntimeConfig.h"
#include "Core/Config/ConfigNode.h"
#include "Core/PtySession.h"
#include "Core/TerminalScreen.h"
#include "Core/TerminalCmdHistory.h"
#include "gvt/Terminal.h"
#include "gvt/Input.h"

namespace gedit {
    struct TerminalSession;   // Core/Session/SessionState.h - the .bin pointer

    // The pty side of the embedded terminal: shell, local line editing, viewport. The emulation is
    // gnilk::vt::Terminal inside TerminalScreen; this class is its host (ITerminalHost) - it writes the terminal's
    // replies to the pty and takes where a command's output starts from OSC 133.
    class TerminalController : public BaseController, IOutputConsole, gnilk::vt::ITerminalHost {
    public:
        TerminalController();
        virtual ~TerminalController();

        // The terminal's settings - a config section, resolved (its 'inherit:' folded in, panel-tabs.md §7): which
        // shell, its bootstrap, scrollback... Handed over by whoever makes the terminal; this class never looks a
        // section up by name. Without them the code's defaults hold. Set before Begin.
        void SetSettings(const ConfigNode &newSettings);
        const ConfigNode &Settings() const { return settings; }
        // The shell's directory now (read from its process); empty when it isn't known
        std::string WorkingDirectory() { return shell->GetWorkingDirectory(); }

        void Begin() override;
        void Resize(int cols, int rows);
        bool HandleKeyPress(Cursor &cursor, size_t &idxActiveLine, const KeyPress &keyPress) override;

        // The shell's pty-output sink: feed raw bytes here (Begin() wires it as Shell's output
        // delegate, called on the pty-reader thread). Feeds the terminal under screenLock; sequences
        // split across reads are fine. Public so a test can drive a scripted byte stream (e.g. OSC 133 markers) into
        // the controller without a live shell - the same role RegisterAsOutputConsole plays for output.
        void HandleTerminalData(const uint8_t *buffer, size_t length);

        const TerminalScreen &GetScreen() const { return screen; }
        // True while the app has synchronized output on (?2026, at most kMaxSyncHold): output is taken in but no
        // redraw is asked for until the app ends the update, and the view draws the screen's held frame - the
        // screen is never drawn half-way through a frame. Call with screenLock held.
        bool IsHoldingRedraw() const;
        std::mutex &GetScreenLock() { return screenLock; }
        // Alt+Left/Right to an app: ESC b / ESC f (readline's word motion, as Terminal.app/iTerm2 send) instead of
        // xterm's CSI 1;3D / 1;3C. Setting 'alt_arrows: words | xterm'; macOS defaults to words.
        void SetAltArrowsAsWords(bool isWords) { isAltArrowsAsWords = isWords; }

        Line::Ref GetInputLine() const { return inputLine; }
        void CommitLine();
        int GetCursorXPos();

        bool DoesShellOwnLineEditing() const { return doesShellOwnLineEditing && !isShellEnded; }
        // The shell ended by itself (hitlist #82) - the panel says so, and Enter starts a new one
        // ('enter_restarts_shell', on unless the settings say no: the Editor Agent's tab)
        bool IsShellEnded() const { return isShellEnded; }

        // An application owns the terminal: a full-screen app on the alternate screen, or any job in the foreground
        // (dialog, python, ssh, sleep, ...: the pty's foreground process group is not the shell's). Then every key
        // goes to the pty except the escape hatch (IsTerminalEscapeHatch), and the view shows the grid as is.
        bool IsAppActive();
        // The editor keeps these while an app owns the terminal: view focus/cycling/resizing, the
        // view modes, paste (sent to the app as a paste) and anything with Cmd. Everything else reaches the app.
        static bool IsTerminalEscapeHatch(const EditorAction &kpAction);

        // Clipboard text into the terminal. An app (or readline, while it owns the line) gets it as a paste
        // (bracketed when it asked, ?2004). At the local prompt one line is inserted at the caret; several lines go
        // to readline as one bracketed paste with the typed line - shown there for review, not run.
        void Paste(const std::u32string &text);
        // Text from the editor (hitlist #47): pasted as Paste does, then - with 'isSubmit' - Enter: the app gets
        // '\r' after the paste, a line at the local prompt runs as typed (CommitLine), several lines run in readline.
        // A trailing line break is dropped, so Enter isn't pressed twice.
        void Promote(std::u32string text, bool isSubmit);
        // Focus in/out for apps that asked for focus events (?1004)
        void SetFocus(bool isFocused);
        // The theme changed (Editor::ApplyTheme): the default colours and the palette again
        void RefreshThemeColors();
        // A mouse event at a grid cell, for an app that turned on mouse reporting. False when nothing was sent
        // (reporting off, or not an event the mode reports) - the view then handles it itself.
        bool ForwardMouse(gnilk::vt::MouseButton button, gnilk::vt::MouseAction action, int x, int y,
                          uint8_t modifiers);
        // The terminal's modes (DECCKM, bracketed paste, mouse, ...) - a copy taken under screenLock
        gnilk::vt::Modes GetModes();
        // The app has settled down (agent-integration.md §6.3): it reads a paste (?2004 on) and nothing has come from
        // the pty for 'quietTime'. Whether an app runs at all is HasRunningJob's - a shell's prompt reads pastes too.
        bool IsSettled(std::chrono::milliseconds quietTime);
        // When the pty last gave output (steady clock); the epoch before any
        std::chrono::steady_clock::time_point LastOutputAt();
        // The view has the keyboard (SetFocus)
        bool HasFocus() const { return hasFocus; }

        // Test seams: where pty bytes go (default: the shell), and the foreground-job probe (default:
        // Shell::IsForegroundJobRunning)
        void SetPtyWriter(std::function<void(std::string_view)> writer) { ptyWriter = std::move(writer); }
        // Where an app's OSC 52 copy goes; unset: the OS pasteboard through the editor's ClipBoard, on the main thread
        void SetClipboardWriter(std::function<void(const std::u32string &)> writer) { clipboardWriter = std::move(writer); }
        // The most an app may copy at once (decoded) - more is dropped
        static constexpr size_t kMaxAppCopyBytes = 1024 * 1024;
        void SetForegroundJobProbe(std::function<bool()> probe) { foregroundJobProbe = std::move(probe); }
        // For the tests: what asks the UI to redraw (default Editor::TriggerUIRedraw), and the synchronized-output cap
        void SetRedrawTrigger(std::function<void()> trigger) { redrawTrigger = std::move(trigger); }
        void SetMaxSyncHold(std::chrono::milliseconds hold) { maxSyncHold = hold; }

        // Viewport (§5.1 of docs/terminal-scrollback.md): scroll position is a UI/viewport concern,
        // not model state - it lives here, not on TerminalScreen.
        bool IsFollowingBottom() const { return followBottom; }
        uint64_t GetAnchorAbsRow() const { return anchorAbsRow; }

        // Move the visible window by 'deltaRows' (positive = toward the live bottom/newer content,
        // negative = toward older history), clamped into [screen.ScrollbackBase(), screen.AbsRowCount()].
        // Landing exactly on the bottom snaps back to followBottom. A plain, independently-testable
        // mutator - TS-0f wires wheel/PageUp-Down gestures to it, nothing calls it yet.
        void ScrollViewport(int64_t deltaRows);

        // Explicit snap back to the live bottom. Wired to the two triggers in §5.3: committing a line
        // (CommitLine) and any local text input into inputLine (HandleKeyPress's local-edit path).
        // New output streaming in does NOT snap - so you can keep reading while output scrolls by.
        void ScrollToBottom();

        // Jump to the oldest retained row. Wired to kUIActionBufferStart (Ctrl+Home) in the
        // shell-prompt path - the backlog equivalent of "go to top".
        void ScrollToTop();

        bool OnAction(const EditorAction &kpAction);
        // Ctrl+C at the local prompt: the line is abandoned as the shell does it (see InterruptLocalLine)
        static bool IsInterruptKey(const KeyPress &keyPress);
        bool ForwardActionToShell(const EditorAction &kpAction);
        void WriteLine(const std::u32string &str) override;

        // Register this controller as the process-wide output console (RuntimeConfig::OutputConsole()) -
        // the IOutputConsole the JS Console/Terminal surfaces route to. IOutputConsole is a PRIVATE base
        // (external code reaches it only through RuntimeConfig, never via TerminalController*), so the
        // upcast must happen in here. Called from Begin(); exposed so a test can wire a controller up
        // without starting a real shell. A terminal whose settings say 'output_console: no' never is one (the Editor
        // Agent's tab - dot-command output must not land in an agent's input).
        void RegisterAsOutputConsole() {
            if (settings.GetBool("output_console", true)) {
                RuntimeConfig::Instance().SetOutputConsole(this);
            }
        }

        // IOutputConsole: the last command's output joined with '\n', or nullopt when there is none. Takes
        // screenLock - safe from the JS/main thread while the pty thread writes.
        std::optional<std::u32string> GetLastOutputText() override;

        // Scrollback persistence (terminal-scrollback.md §8). Driven by the session orchestrator:
        // Editor::SaveSession calls ToSession (clean-exit only); restore runs inside Begin() before the
        // shell starts (FromSession). Both gate on `terminal.persist_scrollback` (on by default) and on a
        // project `.goatedit` dir (the .bin lives alongside session.yml); a no-op otherwise.
        //
        // ToSession snapshots the last `terminal.persist_scrollback_lines` scrollback lines under
        // screenLock, writes them (with ANSI colours) to the .bin OUTSIDE the lock via
        // TextBuffer::SaveWithAttributes, and names the file in `out`. Returns false
        // (leaving `out` empty) while alt-screen, when scrollback is empty, or on a write failure.
        bool ToSession(std::string &outScrollbackFile);

        // FromSession loads the .bin (LoadWithAttributes - missing/corrupt -> no-op) and seeds
        // the scrollback via TerminalScreen::SeedScrollback. MUST be called before shell->Begin().
        void FromSession(const std::string &scrollbackFile);

        // The tab this terminal is (docs/panel-tabs.md, hitlist #53). 'id' names its files - scrollback
        // 'terminal_scrollback[.id].bin', history 'terminal_history[.id]' ("" keeps the names from before tabs) -
        // and 'scrollbackFile' is what Begin restores. Set before Begin.
        void SetSessionTab(const std::string &id, const std::string &scrollbackFile);
        const std::string &GetSessionTabId() const { return sessionTabId; }
        // Its tab was closed: its scrollback goes, and its history (the first terminal's, shared, stays)
        void ForgetSession();
        // The title the shell or an app set (OSC 0 / 2), empty when none. The handler is called on the pty thread.
        std::string GetTitle();
        void SetTitleChangedHandler(std::function<void()> handler) { titleChangedHandler = std::move(handler); }
        // A job runs in the foreground (not the shell at its prompt)
        bool HasRunningJob() { return IsForegroundJobRunning(); }

        // gnilk::vt::ITerminalHost - called by the terminal inside HandleTerminalData, screenLock held
        void WriteToPty(std::string_view bytes) override;
        void OnSemanticPrompt(char kind, std::string_view params) override;
        void OnClipboardWrite(std::string_view selection, std::string_view base64) override;
        void OnTitle(std::string_view newTitle) override;

    protected:
        // The shell with the settings' bootstrap - the first one, or a new one after it ended
        void StartShell();
        void RestartShell();
        void OnShellEnded();
        void SyncInputLineFromGrid();
        void EnterShellOwned();
        bool HandCtrlKeyToShell(const KeyPress &keyPress);
        std::u32string PromptTextOf(const TerminalScreen::Row &row) const;
        bool IsPromptRow(const TerminalScreen::Row &row) const;
        void ExitShellOwned();
        void InterruptLocalLine();
        // Enter while readline owns the line: run what it holds (or a dot-command), back to local editing
        void CommitShellOwnedLine();
        bool CommitShellOwnedDotCommand();
        void RunDotCommand(const std::u32string &cmdLine);
        void ExecuteDotCommand(const std::u32string &cmdLine);
        static std::string ConsoleText(const std::u32string &str);
        void RecordCommand(const std::u32string &cmdLine);
        void MarkCommandOutput();
        // A command went to the shell: its output is marked, and a build command starts a build-messages run (#52)
        void OnShellCommand(const std::u32string &cmdLine);
        // The pty's bytes to the build-messages run, if one is running; its job's end shows the summary
        void FeedBuildMessages(const uint8_t *buffer, size_t length);
        bool IsForegroundJobRunning();
        // Default fg/bg and the 16 system colours from the theme's terminal colours (the rest of the
        // 256-colour palette is xterm's). Caller holds screenLock.
        void ApplyThemeColors();

        // Encode a keypress as pty bytes (gvt EncodeKey/EncodeText over the current modes) and send it. Used by
        // every passthrough path: an app owns the terminal, or readline owns the line. False for keys that never
        // go to the pty (Cmd combinations, keys with no encoding).
        bool ForwardKeyPressToShell(const KeyPress &keyPress);
        static bool IsEndOfInputKey(const KeyPress &keyPress);
        bool IsShellOwnedLineEmpty();

        void RequestRedraw();
        // One redraw at 'deadline' - the end of a synchronized update the app never ended - on the timer thread
        void ArmSyncTimer(std::chrono::steady_clock::time_point deadline);
        // The build run's quiet check (FeedBuildMessages) on the same timer thread
        void ArmBuildQuietTimer(std::chrono::steady_clock::time_point deadline);
        void StartTimerThread();
        void SyncTimerLoop();
        void OnBuildQuiet();
        void PostBuildSummary();

        void LoadCmdHistory();
        // Resolve the project-local path of the scrollback .bin (the kProject `.goatedit` write path for
        // `filename`), or empty when there is no project dir - the gate for project-scoped persistence.
        std::filesystem::path ResolveScrollbackBinPath(const std::string &filename) const;

        // The abs id of the row currently at the top of the visible window - the followBottom
        // window-top when pinned to the bottom, or anchorAbsRow itself when already scrolled. Used
        // by ScrollViewport to know "where we are". Assumes
        // screenLock is already held.
        uint64_t CurrentTopVisibleAbsRow() const;

    private:
        ConfigNode settings = ConfigNode(YAML::Node(YAML::NodeType::Map));
        // The platform's (PtySession::Create): forkpty on unix, ConPTY on Windows
        PtySession::Ref shell = PtySession::Create();
        TerminalCmdHistory cmdHistory;
        std::filesystem::path cmdHistoryPath;
        // The tab's files (SetSessionTab)
        std::string sessionTabId;
        std::string restoreScrollbackFile;
        // OSC 0 / 2, under screenLock
        std::string title;
        std::function<void()> titleChangedHandler;
        gnilk::ILogger *logger = nullptr;

        // Default-constructed (not nullptr) so the controller is usable in unit tests that never call
        // Begin() (no real shell, the established pattern - see WriteLine's doc comment). Begin()
        // re-creates it anyway for an explicit reset on a real session start.
        Line::Ref inputLine = std::make_shared<Line>();
        Cursor inputCursor;

        TerminalScreen screen;
        std::mutex screenLock;
        // Under screenLock
        std::chrono::steady_clock::time_point lastOutputAt = {};
        std::atomic<bool> hasFocus = false;

        std::function<void(std::string_view)> ptyWriter;
        std::function<void(const std::u32string &)> clipboardWriter;
        std::function<bool()> foregroundJobProbe;

        // Line-ownership flag - ONE of two independent dimensions that decide how a keypress is
        // handled; the other is screen.IsAltScreen() (a flag on the TerminalScreen model, flipped by
        // ANSI alt-screen escapes - independent of this, NOT a sub-state of it). See HandleKeyPress
        // for how the two combine.
        //  false (default) - we edit the line locally (inputLine); nothing reaches the shell until
        //                    the line is committed.
        //  true            - entered on the first Tab/ShellCompletion: the line is handed to the
        //                    shell's readline so it can complete. Keys pass through to the pty and
        //                    the grid is mirrored back into inputLine until the line is committed
        //                    (or aborted), which returns to local editing.
        // Written on the UI thread under screenLock (EnterShellOwned / ExitShellOwned); the pty thread reads it under
        // screenLock - the UI thread, its only writer, may read it without.
        bool doesShellOwnLineEditing = false;
        // Synchronized output (?2026): when the app began the update; held for at most kMaxSyncHold, as Ghostty
        static constexpr std::chrono::milliseconds kMaxSyncHold{1000};
        std::chrono::milliseconds maxSyncHold = kMaxSyncHold;
        std::optional<std::chrono::steady_clock::time_point> syncStart;
        std::function<void()> redrawTrigger;
        std::thread syncTimer;
        std::mutex syncTimerLock;
        std::condition_variable syncTimerWake;
        std::optional<std::chrono::steady_clock::time_point> syncTimerDeadline;
        std::optional<std::chrono::steady_clock::time_point> buildQuietDeadline;
        bool isSyncTimerStopping = false;
        // How long the terminal stays quiet before a build run with no job running is taken as ended
        static constexpr std::chrono::milliseconds kBuildQuiet{250};
#ifdef GEDIT_MACOS
        bool isAltArrowsAsWords = true;
#else
        bool isAltArrowsAsWords = false;
#endif
        // Set on the pty thread when the shell ends by itself, cleared on the UI thread by RestartShell
        std::atomic<bool> isShellEnded = false;
        // Where the prompt ends, captured on the local->shell-owned transition (the real grid cursor
        // stays parked there while editing locally, since local edits never touch the grid). Used to
        // read the line back. The row is an abs id (TerminalScreen::AbsRowCount), so it follows the
        // prompt when the screen scrolls under it. Under screenLock.
        int promptAnchorCol = 0;
        uint64_t promptAnchorAbs = 0;
        // The prompt's text (left of promptAnchorCol) - a row starting with it is the prompt redrawn, where the
        // anchor moves (Tab Tab lists the candidates and redraws the prompt below them). Under screenLock.
        std::u32string promptText;
        // The mirror in inputLine is the whole of readline's line: the cursor is on the prompt's row and the row
        // doesn't run to its last column (where the line may go on below). A dot-command runs from the mirror only
        // while this holds - otherwise the shell gets its own line. Under screenLock.
        bool isLineMirrorValid = false;

        // OSC 133 shell integration (§4.2). Set once the first OSC 133 marker arrives: from then on the shell
        // marks where output starts (;C), so the CommitLine guess stands down. Under screenLock.
        bool useOsc133Boundaries = false;
        // OSC 133;D in the bytes being read (pty thread) - FeedBuildMessages takes it
        bool isCommandDoneSeen = false;

        // Viewport state (§5.1) - read/written on the UI thread only (key/mouse handlers); reads of
        // screen.AbsRowCount()/ScrollbackBase() go through screenLock since the pty thread mutates them.
        bool     followBottom = true;
        uint64_t anchorAbsRow = 0;
    };
}

#endif //GOATEDIT_TERMINALCONTROLLER_H
