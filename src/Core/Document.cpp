//
// Refactor this - controller should be the one modifying the textBuffer
// The document should only hold data which sits between the actual text-data and the viewer, like selection and search stuff
// We need a good way to define how the document and the controller interoperate as the controller either needs access to data in the document
// OR the document needs to talk to a modifier API in the controller
//
#include <algorithm>
#include <chrono>
#include <cwctype>
#include "Editor.h"
#include "Document.h"
#include "Core/Session/SessionState.h"
#include "Core/Language/IndentCache.h"
#include "Core/Language/IndentEngine.h"
#include "logger.h"

using namespace gedit;

// Look up the language's indent table and ask the engine for the new line's indent (and the '{|}'
// three-line expansion). The reference text is the line being split, splitX the cursor column on it.
static IndentEngine::Action ComputeNewLineIndent(LanguageBase &language, const std::u32string &referenceText,
                                                 int splitX, int tabSize);
// Prepend nSpaces leading spaces to a line; returns the resulting cursor column (== nSpaces).
static int ApplyLeadingIndent(const Line::Ref &line, const std::u32string &indent);

// This is the global section in the config.yml for this view
static const std::string cfgSectionName = "editorview";

// The document's lines as the navigation model's rows: a line's wrap segments with soft wrap on, else one row
namespace {
    class DocumentRowLayout : public NavRowLayout {
    public:
        DocumentRowLayout(const std::vector<Line::Ref> &newLines, int newTabSize, WrapMode newWrapMode, int newWrapWidth) :
            lines(newLines), tabSize(newTabSize), wrapMode(newWrapMode), wrapWidth(newWrapWidth) {
        }
        size_t ItemCount() const override {
            return lines.size();
        }
        size_t ItemLength(size_t idxItem) const override {
            return lines[idxItem]->Length();
        }
        std::vector<NavRow> Rows(size_t idxItem) const override {
            auto &line = *lines[idxItem];
            if ((wrapMode == WrapMode::kNone) || (wrapWidth <= 0)) {
                return { NavRow{ 0, line.Length(), 0 } };
            }
            std::vector<NavRow> rows;
            for (auto &segment : WrapProjection::WrapLine(line, wrapWidth, tabSize, wrapMode)) {
                rows.push_back({ segment.charStart, segment.charEnd, segment.visualStart });
            }
            return rows;
        }
        size_t FirstNonBlank(size_t idxItem) const override {
            auto &text = lines[idxItem]->Buffer();
            size_t idx = 0;
            while ((idx < text.size()) && ((text[idx] == U' ') || (text[idx] == U'\t'))) {
                ++idx;
            }
            return idx;
        }
        int CharToVisual(size_t idxItem, size_t idxChar) const override {
            return lines[idxItem]->CharToVisualColumn((int)idxChar, tabSize);
        }
        size_t VisualToChar(size_t idxItem, int visualColumn) const override {
            auto idxChar = lines[idxItem]->VisualToCharIndex(visualColumn, tabSize);
            return std::min((size_t)std::max(idxChar, 0), lines[idxItem]->Length());
        }
    private:
        const std::vector<Line::Ref> &lines;
        int tabSize;
        WrapMode wrapMode;
        int wrapWidth;
    };
}


Document::Ref Document::Create(BufferBase::Ref useBuffer) {
    Document::Ref document = std::make_shared<Document>(useBuffer);
    document->Begin();
    return document;
}

Document::BaseHashes Document::HashLines(std::string_view text) {
    std::vector<std::u32string> lines;
    TextBuffer::SplitLines(text, lines);
    auto hashes = std::make_shared<std::vector<uint64_t>>();
    hashes->reserve(lines.size());
    for (auto &line : lines) {
        hashes->push_back(Line::HashOf(line));
    }
    return hashes;
}

void Document::SetChangeBase(BaseHashes newBaseHashes) {
    {
        std::lock_guard<std::mutex> guard(changesLock);
        hasChangeBase = true;
        isAllAdded = false;
        baseHashes = std::move(newBaseHashes);
    }
    WatchLineHashes();
}

void Document::SetChangeBaseAllAdded() {
    {
        std::lock_guard<std::mutex> guard(changesLock);
        hasChangeBase = true;
        isAllAdded = true;
        baseHashes = nullptr;
    }
    WatchLineHashes();
}

void Document::ClearChangeBase() {
    if (textBuffer != nullptr) {
        textBuffer->SetLineHashesHandler(nullptr);
    }
    std::lock_guard<std::mutex> guard(changesLock);
    hasChangeBase = false;
    isAllAdded = false;
    baseHashes = nullptr;
    lineChanges = nullptr;
}

// The buffer reports its lines to this document while it has a base; the destructor and ClearChangeBase stop it
void Document::WatchLineHashes() {
    if (!IsText()) {
        return;
    }
    textBuffer->SetLineHashesHandler([this](const std::vector<uint64_t> &hashes) {
        UpdateLineChanges(hashes);
    });
    textBuffer->RequestLineHashes();
}

LineDiff::Changes::Ref Document::GetLineChanges() {
    std::lock_guard<std::mutex> guard(changesLock);
    return lineChanges;
}

void Document::UpdateLineChanges(const std::vector<uint64_t> &hashes) {
    BaseHashes base;
    bool isAllAddedNow;
    {
        std::lock_guard<std::mutex> guard(changesLock);
        if (!hasChangeBase) {
            return;
        }
        base = baseHashes;
        isAllAddedNow = isAllAdded;
    }
    if (!isAllAddedNow && (base == nullptr)) {
        return;
    }
    // Compared outside the lock: GetLineChanges, from the drawing, doesn't wait for it
    auto changes = std::make_shared<LineDiff::Changes>(isAllAddedNow ? LineDiff::AllAdded(hashes.size()) : LineDiff::Compute(*base, hashes));
    std::lock_guard<std::mutex> guard(changesLock);
    if (hasChangeBase) {
        lineChanges = std::move(changes);
    }
}

void Document::Begin() {
    logger = gnilk::Logger::GetLogRef("Document");
    bUseCLionPageNav = Config::Instance()[cfgSectionName].GetBool("pgupdown_content_first", true);
    if (bUseCLionPageNav) {
        verticalNavigationViewModel = std::make_unique<VerticalNavigationCLion>();
    } else {
        verticalNavigationViewModel = std::make_unique<VerticalNavigationVSCode>();
    }
    verticalNavigationViewModel->lineCursor = GetLineCursorRef();

}

void Document::OnViewInit(const Rect &rect) {
    viewRect = rect;

    verticalNavigationViewModel->HandleResize(rect);

    // Re-seed the viewport against the (possibly new) view height WITHOUT discarding the saved scroll
    // anchor. OnViewInit runs on every view (re-)init - including the document-switch re-point, where
    // the EditorView re-points at the now-active document (EditorView::ReInitView). Forcing
    // viewTopLine=0 here would throw away each document's scroll position on every switch, drawing the
    // caret off-screen even though its logical position survived. Keep viewTopLine; derive the bottom
    // from it + the height; then RefocusViewArea re-centres only if the active line fell out of view
    // (e.g. the height shrank). A freshly created document has viewTopLine==0, so first init is
    // unchanged.
    documentViewState->lineCursor.viewBottomLine = documentViewState->lineCursor.viewTopLine + rect.Height();
    RefocusViewArea();

    UpdateDocumentFromNavigation(true);

}



// This is a little naive and I should probably spin it of to a specific thread
static std::u32string ToLower(std::u32string_view str) {
    std::u32string lower(str);
    for (auto &ch : lower) {
        ch = (char32_t)std::towlower((wint_t)ch);
    }
    return lower;
}

size_t Document::SearchFor(const std::u32string &searchItem, bool isCaseSensitive) {
    if (!IsText()) {
        searchResults.clear();
        return 0;
    }

    auto tStart = std::chrono::steady_clock::now();

    searchResults.clear();
    auto nLines = textBuffer->NumLines();
    auto len = searchItem.length();
    auto needle = isCaseSensitive ? searchItem : ToLower(searchItem);
    for(size_t idxLine = 0; idxLine < nLines; idxLine++) {
        // This is a cut-off time for searching, we don't want to stall
        // Currently my Macbook M1 use 170ms to search through 105MB of data
        auto tDuration = std::chrono::steady_clock::now() - tStart;
        auto msDuration = std::chrono::duration_cast<std::chrono::milliseconds>(tDuration).count();
        if (msDuration > 1000) {
            logger->Debug("Search aborted at line: %zu, exceeding run-time!", idxLine);
            break;
        }



        auto line = textBuffer->LineAt(idxLine);
        auto idxStart = isCaseSensitive ? line->Buffer().find(needle) : ToLower(line->Buffer()).find(needle);
        if (idxStart == std::string_view::npos) {
            continue;
        }
        SearchResult result;
        result.idxLine = idxLine;
        result.cursor_x = idxStart;
        result.length = len;
        searchResults.push_back(result);

    }

    auto tDuration = std::chrono::steady_clock::now() - tStart;
    auto msDuration = std::chrono::duration_cast<std::chrono::milliseconds>(tDuration).count();
    logger->Debug("Search took %zu milliseconds", msDuration);

    // Number of hits..
    return searchResults.size();
}

void Document::SetCursorPosition(size_t idxLine, size_t idxChar) {
    GetCursor().position.x = idxChar;
    documentViewState->lineCursor.idxActiveLine = idxLine;
    CaptureWantedColumn(GetCursor(), LineAt(idxLine));

    RefocusViewArea();

    // cursor.position.y is the caret's SCREEN row (relative to viewTopLine) everywhere else
    // (VerticalNavigationViewModel::OnNavigateUp/Down) - derive it the same way here, after
    // RefocusViewArea has settled viewTopLine, instead of leaving the absolute idxLine in place.
    GetCursor().position.y = (int)idxLine - documentViewState->lineCursor.viewTopLine;
}

void Document::MoveCursorByLines(int delta) {
    // One row at a time, like a repeated arrow-key press - VerticalNavigationCLion only fast-paths
    // rows==1 as a simple line-step; rows>1 takes its page-jump branch (viewTopLine and idxActiveLine
    // shift together, so the caret's screen row deliberately stays put) which is wrong for a wheel
    // nudge - it should move the caret, not page the content.
    for (int i = 0; i < -delta; i++) {
        verticalNavigationViewModel->OnNavigateUp(1, viewRect, Lines().size());
    }
    for (int i = 0; i < delta; i++) {
        verticalNavigationViewModel->OnNavigateDown(1, viewRect, Lines().size());
    }
    UpdateDocumentFromNavigation(true);
}

