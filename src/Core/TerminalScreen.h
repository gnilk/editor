//
// Created by gnilk on 04.06.26.
//

#ifndef GOATEDIT_TERMINALSCREEN_H
#define GOATEDIT_TERMINALSCREEN_H

#include <array>
#include <set>
#include <vector>
#include <memory>
#include <cstdint>
#include <variant>
#include <optional>
#include <filesystem>
#include <string_view>

#include "gvt/Terminal.h"

#include "Core/ColorRGBA.h"
#include "Core/Point.h"
#include "Core/TextBuffer.h"
#include "Core/Line.h"

namespace gedit {
    //
    // The embedded terminal's model. The emulation itself - parsing, grid, cursor, modes, alternate screen - is a
    // gnilk::vt::Terminal (src/ext/gvt, docs/terminal-vt.md); this class owns what the EDITOR adds on top of it:
    // the scrollback history (rows the terminal pushes out at the top, as Lines), where the last command's output
    // starts, the abs-row spine, persistence, and a row cache in resolved colours for the view (GetRow).
    //
    // Not thread-safe; the controller serialises everything under screenLock. Not copyable or movable: the
    // gvt::Terminal holds a reference back to this object as its host.
    //
    class TerminalScreen : private gnilk::vt::ITerminalHost {
    public:
        using Ref = std::shared_ptr<TerminalScreen>;

        static constexpr uint8_t kAttrBold      = 0x01;
        static constexpr uint8_t kAttrItalic    = 0x02;
        static constexpr uint8_t kAttrUnderline = 0x04;
        static constexpr uint8_t kAttrStrike    = 0x08;

        static constexpr int DEFAULT_SCROLLBACK_LINES = 10000;

        // A grid cell with its colours resolved. Inverse and hidden are already applied to fg/bg. A wide
        // character's right half is a width-0 cell with ch == 0 (draw it as nothing; skip it when reading text).
        struct Cell {
            char32_t  ch    = U' ';
            ColorRGBA fg    = {};
            ColorRGBA bg    = {};
            uint8_t   attrs = 0;
            uint8_t   width = 1;
        };

        using Row = std::vector<Cell>;

        // What the view draws of the grid: its rows (resolved), the cursor and where the grid starts in the abs-row
        // spine. CaptureFrame takes the live one; GetHeldFrame is the one taken when the app began a synchronized
        // update (?2026), shown until it ends.
        struct Frame {
            std::vector<Row> rows;
            Point cursor = {};
            bool isCursorVisible = true;
            gnilk::vt::CursorShape cursorShape = gnilk::vt::CursorShape::kDefault;
            bool isAltScreen = false;
            uint64_t gridTopAbs = 0;        // abs id of rows[0]; older rows resolve via RowAtAbs

            const Row &GetRow(int y) const {
                static const Row empty;
                return ((y >= 0) && (y < (int)rows.size())) ? rows[y] : empty;
            }
        };

        // Resolved location of an absolute row id (see AbsRowCount/RowAtAbs): either a line in the
        // immutable scrollback, a still-live row in the grid, or empty (evicted/out of range).
        using AbsRow = std::variant<std::monostate, Line::Ref, const Row *>;

    public:
        TerminalScreen();
        TerminalScreen(const TerminalScreen &) = delete;
        TerminalScreen &operator=(const TerminalScreen &) = delete;

        // The pty byte stream, any chunking (a sequence split across reads parses like a whole one)
        void Feed(const uint8_t *data, size_t length);
        void Feed(std::string_view data);

        // A zero/negative size (the pane squeezed to nothing) is ignored: the grid keeps its last real size
        // while Cols()/Rows() report 0, so nothing is drawn and no content is lost.
        void Resize(int newCols, int newRows);

        // Colours the cells resolve to: default fg/bg, and the 256-colour palette (DefaultPalette() + the theme's
        // first 16). Set before content arrives or at any time - the cache re-resolves.
        void SetDefaultColors(ColorRGBA fg, ColorRGBA bg);
        void SetPalette(const std::array<ColorRGBA, 256> &colors);
        static std::array<ColorRGBA, 256> DefaultPalette();

