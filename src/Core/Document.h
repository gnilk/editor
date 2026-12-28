//
// Created by gnilk on 17.03.23.
//

#ifndef EDITOR_DOCUMENT_H
#define EDITOR_DOCUMENT_H

#include "Core/TextBuffer.h"
#include "Core/FileKinds.h"
#include "Core/Graphics/Cursor.h"
#include "Core/KeyPress.h"
#include "Core/VerticalNavigationViewModel.h"
#include "Core/Rect.h"
#include "Core/UndoHistory.h"
#include "Core/KeyMapping.h"
#include "Core/DocumentViewState.h"
#include "Core/EditState.h"
#include "Core/LineDiff.h"
#include "Core/Diff/LineMerge.h"
#include "Core/Platform.h"

#include <memory>
#include <optional>
#include <mutex>

namespace gedit {

    class Document;
    struct SearchResult {
        size_t idxLine;
        size_t cursor_x;
        size_t length;
    };
    // NOTE: 'Selection' moved to DocumentViewState.h (Phase 2 - it is per-view state, not document data).

    // The open document: owns its buffer (BufferBase - a TextBuffer, or another kind: image-view §2.4 C) and file
    // identity (path), plus the editing state that
    // sits between the text data and the view (cursor, selection, undo, search). The EditController
    // references this document (it does not live here). Workspace owns the lifetime of open documents.
    class Document {
    public:
        using Ref = std::shared_ptr<Document>;

    public:
        Document() = default;
        explicit Document(BufferBase::Ref useBuffer) :
            buffer(useBuffer),
            textBuffer(TextOf(useBuffer)) {
        }
        virtual ~Document() {
            // The parse thread may be about to report to this document: no more (waits for a report under way)
            if (textBuffer != nullptr) {
                textBuffer->SetLineHashesHandler(nullptr);
            }
        }
        static Ref Create(BufferBase::Ref useBuffer);

        // FIXME: Rename this
        void OnViewInit(const Rect &rect);
        void RefocusViewArea();

        // Closed but kept (the workspace node holds it, a reopen reuses it): drop what refers to the
        // in-memory lines - the reopen loads them from disk again. Cursor/scroll stay (reopen where you were).
        void Close() {
            ClearChangeBase();
            buffer->Close();
            editState = EditState::Create();     // undo items point at the old lines
            CancelSelection();
            ClearSearchResults();
        }

        // Edited since it was loaded/saved
        bool IsModified() {
            return buffer->GetBufferState() == BufferBase::kBuffer_Changed;
        }

        // The buffer, whatever its kind - for what every open file does (save, state, read-only)
        BufferBase::Ref GetBuffer() {
            return buffer;
        }
        // The buffer as text - null for another kind: a service that is for text asks this and stops on null
        TextBuffer::Ref GetTextBuffer() {
            return textBuffer;
        }
        bool IsText() const {
            return textBuffer != nullptr;
        }

        // proxies - no lines (and no line) for a buffer that isn't text
        __inline const std::vector<Line::Ref> &Lines() {
            if (textBuffer == nullptr) {
                return NoLines();
            }
            return textBuffer->Lines();
        }
        __inline Line::Ref LineAt(size_t idxLine) {
            if (textBuffer == nullptr) {
                return nullptr;
            }
            return textBuffer->LineAt(idxLine);
        }
        __inline Line::Ref ActiveLine() {
            return LineAt(documentViewState->lineCursor.idxActiveLine);
        }

        void AddLineComment(size_t idxLineStart, size_t idxLineEnd, const std::u32string &lineCommentPrefix);
        void IndentLines(size_t idxLineStart, size_t idxLineEnd);
        void UnindentLines(size_t idxLineStart, size_t idxLineEnd);
        // Reformat: re-derive the indentation of lines [startY..endY] (inclusive) via the indent engine,
        // seeded from the trusted line above and forward-extended through any construct it ends inside.
        void ReindentLineRange(size_t startY, size_t endY);
        // Whether this document's language lets reformat rewrite indentation (`reindent: no` in indent.yml - YAML)
        bool IsReindentable();
        // Reformat every line - one undo item. False when there is nothing to do (no language, reformat off).
        bool ReformatFile();
        // What Cmd+I does: the selection, else the enclosing '{ }' block, else the current line. False as above.
        bool ReformatSelectionOrBlock();
        // Replace lines [startY..endY] (inclusive) with newLines as ONE undo item (count may differ).
        void ReplaceLineRange(size_t startY, size_t endY, const std::vector<std::u32string> &newLines);
        // Wrap lines [startY..endY] in an open/close block on their own lines, reindented - one undo item.
        void SurroundLineRangeWithBlock(size_t startY, size_t endY, char32_t open, char32_t close);

