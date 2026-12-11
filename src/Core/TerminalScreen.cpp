//
// Created by gnilk on 04.06.26.
//

#include <algorithm>
#include <cmath>
#include "TerminalScreen.h"
#include "Core/StrUtil.h"

using namespace gedit;

// The default colours in a history line: alpha 0, which no resolved colour has (the palette, the theme and SGR
// RGB are opaque). Two of them - an inverse cell carries the default background as its foreground.
static const ColorRGBA kHistoryDefaultFg = ColorRGBA::FromRGBA(1.0f, 0.0f, 0.0f, 0.0f);
static const ColorRGBA kHistoryDefaultBg = ColorRGBA::FromRGBA(0.0f, 1.0f, 0.0f, 0.0f);

TextBuffer::Ref TerminalScreen::MakeScrollbackBuffer() {
    // Plain line store: no language attached (no async tokenizer running over scrollback - it is
    // mutated only from RowToLine under screenLock), read-only (it is a history, not an editable
    // buffer).
    auto buffer = std::make_shared<TextBuffer>();
    buffer->SetReadOnly(true);
    return buffer;
}

TerminalScreen::TerminalScreen() : palette(DefaultPalette()) {
    // A working size until the view's first Resize: output that arrives before it (the shell banner) is kept and
    // reflowed into place - top rows go to scrollback - instead of dropped. Cols()/Rows() report 0 until then.
    terminal = std::make_unique<gnilk::vt::Terminal>(static_cast<gnilk::vt::ITerminalHost &>(*this), 80, 24);
    scrollback = MakeScrollbackBuffer();
}

// Not on the alternate screen: an app's rows never reach the scrollback, so there is no output to point at
void TerminalScreen::MarkOutputStart(bool isOnCursorRow) {
    if (IsAltScreen()) {
        return;
    }
    lastOutputStart = AbsRowCount() + (isOnCursorRow ? 0 : 1);
    lastOutputEnd.reset();
}

void TerminalScreen::MarkOutputEnd() {
    if (lastOutputStart.has_value() && !lastOutputEnd.has_value()) {
        lastOutputEnd = std::max(AbsRowCount(), lastOutputStart.value());
    }
}

// The cursor's line - its row and the rows it wrapped from - is encoded, erased, the text written where it began
// (scrolling into scrollback as any output does) and the line put back below it. Only the screen changes: the shell's
// line editor works relative to the cursor, which is where it left it.
void TerminalScreen::WriteAboveCursorLine(std::string_view text) {
    if (IsAltScreen()) {
        if (GetCursorPos().x > 0) {
            Feed("\r\n");
        }
        Feed(text);
        Feed("\r\n");
        return;
    }
    auto cursor = terminal->GetCursor();
    auto pen = terminal->GetPen();
    int top = cursor.y;
    while ((top > 0) && terminal->IsRowWrapped(top - 1)) {
        top--;
    }
    std::string line;
    for (int y = top; y <= cursor.y; y++) {
        line += terminal->EncodeRow(y);
    }

    std::string out = "\x1b[0m\r";
    if (cursor.y > top) {
        out += "\x1b[" + std::to_string(cursor.y - top) + "A";
    }
    out += "\x1b[J";
    out += text;
    out += "\r\n";
    out += line;
    // A line that ended on the last column left a wrap pending - feeding it again leaves the same; otherwise back
    // to the cursor's column on the line's last row
    if (!cursor.isPendingWrap) {
        out += "\r";
        if (cursor.x > 0) {
            out += "\x1b[" + std::to_string(cursor.x) + "C";
        }
    }
    out += gnilk::vt::Terminal::EncodePen(pen);
    Feed(out);
}

std::vector<std::u32string> TerminalScreen::GetLastOutputText() const {
    std::vector<std::u32string> out;
    if (!lastOutputStart.has_value()) {
        return out;
    }
    uint64_t end = std::min(lastOutputEnd.value_or(AbsRowCount()), AbsRowCount());
    for (uint64_t abs = lastOutputStart.value(); abs < end; abs++) {
        AbsRow located = RowAtAbs(abs);
        if (auto *line = std::get_if<Line::Ref>(&located)) {
            out.push_back((*line)->Buffer());
        } else if (auto *gridRow = std::get_if<const Row *>(&located)) {
            // Through RowToLine so a grid row trims as it will once it scrolls into scrollback
            out.push_back(RowToLine(**gridRow)->Buffer());
        }
    }
    return out;
}