        // Everything gvt reports that the screen itself does not handle (replies for the pty, OSC 133/7, title,
        // bell, ...) is passed on to this host; scrollback (OnRowScrolledOut) is handled here. nullptr = dropped.
        void SetHost(gnilk::vt::ITerminalHost *newHost) { host = newHost; }

        // Rendering accessors
        const Row &GetRow(int y) const;
        TextBuffer::Ref GetScrollback() const;
        Point GetCursorPos() const;
        bool IsCursorVisible() const;
        int Cols() const;
        int Rows() const;
        const gnilk::vt::Modes &GetModes() const { return terminal->GetModes(); }

        // Abs-line spine (§3.1 of docs/terminal-scrollback.md): a monotonic id space spanning
        // scrollback lines then live grid history rows, stable across scrollback eviction.
        uint64_t ScrollbackBase() const { return scrollbackBase; }
        uint64_t AbsRowCount() const;             // == absBottom (the live/cursor row's abs id)
        AbsRow RowAtAbs(uint64_t abs) const;
        // The row continues on the next one - the terminal wrapped it, not a line end (a URL longer than the row is
        // read as one). Scrollback rows keep it from when they scrolled out; grid rows ask the terminal.
        bool IsAbsRowWrapped(uint64_t abs) const;

        // At most this many scrollback lines are kept, the oldest go; 0 = unlimited. The terminal's
        // 'scrollback_lines', handed over by its controller (the pty thread trims - never reads the config)
        void SetScrollbackCap(int maxLines) { scrollbackCap = maxLines; }

        // Alternate screen (a full-screen app owns the grid; nothing reaches scrollback meanwhile)
        bool IsAltScreen() const { return terminal->IsAltScreen(); }

        // History lines (scrollback, and what is persisted) keep the DEFAULT colours as markers, not as the theme's
        // colours of the moment - so they follow the theme, also after a restart under another one. Only colours an
        // app set (SGR) are stored as they are. This is a history line with its markers resolved for drawing (the
        // line itself when it has none).
        Line::Ref ResolveHistoryLine(const Line::Ref &line) const;

        Frame CaptureFrame() const;
        // The frame from just before the current synchronized update; null when there is none
        const Frame *GetHeldFrame() const;

        // The last command's output (a stack trace to copy): MarkOutputStart is called when a command is committed -
        // its output starts on the row below the cursor (the command line) - or, with shell integration, at OSC
        // 133;C, where it starts on the cursor row. GetLastOutputText is that output, one string per row, up to the
        // cursor row (the next prompt); empty when there is none, or it has been trimmed or cleared away.
        void MarkOutputStart(bool isOnCursorRow);
        // The output stops at the cursor row - the prompt a dot-command was typed at (the editor writes there, the
        // shell's output is over). Only the first: a second dot-command leaves the end where it is.
        void MarkOutputEnd();

        // The editor's own output (JS Console, plugins) while a shell may sit at its prompt: 'text' (UTF-8, lines
        // apart by "\r\n", no control sequences) goes on the lines ABOVE the cursor's line - the prompt and what is
        // typed after it - which is drawn again below it, in its colours, with the cursor, pen and pending wrap as
        // they were. The shell never knows; its line is where it left it, lower down. On the alternate screen (an
        // app owns the grid) the text is written at the cursor, as before.
        void WriteAboveCursorLine(std::string_view text);
        std::vector<std::u32string> GetLastOutputText() const;

        // --- Persistence (terminal-scrollback.md §8) --------------------------------------------------
        // The last `maxLines` lines of history (0 = all): the scrollback, then what is still on screen (the grid rows
        // up to the cursor, trailing blank rows dropped) - on the alternate screen the scrollback only (§10). Pure
        // read; the caller holds screenLock.
        std::vector<Line::Ref> SnapshotScrollbackTail(size_t maxLines) const;