void Document::ScrollViewTo(size_t idxTopLine) {
    auto numLines = Lines().size();
    if (numLines == 0) {
        return;
    }
    auto &lineCursor = documentViewState->lineCursor;
    auto height = std::max(lineCursor.Height(), (int32_t)1);
    idxTopLine = std::min(idxTopLine, numLines - 1);
    auto caretRow = std::clamp(GetCursor().position.y, 0, height - 1);
    auto idxLine = std::min(idxTopLine + (size_t)caretRow, numLines - 1);

    lineCursor.viewTopLine = (int32_t)idxTopLine;
    lineCursor.viewBottomLine = lineCursor.viewTopLine + height;
    lineCursor.idxActiveLine = idxLine;
    ApplyWantedColumn(GetCursor(), LineAt(idxLine));
    GetCursor().position.y = (int32_t)(idxLine - idxTopLine);
}

bool Document::JumpToSearchHit(size_t idxHit) {
    if (idxHit >= searchResults.size()) {
        return false;
    }
    auto &result = searchResults[idxHit];
    SetCursorPosition(result.idxLine, result.cursor_x);
    return true;
}

// Call this function to re-center the view area around the active line...
// the active line (line in focus) is positioned 1/3 (of num-lines) down from top
void Document::RefocusViewArea() {
    if (!documentViewState->lineCursor.IsInside(documentViewState->lineCursor.idxActiveLine)) {

        auto height = documentViewState->lineCursor.Height();
        int margin = height / 3;

        documentViewState->lineCursor.viewTopLine = documentViewState->lineCursor.idxActiveLine - margin;
        if (documentViewState->lineCursor.viewTopLine < 0) {
            documentViewState->lineCursor.viewTopLine = 0;
        }
        documentViewState->lineCursor.viewBottomLine = documentViewState->lineCursor.viewTopLine + height;
    }
}


void Document::ClearSearchResults() {
    searchResults.clear();
}

void Document::NextSearchResult() {
    idxActiveSearchHit++;
    if (!JumpToSearchHit(idxActiveSearchHit) && (idxActiveSearchHit > 0)) {
        idxActiveSearchHit -=1;
    }

}
void Document::PrevSearchResult() {
    if (idxActiveSearchHit > 0) {
        idxActiveSearchHit -= 1;
    }
    JumpToSearchHit(idxActiveSearchHit);

}

void Document::ResetSearchHitIndex() {
    idxActiveSearchHit = 0;
}

void Document::SetSearchHitIndex(size_t idxHit) {
    idxActiveSearchHit = idxHit;
}

void Document::ScrollActiveLineIntoLowerPart() {
    auto &lineCursor = documentViewState->lineCursor;
    auto height = lineCursor.Height();
    if (height <= 0) {
        return;
    }
    auto row = (int32_t)lineCursor.idxActiveLine - lineCursor.viewTopLine;
    if ((row >= height / 2) && (row < height)) {
        return;
    }
    // Two thirds down
    lineCursor.viewTopLine = std::max((int32_t)0, (int32_t)lineCursor.idxActiveLine - (height * 2) / 3);
    lineCursor.viewBottomLine = lineCursor.viewTopLine + height;
    GetCursor().position.y = (int32_t)lineCursor.idxActiveLine - lineCursor.viewTopLine;
}

void Document::RestoreCursorAndViewTop(size_t idxLine, size_t idxChar, int32_t viewTopLine) {
    SetCursorPosition(idxLine, idxChar);
    auto &lineCursor = documentViewState->lineCursor;
    auto height = lineCursor.Height();
    lineCursor.viewTopLine = viewTopLine;
    lineCursor.viewBottomLine = viewTopLine + height;
    GetCursor().position.y = (int32_t)idxLine - lineCursor.viewTopLine;
}

size_t Document::GetSearchHitIndex() {
    return idxActiveSearchHit;
}

bool Document::LoadData(const std::filesystem::path &pathName) {
    logger->Debug("LoadData, start: %s", pathName.string().c_str());
    if (!buffer->Load(pathName)) {
        return false;
    }
    TakeDiskStamp();
    logger->Debug("LoadData, ok, file loaded");
    auto lang = IsText() ? Editor::Instance().GetLanguageForFile(pathName) : nullptr;
    if (lang != nullptr) {
        logger->Debug("LoadData, setting language: %s", UnicodeHelper::utf32toascii(lang->Identifier()).c_str());
        textBuffer->SetLanguage(lang);
        logger->Debug("LoadData, done");
    }
    return true;
}

bool Document::SaveData(const std::filesystem::path &pathName) {
    // A save of an unchanged buffer writes nothing: the stamp stays, or a file rewritten meanwhile would never reload
    bool isWriting = IsModified();
    if (!buffer->Save(pathName)) {
        return false;
    }
    if (isWriting) {
        TakeDiskStamp();
        SetConflictOnDisk(false);
    }
    return true;
}
bool Document::SaveDataNoChangeCheck(const std::filesystem::path &pathName) {
    if (!buffer->SaveForce(pathName)) {
        return false;
    }
    TakeDiskStamp();
    SetConflictOnDisk(false);
    return true;
}

// No-arg variants operate on the document's own path (its file identity).
bool Document::Load() {
    return LoadData(path);
}
bool Document::Save() {
    return SaveData(path);
}
bool Document::SaveForce() {
    return SaveDataNoChangeCheck(path);
}

void Document::TakeDiskStamp() {
    std::error_code error;
    diskStamp = {};
    auto size = std::filesystem::file_size(path, error);
    if (error) {
        return;
    }
    auto time = std::filesystem::last_write_time(path, error);
    if (error) {
        return;
    }
    diskStamp = {true, size, time, Platform::FileIdentityOf(path)};
}

bool Document::IsChangedOnDisk() {
    if (!diskStamp.isValid) {
        return false;
    }
    std::error_code error;
    auto size = std::filesystem::file_size(path, error);
    if (error) {
        return false;
    }
    auto time = std::filesystem::last_write_time(path, error);
    if (error) {
        return false;
    }
    return (size != diskStamp.size) || (time != diskStamp.time);
}

void Document::SetConflictOnDisk(bool newIsConflict) {
    if (!newIsConflict) {
        diskConflicts.clear();
        lastDiskMerge.conflicts.clear();
    }
    if (isConflictOnDisk == newIsConflict) {
        return;
    }
    isConflictOnDisk = newIsConflict;
    Editor::Instance().OnDiskStateChanged();
}

bool Document::ReloadFromDisk() {
    // Another kind has no lines to merge: it is read again
    if (!IsText()) {
        if (!buffer->Load(path)) {
            return false;
        }
        TakeDiskStamp();
        SetConflictOnDisk(false);
        return true;
    }
    std::vector<std::u32string> newLines;
    auto diskEncoding = TextEncoding::kEncoding::kUTF8;
    TextBuffer::FileLineEndings diskEndings;
    if (!TextBuffer::ReadLines(path, newLines, &diskEncoding, &diskEndings)) {
        return false;
    }
    auto &oldLines = textBuffer->Lines();
    size_t numOld = oldLines.size();
    size_t numNew = newLines.size();

    // What is the same at the start and at the end stays - lines, colours and all
    size_t idxFirst = 0;
    while ((idxFirst < numOld) && (idxFirst < numNew) && (oldLines[idxFirst]->Buffer() == newLines[idxFirst])) {
        idxFirst++;
    }
    size_t numSameAtEnd = 0;
    while ((numSameAtEnd < (numOld - idxFirst)) && (numSameAtEnd < (numNew - idxFirst))
           && (oldLines[numOld - 1 - numSameAtEnd]->Buffer() == newLines[numNew - 1 - numSameAtEnd])) {
        numSameAtEnd++;
    }

    lastReloadedLines.reset();
    if ((idxFirst != numOld) || (numOld != numNew)) {
        size_t idxOldEnd = numOld - numSameAtEnd;      // exclusive
        size_t idxNewEnd = numNew - numSameAtEnd;
        // What changed, as the file is now: lines only removed are said at the line after them
        size_t idxLastChanged = (idxNewEnd > idxFirst) ? (idxNewEnd - 1) : idxFirst;
        lastReloadedLines = std::make_pair(std::min(idxFirst, numNew - 1), std::min(idxLastChanged, numNew - 1));
        // ReplaceLineRange replaces at least one line: lines only added take a neighbour along
        if (idxOldEnd == idxFirst) {
            if (idxFirst > 0) {
                idxFirst--;
            } else {
                idxOldEnd++;
                idxNewEnd++;
            }
        }
        std::vector<std::u32string> replacement(newLines.begin() + (long)idxFirst, newLines.begin() + (long)idxNewEnd);
        ReplaceLineRange(idxFirst, idxOldEnd - 1, replacement);
    }
    // The kept lines too: a file that only changed its line endings compares equal above
    textBuffer->SetFileLineEndings(diskEndings);
    textBuffer->MarkInSyncWithDisk(diskEncoding);
    TakeDiskStamp();
    SetConflictOnDisk(false);

    // A shorter file: the cursor goes to what is left
    auto idxLine = (size_t)documentViewState->lineCursor.idxActiveLine;
    auto numLines = textBuffer->NumLines();
    if (idxLine >= numLines) {
        auto idxLast = numLines - 1;
        SetCursorPosition(idxLast, std::min((size_t)GetCursor().position.x, LineAt(idxLast)->Length()));
    } else if ((size_t)GetCursor().position.x > LineAt(idxLine)->Length()) {
        GetCursor().position.x = (int)LineAt(idxLine)->Length();
    }
    return true;
}