        void AddTab();
        void DelTab();

        void AddCharToLineNoUndo(Cursor &cursor, Line::Ref line, char32_t ch);
        void RemoveCharFromLineNoUndo(gedit::Cursor &cursor, Line::Ref line);

        void UpdateDocumentFromNavigation(bool updateCursor);

        // Visual tab width for the active language (falls back to 4 if no language is set)
        int GetTabSize();
        // The whitespace that indents 'columns' columns in this document's language - spaces, or tabs (Go)
        std::u32string IndentText(int columns);
        // wantedColumn is a *visual* column (tab-expanded), so vertical navigation preserves the
        // on-screen column across lines with differing tab/space layouts. Capture stores the visual
        // column of the cursor; Apply maps a stored visual column back to a character index.
        void CaptureWantedColumn(Cursor &cursor, const Line::Ref &line);
        void CaptureWantedColumn() { CaptureWantedColumn(documentViewState->lineCursor.cursor, ActiveLine()); }
        void ApplyWantedColumn(Cursor &cursor, const Line::Ref &line);


            // FIXME: Cursor and idxActiveLine not needed
        void Undo(Cursor &cursor, size_t &idxActiveLine);

        UndoHistory::UndoItem::Ref BeginUndoItem();
        UndoHistory::UndoItem::Ref BeginUndoFromLineRange(size_t idxStart, size_t idxEnd);
        void EndUndoItem(UndoHistory::UndoItem::Ref undoItem);

        // should be protected?
        void UpdateSyntaxForBuffer();
        Job::Ref UpdateSyntaxForActiveLineRegion();
        Job::Ref UpdateSyntaxForRegion(size_t idxStartLine, size_t idxEndLine);


        size_t NewLine(size_t idxActiveLine, Cursor &cursor);

        void DeleteLinesNoSyntaxUpdate(size_t idxLineStart, size_t idxLineEnd);
        void DeleteRange(const Point &startPos, const Point &endPos);


        // One hit per line (the first). Case-insensitive compares lower case (std::towlower).
        size_t SearchFor(const std::u32string &searchItem, bool isCaseSensitive = true);
        void ClearSearchResults();
        bool HaveSearchResults() {
            return !searchResults.empty();
        }
        const std::vector<SearchResult> &GetSearchResults() const {
            return searchResults;
        }
        size_t GetSearchHitIndex();
        // Next/Prev continue from here
        void SetSearchHitIndex(size_t idxHit);
        bool JumpToSearchHit(size_t idxHit);
        void NextSearchResult();
        void PrevSearchResult();
        void ResetSearchHitIndex();
        // An overlay covers the top of the view (Find): scroll so the active line sits in the lower part,
        // unless it already does
        void ScrollActiveLineIntoLowerPart();
        // Put the cursor and the view back exactly (Find cancelled)
        void RestoreCursorAndViewTop(size_t idxLine, size_t idxChar, int32_t viewTopLine);

        bool LoadData(const std::filesystem::path &pathName);
        bool SaveData(const std::filesystem::path &pathName);
        bool SaveDataNoChangeCheck(const std::filesystem::path &pathName);

        // File identity. A document knows the path it loads from / saves to; this is the document's own
        // identity, not something the browse-tree node lends it. The no-arg Load/Save use it.
        const std::filesystem::path &GetPath() const {
            return path;
        }
        void SetPath(const std::filesystem::path &newPath) {
            path = newPath;
        }
        bool Load();
        bool Save();
        bool SaveForce();

        // The file on disk against the one this document last read or wrote (docs/usability-round.md §0b): by size and
        // modification time. False when it is gone - that is the workspace's 'missing on disk' - or never read.
        bool IsChangedOnDisk();
        // The file this document last read or wrote, as the volume knows it (follows a move, open-bugs #45)
        std::optional<Platform::FileIdentity> GetFileIdentity() const {
            return diskStamp.identity;
        }
        // Take in what the file holds now: only the lines that differ are replaced, as one undo step, so the colouring
        // of the rest stays and undo steps back over what another program wrote. Clean afterwards. The cursor stays on
        // its line, clamped.
        bool ReloadFromDisk();
        // The lines the last ReloadFromDisk changed, 0-based and inclusive, in the text as it is now - none when only the
        // line endings did
        std::optional<std::pair<size_t, size_t>> LastReloadedLines() const {
            return lastReloadedLines;
        }
        // Changed on disk while this document has unsaved edits: they are kept, the file isn't overwritten unasked
        bool HasConflictOnDisk() const {
            return isConflictOnDisk;
        }
        // A change either way is said (the bar above the text, hitlist #85). False also forgets the places a merge
        // left in conflict.
        void SetConflictOnDisk(bool newIsConflict);