        // Replace the scrollback with persisted lines, BEFORE the shell starts producing output (§8.2 - the pty
        // thread writes immediately); they take abs ids [0, lines.size()). No-op if `lines` is empty.
        void SeedScrollback(const std::vector<Line::Ref> &lines);

    private:
        // gnilk::vt::ITerminalHost - OnRowScrolledOut feeds scrollback; the rest goes on to `host`
        void OnRowScrolledOut(std::span<const gnilk::vt::Cell> row, bool isWrapped) override;
        void WriteToPty(std::string_view bytes) override;
        bool QueryColor(int which, gnilk::vt::Rgb &out) override;
        void OnClearScrollback() override;
        void OnSynchronizedOutput(bool isOn) override;
        void OnBell() override;
        void OnTitle(std::string_view title) override;
        void OnWorkingDirectory(std::string_view uri) override;
        void OnSemanticPrompt(char kind, std::string_view params) override;
        void OnHyperlink(std::string_view params, std::string_view uri) override;
        void OnClipboardWrite(std::string_view selection, std::string_view base64) override;
        void OnUnhandled(std::string_view description) override;

        // gvt cells -> the editor's resolved Cells (colour references through the palette, inverse/hidden applied).
        // 'isForHistory': the default colours become the history markers (ResolveHistoryLine) instead.
        Row ResolveRow(std::span<const gnilk::vt::Cell> cells, bool isForHistory = false) const;
        ColorRGBA ResolveColor(const gnilk::vt::Color &color, bool isForeground, bool isForHistory = false) const;
        // Grid row 'y' as a history line (default colours as markers)
        Line::Ref GridRowToHistoryLine(int y) const;
        void RefreshRowCache() const;

        // Lossless Row -> Line conversion (run-length encodes maximal same fg/bg/attrs spans into
        // LineAttrib spans, the same batching DrawScreenRow already does for live rendering) used at
        // every point a row leaves the live grid and becomes immutable scrollback history. Trailing
        // blank cells are trimmed here (a Line keeps its text as given; padding cells aren't content). A wide character's right half (width 0) contributes nothing.
        Line::Ref RowToLine(const Row &row) const;

        static TextBuffer::Ref MakeScrollbackBuffer();

        // Cap enforcement: "terminal.scrollback_lines" config, default 10000, 0 = unlimited - the oldest lines
        // go. Called right after every scrollback->AddLine() so the buffer never grows past the cap.
        void TrimScrollbackIfNeeded();

    private:
        std::unique_ptr<gnilk::vt::Terminal> terminal;
        gnilk::vt::ITerminalHost *host = nullptr;
        bool isSized = false;           // false until the first real Resize, and while squeezed to nothing

        // GetRow's cache of the grid in resolved colours. Marked stale on every Feed/Resize/colour change - and
        // before each host callback, which runs mid-Feed and may read the grid (OSC 133 reads the command text).
        mutable std::vector<Row> rowCache;
        mutable bool isRowCacheStale = true;
        std::optional<Frame> heldFrame;

        ColorRGBA defaultFg = {};
        ColorRGBA defaultBg = {};
        std::array<ColorRGBA, 256> palette;

        // Immutable scrollback history. Fed by RowToLine() whenever a row scrolls off the top of the
        // grid. Read-only, no language attached (plain ANSI-colored lines, no async tokenizer).
        TextBuffer::Ref scrollback;
        uint64_t scrollbackBase = 0;   // abs id of scrollback line 0 (bumped on eviction, §7)
        int scrollbackCap = DEFAULT_SCROLLBACK_LINES;
        // Abs ids of the scrollback lines that wrapped into the next one (gvt's soft-wrap flag, kept as they scroll out)
        std::set<uint64_t> wrappedHistory;
        // Abs id of the first row of the last command's output (MarkOutputStart)
        std::optional<uint64_t> lastOutputStart;
        // Abs id of the row after it, once known (MarkOutputEnd); none: up to the cursor row
        std::optional<uint64_t> lastOutputEnd;

    };
}

#endif //GOATEDIT_TERMINALSCREEN_H