bool Document::MergeFromDisk() {
    if (!IsText()) {
        return false;
    }
    std::vector<std::u32string> theirsLines;
    auto diskEncoding = TextEncoding::kEncoding::kUTF8;
    if (!TextBuffer::ReadLines(path, theirsLines, &diskEncoding, nullptr)) {
        return false;
    }
    std::vector<uint64_t> theirs;
    theirs.reserve(theirsLines.size());
    for (auto &text : theirsLines) {
        theirs.push_back(Line::HashOf(text));
    }
    auto base = textBuffer->DiskLineHashes();
    auto result = LineMerge::Merge(base, BufferLineHashes(), theirs);

    // The places in conflict: an earlier merge's, where they are in the file now (one theirs changed again is in this
    // merge's result if it still is one), and this merge's
    auto baseToTheirs = LineDiff::Hunks(base, theirs);
    std::vector<DiskRange> conflicts;
    for (auto place : diskConflicts) {
        if (LineMerge::MapRange(baseToTheirs, place.start, place.count)) {
            conflicts.push_back(place);
        }
    }
    for (auto &conflict : result.conflicts) {
        conflicts.push_back({conflict.theirsStart, conflict.theirsCount});
    }
    std::sort(conflicts.begin(), conflicts.end(), [](const DiskRange &a, const DiskRange &b) {
        return a.start < b.start;
    });

    ApplyLineEdits(result.edits, theirsLines);

    lastDiskMerge = {};
    auto numLines = textBuffer->NumLines();
    if (!result.edits.empty() && (numLines > 0)) {
        auto &last = result.edits.back();
        size_t idxFirst = std::min(result.edits.front().resultStart, numLines - 1);
        size_t idxLast = std::min(last.resultStart + std::max<size_t>(last.theirsCount, 1) - 1, numLines - 1);
        lastDiskMerge.taken = std::make_pair(idxFirst, std::max(idxFirst, idxLast));
    }

    // The file as it is now is the base: undo back to it reads as clean, the next merge starts from it
    auto mine = BufferLineHashes();
    if (mine == theirs) {
        textBuffer->MarkInSyncWithDisk(diskEncoding);
    } else {
        textBuffer->TakeDiskText(theirsLines);
    }
    TakeDiskStamp();
    diskConflicts = std::move(conflicts);
    auto hunks = ConflictHunks(theirs, mine);
    for (auto &hunk : hunks) {
        if (numLines == 0) {
            break;
        }
        size_t idxFirst = std::min(hunk.currentStart, numLines - 1);
        size_t idxLast = std::min(hunk.currentStart + std::max<size_t>(hunk.currentCount, 1) - 1, numLines - 1);
        lastDiskMerge.conflicts.emplace_back(idxFirst, std::max(idxFirst, idxLast));
    }
    if (diskConflicts.empty()) {
        SetConflictOnDisk(false);
    } else {
        // Already in conflict: still said, with the new places
        if (isConflictOnDisk) {
            Editor::Instance().OnDiskStateChanged();
        }
        SetConflictOnDisk(true);
    }
    return true;
}

bool Document::TakeTheirs() {
    if (!IsText() || diskConflicts.empty()) {
        return false;
    }
    // Rewritten again since the merge: merged first, the places with it
    if (IsChangedOnDisk()) {
        if (!MergeFromDisk()) {
            return false;
        }
        if (diskConflicts.empty()) {
            return true;
        }
    }
    std::vector<std::u32string> theirsLines;
    auto diskEncoding = TextEncoding::kEncoding::kUTF8;
    if (!TextBuffer::ReadLines(path, theirsLines, &diskEncoding, nullptr)) {
        return false;
    }
    std::vector<uint64_t> theirs;
    theirs.reserve(theirsLines.size());
    for (auto &text : theirsLines) {
        theirs.push_back(Line::HashOf(text));
    }
    // The places are lines of the file as merged; a file that isn't that any more (no stamp change seen) is merged later
    if (theirs != textBuffer->DiskLineHashes()) {
        return false;
    }
    std::vector<LineMerge::Edit> edits;
    long resultDelta = 0;
    for (auto &hunk : ConflictHunks(theirs, BufferLineHashes())) {
        edits.push_back({hunk.currentStart, hunk.currentCount, hunk.baseStart, hunk.baseCount,
                         (size_t)((long)hunk.currentStart + resultDelta)});
        resultDelta += (long)hunk.baseCount - (long)hunk.currentCount;
    }
    ApplyLineEdits(edits, theirsLines);
    if (BufferLineHashes() == theirs) {
        textBuffer->MarkInSyncWithDisk(diskEncoding);
    }
    SetConflictOnDisk(false);
    return true;
}

std::vector<uint64_t> Document::BufferLineHashes() {
    auto &lines = textBuffer->Lines();
    std::vector<uint64_t> hashes;
    hashes.reserve(lines.size());
    for (auto &line : lines) {
        line->Lock();
        hashes.push_back(line->ContentHashLocked());
        line->Release();
    }
    return hashes;
}

std::vector<LineDiff::Hunk> Document::ConflictHunks(const std::vector<uint64_t> &disk, const std::vector<uint64_t> &mine) {
    std::vector<LineDiff::Hunk> inConflict;
    std::vector<DiskRange> kept;
    auto hunks = LineDiff::Hunks(disk, mine);
    for (auto &place : diskConflicts) {
        bool isKept = false;
        for (auto &hunk : hunks) {
            if (!LineMerge::IsInTheWay(place.start, place.start + place.count, hunk.baseStart, hunk.baseStart + hunk.baseCount)) {
                continue;
            }
            isKept = true;
            if (inConflict.empty() || !(inConflict.back() == hunk)) {
                inConflict.push_back(hunk);
            }
        }
        if (isKept) {
            kept.push_back(place);
        }
    }
    diskConflicts = std::move(kept);
    return inConflict;
}

namespace {
    // Where a line of mine is after the edits: moved by those above it; one inside an edit goes to theirs' lines there
    size_t LineAfterEdits(const std::vector<LineMerge::Edit> &edits, size_t idxLine) {
        long delta = 0;
        for (auto &edit : edits) {
            if (idxLine < edit.mineStart) {
                break;
            }
            if (idxLine < edit.mineStart + edit.mineCount) {
                return edit.resultStart + std::min(idxLine - edit.mineStart, (edit.theirsCount > 0) ? (edit.theirsCount - 1) : 0);
            }
            delta += (long)edit.theirsCount - (long)edit.mineCount;
        }
        return (size_t)std::max<long>(0, (long)idxLine + delta);
    }
}

void Document::ApplyLineEdits(const std::vector<LineMerge::Edit> &edits, const std::vector<std::u32string> &theirs) {
    if (edits.empty()) {
        return;
    }
    auto &lines = textBuffer->Lines();
    size_t numLines = lines.size();
    // One replace from the first edit to the last, the lines between as they are - one undo step
    size_t idxStart = edits.front().mineStart;
    size_t idxEnd = edits.back().mineStart + edits.back().mineCount;     // exclusive
    std::vector<std::u32string> replacement;
    size_t idxMine = idxStart;
    for (auto &edit : edits) {
        for (; idxMine < edit.mineStart; idxMine++) {
            replacement.push_back(lines[idxMine]->Buffer());
        }
        replacement.insert(replacement.end(), theirs.begin() + (long)edit.theirsStart,
                           theirs.begin() + (long)(edit.theirsStart + edit.theirsCount));
        idxMine = edit.mineStart + edit.mineCount;
    }
    // ReplaceLineRange replaces at least one line: lines only added take a neighbour along
    if (idxEnd == idxStart) {
        if (idxStart > 0) {
            idxStart--;
            replacement.insert(replacement.begin(), lines[idxStart]->Buffer());
        } else if (numLines > 0) {
            replacement.push_back(lines[idxEnd]->Buffer());
            idxEnd++;
        }
    }

    auto &lineCursor = documentViewState->lineCursor;
    auto idxActive = LineAfterEdits(edits, (size_t)std::max<int64_t>(lineCursor.idxActiveLine, 0));
    auto idxViewTop = LineAfterEdits(edits, (size_t)std::max<int64_t>(lineCursor.viewTopLine, 0));
    size_t column = (size_t)std::max<int64_t>(GetCursor().position.x, 0);

    ReplaceLineRange(idxStart, idxEnd - 1, replacement);

    numLines = textBuffer->NumLines();
    idxActive = std::min(idxActive, numLines - 1);
    int32_t viewDelta = (int32_t)idxViewTop - lineCursor.viewTopLine;
    lineCursor.viewTopLine += viewDelta;
    lineCursor.viewBottomLine += viewDelta;
    SetCursorPosition(idxActive, std::min(column, LineAt(idxActive)->Length()));
    ClampViewStateToText();
}

DocumentSession Document::ToSession() const {
    DocumentSession session = documentViewState->ToSession();
    session.path = path.string();
    return session;
}

void Document::FromSession(const DocumentSession &session) {
    // Path/buffer identity is owned by the reopen path; here we only restore the per-view editing state.
    documentViewState->FromSession(session);
    // A stored mode this kind doesn't allow (a .png kept as "text" before images were known) - its kind's own
    if (!AllowsViewMode(GetViewMode())) {
        SetViewMode(fileKind.defaultMode);
    }
    ClampViewStateToText();
}

// The session was saved against the text as it was then; the file may have been changed elsewhere since
// (shorter, or a line cut). Cursor and selection go to what is left - same rule as ReloadFromDisk.
void Document::ClampViewStateToText() {
    if ((textBuffer == nullptr) || (textBuffer->NumLines() == 0)) {
        return;
    }
    auto numLines = textBuffer->NumLines();
    auto clampPoint = [&](const Point &pt) {
        auto idxLine = std::min((size_t)std::max(pt.y, 0), numLines - 1);
        auto x = std::min((size_t)std::max(pt.x, 0), LineAt(idxLine)->Length());
        return Point((int)x, (int)idxLine);
    };
    auto &selection = documentViewState->currentSelection;
    selection.SetStart(clampPoint(selection.GetRawStart()));
    selection.SetEnd(clampPoint(selection.GetRawEnd()));

    auto idxLine = (size_t)documentViewState->lineCursor.idxActiveLine;
    if (idxLine >= numLines) {
        auto idxLast = numLines - 1;
        SetCursorPosition(idxLast, std::min((size_t)std::max(GetCursor().position.x, 0), LineAt(idxLast)->Length()));
    } else if ((size_t)GetCursor().position.x > LineAt(idxLine)->Length()) {
        GetCursor().position.x = (int)LineAt(idxLine)->Length();
    }
}