Line::Ref TerminalScreen::ResolveHistoryLine(const Line::Ref &line) const {
    auto resolve = [this](const ColorRGBA &color) {
        if (color == kHistoryDefaultFg) {
            return defaultFg;
        }
        if (color == kHistoryDefaultBg) {
            return defaultBg;
        }
        return color;
    };
    bool hasMarker = false;
    for (const auto &attrib : line->Attributes()) {
        if ((resolve(attrib.foregroundColor) != attrib.foregroundColor) ||
            (resolve(attrib.backgroundColor) != attrib.backgroundColor)) {
            hasMarker = true;
            break;
        }
    }
    if (!hasMarker) {
        return line;
    }
    auto resolved = std::make_shared<Line>(line);
    for (auto &attrib : resolved->Attributes()) {
        attrib.foregroundColor = resolve(attrib.foregroundColor);
        attrib.backgroundColor = resolve(attrib.backgroundColor);
    }
    return resolved;
}

std::vector<Line::Ref> TerminalScreen::SnapshotScrollbackTail(size_t maxLines) const {
    // What is still on screen is the newest history: the grid rows up to the cursor (content is cursor-anchored),
    // trailing blank rows dropped. Not on the alternate screen - that grid is the app's (§10).
    std::vector<Line::Ref> screenLines;
    if (!IsAltScreen()) {
        for (int y = 0; y <= GetCursorPos().y; y++) {
            screenLines.push_back(GridRowToHistoryLine(y));
        }
        while (!screenLines.empty() && (screenLines.back()->Length() == 0)) {
            screenLines.pop_back();
        }
    }

    size_t numLines = scrollback->NumLines() + screenLines.size();
    size_t keep = ((maxLines != 0) && (numLines > maxLines)) ? maxLines : numLines;
    std::vector<Line::Ref> lines;
    lines.reserve(keep);
    for (size_t i = numLines - keep; i < numLines; i++) {
        lines.push_back((i < scrollback->NumLines()) ? scrollback->LineAt(i) : screenLines[i - scrollback->NumLines()]);
    }
    return lines;
}

void TerminalScreen::SeedScrollback(const std::vector<Line::Ref> &lines) {
    if (lines.empty()) {
        return;
    }
    scrollback = MakeScrollbackBuffer();
    for (const auto &line : lines) {
        scrollback->AddLine(line);
    }
    scrollbackBase = 0;
    wrappedHistory.clear();     // a restored session's rows are whole lines
    lastOutputStart.reset();
    lastOutputEnd.reset();
}

void TerminalScreen::TrimScrollbackIfNeeded() {
    auto cap = scrollbackCap;
    if (cap <= 0) {
        return;   // 0 = unlimited
    }
    while ((int)scrollback->NumLines() > cap) {
        scrollback->DeleteLineAt(0);
        scrollbackBase++;
    }
    wrappedHistory.erase(wrappedHistory.begin(), wrappedHistory.lower_bound(scrollbackBase));
    if (lastOutputStart.has_value() && (lastOutputStart.value() < scrollbackBase)) {
        lastOutputStart.reset();    // its start is gone - a partial output is not the output
        lastOutputEnd.reset();
    }
}

Line::Ref TerminalScreen::RowToLine(const Row &row) const {
    // A wide character's right half is not text
    Row cells;
    cells.reserve(row.size());
    for (const auto &cell : row) {
        if (cell.width != 0) {
            cells.push_back(cell);
        }
    }

    std::u32string text;
    text.reserve(cells.size());
    for (const auto &cell : cells) {
        text.push_back(cell.ch);
    }

    // The blank padding cells after the row's content go - no visible content is lost (a Line keeps its text as
    // given, the terminal trims its own rows)
    strutil::rtrim(text);
    auto line = Line::Create(text);
    auto trimmedLen = (int)line->Length();

    // Run-length encode maximal same fg/bg/attrs spans into LineAttrib spans - the same batching
    // DrawScreenRow does for live rendering, so the converted Line reproduces the original ANSI colors.
    int x = 0;
    while (x < trimmedLen) {
        const Cell &runCell = cells[x];
        Line::LineAttrib attrib;
        attrib.idxOrigString   = x;
        attrib.foregroundColor = runCell.fg;
        attrib.backgroundColor = runCell.bg;
        attrib.textAttributes  = kTextAttributes::kNormal;
        if (runCell.attrs & kAttrBold)      { attrib.textAttributes = attrib.textAttributes | kTextAttributes::kBold; }
        if (runCell.attrs & kAttrItalic)    { attrib.textAttributes = attrib.textAttributes | kTextAttributes::kItalic; }
        if (runCell.attrs & kAttrUnderline) { attrib.textAttributes = attrib.textAttributes | kTextAttributes::kUnderline; }
        if (runCell.attrs & kAttrStrike)    { attrib.textAttributes = attrib.textAttributes | kTextAttributes::kStrikethrough; }
        line->Attributes().push_back(attrib);

        int y = x + 1;
        while (y < trimmedLen
               && cells[y].fg == runCell.fg
               && cells[y].bg == runCell.bg
               && cells[y].attrs == runCell.attrs) {
            y++;
        }
        x = y;
    }
    return line;
}