        // The file changed on disk while this document has unsaved edits: merged in (hitlist #85, way C) - base = the
        // file as last read or written (TextBuffer::DiskLineHashes), mine = the buffer, theirs = the file now. Their
        // changes apart from yours are taken in, as one undo step, the cursor kept on its text; where both changed the
        // same lines yours stay and it is a conflict until a save, a reload or TakeTheirs. Afterwards the file as it is
        // now is the base and the disk stamp - the next merge starts from it. False: not a text, or the file couldn't
        // be read (nothing changed).
        bool MergeFromDisk();
        struct DiskMerge {
            using Lines = std::pair<size_t, size_t>;      // 0-based, inclusive, in the buffer as the merge left it
            std::optional<Lines> taken;                   // their lines taken in, first to last
            std::vector<Lines> conflicts;                 // both changed - yours kept there
        };
        // What the last MergeFromDisk did
        const DiskMerge &LastDiskMerge() const {
            return lastDiskMerge;
        }
        size_t NumDiskConflicts() const {
            return diskConflicts.size();
        }
        // The places in conflict take the file's lines; the rest of your edits stay. False: nothing in conflict, or the
        // file couldn't be read.
        bool TakeTheirs();

        // Session serialisation (docs/session-cache.md §11.3). Aggregates the document's file identity
        // (path) with its DocumentViewState (cursor/scroll/selection/view-mode) into one DocumentSession.
        // FromSession restores the view-state only — the buffer is (re)loaded by the Workspace reopen path,
        // which owns finding/opening the file; a missing file is skipped there, never here.
        DocumentSession ToSession() const;
        void FromSession(const DocumentSession &session);

        Cursor &GetCursor() {
            return documentViewState->lineCursor.cursor;
        }

        LineCursor &GetLineCursor() {
            return documentViewState->lineCursor;
        }
        LineCursor::Ref  GetLineCursorRef() {
            return &documentViewState->lineCursor;
        }

        // The view modes this document's kind allows (FileKinds) - Text and Hex unless its kind says otherwise
        void SetFileKind(const FileKind &newFileKind) {
            fileKind = newFileKind;
        }
        const FileKind &GetFileKind() const {
            return fileKind;
        }
        bool AllowsViewMode(DocumentViewMode mode) const {
            // A diff is of text: any document with a text buffer, whatever its kind lists (an SVG's too)
            if (mode == DocumentViewMode::kDiff) {
                return textBuffer != nullptr;
            }
            return fileKind.Allows(mode);
        }
        // What the diff view compares the text with ('.diff <base>': HEAD, bp, a revision - hitlist #68)
        const std::string &GetDiffBase() const {
            return documentViewState->diffBase;
        }
        void SetDiffBase(const std::string &newDiffBase) {
            documentViewState->diffBase = newDiffBase;
        }
        DocumentViewMode GetViewMode() const {
            return documentViewState->viewMode;
        }
        void SetViewMode(DocumentViewMode newViewMode) {
            documentViewState->viewMode = newViewMode;
        }
        // A drawn document's zoom and pan (ImageView, GraphView)
        const PictureView &GetPictureView() const {
            return documentViewState->pictureView;
        }
        void SetPictureView(const PictureView &newPictureView) {
            documentViewState->pictureView = newPictureView;
        }

        // Soft-wrap: the editor view pushes its mode + content width; editor and gutter both draw from
        // GetVisibleRows() (see DocumentViewState::ProjectVisibleRows).
        void SetWrap(WrapMode newWrapMode, int newWrapWidth) {
            documentViewState->wrapMode = newWrapMode;
            documentViewState->wrapWidth = newWrapWidth;
        }
        WrapMode GetWrapMode() const {
            return documentViewState->wrapMode;
        }
        // Settles the scroll first: every consumer of the rows (gutter, text, caret, mouse) comes through here, so
        // this is the one chokepoint where the line-based scroll is corrected for wrapped rows - whatever moved
        // the caret (keys, typing, goto, wheel, a search from another view).
        std::vector<WrapRow> GetVisibleRows() {
            documentViewState->ScrollActiveRowIntoView(Lines(), GetTabSize());
            return documentViewState->ProjectVisibleRows(Lines(), GetTabSize());
        }