void Document::SelectAll() {
    if (!IsText()) {
        return;
    }
    auto numLines = textBuffer->NumLines();
    if ((numLines == 0) || ((numLines == 1) && (LineAt(0)->Length() == 0))) {
        CancelSelection();
        return;
    }
    auto idxLast = numLines - 1;
    auto &selection = documentViewState->currentSelection;
    selection.SetActive(true);
    selection.SetStartLine(0);
    selection.SetStart(Point(0, 0));
    SetCursorPosition(idxLast, LineAt(idxLast)->Length());
    UpdateSelection();
}

/////////
bool Document::OnAction(const EditorAction &kpAction) {
    // Every action here edits or moves through text
    if (!IsText()) {
        return false;
    }
    if (kpAction.actionModifier == kActionModifier::kActionModifierSelection) {
        if (!IsSelectionActive()) {
            logger->Debug("Shift pressed, selection inactive - BeginSelection");
            BeginSelection();
        }
    }

    bool result = false;

    // This is convoluted - will be dealt with when copy/paste works...
    if (kpAction.action == kAction::kActionCopyToClipboard) {
        logger->Debug("Set text to clipboard");
        auto selection = GetSelection();
        auto &clipboard = Editor::Instance().GetClipBoard();
        clipboard.CopyFromBuffer(GetTextBuffer(), selection.GetStart(), SelectionEndForCopy(selection));

    } else if (kpAction.action == kAction::kActionCutToClipboard) {
        logger->Debug("Cut text to clipboard");
        auto selection = GetSelection();
        auto startPos = selection.GetStart();
        auto endPos = SelectionEndForCopy(selection);   // whole-line cuts consume the trailing newline
        auto &clipboard = Editor::Instance().GetClipBoard();
        clipboard.CopyFromBuffer(GetTextBuffer(), startPos, endPos);

        documentViewState->lineCursor.idxActiveLine = startPos.y;
        documentViewState->lineCursor.cursor.position = startPos;
        documentViewState->lineCursor.cursor.position.y -= documentViewState->lineCursor.viewTopLine;   // Translate to screen coords..

        DeleteRange(startPos, endPos);
        CancelSelection();
        UpdateDocumentFromNavigation(false);
    } else if (kpAction.action == kAction::kActionPasteFromClipboard) {
        PasteFromClipboard();
    } else if (kpAction.action == kAction::kActionInsertLineComment) {
        // Handle this here since we want to keep the selection...
        CommentSelectionOrLine();
    } else if (kpAction.action == kAction::kActionPromoteToTerminal) {
        // Here, as the comment: the selection stays, to send it again or change it
        Editor::Instance().PromoteToTerminal(SelectionOrLineText());
    } else if (kpAction.action == kAction::kActionSelectAll) {
        // Here, not in DispatchAction: a handled action there cancels the selection it just made
        SelectAll();
    } else if (kpAction.action == kAction::kActionIndent && IsSelectionActive()) {
        IndentSelectionOrLine();
    } else if (kpAction.action == kAction::kActionUnindent && IsSelectionActive()) {
        UnindentSelectionOrLine();
    } else {
        result = DispatchAction(kpAction);
    }


    // We cancel selection here unless you have taken appropriate action..
    if ((kpAction.actionModifier != kActionModifier::kActionModifierSelection) && result && IsSelectionActive()) {
        CancelSelection();
    }

    // Update with cursor after navigation (if any happened)
    if (IsSelectionActive()) {
        UpdateSelection();
        logger->Debug(" Selection is Active, start=(%d:%d), end=(%d:%d)",
                      GetSelection().GetStart().x, GetSelection().GetStart().y,
                      GetSelection().GetEnd().x, GetSelection().GetEnd().y);
    }
    return result;
}


bool Document::DispatchAction(const EditorAction &kpAction) {
    switch(kpAction.uiAction) {
        case kUIAction::kUIActionLineLeft :
            return OnActionStepLeft();
        case kUIAction::kUIActionLineRight :
            return OnActionStepRight();
        case kUIAction::kUIActionPageUp :
            return OnActionPageUp();
        case kUIAction::kUIActionPageDown :
            return OnActionPageDown();
        case kUIAction::kUIActionLineDown :
            return OnActionLineDown(kpAction);
        case kUIAction::kUIActionLineUp :
            return OnActionLineUp();
        case kUIAction::kUIActionLineEnd :
            return OnActionLineEnd();
        case kUIAction::kUIActionLineHome :
            return OnActionLineHome();
        case kUIAction::kUIActionCommitLine :
            return OnActionCommitLine();
        case kUIAction::kUIActionBufferStart :
            return OnActionGotoFirstLine();
        case kUIAction::kUIActionBufferEnd :
            return OnActionGotoLastLine();
        case kUIAction::kUIActionGotoTopLine :
            return OnActionGotoTopLine();
        case kUIAction::kUIActionGotoBottomLine :
            return OnActionGotoBottomLine();
        case kUIAction::kUIActionLineWordLeft :
            return OnActionWordLeft();
        case kUIAction::kUIActionLineWordRight :
            return OnActionWordRight();
        default:
            break;
    }

    switch(kpAction.action) {
        case kAction::kActionIndent :
            return OnActionIndent();
        case kAction::kActionUnindent :
            return OnActionUnindent();
        case kAction::kActionReformatLine :
            return OnActionReformatLine();
        case kAction::kActionReformatBlock :
            return OnActionReformatBlock();
        case kAction::kActionGotoFirstLine :
            return OnActionGotoFirstLine();
        case kAction::kActionGotoLastLine :
            return OnActionGotoLastLine();
        case kAction::kActionUndo :
            return OnActionUndo();
        case kAction::kActionNextSearchResult :
            return OnNextSearchResult();
        case kAction::kActionPrevSearchResult :
            return OnPrevSearchResult();
        default:
            break;
    }
    return false;
}
bool Document::OnActionIndent() {
    auto undoItem = BeginUndoItem();
    AddTab();
    EndUndoItem(undoItem);
    UpdateSyntaxForActiveLineRegion();
    return true;
}
bool Document::OnActionUnindent() {
    auto undoItem = BeginUndoItem();
    DelTab();
    EndUndoItem(undoItem);
    UpdateSyntaxForActiveLineRegion();
    return true;
}
bool Document::OnActionReformatLine() {
    auto idxLine = documentViewState->lineCursor.idxActiveLine;
    ReindentLineRange(idxLine, idxLine);
    return true;
}
bool Document::OnActionReformatBlock() {
    ReformatSelectionOrBlock();
    return true;
}

bool Document::IsReindentable() {
    if (!IsText()) {
        return false;
    }
    if (!textBuffer->HaveLanguage()) {
        return false;
    }
    auto table = IndentCache::Instance().GetTableForLanguage(textBuffer->GetLanguage().GetConfigNodeName());
    return (table != nullptr) && table->isReindentable;
}

bool Document::ReformatFile() {
    if (!IsReindentable() || (textBuffer->NumLines() == 0)) {
        return false;
    }
    ReindentLineRange(0, textBuffer->NumLines() - 1);
    return true;
}

bool Document::ReformatSelectionOrBlock() {
    if (!IsText()) {
        return false;
    }
    if (!IsReindentable()) {
        return false;
    }
    if (IsSelectionActive()) {
        auto start = documentViewState->currentSelection.GetStart();
        auto end = documentViewState->currentSelection.GetEnd();
        size_t endY = end.y;
        // A selection ending at the very start of end.y doesn't actually include that line.
        if ((end.x == 0) && (end.y > start.y)) {
            endY = end.y - 1;
        }
        ReindentLineRange(start.y, endY);
    } else {
        // No selection: reformat the enclosing '{ }' block (or just the current line if not inside one).
        auto &lc = documentViewState->lineCursor;
        auto table = IndentCache::Instance().GetTableForLanguage(textBuffer->GetLanguage().GetConfigNodeName()).get();
        auto block = IndentEngine::FindEnclosingBlock(textBuffer->Lines(), lc.idxActiveLine,
                                                      lc.cursor.position.x, table);
        if (block.found) {
            ReindentLineRange(block.openY, block.closeY);
        } else {
            ReindentLineRange(lc.idxActiveLine, lc.idxActiveLine);
        }
    }
    return true;
}


//bool EditorView::OnActionBackspace() {
//    auto currentLine = document->GetEditController()->LineAt(document->idxActiveLine);
//    if (document->cursor.position.x > 0) {
//        logger->Debug("OnActionBackspace");
//        std::string strMarker(document->cursor.position.x-1,' ');
//        logger->Debug("  LineBefore: '%s'", currentLine->Buffer().data());
//        logger->Debug("               %s*", strMarker.c_str());
//        logger->Debug("  Delete at: %d", document->cursor.position.x-1);
//        currentLine->Delete(document->cursor.position.x-1);
//        logger->Debug("  LineAfter: '%s'", currentLine->Buffer().data());
//        document->cursor.position.x--;
//        document->GetEditController()->UpdateSyntaxForBuffer();
//    }
//    return true;
//}

// Move all actions to controller/document...
bool Document::OnActionUndo() {
    //document->GetTextBuffer()->Undo();
    Undo(documentViewState->lineCursor.cursor, documentViewState->lineCursor.idxActiveLine);
    // auto nLinesAfter = GetTextBuffer()->NumLines();
    // //if ((nLinesAfter > documentViewState->lineCursor.viewBottomLine) && (documentViewState->lineCursor.Height() < nLinesAfter)
    // if (nLinesAfter > viewRect.Height()) {
    //     nLinesAfter = viewRect.Height();
    // }
    // documentViewState->lineCursor.viewBottomLine = documentViewState->lineCursor.viewTopLine + nLinesAfter;


    return true;
}

bool Document::OnActionLineHome() {
    verticalNavigationViewModel->OnHome(DocumentRowLayout(Lines(), GetTabSize(), documentViewState->wrapMode,
                                                          documentViewState->wrapWidth));
    return true;
}

bool Document::OnActionLineEnd() {
    verticalNavigationViewModel->OnEnd(DocumentRowLayout(Lines(), GetTabSize(), documentViewState->wrapMode,
                                                         documentViewState->wrapWidth));
    return true;
}


bool Document::OnActionCommitLine() {

    // Should newline be here
    logger->Debug("OnActionCommitLine, Before: idxActive=%zu", documentViewState->lineCursor.idxActiveLine);
    NewLine(documentViewState->lineCursor.idxActiveLine, documentViewState->lineCursor.cursor);

    // Need viewRect - this is the visible view of the renderer
    verticalNavigationViewModel->OnNavigateDown(1, viewRect, Lines().size());
    UpdateDocumentFromNavigation(true);
    logger->Debug("OnActionCommitLine, After: idxActive=%zu", documentViewState->lineCursor.idxActiveLine);

    //InvalidateView();
    return true;
}

