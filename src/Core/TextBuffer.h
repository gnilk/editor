//
// Created by gnilk on 15.02.23.
//

#ifndef EDITOR_TEXTBUFFER_H
#define EDITOR_TEXTBUFFER_H

#include <atomic>
#include <vector>
#include <thread>
#include <memory>
#include <optional>
#include <filesystem>
#include <semaphore>
#include <mutex>
#include <chrono>
#include <unordered_set>

#include "logger.h"
#include "Core/TextEncoding.h"
#include "Core/BufferBase.h"

#include "Core/Language/LanguageBase.h"
#include "Core/Index/StructureScanner.h"
#include "Core/Index/SemanticNames.h"
#include "Core/Index/WorkspaceNames.h"
#include "Core/Index/LibraryNames.h"
#include "Core/Line.h"
#include "Core/Point.h"
#include "Core/UnicodeHelper.h"
#include "Core/Timer.h"
#include "SafeQueue.h"
#include "Job.h"

namespace gedit {


    class TextBuffer : public BufferBase, public std::enable_shared_from_this<TextBuffer> {
    public:
        using Ref = std::shared_ptr<TextBuffer>;
        using StructureHandler = std::function<void(const FileStructure &structure)>;
        using LineHashesHandler = std::function<void(const std::vector<uint64_t> &hashes)>;
        // The current names across the workspace. nullptr: nothing new yet, keep what you have.
        using WorkspaceNamesSource = std::function<WorkspaceNames::Ref()>;

    public:
        typedef enum {
            kState_None,
            kState_Idle,
            kState_Start,
            kState_Parsing,
        } ParseState;

        struct ParseMetrics {
            size_t total = 0;
            size_t full = 0;
            size_t region = 0;
        } parseMetrics;

    public:
        explicit TextBuffer();
        virtual ~TextBuffer();

        kBufferKind Kind() const override {
            return kBufferKind::kText;
        }

        static TextBuffer::Ref CreateEmptyBuffer();
        static TextBuffer::Ref CreateFileReferenceBuffer();
        static TextBuffer::Ref CreateBufferFromFile(const std::filesystem::path &fromPath);
        // A read-only buffer holding 'text', split as a file is - no file behind it: the left side of a diff, a file at
        // another revision (hitlist #67). The language is the default one until the caller sets one.
        static TextBuffer::Ref CreateReadOnlyFromText(std::string_view text);

        bool Save(const std::filesystem::path &pathName) override;
        bool SaveForce(const std::filesystem::path &pathName) override;
        bool Load(const std::filesystem::path &pathName) override;
        // How a file's lines end, as read (docs/windows-port.md §4.2)
        struct FileLineEndings {
            // One per line - kDefault for a last line with no newline after it
            std::vector<kLineEnding> endings;
            bool hasFinalNewline = true;
        };
        // A file's lines as Load reads them, without a buffer - what a reload compares against
        // The file's encoding is detected (TextEncoding::Detect, main.encoding_fallback for what isn't UTF-8)
        static bool ReadLines(const std::filesystem::path &pathName, std::vector<std::u32string> &outLines,
                              TextEncoding::kEncoding *outEncoding = nullptr, FileLineEndings *outEndings = nullptr);
        // Text split into lines as ReadLines splits a file - the file as git has it
        static void SplitLines(std::string_view text, std::vector<std::u32string> &outLines);
        // The lines are what the file holds (a reload put them there): not changed, nothing to save
        void MarkInSyncWithDisk(TextEncoding::kEncoding diskEncoding);
        // The file's lines as this buffer last read or wrote them, as hashes (Line::HashOf) - what was written, trimmed
        // or not: the base of a merge with the file changed on disk (hitlist #85, LineMerge). UI thread.
        const std::vector<uint64_t> &DiskLineHashes() const {
            return diskLineHashes;
        }
        // The file holds 'diskLines' now, and the buffer has taken them in by a merge but is still edited: they are
        // what a save compares against, what undo comes back to as clean, the next merge's base
        void TakeDiskText(const std::vector<std::u32string> &diskLines);
        // Trailing white space on save (main.trim_trailing_whitespace, hitlist #83): 'edited' (default) trims a line
        // whose text isn't one the file had - a line read and written back untouched keeps its blanks, so a save
        // never rewrites lines nobody edited; 'all' trims every line; 'none' writes lines as they are
        enum class kTrimTrailing {
            kEdited,
            kAll,
            kNone,
        };
        static kTrimTrailing TrimTrailingPolicy();
        // What a save writes for 'text' - 'diskLines' are the hashes of the file's lines that end in white space
        static std::u32string_view TextToSave(const std::u32string &text, kTrimTrailing policy,
                                              const std::unordered_set<size_t> &diskLines);
        // What the file was loaded in, and what a save writes (main.convert_encoding: 'keep' - or 'auto': UTF-8)
        TextEncoding::kEncoding GetEncoding() const {
            return encoding;
        }
        // Converting on purpose ('.encoding utf-8'): a change to save, even with no line touched
        void SetEncoding(TextEncoding::kEncoding newEncoding);