void TerminalScreen::Feed(const uint8_t *data, size_t length) {
    isRowCacheStale = true;
    terminal->Feed(data, length);
    isRowCacheStale = true;
}

void TerminalScreen::Feed(std::string_view data) {
    Feed(reinterpret_cast<const uint8_t *>(data.data()), data.size());
}

void TerminalScreen::Resize(int newCols, int newRows) {
    isRowCacheStale = true;
    heldFrame.reset();      // the app redraws for the new size; a frame of the old one would be drawn wrong
    if ((newCols <= 0) || (newRows <= 0)) {
        isSized = false;
        return;
    }
    // Rows above the cursor that no longer fit go to scrollback (OnRowScrolledOut) - content stays anchored to
    // the cursor, the rows below it are padding.
    terminal->Resize(newCols, newRows);
    isSized = true;
}

void TerminalScreen::SetDefaultColors(ColorRGBA fg, ColorRGBA bg) {
    defaultFg = fg;
    defaultBg = bg;
    isRowCacheStale = true;
}

void TerminalScreen::SetPalette(const std::array<ColorRGBA, 256> &colors) {
    palette = colors;
    isRowCacheStale = true;
}

// xterm's 256 colours: 16 system colours (kitty's), the 6x6x6 cube, 24 greys
std::array<ColorRGBA, 256> TerminalScreen::DefaultPalette() {
    static const uint8_t kSystem[16][3] = {
        {0x00, 0x00, 0x00}, {0xcd, 0x00, 0x00}, {0x00, 0xcd, 0x00}, {0xcd, 0xcd, 0x00},
        {0x00, 0x00, 0xee}, {0xcd, 0x00, 0xcd}, {0x00, 0xcd, 0xcd}, {0xe5, 0xe5, 0xe5},
        {0x7f, 0x7f, 0x7f}, {0xff, 0x00, 0x00}, {0x00, 0xff, 0x00}, {0xff, 0xff, 0x00},
        {0x5c, 0x5c, 0xff}, {0xff, 0x00, 0xff}, {0x00, 0xff, 0xff}, {0xff, 0xff, 0xff},
    };
    static const int kCube[6] = {0x00, 0x5f, 0x87, 0xaf, 0xd7, 0xff};
    std::array<ColorRGBA, 256> colors;
    for (int i = 0; i < 16; i++) {
        colors[i] = ColorRGBA::FromRGB((int)kSystem[i][0], (int)kSystem[i][1], (int)kSystem[i][2]);
    }
    for (int i = 0; i < 216; i++) {
        colors[16 + i] = ColorRGBA::FromRGB(kCube[(i / 36) % 6], kCube[(i / 6) % 6], kCube[i % 6]);
    }
    for (int i = 0; i < 24; i++) {
        int v = 8 + i * 10;
        colors[232 + i] = ColorRGBA::FromRGB(v, v, v);
    }
    return colors;
}

const TerminalScreen::Row &TerminalScreen::GetRow(int y) const {
    static const Row empty;
    if ((y < 0) || (y >= Rows())) {
        return empty;
    }
    RefreshRowCache();
    return rowCache[y];
}

TextBuffer::Ref TerminalScreen::GetScrollback() const {
    return scrollback;
}

uint64_t TerminalScreen::AbsRowCount() const {
    return scrollbackBase + scrollback->NumLines() + GetCursorPos().y;
}