// Word right / left step between the starts of the line's token spans (a word, a run of punctuation): right to the
// next start after the caret, else the end of the line, else the next line; left to the last start before the caret,
// else column 0, else the end of the line above. No AttributeAt - the span starts are all it needs.
bool Document::OnActionWordRight() {
    auto currentLine = ActiveLine();
    auto &cursor = GetCursor();
    if ((size_t)cursor.position.x >= currentLine->Length()) {
        if (documentViewState->lineCursor.idxActiveLine + 1 < Lines().size()) {
            verticalNavigationViewModel->OnNavigateDown(1, viewRect, Lines().size());
            cursor.position.x = 0;
        }
        return true;
    }
    int next = (int)currentLine->Length();
    for (auto &attrib : currentLine->Attributes()) {
        if (attrib.idxOrigString > cursor.position.x) {
            next = std::min(next, attrib.idxOrigString);
            break;
        }
    }
    cursor.position.x = next;
    return true;
}

bool Document::OnActionWordLeft() {
    auto currentLine = ActiveLine();
    auto &cursor = GetCursor();
    if (cursor.position.x <= 0) {
        if (documentViewState->lineCursor.idxActiveLine > 0) {
            verticalNavigationViewModel->OnNavigateUp(1, viewRect, Lines().size());
            cursor.position.x = (int)ActiveLine()->Length();
        }
        return true;
    }
    int previous = 0;
    for (auto &attrib : currentLine->Attributes()) {
        if (attrib.idxOrigString >= cursor.position.x) {
            break;
        }
        previous = attrib.idxOrigString;
    }
    cursor.position.x = previous;
    return true;
}

bool Document::OnActionGotoFirstLine() {
    logger->Debug("GotoFirstLine (def: CMD+Home), resetting cursor and view data!");
    documentViewState->lineCursor.cursor.position.x = 0;
    documentViewState->lineCursor.cursor.position.y = 0;
    documentViewState->lineCursor.idxActiveLine = 0;
    documentViewState->lineCursor.viewTopLine = 0;
    // Need viewRect
    documentViewState->lineCursor.viewBottomLine = viewRect.Height();

    return true;
}
bool Document::OnActionGotoLastLine() {
    logger->Debug("GotoLastLine (def: CMD+End), set cursor to last line!");
    auto &lineCursor = documentViewState->lineCursor;
    lineCursor.cursor.position.x = 0;
    lineCursor.idxActiveLine = Lines().empty() ? 0 : Lines().size()-1;
    lineCursor.ScrollToEnd(viewRect.Height(), Lines().size());
    lineCursor.cursor.position.y = (int32_t)lineCursor.idxActiveLine - lineCursor.viewTopLine;

    logger->Debug("Cursor: %d:%d, idxActiveLine: %d",documentViewState->lineCursor.cursor.position.x, documentViewState->lineCursor.cursor.position.y, documentViewState->lineCursor.idxActiveLine);

    return true;
}


// Left / Right cross the line break (to the end of the line above, the start of the line below)
bool Document::OnActionStepLeft() {
    verticalNavigationViewModel->OnStepLeft(DocumentRowLayout(Lines(), GetTabSize(), documentViewState->wrapMode,
                                                              documentViewState->wrapWidth), viewRect);
    return true;
}
bool Document::OnActionStepRight() {
    verticalNavigationViewModel->OnStepRight(DocumentRowLayout(Lines(), GetTabSize(), documentViewState->wrapMode,
                                                               documentViewState->wrapWidth), viewRect);
    return true;
}

bool Document::OnNextSearchResult() {
    if (!HaveSearchResults()) {
        return false;
    }
    NextSearchResult();
    return true;
}
bool Document::OnPrevSearchResult() {
    if (!HaveSearchResults()) {
        return false;
    }
    PrevSearchResult();
    return true;
}


// Not sure this should be here
void Document::UpdateDocumentFromNavigation(bool updateCursor) {

    if (!updateCursor) {
        return;
    }

    auto currentLine = LineAt(documentViewState->lineCursor.idxActiveLine);
    if (currentLine == nullptr) {
        documentViewState->lineCursor.cursor.position.x = 0;
        documentViewState->lineCursor.cursor.position.y = 0;
        documentViewState->lineCursor.cursor.wantedColumn = 0;
        return;
    }

    ApplyWantedColumn(documentViewState->lineCursor.cursor, currentLine);
}

int Document::GetTabSize() {
    if (!IsText()) {
        return 4;
    }
    if (!textBuffer->HaveLanguage()) {
        return 4;
    }
    return textBuffer->GetLanguage().GetTabSize();
}

std::u32string Document::IndentText(int columns) {
    auto isUsingTabs = IsText() && textBuffer->HaveLanguage() && textBuffer->GetLanguage().IsIndentWithTabs();
    return IndentEngine::IndentText(columns, GetTabSize(), isUsingTabs);
}

void Document::CaptureWantedColumn(Cursor &cursor, const Line::Ref &line) {
    if (line == nullptr) {
        cursor.wantedColumn = cursor.position.x;
        return;
    }
    cursor.wantedColumn = line->CharToVisualColumn(cursor.position.x, GetTabSize());
}

void Document::ApplyWantedColumn(Cursor &cursor, const Line::Ref &line) {
    if (line == nullptr) {
        cursor.position.x = 0;
        return;
    }
    cursor.position.x = line->VisualToCharIndex(cursor.wantedColumn, GetTabSize());
    if (cursor.position.x > (int) line->Length()) {
        cursor.position.x = (int) line->Length();
    }
}

/*
 * Page Up/Down navigation works differently depending on your editor
 * CLion/Sublime:
 *      The content/text moves and cursor stays in position
 *      ALT+Up/Down, the cursor moves within the view area, content/text stays
 * VSCode:
 *      The cursor moves to next to last-visible line
 *      ALT+Up/Down the view area moves but cursor/activeline stays
 */

bool Document::OnActionPageDown() {
    verticalNavigationViewModel->OnNavigateDown(viewRect.Height() - 1, viewRect, Lines().size());
    UpdateDocumentFromNavigation(true);
    return true;
}

bool Document::OnActionPageUp() {
    verticalNavigationViewModel->OnNavigateUp(viewRect.Height() - 1, viewRect, Lines().size());
    UpdateDocumentFromNavigation(true);
    return true;
}

bool Document::OnActionLineDown(const EditorAction &kpAction) {
    auto currentLine = ActiveLine();
    if (currentLine == nullptr) {
        return true;
    }
    // Up / Down step a drawn row - inside a wrapped line, or into the next line's first / last row. Down on the
    // last row goes to the end - otherwise a line-wise selection can never take in the last line (open-bugs #27)
    DocumentRowLayout layout(Lines(), GetTabSize(), documentViewState->wrapMode, documentViewState->wrapWidth);
    if (!verticalNavigationViewModel->OnRowDown(layout, viewRect)) {
        auto &cursor = GetCursor();
        cursor.position.x = (int)currentLine->Length();
        CaptureWantedColumn(cursor, currentLine);
    }
    return true;
}
bool Document::OnActionLineUp() {
    auto currentLine = ActiveLine();
    if (currentLine == nullptr) {
        return true;
    }

    DocumentRowLayout layout(Lines(), GetTabSize(), documentViewState->wrapMode, documentViewState->wrapWidth);
    if (!verticalNavigationViewModel->OnRowUp(layout, viewRect)) {
        // Up on the first row goes to the start, as Down on the last goes to the end
        GetCursor().position.x = 0;
        GetCursor().wantedColumn = 0;
    }
    return true;
}

bool Document::OnActionGotoTopLine() {

    documentViewState->lineCursor.cursor.position.y = 0;
    documentViewState->lineCursor.idxActiveLine = documentViewState->lineCursor.viewTopLine;
    //logger->Debug("GotoTopLine, new cursor=(%d:%d)", document->cursor.position.x, document->cursor.position.y);
    return true;
}

bool Document::OnActionGotoBottomLine() {
    //logger->Debug("GotoBottomLine (def: PageDown+CMDKey), cursor=(%d:%d)", document->cursor.position.x, document->cursor.position.y);

    // The last line in view - in a file shorter than the view that is the file's last line, not a row past it
    auto &lineCursor = documentViewState->lineCursor;
    auto idxLastInView = std::min((int32_t)Lines().size(), lineCursor.viewBottomLine) - 1;
    lineCursor.idxActiveLine = (size_t)std::max((int32_t)0, idxLastInView);
    lineCursor.cursor.position.y = (int32_t)lineCursor.idxActiveLine - lineCursor.viewTopLine;

    //logger->Debug("GotoBottomLine, new  cursor=(%d:%d)", document->cursor.position.x, document->cursor.position.y);
    return true;
}

void Document::Undo(Cursor &cursor, size_t &idxActiveLine) {
    if (!IsText()) {
        return;
    }
    if (!editState->historyBuffer.HaveHistory()) {
        return;
    }

    auto regionStartLine = idxActiveLine;
    auto regionEndLine = idxActiveLine;

    logger->Debug("Undo, regionStartLine=%d", (int)regionStartLine);

    editState->historyBuffer.Dump();
    logger->Debug("Undo, lines before: %zu", textBuffer->NumLines());
    auto nLinesRestored = editState->historyBuffer.RestoreOneItem(cursor, idxActiveLine, textBuffer);
    logger->Debug("Undo, lines after: %zu - restored: %d", textBuffer->NumLines(), nLinesRestored);

    // Subtraction would lead to UB...
    if ((size_t)nLinesRestored > regionStartLine) {
        regionStartLine = 0;
    }
    regionEndLine += nLinesRestored;
    UpdateSyntaxForRegion(regionStartLine, regionEndLine);
}