        // --- Line endings (docs/windows-port.md §4.2, LineEnding.h) ---
        // Each line as the file has it (a reload put the lines there) - one ending per line
        void SetFileLineEndings(const FileLineEndings &fileEndings);
        // The lines' own endings, as counted at the last load / convert / save - never per keystroke
        const LineEndingCounts &GetLineEndingCounts() const {
            return lineEndingCounts;
        }
        // What a line an edit made is written with: most lines' ending, main.line_endings when none says
        kLineEnding GetDominantLineEnding() const;
        // Converting on purpose ('.line_endings windows'): every line gets 'ending' - a change to save
        void ConvertLineEndings(kLineEnding ending);
        // Whether the file ended with a newline - kept on save ('false' for a file read without one)
        bool HasFinalNewline() const {
            return hasFinalNewline;
        }
        // A mixed file's save asked, and the answer was 'keep': not asked again for this buffer
        bool IsMixedLineEndingsKept() const {
            return isMixedLineEndingsKept;
        }
        void KeepMixedLineEndings() {
            isMixedLineEndingsKept = true;
        }

        // Called with the buffer's structure after a pause in editing (docs/code-index.md §4.4), on the parse
        // thread: no text copy, no lexing, just what the lines carry. Line numbers are the current ones.
        void SetStructureHandler(StructureHandler newHandler);
        // Called with a hash per line (Line::ContentHashLocked) after a pause in editing - any language - on the parse
        // thread, or at once without one. For the change marks (docs/usability-round.md §0c).
        void SetLineHashesHandler(LineHashesHandler newHandler);
        // The hashes again at the next pause, edited or not - the base they are compared with changed
        void RequestLineHashes();
        FileStructure CollectStructure();

        // Where the names this buffer doesn't declare itself come from (docs/code-index.md §11.5). Asked at each
        // full parse and on the idle tick, on the parse thread; a new answer recolours the lines without lexing.
        // Only a language with a structure scanner takes them.
        void SetWorkspaceNamesSource(WorkspaceNamesSource newSource);

        // TS-5a (docs/terminal-scrollback.md §8.1): persist the buffer's text AND its
        // per-span LineAttrib colours/attributes to a versioned binary file, and restore them. Unlike
        // Save/Load (text only), this round-trips the attribute spans so restored terminal scrollback keeps
        // its ANSI colours without a re-parse. The file opens with a fixed header (magic "GTSB" + a
        // sequential uint32 version + flags + lineCount); LoadWithAttributes rejects a bad magic or an
        // unknown/newer version by returning false (the caller starts with an empty buffer) - it never
        // throws. Does NOT use the logger (the scrollback buffer is created without one).
        bool SaveWithAttributes(const std::filesystem::path &pathName);
        bool LoadWithAttributes(const std::filesystem::path &pathName);

        void Close() override;

        void AddLine(Line::Ref newLine) {
            newLine->SetOnChangeDelegate([this](const Line &line) {
                OnLineChanged(line);
            });
            {
                std::lock_guard<std::mutex> guard(linesLock);
                linesGeneration++;
                editCounter++;
                lines.push_back(newLine);
            }
            ChangeBufferState(kBuffer_Changed);
        }

        void AddLine(const std::u32string string) {
            auto newLine = Line::Create(string);
            AddLine(newLine);
        }

        void AddLineUTF8(const char *textString) {
            auto u32str = UnicodeHelper::utf8to32(textString);
            AddLine(u32str);
        }

        void Insert(size_t idxPos, Line::Ref newLine) {
            newLine->SetOnChangeDelegate([this](const Line &line) {
                OnLineChanged(line);
            });
            {
                std::lock_guard<std::mutex> guard(linesLock);
                linesGeneration++;
                editCounter++;
                lines.insert(lines.begin() + idxPos, newLine);
            }
            ChangeBufferState(kBuffer_Changed);
        }