TerminalScreen::AbsRow TerminalScreen::RowAtAbs(uint64_t abs) const {
    if (abs < scrollbackBase) {
        return std::monostate{};   // evicted
    }
    uint64_t rel = abs - scrollbackBase;
    uint64_t scrollbackLines = scrollback->NumLines();
    if (rel < scrollbackLines) {
        return scrollback->LineAt((size_t)rel);
    }
    int gridRow = (int)(rel - scrollbackLines);
    if (gridRow < GetCursorPos().y && gridRow < Rows()) {
        RefreshRowCache();
        return &rowCache[gridRow];
    }
    return std::monostate{};
}

bool TerminalScreen::IsAbsRowWrapped(uint64_t abs) const {
    if (abs < scrollbackBase) {
        return false;
    }
    uint64_t rel = abs - scrollbackBase;
    uint64_t scrollbackLines = scrollback->NumLines();
    if (rel < scrollbackLines) {
        return wrappedHistory.count(abs) != 0;
    }
    return terminal->IsRowWrapped((int)(rel - scrollbackLines));
}

TerminalScreen::Frame TerminalScreen::CaptureFrame() const {
    Frame frame;
    frame.rows.reserve(Rows());
    for (int y = 0; y < Rows(); y++) {
        frame.rows.push_back(GetRow(y));
    }
    frame.cursor = GetCursorPos();
    frame.isCursorVisible = IsCursorVisible();
    frame.cursorShape = GetModes().cursorShape;
    frame.isAltScreen = IsAltScreen();
    frame.gridTopAbs = scrollbackBase + scrollback->NumLines();
    return frame;
}

const TerminalScreen::Frame *TerminalScreen::GetHeldFrame() const {
    if (!heldFrame.has_value() || !GetModes().isSynchronizedOutput) {
        return nullptr;
    }
    return &heldFrame.value();
}

Point TerminalScreen::GetCursorPos() const {
    auto cursor = terminal->GetCursor();
    return {cursor.x, cursor.y};
}

bool TerminalScreen::IsCursorVisible() const {
    return terminal->GetCursor().isVisible;
}

int TerminalScreen::Cols() const {
    return isSized ? terminal->Cols() : 0;
}

int TerminalScreen::Rows() const {
    return isSized ? terminal->Rows() : 0;
}

//
// gnilk::vt::ITerminalHost
//
void TerminalScreen::OnRowScrolledOut(std::span<const gnilk::vt::Cell> row, bool isWrapped) {
    if (isWrapped) {
        wrappedHistory.insert(scrollbackBase + scrollback->NumLines());
    }
    scrollback->AddLine(RowToLine(ResolveRow(row, true)));
    TrimScrollbackIfNeeded();
}

// ED 3 (`clear`): the history goes. Abs ids stay monotonic - the base moves past the dropped lines.
void TerminalScreen::OnClearScrollback() {
    scrollbackBase += scrollback->NumLines();
    scrollback = MakeScrollbackBuffer();
    wrappedHistory.clear();
    if (lastOutputStart.has_value() && (lastOutputStart.value() < scrollbackBase)) {
        lastOutputStart.reset();
        lastOutputEnd.reset();
    }
}

void TerminalScreen::WriteToPty(std::string_view bytes) {
    if (host != nullptr) {
        host->WriteToPty(bytes);
    }
}

// OSC 10/11/12 and OSC 4: the colours cells resolve to
bool TerminalScreen::QueryColor(int which, gnilk::vt::Rgb &out) {
    ColorRGBA color;
    if ((which == 10) || (which == 12)) {
        color = defaultFg;
    } else if (which == 11) {
        color = defaultBg;
    } else if ((which >= 0) && (which < 256)) {
        color = palette[which];
    } else {
        return false;
    }
    auto channel = [](float value) {
        return (uint8_t)std::clamp((int)std::lround(value * 255.0f), 0, 255);
    };
    out = {channel(color.R()), channel(color.G()), channel(color.B())};
    return true;
}

// Mid-Feed, at the mode change: the grid is the app's last whole frame
void TerminalScreen::OnSynchronizedOutput(bool isOn) {
    isRowCacheStale = true;
    heldFrame.reset();
    if (isOn) {
        heldFrame = CaptureFrame();
    }
    if (host != nullptr) {
        host->OnSynchronizedOutput(isOn);
    }
}

void TerminalScreen::OnBell() {
    if (host != nullptr) {
        host->OnBell();
    }
}