size_t Document::NewLine(size_t idxActiveLine, Cursor &cursor) {

    auto undoItem = editState->historyBuffer.NewUndoFromLineRange(idxActiveLine, idxActiveLine+1, GetLineCursor(), textBuffer);
    undoItem->SetRestoreAction(UndoHistory::kRestoreAction::kDeleteBeforeInsert);


    auto &lines = Lines();
    auto currentLine = LineAt(idxActiveLine);
    //auto tabSize = EditorConfig::Instance().tabSize;
    auto tabSize = textBuffer->GetLanguage().GetTabSize();

    int cursorXPos = 0;

    if (currentLine != nullptr) {
        logger->Debug("NewLine, current=%s [indent=%d]", UnicodeHelper::utf32toascii(currentLine->Buffer().data()).c_str(), currentLine->GetIndent());
    }

    Line::Ref emptyLine = nullptr;

    if (lines.size() == 0) {
        textBuffer->Insert(idxActiveLine, Line::Create());
        UpdateSyntaxForBuffer();
    } else {
        if (cursor.position.x == 0) {
            // Insert empty line...
            textBuffer->Insert(idxActiveLine, Line::Create());
            UpdateSyntaxForActiveLineRegion();
            idxActiveLine++;
        } else {
            // Split: the part AFTER the cursor moves down to a new line; the part before stays as the
            // reference line whose leading whitespace the indent engine measures.
            auto referenceText = currentLine->Buffer();
            int splitX = cursor.position.x;

            auto newLine = Line::Create();
            currentLine->Move(newLine, 0, splitX);

            // Ask the indent engine for the new line's indent + whether to expand '{|}' into three lines.
            auto indent = ComputeNewLineIndent(textBuffer->GetLanguage(), referenceText, splitX, tabSize);

            if (indent.insertBlankLine) {
                // '{|}' expansion: an indented empty line (where the cursor lands) above the closer line.
                emptyLine = Line::Create(U"");
                textBuffer->Insert(idxActiveLine + 1, emptyLine);
                textBuffer->Insert(idxActiveLine + 2, newLine);
            } else {
                textBuffer->Insert(idxActiveLine + 1, newLine);
            }

            // Reparse the region for tokenisation / drawing (-2/+2 expands it; the parser also clips). The
            // indent VALUE now comes from the engine above, not this reparse.
            size_t idxStartParse = (idxActiveLine>2)?idxActiveLine-2:0;
            size_t idxEndParse = (textBuffer->NumLines() > (idxActiveLine + 2))?idxActiveLine+2:textBuffer->NumLines();

            // With threaded parsing off the region is parsed synchronously and the job is null.
            auto ptrJob = UpdateSyntaxForRegion(idxStartParse, idxEndParse);
            if (ptrJob != nullptr) {
                ptrJob->WaitComplete();
            }

            // Apply the engine indent. In the expansion case the cursor lands on the middle empty line.
            if (indent.insertBlankLine) {
                ApplyLeadingIndent(newLine, IndentText(indent.indentLevel * tabSize));
                cursorXPos = ApplyLeadingIndent(emptyLine, IndentText(indent.blankLineLevel * tabSize));
            } else {
                cursorXPos = ApplyLeadingIndent(newLine, IndentText(indent.indentLevel * tabSize));
            }

            idxActiveLine++;
        }
    }

    cursor.position.x = cursorXPos;
    CaptureWantedColumn(cursor, LineAt(idxActiveLine));

    EndUndoItem(undoItem);

    return idxActiveLine;
}

static IndentEngine::Action ComputeNewLineIndent(LanguageBase &language, const std::u32string &referenceText,
                                                 int splitX, int tabSize) {
    IndentEngine::Context ctx;
    ctx.table = IndentCache::Instance().GetTableForLanguage(language.GetConfigNodeName()).get();
    ctx.lineText = referenceText;
    ctx.cursorX = splitX;
    ctx.tabSize = tabSize;
    auto lineBeforeCursor = std::u32string_view(referenceText).substr(0, splitX);
    ctx.referenceColumn = language.GetContinuationColumn(lineBeforeCursor);
    ctx.isOpenedByLanguage = language.OpensBlockAtEnd(lineBeforeCursor);
    return IndentEngine::OnNewLine(ctx);
}

// Where the cursor goes: after the indent (its characters - a tab is one)
static int ApplyLeadingIndent(const Line::Ref &line, const std::u32string &indent) {
    if (!indent.empty()) {
        line->Insert(0, indent);
    }
    return (int)indent.size();
}

// Replace a line's existing leading-whitespace run with exactly 'indent' (reformat both grows and shrinks,
// unlike the newline path which only inserts). A wholly-blank line is left empty - reformat does not leave
// trailing whitespace on blank lines.
static void SetLineLeadingIndent(const Line::Ref &line, const std::u32string &indent) {
    const auto &buf = line->Buffer();
    int runLen = 0;
    while ((runLen < (int)buf.size()) && ((buf[runLen] == U' ') || (buf[runLen] == U'\t'))) {
        runLen++;
    }
    bool allWhitespace = (runLen == (int)buf.size());
    if (runLen > 0) {
        line->Delete(0, runLen);
    }
    if (!allWhitespace && !indent.empty()) {
        line->Insert(0, indent);
    }
}

// Count of leading whitespace characters (spaces/tabs) on a line buffer.
static int LeadingWhitespaceCharCount(const std::u32string &buf) {
    int n = 0;
    while ((n < (int)buf.size()) && ((buf[n] == U' ') || (buf[n] == U'\t'))) {
        n++;
    }
    return n;
}

// Token class of the char at position x: the span whose start is the greatest idxOrigString <= x (attribs are
// ascending). kRegular when the line is unparsed (so an unparsed brace still counts - degrades to naive
// matching). NB: does NOT use Line::AttributeAt - that returns the FIRST span for any x in the last span,
// which would misread a trailing comment (always the last span) as code.
static kLanguageTokenClass TokenClassAtChar(const Line::Ref &line, int x) {
    auto &attribs = line->Attributes();
    if (attribs.empty()) {
        return kLanguageTokenClass::kRegular;
    }
    kLanguageTokenClass cls = kLanguageTokenClass::kRegular;
    for (const auto &a : attribs) {
        if (a.idxOrigString > x) {
            break;
        }
        cls = a.tokenClass;
    }
    return cls;
}

// True when a frozen line's content is a COMMENT (vs a string). A block-comment interior may be shifted as a
// rigid unit to follow its code; a multi-line/raw string must stay byte-faithful. Classifies by the first
// content char's token class (a frozen line sits entirely within one construct, so one char is decisive).
static bool IsCommentInterior(const Line::Ref &line) {
    const auto &buf = line->Buffer();
    for (int x = 0; x < (int)buf.size(); x++) {
        char32_t ch = buf[x];
        if ((ch == U' ') || (ch == U'\t')) {
            continue;
        }
        kLanguageTokenClass cls = TokenClassAtChar(line, x);
        return (cls == kLanguageTokenClass::kLineComment) || (cls == kLanguageTokenClass::kBlockComment) ||
               (cls == kLanguageTokenClass::kCommentedText);
    }
    return false;   // a blank line inside a construct - nothing to shift, leave it
}

// Resolve a line's structural triggers for the reindent walk: the first/last non-space char that is NOT
// inside a string/comment, plus whether the line STARTS inside a multi-line construct (then it is frozen -
// left byte-faithful, contributing no structure). Needs the parsed tokens + lexer state, so it lives here at
// the Document layer rather than in the pure engine.
static IndentEngine::RangeLineSyntax ComputeLineSyntax(const Line::Ref &line, const IndentTable *table) {
    IndentEngine::RangeLineSyntax syn;
    syn.isFrozen = (line->GetStateStackDepth() > 1);
    if (syn.isFrozen) {
        return syn;
    }
    const auto &buf = line->Buffer();
    for (int x = 0; x < (int)buf.size(); x++) {
        char32_t ch = buf[x];
        if ((ch == U' ') || (ch == U'\t')) {
            continue;
        }
        if ((table != nullptr) && table->IsSuppressed(TokenClassAtChar(line, x))) {
            continue;   // inside a string/comment span - not a structural trigger
        }
        if (syn.firstStructural == 0) {
            syn.firstStructural = ch;
        }
        syn.lastStructural = ch;
    }
    return syn;
}

// String form of SetLineLeadingIndent - used when building replacement line content before it is committed.
static void SetStringLeadingIndent(std::u32string &str, const std::u32string &indent) {
    size_t runLen = 0;
    while ((runLen < str.size()) && ((str[runLen] == U' ') || (str[runLen] == U'\t'))) {
        runLen++;
    }
    bool allWhitespace = (runLen == str.size());
    str.erase(0, runLen);
    if (!allWhitespace && !indent.empty()) {
        str.insert(0, indent);
    }
}


void Document::UpdateSyntaxForBuffer() {
    if (!IsText()) {
        return;
    }
    logger->Debug("Syntax update for full bufffer");
    textBuffer->Reparse();
}

Job::Ref Document::UpdateSyntaxForRegion(size_t idxStartLine, size_t idxEndLine) {
    if (!IsText()) {
        return nullptr;
    }
    logger->Debug("Syntax update for region %zu - %zu", idxStartLine, idxEndLine);
    return textBuffer->ReparseRegion(idxStartLine, idxEndLine);
}

Job::Ref Document::UpdateSyntaxForActiveLineRegion() {
    if (!IsText()) {
        return nullptr;
    }

    auto idxActiveLine = documentViewState->lineCursor.idxActiveLine;
    size_t idxStartParse = (idxActiveLine>2)?idxActiveLine-2:0;
    size_t idxEndParse = (textBuffer->NumLines() > (idxActiveLine + 2))?idxActiveLine+2:textBuffer->NumLines();
    logger->Debug("Syntax update for active line region, active line = %zu", idxActiveLine);
    return UpdateSyntaxForRegion(idxStartParse,idxEndParse);
}


UndoHistory::UndoItem::Ref Document::BeginUndoItem() {
    auto undoItem = editState->historyBuffer.NewUndoItem(GetLineCursor(), textBuffer);
    return undoItem;
}
UndoHistory::UndoItem::Ref Document::BeginUndoFromLineRange(size_t idxStartLine, size_t idxEndLine) {
    auto undoItem = editState->historyBuffer.NewUndoFromLineRange(idxStartLine, idxEndLine, GetLineCursor(), textBuffer);
    return undoItem;
}


void Document::EndUndoItem(UndoHistory::UndoItem::Ref undoItem) {
    editState->historyBuffer.PushUndoItem(undoItem);
}