        void Insert(std::vector<Line::Ref>::const_iterator it, Line::Ref newLine) {
            newLine->SetOnChangeDelegate([this](const Line &line) {
                OnLineChanged(line);
            });
            {
                std::lock_guard<std::mutex> guard(linesLock);
                linesGeneration++;
                editCounter++;
                lines.insert(it, newLine);
            }
            ChangeBufferState(kBuffer_Changed);
        }

        void Insert(size_t idxPos, const std::u32string &text) {
            auto newLine = Line::Create(text);
            Insert(idxPos, newLine);
        }

        const std::vector<Line::Ref> &Lines() { return lines; }

        Line::Ref LineAt(size_t idxLine) {
            if (idxLine >= NumLines()) {
                return nullptr;
            }
            return lines[idxLine];
        }

        size_t NumLines() {
            return lines.size();
        }

        void DeleteLineAt(size_t idxLine) {
            auto line = LineAt(idxLine);
            line->Lock();
            {
                std::lock_guard<std::mutex> guard(linesLock);
                linesGeneration++;
                editCounter++;
                lines.erase(lines.begin() + idxLine);
            }
            OnLineRemoved(*line);
            line->Release();
            ChangeBufferState(kBuffer_Changed);
        }

        void CopyRegionToString(std::u32string &outText, const Point &start, const Point &end);

        void SetLanguage(LanguageBase::Ref newLanguage) {
            language = newLanguage;
            Reparse();
        }

        // Flatten the buffer to a regular char array with CRLN
        // nLines = 0, process as much data as possible..
        // returns the number of line..
        size_t Flatten(std::u32string &out, size_t idxFromLine, size_t nLines);
        bool HaveLanguage() { return language != nullptr; }
        LanguageBase &GetLanguage() { return *language; }

        bool CanEdit() override;
        void Reparse();
        Job::Ref ReparseRegion(size_t idxStartLine, size_t idxEndLine);
        const ParseMetrics &GetParseMetrics() {
            return parseMetrics;
        }

    public:
        // For unit testing...
        ParseState GetParseState() {
            return parseState;
        }

    protected:
        void OnLineChanged(const Line &line);
        bool DoSave(const std::filesystem::path &pathName, bool skipChangedCheck);
    private:
        enum class ParseJobType {
            kParseFull,
            kParseRegion,
            kWorkspaceNames,
        };

        class ParseJob : public Job {
        public:
            using Ref = std::shared_ptr<ParseJob>;
            // Need DTOR!!
            virtual ~ParseJob() = default;

            static Ref Create(ParseJobType jobType, size_t idxLineStart, size_t idxLineEnd) {
                // Can't use 'make_shared' here - since CTOR is private
                auto ptrJob = new TextBuffer::ParseJob(jobType, idxLineStart, idxLineEnd);
                return std::shared_ptr<TextBuffer::ParseJob>(ptrJob);
            }


        private:
            ParseJob(ParseJobType jType, size_t lStart, size_t lEnd) :
                    Job(),
                    jobType(jType),
                    idxLineStart(lStart),
                    idxLineEnd(lEnd) {

            }

        public:
            ParseJobType jobType = ParseJobType::kParseFull;
            size_t idxLineStart = {};
            size_t idxLineEnd = {};
        };

    private:
        void StartParseThread();
        void ParseThread();
        void ChangeParseState(ParseState newState);
        void ChangeParseState_NoLock(ParseState newState);
        ParseJob::Ref StartParseJob(ParseJobType jobType, size_t idxLineStart = 0, size_t idxLineEnd = 0);
        void ExecuteParseJob(const ParseJob::Ref &job);
        void ExecuteFullParse();
        size_t ExecuteRegionParse(size_t idxLineStart, size_t idxLineEnd);
        LangLineTokenizer ParserTokenizer();
        using LinesSnapshot = std::shared_ptr<const std::vector<Line::Ref>>;
        LinesSnapshot SnapshotLines();
        void ClearLines();
        bool ScanStructure(const std::vector<Line::Ref> &snapshot, size_t idxLineStart, size_t idxLineEnd, bool isFullScan);
        bool PrepareStructureScanner();
        void RecolourSemanticNames();
        void RecolourSemanticNames(const std::vector<Line::Ref> &snapshot);
        void TakeWorkspaceNames();
        bool RefreshWorkspaceNames();
        void NotifyStructureChanged();
        void PublishStructure();
        void NotifyLinesChanged();
        void PublishLineHashes();
        void ApplySemanticNames(Line &line);
        kLanguageTokenClass TokenClassOfName(const std::u32string &text, size_t idxName, const std::u32string &name);
        void OnLineRemoved(Line &line);
        void TakeCleanBaseline();
        void TakeDiskLines();
        bool CanMatchCleanBaseline(size_t numLines);
        bool MatchesCleanBaseline(const std::vector<uint64_t> &hashes);
        void MarkCleanIfUnedited(uint64_t editsAtSweep);
    private:
        volatile ParseState parseState = kState_None;