void TerminalScreen::OnTitle(std::string_view title) {
    if (host != nullptr) {
        host->OnTitle(title);
    }
}

void TerminalScreen::OnWorkingDirectory(std::string_view uri) {
    isRowCacheStale = true;
    if (host != nullptr) {
        host->OnWorkingDirectory(uri);
    }
}

void TerminalScreen::OnSemanticPrompt(char kind, std::string_view params) {
    isRowCacheStale = true;
    if (host != nullptr) {
        host->OnSemanticPrompt(kind, params);
    }
}

void TerminalScreen::OnHyperlink(std::string_view params, std::string_view uri) {
    if (host != nullptr) {
        host->OnHyperlink(params, uri);
    }
}

void TerminalScreen::OnClipboardWrite(std::string_view selection, std::string_view base64) {
    if (host != nullptr) {
        host->OnClipboardWrite(selection, base64);
    }
}

void TerminalScreen::OnUnhandled(std::string_view description) {
    if (host != nullptr) {
        host->OnUnhandled(description);
    }
}

//
// Private
//
void TerminalScreen::RefreshRowCache() const {
    if (!isRowCacheStale) {
        return;
    }
    int cols = terminal->Cols();
    int rows = terminal->Rows();
    std::vector<gnilk::vt::Cell> cells(static_cast<size_t>(cols));
    rowCache.resize(static_cast<size_t>(rows));
    for (int y = 0; y < rows; y++) {
        for (int x = 0; x < cols; x++) {
            cells[x] = terminal->At(x, y);
        }
        rowCache[y] = ResolveRow(cells);
    }
    isRowCacheStale = false;
}

TerminalScreen::Row TerminalScreen::ResolveRow(std::span<const gnilk::vt::Cell> cells, bool isForHistory) const {
    Row row;
    row.reserve(cells.size());
    for (const auto &cell : cells) {
        Cell resolved;
        resolved.ch = cell.codepoint;
        resolved.width = cell.width;
        resolved.fg = ResolveColor(cell.fg, true, isForHistory);
        resolved.bg = ResolveColor(cell.bg, false, isForHistory);
        // Dim (SGR 2): the foreground half way to the background, as xterm and Ghostty draw it - a mix of real
        // colours, so a dim history cell keeps the theme's colours of the moment
        if (cell.attrs & gnilk::vt::kAttrDim) {
            auto fg = ResolveColor(cell.fg, true);
            auto bg = ResolveColor(cell.bg, false);
            resolved.fg = ColorRGBA::FromRGBA((fg.R() + bg.R()) * 0.5f, (fg.G() + bg.G()) * 0.5f,
                                              (fg.B() + bg.B()) * 0.5f, fg.A());
        }
        if (cell.attrs & gnilk::vt::kAttrInverse) {
            std::swap(resolved.fg, resolved.bg);
        }
        if (cell.attrs & gnilk::vt::kAttrHidden) {
            resolved.fg = resolved.bg;
        }
        if (cell.attrs & gnilk::vt::kAttrBold)      { resolved.attrs |= kAttrBold; }
        if (cell.attrs & gnilk::vt::kAttrItalic)    { resolved.attrs |= kAttrItalic; }
        if (cell.attrs & gnilk::vt::kAttrUnderline) { resolved.attrs |= kAttrUnderline; }
        if (cell.attrs & gnilk::vt::kAttrStrike)    { resolved.attrs |= kAttrStrike; }
        row.push_back(resolved);
    }
    return row;
}

ColorRGBA TerminalScreen::ResolveColor(const gnilk::vt::Color &color, bool isForeground, bool isForHistory) const {
    switch (color.kind) {
        case gnilk::vt::Color::Kind::kIndexed:
            return palette[color.index];
        case gnilk::vt::Color::Kind::kRgb:
            return ColorRGBA::FromRGB((int)color.r, (int)color.g, (int)color.b);
        default:
            if (isForHistory) {
                return isForeground ? kHistoryDefaultFg : kHistoryDefaultBg;
            }
            return isForeground ? defaultFg : defaultBg;
    }
}

Line::Ref TerminalScreen::GridRowToHistoryLine(int y) const {
    std::vector<gnilk::vt::Cell> cells(static_cast<size_t>(terminal->Cols()));
    for (int x = 0; x < terminal->Cols(); x++) {
        cells[x] = terminal->At(x, y);
    }
    return RowToLine(ResolveRow(cells, true));
}