void Document::DeleteLinesNoSyntaxUpdate(size_t idxLineStart, size_t idxLineEnd) {
    if (!IsText()) {
        return;
    }
    for(auto lineIndex = idxLineStart;lineIndex < idxLineEnd; lineIndex++) {
        // Delete the same line several times - as we move the lines after up..
        textBuffer->DeleteLineAt(idxLineStart);
    }
}

void Document::DeleteRange(const Point &startPos, const Point &endPos) {
    if (!IsText()) {
        return;
    }
    logger->Debug("DeleteRange, startPos (x=%d, y=%d), endPos (x=%d, y=%d)",
                  startPos.x, startPos.y,
                  endPos.x, endPos.y);

    auto undoItem = editState->historyBuffer.NewUndoFromSelection(GetLineCursor(), GetSelection(), textBuffer);
    if ((startPos.x == 0) && (endPos.x == 0)) {
        undoItem->SetRestoreAction(UndoHistory::kRestoreAction::kInsertAsNew);
    } else {
        undoItem->SetRestoreAction(UndoHistory::kRestoreAction::kDeleteFirstBeforeInsert);
    }
    editState->historyBuffer.PushUndoItem(undoItem);


    // Delete range within one line..
    if (startPos.y == endPos.y) {
        auto line = textBuffer->LineAt(startPos.y);
        line->Delete(startPos.x, endPos.x - startPos.x);
        UpdateSyntaxForRegion(startPos.y, endPos.y+1);

        return;
    }

    auto startLine = textBuffer->LineAt(startPos.y);
    int y = startPos.y;
    int dy = endPos.y - startPos.y;
    if (startPos.x != 0) {
        startLine->Delete(startPos.x, startLine->Length()-startPos.x);
        y++;
    }
    // FIX-ME: Special case, when (endPos.x == 0) && (start.x > 0) && (start.y != end.y) -> we should pull the last FULL line upp to start.x
    // Perhaps easier, if startPos.x > 0 and start.y != end.y we should concat the endpos line
    // I.e. no need for the if-case below, it can be integrated in to the upper if-case and solved directly (which makes it easier)

    // If x > 0, we have a partial marked end-line so let's delete that partial data before we chunk the lines
    if (endPos.x > 0) {
        // end-pos is not 0, so we need to chop off stuff at the last line and merge with the first line...
        auto line = textBuffer->LineAt(endPos.y);
        line->Delete(0, endPos.x);
        startLine->Append(line);
    }

    logger->Debug("DeleteRange, fromLine=%d, nLines=%d",y,dy);
    if (dy > 0) {
        DeleteLinesNoSyntaxUpdate(y, y + dy);
    }

    UpdateSyntaxForRegion(startPos.y, endPos.y+1);
}


void Document::DeleteSelection() {
    if (!IsText()) {
        return;
    }
    auto startPos = documentViewState->currentSelection.GetStart();
    auto endPos = documentViewState->currentSelection.GetEnd();

    DeleteRange(startPos, endPos);
}

gedit::Point Document::SelectionEndForCopy(const Selection &selection) {
    auto startPos = selection.GetStart();
    auto endPos = selection.GetEnd();
    if ((startPos.x != 0) || (endPos.x == 0)) {
        return endPos;      // not a whole-line selection, or already at a line break
    }
    auto lastLine = GetTextBuffer()->LineAt(endPos.y);
    bool endsAtEol = (lastLine != nullptr) && (endPos.x == (int)lastLine->Length());
    bool hasFollowingLine = ((size_t)(endPos.y + 1) < GetTextBuffer()->NumLines());
    if (endsAtEol && hasFollowingLine) {
        // Whole lines selected to EOL: the canonical end is column 0 of the next line. There the
        // existing copy/delete paths preserve / remove the trailing newline symmetrically.
        return gedit::Point(0, endPos.y + 1);
    }
    return endPos;          // stops mid-line, or at the buffer's last line (no trailing newline)
}

std::u32string Document::SelectionOrLineText() {
    if (!IsText()) {
        return {};
    }
    std::u32string text;
    if (IsSelectionActive()) {
        auto selection = GetSelection();
        text = ClipBoard::ClipBoardItem::Create(GetTextBuffer(), selection.GetStart(), SelectionEndForCopy(selection))->AsText();
    } else {
        text = ActiveLine()->Buffer();
    }
    while (!text.empty() && ((text.back() == U'\n') || (text.back() == U'\r'))) {
        text.pop_back();
    }
    return text;
}

void Document::CommentSelectionOrLine() {


    if (!textBuffer->HaveLanguage()) {
        return;
    }
    auto lineCommentPrefix = textBuffer->GetLanguage().GetLineComment();
    if (lineCommentPrefix.empty()) {
        return;
    }

    if (!IsSelectionActive()) {
        AddLineComment(documentViewState->lineCursor.idxActiveLine, documentViewState->lineCursor.idxActiveLine+1, lineCommentPrefix);
        return;
    }

    auto start = documentViewState->currentSelection.GetStart();
    auto end = documentViewState->currentSelection.GetEnd();
    AddLineComment(start.y, end.y, lineCommentPrefix);
}

void Document::IndentSelectionOrLine() {
    if (!GetTextBuffer()->HaveLanguage()) {
        return;
    }

    if (!IsSelectionActive()) {
        IndentLines(documentViewState->lineCursor.idxActiveLine, documentViewState->lineCursor.idxActiveLine + 1);
        return;
    }
    auto start = documentViewState->currentSelection.GetStart();
    auto end = documentViewState->currentSelection.GetEnd();
    IndentLines(start.y, end.y);
}

void Document::UnindentSelectionOrLine() {

    if (!GetTextBuffer()->HaveLanguage()) {
        return;
    }

    if (!IsSelectionActive()) {
        UnindentLines(documentViewState->lineCursor.idxActiveLine, documentViewState->lineCursor.idxActiveLine + 1);
        return;
    }
    auto start = documentViewState->currentSelection.GetStart();
    auto end = documentViewState->currentSelection.GetEnd();
    UnindentLines(start.y, end.y);
}

void Document::AddLineComment(size_t idxLineStart, size_t idxLineEnd, const std::u32string &lineCommentPrefix) {
    if (!IsText()) {
        return;
    }

    auto undoItem = BeginUndoFromLineRange(idxLineStart, idxLineEnd);
    undoItem->SetRestoreAction(UndoHistory::kRestoreAction::kClearAndAppend);
    EndUndoItem(undoItem);


    for (size_t idxLine = idxLineStart; idxLine < idxLineEnd; idxLine += 1) {
        auto line = LineAt(idxLine);
        if (!line->StartsWith(lineCommentPrefix)) {
            line->Insert(0, lineCommentPrefix);
        } else {
            line->Delete(0, (int)lineCommentPrefix.size());
        }
    }

    UpdateSyntaxForRegion(idxLineStart, idxLineEnd);
}

void Document::IndentLines(size_t idxLineStart, size_t idxLineEnd) {
    if (!IsText()) {
        return;
    }
    auto undoItem = BeginUndoFromLineRange(idxLineStart, idxLineEnd);
    undoItem->SetRestoreAction(UndoHistory::kRestoreAction::kClearAndAppend);
    EndUndoItem(undoItem);

    auto strIndent = IndentText(GetTabSize());

    for (size_t idxLine = idxLineStart; idxLine < idxLineEnd; idxLine += 1) {
        auto line = LineAt(idxLine);
        line->Insert(0, strIndent);
    }

    UpdateSyntaxForRegion(idxLineStart, idxLineEnd);
}

void Document::UnindentLines(size_t idxLineStart, size_t idxLineEnd) {
    if (!IsText()) {
        return;
    }
    auto undoItem = BeginUndoFromLineRange(idxLineStart, idxLineEnd);
    undoItem->SetRestoreAction(UndoHistory::kRestoreAction::kClearAndAppend);
    EndUndoItem(undoItem);

    auto tabSize = GetTextBuffer()->GetLanguage().GetTabSize();

    for (size_t idxLine = idxLineStart; idxLine < idxLineEnd; idxLine += 1) {
        auto line = LineAt(idxLine);
        line->Unindent(tabSize);
    }

    UpdateSyntaxForRegion(idxLineStart, idxLineEnd);

}

void Document::ReindentLineRange(size_t startY, size_t endY) {
    if (!IsText()) {
        return;
    }
    if (!GetTextBuffer()->HaveLanguage()) {
        return;
    }
    const auto &lines = textBuffer->Lines();
    size_t numLines = textBuffer->NumLines();
    if (lines.empty() || (startY >= numLines)) {
        return;
    }
    if (endY >= numLines) {
        endY = numLines - 1;
    }
    if (endY < startY) {
        endY = startY;
    }

    int tabSize = GetTabSize();
    auto table = IndentCache::Instance().GetTableForLanguage(textBuffer->GetLanguage().GetConfigNodeName()).get();

    // Forward-extend through any construct the range ends inside; seed from the trusted clean line above.
    size_t endExtended = IndentEngine::FindRangeEnd(lines, endY);
    int anchorLevel = IndentEngine::FindAnchorLevel(lines, startY, table, tabSize);

    // Compute the new levels BEFORE mutating - the RangeContext views point into the live line buffers.
    IndentEngine::RangeContext ctx;
    ctx.table = table;
    ctx.tabSize = tabSize;
    ctx.anchorLevel = anchorLevel;
    for (size_t y = startY; y <= endExtended; y++) {
        ctx.lines.emplace_back(lines[y]->Buffer());
        ctx.syntax.emplace_back(ComputeLineSyntax(lines[y], table));
    }
    auto levels = IndentEngine::ReindentRange(ctx);

    // Snapshot the rewritten range for undo, then set each line's leading whitespace to its computed level.
    auto undoItem = BeginUndoFromLineRange(startY, endExtended + 1);
    undoItem->SetRestoreAction(UndoHistory::kRestoreAction::kClearAndAppend);
    EndUndoItem(undoItem);

    // Capture the active line's pre-edit geometry so the caret can follow its content across the reindent.
    auto &lineCursor = documentViewState->lineCursor;
    size_t activeIdx = lineCursor.idxActiveLine;
    bool activeInRange = (activeIdx >= startY) && (activeIdx <= endExtended);
    int oldCursorX = lineCursor.cursor.position.x;
    int oldLeadingChars = activeInRange ? LeadingWhitespaceCharCount(lines[activeIdx]->Buffer()) : 0;

    // Apply the computed indents. A frozen line (-1) is the interior of a multi-line construct: a COMMENT is
    // shifted as a rigid unit by the delta its opener moved (preserving its internal art), while a STRING is
    // left byte-faithful (shifting it would change the string's value). constructDelta carries the opener's
    // shift forward to the frozen run that immediately follows it.
    int constructDelta = 0;
    for (size_t i = 0; i < levels.size(); i++) {
        const auto &ln = lines[startY + i];
        // In columns - a tab is up to tabSize of them
        int oldLead = IndentEngine::LeadingColumns(ln->Buffer(), tabSize);
        if (levels[i] >= 0) {
            SetLineLeadingIndent(ln, IndentText(levels[i] * tabSize));
            constructDelta = (levels[i] * tabSize) - oldLead;
        } else if (IsCommentInterior(ln)) {
            int newLead = oldLead + constructDelta;
            SetLineLeadingIndent(ln, IndentText((newLead < 0) ? 0 : newLead));
        }
        // else: string interior - leave its bytes untouched.
    }

    UpdateSyntaxForRegion(startY, endExtended + 1);

    // Reposition the caret. A caret that sat in (or at the start of) the old indentation rides to the new
    // start of text; one already within the text keeps its character by shifting with the indent delta.
    auto activeLine = LineAt(activeIdx);
    if (activeLine != nullptr) {
        int newCursorX = oldCursorX;
        if (activeInRange) {
            int newLeadingChars = LeadingWhitespaceCharCount(activeLine->Buffer());
            newCursorX = (oldCursorX <= oldLeadingChars) ? newLeadingChars
                                                         : (oldCursorX + (newLeadingChars - oldLeadingChars));
        }
        if (newCursorX < 0) {
            newCursorX = 0;
        }
        if (newCursorX > (int)activeLine->Length()) {
            newCursorX = (int)activeLine->Length();
        }
        lineCursor.cursor.position.x = newCursorX;
        lineCursor.cursor.wantedColumn = activeLine->CharToVisualColumn(newCursorX, tabSize);
    }
}