        Timer::Ref autoSaveTimer = nullptr;

        // Only the UI thread changes 'lines', and it does so under 'linesLock' - an insert/erase/growth moves every
        // Line::Ref. The parse thread never walks 'lines': it walks a copy of the Refs (SnapshotLines), each line
        // under its own lock. The copy is made again only after lines were added/removed ('linesGeneration'), so
        // typing within a line copies nothing. The UI thread reads 'lines' without the lock.
        std::vector<Line::Ref> lines;
        std::mutex linesLock;
        uint64_t linesGeneration = 0;           // bumped under 'linesLock' by every add/insert/erase/clear
        LinesSnapshot linesSnapshot = nullptr;  // the copy, guarded by 'linesLock'
        uint64_t snapshotGeneration = 0;        // the 'linesGeneration' the copy was made at

        // Language parsing variables
        LanguageBase::Ref language = nullptr;
        std::thread *reparseThread = nullptr;

        // Semantic highlighting (docs/code-index.md §10.1) - the structure pass over the lines the highlighter
        // parsed, used by the parse (thread) only
        StructureScanner::Ptr structureScanner = nullptr;
        const LanguageBase *structureScannerLanguage = nullptr;     // the language 'structureScanner' was made for
        SemanticNames semanticNames;
        WorkspaceNames::Ref workspaceNames = nullptr;       // the file's own names go first
        LibraryNames::Ref libraryNames = nullptr;           // the file's and the workspace's go first
        bool isSyntaxColoured = false;                      // a language with a structure scanner - set by each parse
        bool isRecolourPending = false;     // the names changed - the lines outside the edit wait for a pause
        bool isStructurePending = false;    // the lines changed - the structure handler waits for a pause
        std::chrono::steady_clock::time_point timeStructureChanged = {};
        std::mutex structureHandlerLock;
        StructureHandler structureHandler = nullptr;
        std::atomic<bool> isLineHashesPending = false;
        std::chrono::steady_clock::time_point timeLinesChanged = {};
        std::mutex lineHashesLock;
        LineHashesHandler lineHashesHandler = nullptr;
        // Back to clean after an undo (or retyping what was there): the line hashes as last loaded/saved, compared
        // by the hash sweep after a pause in editing. 'editCounter' counts edits (a line's text, lines added or
        // removed) - the UI thread only takes a "clean" answer when no edit came after the sweep started.
        std::atomic<uint64_t> editCounter = 0;
        std::mutex cleanBaselineLock;
        std::vector<uint64_t> cleanBaseline;
        // The file's lines that end in white space, as hashes (TextToSave) - taken on load, save and reload (UI thread)
        std::unordered_set<size_t> diskLinesWithTrailing;
        // The file's lines as hashes - taken on load, save, reload and merge (UI thread)
        std::vector<uint64_t> diskLineHashes;
        bool hasCleanBaseline = false;
        TextEncoding::kEncoding cleanBaselineEncoding = TextEncoding::kEncoding::kUTF8;
        std::atomic<TextEncoding::kEncoding> encoding = TextEncoding::kEncoding::kUTF8;
        // A convert is a change even when the text comes back to the baseline (as the encoding is)
        uint32_t lineEndingsGeneration = 0;
        uint32_t cleanBaselineLineEndings = 0;
        LineEndingCounts lineEndingCounts = {};
        bool hasFinalNewline = true;
        bool isMixedLineEndingsKept = false;
        WorkspaceNamesSource workspaceNamesSource = nullptr;
        std::chrono::steady_clock::time_point timeNamesChanged = {};
        // What deleted lines declared - deleted on the UI thread, taken out of 'semanticNames' by the next scan
        std::mutex removedDeclarationsLock;
        std::vector<SemanticDeclaration> removedDeclarations;
        std::mutex parseThreadLock;

        std::binary_semaphore parseQueueEvent;
        SafeQueue<ParseJob::Ref> parseQueue;

        bool bQuitReparse = false;

        gnilk::ILogger *logger = nullptr;
    };
}


#endif //EDITOR_TEXTBUFFER_H