        // Move the caret to an absolute (line, charIdx) text position and refocus the text view around
        // it. The single canonical way to set the cursor from outside navigation - used by search jumps
        // and by the HexView write-back (a hex-space move translated back into text coords).
        void SetCursorPosition(size_t idxLine, size_t idxChar);

        // Move the active line by 'delta' rows (negative = up, positive = down) and re-apply the
        // wanted column - the same primitive OnActionLineUp/Down use for a single row, exposed for
        // callers (mouse wheel) that need an arbitrary row count without going through kUIAction.
        void MoveCursorByLines(int delta);

        // Scroll the view so 'idxTopLine' is its top line - the overview's click and drag (docs/usability-round.md §7).
        // The caret is screen-relative and always on screen, so it rides along on its screen row, at its wanted column.
        void ScrollViewTo(size_t idxTopLine);

        void PasteFromClipboard();

        bool OnAction(const EditorAction &kpAction);
        bool DispatchAction(const EditorAction &kpAction);

        // Selection functions - not sure these must be exposed - perhaps for API purposes?
        void BeginSelection() {
            documentViewState->currentSelection.SetActive(true);
            documentViewState->currentSelection.SetStartLine(documentViewState->lineCursor.idxActiveLine);
            documentViewState->currentSelection.SetStart(documentViewState->lineCursor.cursor.position);
            documentViewState->currentSelection.SetEnd(documentViewState->lineCursor.cursor.position);

            documentViewState->currentSelection.SetStartYPos(documentViewState->lineCursor.idxActiveLine);
            documentViewState->currentSelection.SetEndYPos(documentViewState->lineCursor.idxActiveLine);
        }
        __inline bool IsSelectionActive() {
            return documentViewState->currentSelection.IsActive();
        }
        __inline const Selection &GetSelection() {
            return documentViewState->currentSelection;
        }
        // Select the whole buffer, caret at the end of the last line. Nothing to select in an empty buffer.
        void SelectAll();
        // The selection as text, or the active line with no selection - no trailing line break (PromoteToTerminal)
        std::u32string SelectionOrLineText();
        // The caret to (idxLine, idxChar) with the selection following it - begun at the caret if none is active (a
        // mouse drag, Shift+click)
        void SelectTo(size_t idxLine, size_t idxChar) {
            if (!IsSelectionActive()) {
                BeginSelection();
            }
            SetCursorPosition(idxLine, idxChar);
            UpdateSelection();
        }
        __inline void CancelSelection() {
            documentViewState->currentSelection.SetActive(false);
        }
        __inline void RestoreCursorFromSelection() {
            documentViewState->lineCursor.idxActiveLine = documentViewState->currentSelection.GetStartLine();
            documentViewState->lineCursor.cursor.position = documentViewState->currentSelection.GetStart();

            verticalNavigationViewModel->OnNavigateDown(0, viewRect, Lines().size());
        }
        void DeleteSelection();     // Fixme: naming - this looks like a selection-range mgmt function

        // The end Point to use for a copy/cut of `selection`. A whole-line selection (starts at column 0
        // and ends at the very end of its last line) is normalized to column 0 of the FOLLOWING line, so
        // copy preserves the trailing newline and a cut removes whole lines - both via the already-tested
        // end.x==0 paths (open-bugs.md #4 / feel-check E.18). Selections that start mid-line, end mid-line,
        // already end on a line break, or end at the LAST line of the buffer (no trailing newline) are
        // returned unchanged (charwise).
        Point SelectionEndForCopy(const Selection &selection);

        // The change marks (docs/usability-round.md §0c): the lines of the file as the last commit has it, as hashes
        // (Line::HashOf). The buffer is compared with them after each pause in editing, unsaved edits included.
        using BaseHashes = std::shared_ptr<const std::vector<uint64_t>>;
        // The file's text as git prints it, split as a load splits a file
        static BaseHashes HashLines(std::string_view text);
        void SetChangeBase(BaseHashes newBaseHashes);
        // Not in the last commit (new, or only staged): every line is added
        void SetChangeBaseAllAdded();
        // No marks: not in a repository, ignored, or closed
        void ClearChangeBase();
        // The marks of the last comparison; null when there is no base. Any thread.
        LineDiff::Changes::Ref GetLineChanges();
        // Compare the buffer's lines with the base - the buffer calls this after a pause, on its parse thread
        void UpdateLineChanges(const std::vector<uint64_t> &hashes);