void Document::ReplaceLineRange(size_t startY, size_t endY, const std::vector<std::u32string> &newLines) {
    if (!IsText()) {
        return;
    }
    size_t numLines = textBuffer->NumLines();
    if (startY >= numLines) {
        return;
    }
    if (endY >= numLines) {
        endY = numLines - 1;
    }
    if (endY < startY) {
        endY = startY;
    }

    // Snapshot the originals; on undo, delete the newLines.size() replacement lines and restore them.
    auto undoItem = editState->historyBuffer.NewUndoFromLineRange(startY, endY + 1, GetLineCursor(), textBuffer);
    undoItem->SetRestoreAction(UndoHistory::kRestoreAction::kReplaceRange);
    undoItem->SetReplaceCount((int32_t)newLines.size());
    editState->historyBuffer.PushUndoItem(undoItem);

    size_t nOld = (endY - startY) + 1;
    for (size_t i = 0; i < nOld; i++) {
        textBuffer->DeleteLineAt(startY);
    }
    for (size_t i = 0; i < newLines.size(); i++) {
        textBuffer->Insert(startY + i, Line::Create(newLines[i]));
    }

    UpdateSyntaxForRegion(startY, startY + newLines.size());
}

void Document::SurroundLineRangeWithBlock(size_t startY, size_t endY, char32_t open, char32_t close) {
    if (!IsText()) {
        return;
    }
    if (!GetTextBuffer()->HaveLanguage()) {
        return;
    }
    size_t numLines = textBuffer->NumLines();
    if (startY >= numLines) {
        return;
    }
    if (endY >= numLines) {
        endY = numLines - 1;
    }
    if (endY < startY) {
        endY = startY;
    }

    const auto &lines = textBuffer->Lines();
    int tabSize = GetTabSize();
    auto table = IndentCache::Instance().GetTableForLanguage(textBuffer->GetLanguage().GetConfigNodeName()).get();

    // Build the block: opener line, the body lines verbatim, closer line - braces on their own lines so the
    // reindent walk nests them (a line ending in the opener pushes the body in; a line starting with the
    // closer dedents it).
    std::vector<std::u32string> block;
    block.reserve((endY - startY) + 3);
    block.emplace_back(1, open);
    for (size_t y = startY; y <= endY; y++) {
        block.push_back(lines[y]->Buffer());
    }
    block.emplace_back(1, close);

    // Reindent the whole block relative to the trusted line above the range, then apply to the strings.
    int anchorLevel = IndentEngine::FindAnchorLevel(lines, startY, table, tabSize);
    IndentEngine::RangeContext ctx;
    ctx.table = table;
    ctx.tabSize = tabSize;
    ctx.anchorLevel = anchorLevel;
    for (const auto &l : block) {
        ctx.lines.emplace_back(l);
    }
    auto levels = IndentEngine::ReindentRange(ctx);
    for (size_t i = 0; i < block.size(); i++) {
        SetStringLeadingIndent(block[i], IndentText(levels[i] * tabSize));
    }

    ReplaceLineRange(startY, endY, block);

    // Park the cursor at the end of the closer line (the last line of the new block). The block grew the
    // line count, so scroll the new active line back into view (RefocusViewArea) and write position.y in
    // SCREEN coords (idxActiveLine - viewTopLine) - it is the screen row the caret is drawn at, NOT the
    // absolute line index, so an absolute y would put the caret off-screen on a scrolled view.
    auto &lineCursor = documentViewState->lineCursor;
    lineCursor.idxActiveLine = startY + block.size() - 1;
    auto closeLine = LineAt(lineCursor.idxActiveLine);
    int x = (closeLine != nullptr) ? (int)closeLine->Length() : 0;
    RefocusViewArea();
    lineCursor.cursor.position = { x, (int)lineCursor.idxActiveLine - (int)lineCursor.viewTopLine };
    lineCursor.cursor.wantedColumn = (closeLine != nullptr) ? closeLine->CharToVisualColumn(x, tabSize) : 0;
}

void Document::AddTab() {
    if (!IsText()) {
        return;
    }
    auto line = textBuffer->LineAt(documentViewState->lineCursor.idxActiveLine);
    auto undoItem = BeginUndoItem();

    for (auto ch : IndentText(GetTabSize())) {
        AddCharToLineNoUndo(documentViewState->lineCursor.cursor, line, ch);
    }
    EndUndoItem(undoItem);
}

void Document::DelTab() {
    if (!IsText()) {
        return;
    }
    auto line = textBuffer->LineAt(documentViewState->lineCursor.idxActiveLine);
    auto nDel = textBuffer->GetLanguage().GetTabSize();
    if(documentViewState->lineCursor.cursor.position.x < nDel) {
        nDel = documentViewState->lineCursor.cursor.position.x;
    }
    // A tab before the cursor is one level by itself
    auto x = documentViewState->lineCursor.cursor.position.x;
    if ((line != nullptr) && (x > 0) && (x <= (int)line->Length()) && (line->Buffer()[x - 1] == U'\t')) {
        nDel = 1;
    }
    auto undoItem = BeginUndoItem();
    for (int i = 0; i < nDel; i++) {
        RemoveCharFromLineNoUndo(documentViewState->lineCursor.cursor, line);
    }
    EndUndoItem(undoItem);
}


void Document::AddCharToLineNoUndo(Cursor &cursor, Line::Ref line, char32_t ch) {
    line->Insert(cursor.position.x, ch);
    cursor.position.x++;
    CaptureWantedColumn(cursor, line);
}

void Document::RemoveCharFromLineNoUndo(gedit::Cursor &cursor, Line::Ref line) {
    if (cursor.position.x > 0) {
        line->Delete(cursor.position.x-1);
        cursor.position.x--;
        if (cursor.position.x < 0) {
            cursor.position.x = 0;
        }
        CaptureWantedColumn(cursor, line);
    }
}

void Document::PasteFromClipboard() {
    if (!IsText()) {
        return;
    }
    logger->Debug("Paste from clipboard");
    RuntimeConfig::Instance().GetScreen()->UpdateClipboardData();
    auto &clipboard = Editor::Instance().GetClipBoard();
    if (clipboard.Top() == nullptr) {
        logger->Debug("Clipboard empty!");
        return;
    }

    // The paste occupies 'lineCount' lines on the target; 'linesAdded' is how many NEW lines it
    // introduces (0 for a splice contained within a single line). The exact number depends on the
    // selection shape, so ask the clipboard item rather than guessing from its raw line count.
    auto lineCount = clipboard.Top()->GetPasteLineCount();
    size_t linesAdded = (lineCount > 0) ? (lineCount - 1) : 0;

    auto ptWhere = documentViewState->lineCursor.cursor.position;
    ptWhere.y += (int)documentViewState->lineCursor.viewTopLine;

    UndoHistory::UndoItem::Ref undoItem;
    if (linesAdded == 0) {
        // In-place splice on a single line: snapshot and restore just that one line.
        undoItem = BeginUndoFromLineRange(documentViewState->lineCursor.idxActiveLine, documentViewState->lineCursor.idxActiveLine + 1);
        undoItem->SetRestoreAction(UndoHistory::kRestoreAction::kClearAndAppend);
    } else {
        // Multi-line splice: the paste inserts 'linesAdded' new lines; undo deletes them and
        // restores the original target line.
        undoItem = BeginUndoFromLineRange(documentViewState->lineCursor.idxActiveLine, documentViewState->lineCursor.idxActiveLine + linesAdded);
        undoItem->SetRestoreAction(UndoHistory::kRestoreAction::kDeleteBeforeInsert);
    }

    auto ptEnd = clipboard.PasteToBuffer(textBuffer, ptWhere);

    EndUndoItem(undoItem);

    // Reparse every line the splice touched (target line through the last inserted line).
    textBuffer->ReparseRegion(documentViewState->lineCursor.idxActiveLine, documentViewState->lineCursor.idxActiveLine + linesAdded + 1);

    // Land the caret at the end of the pasted text (PasteToBuffer reports where that is).
    documentViewState->lineCursor.idxActiveLine += linesAdded;
    documentViewState->lineCursor.cursor.position.y += (int)linesAdded;
    documentViewState->lineCursor.cursor.position.x = ptEnd.x;
    CaptureWantedColumn(documentViewState->lineCursor.cursor, ActiveLine());
}