    protected:
        static TextBuffer::Ref TextOf(const BufferBase::Ref &useBuffer) {
            if ((useBuffer == nullptr) || (useBuffer->Kind() != BufferBase::kBufferKind::kText)) {
                return nullptr;
            }
            return std::static_pointer_cast<TextBuffer>(useBuffer);
        }
        static const std::vector<Line::Ref> &NoLines() {
            static const std::vector<Line::Ref> noLines;
            return noLines;
        }
        // Remember the file as it is on disk now - after a load, a save that wrote, a reload
        void TakeDiskStamp();
        void WatchLineHashes();
        // The buffer's lines as hashes (Line::HashOf), now
        std::vector<uint64_t> BufferLineHashes();
        // The hunks (file -> buffer) where the places in conflict are; a place the buffer agrees with the file on is
        // no longer in conflict - dropped
        std::vector<LineDiff::Hunk> ConflictHunks(const std::vector<uint64_t> &disk, const std::vector<uint64_t> &mine);
        // Mine's lines replaced by the edits' lines of 'theirs' - one undo step; the cursor and the view stay on their text
        void ApplyLineEdits(const std::vector<LineMerge::Edit> &edits, const std::vector<std::u32string> &theirs);

        void UpdateSelection() {
            // perhaps check if active...
            Point newEnd(documentViewState->lineCursor.cursor.position.x, documentViewState->lineCursor.idxActiveLine);
            documentViewState->currentSelection.SetEnd(newEnd);

        }

        void IndentSelectionOrLine();
        void UnindentSelectionOrLine();
        void CommentSelectionOrLine();


    protected:
        void Begin();
        void ClampViewStateToText();


        bool OnActionLineDown(const EditorAction &kpAction);
        bool OnActionLineUp();
        bool OnActionPageUp();
        bool OnActionPageDown();
        bool OnActionStepLeft();
        bool OnActionStepRight();
        bool OnActionCommitLine();
        bool OnActionIndent();
        bool OnActionUnindent();
        bool OnActionReformatLine();
        bool OnActionReformatBlock();
        bool OnActionGotoFirstLine();   // First line of buffer
        bool OnActionGotoLastLine();    // Last line of buffer
        bool OnActionGotoTopLine();     // Top line of screen
        bool OnActionGotoBottomLine();    // Last visible line on screen
        bool OnActionWordRight();
        bool OnActionWordLeft();
        bool OnActionLineHome();
        bool OnActionLineEnd();
        bool OnActionUndo();
        bool OnNextSearchResult();
        bool OnPrevSearchResult();

        bool bUseCLionPageNav = true;

    public:

        std::vector<SearchResult> searchResults;
        size_t idxActiveSearchHit = 0;
    private:
        gnilk::Log::Ref logger;
        // Per-view state (cursor + selection), referenced not fused. See DocumentViewState.h. Today a
        // document references exactly one; a split/side-by-side view will later give each view-item
        // its own and leave the document holding a saved snapshot.
        DocumentViewState::Ref documentViewState = DocumentViewState::Create();
        VerticalNavigationViewModel::Ref verticalNavigationViewModel = nullptr;
        Rect viewRect = {};
        // Per-document edit history (undo), referenced not fused. See EditState.h. All views of one
        // buffer will share this single EditState while keeping independent DocumentViewState cursors.
        EditState::Ref editState = EditState::Create();

        FileKind fileKind = {};                           // what kind of file - the view modes it allows
        BufferBase::Ref buffer = nullptr;                 // The document owns its buffer
        // 'buffer' as text, set with it - null for another kind. The text editing below uses it, reached only for a
        // text document (OnAction and the reformat entries stop on null)
        TextBuffer::Ref textBuffer = nullptr;
        std::filesystem::path path;                       // File identity (load/save target)

        // The file as this document last read or wrote it
        struct DiskStamp {
            bool isValid = false;
            uintmax_t size = 0;
            std::filesystem::file_time_type time = {};
            std::optional<Platform::FileIdentity> identity = {};   // which file it was, to follow a move (#45)
        };
        DiskStamp diskStamp = {};
        bool isConflictOnDisk = false;
        std::optional<std::pair<size_t, size_t>> lastReloadedLines = {};
        // A place a merge left in conflict, as lines of the file (the merge's base) - they don't move while you type
        struct DiskRange {
            size_t start = 0;
            size_t count = 0;
        };
        std::vector<DiskRange> diskConflicts;
        DiskMerge lastDiskMerge = {};

        // The change marks - set on the main thread, compared on the parse thread
        std::mutex changesLock;
        bool hasChangeBase = false;
        bool isAllAdded = false;
        BaseHashes baseHashes = nullptr;
        LineDiff::Changes::Ref lineChanges = nullptr;

    };
}

#endif //EDITOR_DOCUMENT_H
