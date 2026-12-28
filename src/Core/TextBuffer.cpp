//
// Created by gnilk on 15.02.23.
//

#include "logger.h"
#include "TextBuffer.h"
#include "Runloop.h"
#include "fmt/format.h"
#include "Core/Config/Config.h"
#include "Core/Editor.h"
#include <thread>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <algorithm>
#include <sstream>
#include <cstring>
#include <cstdint>
#include "DurationTimer.h"
#include "Core/CompileTimeConfig.h"
#include "Core/StrUtil.h"
#include "Core/Platform.h"

using namespace gedit;

// The lines outside an edit get changed names after a pause (the parse thread's idle tick)
static const auto RECOLOUR_DELAY = std::chrono::milliseconds(300);

// What 'trailing white space' is for a save (hitlist #83): blanks and tabs - the rest of strutil::rtrim's set can't be in
// a line ('\n') or is kept as text
static bool IsTrailingBlank(char32_t ch) {
    return (ch == U' ') || (ch == U'\t') || (ch == U'\v') || (ch == U'\f');
}

TextBuffer::TextBuffer() : parseQueueEvent(0) {
}

TextBuffer::Ref TextBuffer::CreateEmptyBuffer() {
    auto buffer = std::make_shared<TextBuffer>();
    buffer->logger = gnilk::Logger::GetLogger("TextBuffer");
    buffer->AddLineUTF8("");
    buffer->bufferState = kBuffer_Empty;
    buffer->SetLanguage(Editor::Instance().GetDefaultLanguage());
    return buffer;
}

TextBuffer::Ref TextBuffer::CreateFileReferenceBuffer() {
    auto buffer = CreateEmptyBuffer();
    buffer->bufferState = kBuffer_FileRef;
    return buffer;
}

TextBuffer::Ref TextBuffer::CreateBufferFromFile(const std::filesystem::path &fromPath) {
    auto buffer = CreateFileReferenceBuffer();
    if (!buffer->Load(fromPath)) {
        return nullptr;
    }
    return buffer;
}

TextBuffer::Ref TextBuffer::CreateReadOnlyFromText(std::string_view text) {
    auto buffer = CreateEmptyBuffer();
    std::vector<std::u32string> lines;
    SplitLines(text, lines);
    buffer->ClearLines();
    for (auto &line : lines) {
        buffer->AddLine(line);
    }
    if (buffer->NumLines() == 0) {
        buffer->AddLineUTF8("");
    }
    buffer->ChangeBufferState(kBuffer_Loaded);
    buffer->TakeCleanBaseline();
    buffer->SetReadOnly(true);
    return buffer;
}

TextBuffer::~TextBuffer() {
    // Close the debugging thread if it is running...
    if (reparseThread != nullptr) {
        bQuitReparse = true;
        // Timeout????
        while(GetParseState() != kState_None) {
            std::this_thread::yield();
        }
        reparseThread->join();
    }
}


void TextBuffer::Reparse() {
    // No language, don't do this...
    if (language == nullptr) {
        return ;
    }
    // When a workspace is opened, a lot of text-buffers are created 'passively' and are not loaded until activiated
    if(IsEmpty()) {
        return;
    }

    auto useThreads = Config::Instance()["main"].GetBool("threaded_syntaxparser", false);

    if (!useThreads) {
        ExecuteFullParse();
        return;
    }

    if (reparseThread == nullptr) {
        StartParseThread();
    }

    // Don't queue up full-parse job's unless we are idle
    // On large files this will literally never end and the queue will just fill up...
    if (GetParseState() == kState_Idle) {
        auto job = StartParseJob(ParseJobType::kParseFull);
        job->WaitComplete();
        Editor::Instance().TriggerUIRedraw();
    }
}

Job::Ref TextBuffer::ReparseRegion(size_t idxStartLine, size_t idxEndLine) {
    // No language, don't do this...
    if (language == nullptr) {
        return nullptr;
    }
    // When a workspace is opened, a lot of text-buffers are created 'passively' and are not loaded until activated
    if(IsEmpty()) {
        return nullptr;
    }

    auto useThreads = Config::Instance()["main"].GetBool("threaded_syntaxparser", false);

    if (!useThreads) {
        ExecuteRegionParse(idxStartLine, idxEndLine);
        return nullptr;
    }
    if (reparseThread == nullptr) {
        StartParseThread();
    }
    // Cut this at the end...
    if (idxEndLine > (lines.size()-1)) {
        idxEndLine = lines.size();
    }
    auto job = StartParseJob(ParseJobType::kParseRegion, idxStartLine, idxEndLine);
    return std::static_pointer_cast<Job>(job);
}

// The buffer outlives a close (its Document stays on the workspace node and is reused on reopen), so it
// goes back to 'references a file': a reopen loads it from disk again - unsaved edits are dropped.
void TextBuffer::Close() {
    // A pending autosave must not fire for a closed buffer
    if (autoSaveTimer != nullptr) {
        autoSaveTimer->Stop();
        autoSaveTimer = nullptr;    // joins the timer thread
    }
    if (reparseThread != nullptr) {
        bQuitReparse = true;
        parseQueueEvent.release();
        reparseThread->join();
        reparseThread = nullptr;
    }
    {
        std::lock_guard<std::mutex> guard(linesLock);
        linesSnapshot = nullptr;
    }
    // Independent of the parse thread - without one (single-threaded parser, an empty file, no language)
    // the state used to stay 'loaded' and the reopen refused to load.
    if ((bufferState == kBuffer_Changed) || (bufferState == kBuffer_Loaded)) {
        ChangeBufferState(BufferState::kBuffer_FileRef);
    }
}

bool TextBuffer::CanEdit() {
    // No reparse thread => we can always edit - single threaded mode...
    if (reparseThread == nullptr) return true;
    if (GetParseState() == kState_Idle) return true;
    if (isReadOnly == false) return true;
    return false;
}

TextBuffer::ParseJob::Ref TextBuffer::StartParseJob(TextBuffer::ParseJobType jobType, size_t idxLineStart, size_t idxLineEnd) {
    auto job = ParseJob::Create(jobType, idxLineStart, idxLineEnd);
    job->Begin();
    parseQueue.push(job);
    return job;
}

void TextBuffer::ChangeParseState(ParseState newState) {
//    static unordered_map<ParseState, std::string> stateToString = {
//            {kState_None, "None"},
//            {kState_Idle, "Idle"},
//            {kState_Start, "Start"},
//            {kState_Parsing, "Parsing"}
//    };
//    logger->Debug("ChangeParseState %s -> %s",
//                  stateToString[GetParseState()].c_str(),
//                  stateToString[newState].c_str());

    parseThreadLock.lock();
    parseState = newState;
    parseThreadLock.unlock();
}

void TextBuffer::ChangeParseState_NoLock(gedit::TextBuffer::ParseState newState) {
//    static unordered_map<ParseState, std::string> stateToString = {
//            {kState_None, "None"},
//            {kState_Idle, "Idle"},
//            {kState_Start, "Start"},
//            {kState_Parsing, "Parsing"}
//    };
//    logger->Debug("ChangeParseState %s -> %s",
//                  stateToString[GetParseState()].c_str(),
//                  stateToString[newState].c_str());

    parseState = newState;
}


void TextBuffer::StartParseThread() {
    // Do not start twice...
    if (reparseThread != nullptr) {
        return;
    }

    // Ensure we are in the 'none' state
    bQuitReparse = false;
    parseState = kState_None;
    reparseThread = new std::thread([this]() {
        ParseThread();
    });
    // Wait until the thread has become idle
    while(GetParseState() != kState_Idle) {
        std::this_thread::yield();
    }
}


void TextBuffer::ParseThread() {
    Platform::SetThreadName("TBufParse");

    ChangeParseState(kState_Idle);
    while(!bQuitReparse) {
        if (!parseQueue.wait(GEDIT_DEFAULT_POLL_TMO_MS)) {
            // Idle - a pause in editing
            if (isRecolourPending && ((std::chrono::steady_clock::now() - timeNamesChanged) >= RECOLOUR_DELAY)) {
                RecolourSemanticNames();
                Editor::Instance().TriggerUIRedraw();
            }
            if (isStructurePending && ((std::chrono::steady_clock::now() - timeStructureChanged) >= RECOLOUR_DELAY)) {
                PublishStructure();
            }
            if (isLineHashesPending && ((std::chrono::steady_clock::now() - timeLinesChanged) >= RECOLOUR_DELAY)) {
                PublishLineHashes();
                Editor::Instance().TriggerUIRedraw();
            }
            TakeWorkspaceNames();
            continue;
        }
        auto jobItem = parseQueue.pop();
        if (!jobItem.has_value()) {
            break;
        }
        auto job = *jobItem;
        ChangeParseState(kState_Parsing);
        DurationTimer durationTimer;
        ExecuteParseJob(job);
        revision++;
        auto duration = durationTimer.Sample();
        logger->Debug("ParseThread, job completed. Duration=%ld ms, Type=%s", duration.count(),
                      (job->jobType == ParseJobType::kParseFull) ? "Full" : "Region");

        // Idle before the waiter hears it's done: Reparse queues only when idle, so the next request from a waiter
        // that returned while this still said 'parsing' was dropped
        ChangeParseState(kState_Idle);
        job->NotifyComplete();
        Editor::Instance().TriggerUIRedraw();
    }
    ChangeParseState(kState_None);
}

void TextBuffer::ExecuteParseJob(const ParseJob::Ref &job) {
    if (job->jobType == ParseJobType::kParseFull) {
        ExecuteFullParse();
    } else if (job->jobType == ParseJobType::kParseRegion) {
        ExecuteRegionParse(job->idxLineStart, job->idxLineEnd);
    } else if (job->jobType == ParseJobType::kWorkspaceNames) {
        TakeWorkspaceNames();
    }
}

void TextBuffer::ExecuteFullParse() {
    // Every line is about to be coloured - nothing to recolour for a new answer
    RefreshWorkspaceNames();
    auto snapshotRef = SnapshotLines();
    auto &snapshot = *snapshotRef;
    auto tokenizer = ParserTokenizer();
    tokenizer.ParseLines(snapshot);
    // The names were applied while parsing - new names only need the colours redone, no lexing
    if (ScanStructure(snapshot, 0, snapshot.size(), true)) {
        RecolourSemanticNames(snapshot);
    }
    NotifyStructureChanged();
    NotifyLinesChanged();
    parseMetrics.total += 1;
    parseMetrics.full += 1;
}

size_t TextBuffer::ExecuteRegionParse(size_t idxLineStart, size_t idxLineEnd) {
    // The job's line numbers were taken when it was queued - lines may have gone since
    auto snapshotRef = SnapshotLines();
    auto &snapshot = *snapshotRef;
    if (snapshot.empty()) {
        return 0;
    }
    idxLineStart = std::min(idxLineStart, snapshot.size() - 1);
    idxLineEnd = std::min(idxLineEnd, snapshot.size());
    auto tokenizer = ParserTokenizer();
    auto result = tokenizer.ParseRegion(snapshot, idxLineStart, idxLineEnd);
    if (result != 0) {
        logger->Error("ParseRegion, tokenizer didn't reach complete, result=%zu", result);
        // perhaps issue a full/complete Reparse here??
    }
    // The edited lines got the names while parsing; a declared/removed name changes lines elsewhere too
    if (ScanStructure(snapshot, idxLineStart, idxLineEnd, false)) {
        if (reparseThread != nullptr) {
            isRecolourPending = true;
            timeNamesChanged = std::chrono::steady_clock::now();
        } else {
            RecolourSemanticNames(snapshot);
        }
    }
    NotifyStructureChanged();
    NotifyLinesChanged();
    parseMetrics.total += 1;
    parseMetrics.region += 1;
    return result;
}

// The parse thread's view of the lines: the Refs keep each line alive, so a line deleted meanwhile is only
// coloured for nothing; a line inserted meanwhile comes with its own region parse. Copied again only when lines
// were added or removed since the last copy - the old copy is let go outside the lock, on the caller's thread.
TextBuffer::LinesSnapshot TextBuffer::SnapshotLines() {
    LinesSnapshot previous = nullptr;
    LinesSnapshot current = nullptr;
    {
        std::lock_guard<std::mutex> guard(linesLock);
        if ((linesSnapshot == nullptr) || (snapshotGeneration != linesGeneration)) {
            previous = std::move(linesSnapshot);
            linesSnapshot = std::make_shared<const std::vector<Line::Ref>>(lines);
            snapshotGeneration = linesGeneration;
        }
        current = linesSnapshot;
    }
    return current;
}

void TextBuffer::ClearLines() {
    std::lock_guard<std::mutex> guard(linesLock);
    linesGeneration++;
    editCounter++;
    lines.clear();
}

// Any edit moves the lines below it, so any parse counts as a change. Waits for a pause - one walk over the
// lines per pause, whatever was typed before it.
void TextBuffer::NotifyStructureChanged() {
    if (structureScanner == nullptr) {
        return;
    }
    isStructurePending = true;
    timeStructureChanged = std::chrono::steady_clock::now();
    if (reparseThread == nullptr) {
        PublishStructure();
    }
}

void TextBuffer::SetStructureHandler(StructureHandler newHandler) {
    std::lock_guard<std::mutex> guard(structureHandlerLock);
    structureHandler = std::move(newHandler);
}

// Every parse follows an edit (or a load). Like the structure, waits for a pause: one walk over the lines per pause.
void TextBuffer::NotifyLinesChanged() {
    timeLinesChanged = std::chrono::steady_clock::now();
    isLineHashesPending = true;
    if (reparseThread == nullptr) {
        PublishLineHashes();
    }
}

void TextBuffer::SetLineHashesHandler(LineHashesHandler newHandler) {
    std::lock_guard<std::mutex> guard(lineHashesLock);
    lineHashesHandler = std::move(newHandler);
}

// At the next idle tick: the pause is already there
void TextBuffer::RequestLineHashes() {
    timeLinesChanged = std::chrono::steady_clock::now() - RECOLOUR_DELAY;
    isLineHashesPending = true;
    if (reparseThread == nullptr) {
        PublishLineHashes();
    }
}

// A line's hash is kept until it changes, so this hashes only what was edited. The same sweep tells whether the
// lines are back to what was loaded/saved (an undo); the handler (the gutter's change marks) is optional.
void TextBuffer::PublishLineHashes() {
    std::lock_guard<std::mutex> guard(lineHashesLock);
    isLineHashesPending = false;
    // Read before the lines: an edit after this point makes the answer stale, and the UI thread drops it
    uint64_t editsAtSweep = editCounter;
    auto snapshotRef = SnapshotLines();
    auto &snapshot = *snapshotRef;
    bool canBeClean = CanMatchCleanBaseline(snapshot.size());
    if ((lineHashesHandler == nullptr) && !canBeClean) {
        return;
    }
    std::vector<uint64_t> hashes;
    hashes.reserve(snapshot.size());
    for (auto &line : snapshot) {
        line->Lock();
        hashes.push_back(line->ContentHashLocked());
        line->Release();
    }
    if (canBeClean && MatchesCleanBaseline(hashes)) {
        if (reparseThread == nullptr) {
            MarkCleanIfUnedited(editsAtSweep);
        } else {
            // The buffer state belongs to the UI thread
            std::weak_ptr<TextBuffer> weakBuffer = weak_from_this();
            Runloop::PostMessage(0x00, [weakBuffer, editsAtSweep](uint32_t) {
                if (auto buffer = weakBuffer.lock()) {
                    buffer->MarkCleanIfUnedited(editsAtSweep);
                }
            });
        }
    }
    if (lineHashesHandler != nullptr) {
        lineHashesHandler(hashes);
    }
}

// What the file holds now - loaded, saved, or put there by a reload (UI thread)
void TextBuffer::TakeCleanBaseline() {
    std::vector<uint64_t> hashes;
    hashes.reserve(lines.size());
    for (auto &line : lines) {
        line->Lock();
        hashes.push_back(line->ContentHashLocked());
        line->Release();
    }
    std::lock_guard<std::mutex> guard(cleanBaselineLock);
    cleanBaseline = std::move(hashes);
    cleanBaselineEncoding = encoding;
    cleanBaselineLineEndings = lineEndingsGeneration;
    hasCleanBaseline = true;
}

// Cheap: no baseline (never loaded from a file) or another line count can't be clean - no need to hash
bool TextBuffer::CanMatchCleanBaseline(size_t numLines) {
    std::lock_guard<std::mutex> guard(cleanBaselineLock);
    return hasCleanBaseline && (cleanBaseline.size() == numLines) && (cleanBaselineEncoding == encoding)
           && (cleanBaselineLineEndings == lineEndingsGeneration);
}

bool TextBuffer::MatchesCleanBaseline(const std::vector<uint64_t> &hashes) {
    std::lock_guard<std::mutex> guard(cleanBaselineLock);
    return hasCleanBaseline && (cleanBaselineEncoding == encoding) && (cleanBaselineLineEndings == lineEndingsGeneration)
           && (hashes == cleanBaseline);
}

// UI thread: the sweep found the lines as last loaded/saved. Taken only when nothing was edited since it started.
void TextBuffer::MarkCleanIfUnedited(uint64_t editsAtSweep) {
    if ((bufferState != kBuffer_Changed) || (editCounter != editsAtSweep)) {
        return;
    }
    // Nothing to save - a pending autosave would write the same text
    if (autoSaveTimer != nullptr) {
        autoSaveTimer->Stop();
        autoSaveTimer = nullptr;
    }
    ChangeBufferState(kBuffer_Loaded);
    Editor::Instance().TriggerUIRedraw();
}

// A buffer is parsed before it is opened, so the job is what keeps it from showing plain until the next tick
void TextBuffer::SetWorkspaceNamesSource(WorkspaceNamesSource newSource) {
    bool hasSource = newSource != nullptr;
    {
        std::lock_guard<std::mutex> guard(structureHandlerLock);
        workspaceNamesSource = std::move(newSource);
    }
    if (!hasSource) {
        return;
    }
    if (reparseThread != nullptr) {
        StartParseJob(ParseJobType::kWorkspaceNames);
    } else {
        TakeWorkspaceNames();
    }
}

// With no handler the change stays pending, so a buffer that finished parsing before it was opened publishes
void TextBuffer::PublishStructure() {
    std::lock_guard<std::mutex> guard(structureHandlerLock);
    if (structureHandler == nullptr) {
        return;
    }
    isStructurePending = false;
    structureHandler(CollectStructure());
}

FileStructure TextBuffer::CollectStructure() {
    auto snapshotRef = SnapshotLines();
    auto &snapshot = *snapshotRef;
    FileStructure fileStructure;
    fileStructure.numLines = snapshot.size();
    for (size_t idxLine = 0; idxLine < snapshot.size(); idxLine++) {
        auto &line = snapshot[idxLine];
        line->Lock();
        auto structure = line->GetStructure();
        if (structure != nullptr) {
            for (auto &symbol : structure->symbols) {
                auto &collected = fileStructure.symbols.emplace_back(symbol);
                collected.line = (uint32_t)idxLine;
                collected.beginLine = (uint32_t)idxLine;
                collected.endLine = (uint32_t)idxLine;
                collected.idxParent = -1;
            }
            for (auto &edge : structure->edges) {
                fileStructure.edges.emplace_back(edge).line = (uint32_t)idxLine;
            }
        }
        line->Release();
    }
    return fileStructure;
}

// A copy of the language's tokenizer whose per-line hook also applies the semantic names - after the
// language's own post-process, so the language layer never sees the index
LangLineTokenizer TextBuffer::ParserTokenizer() {
    isSyntaxColoured = PrepareStructureScanner();
    libraryNames = Editor::Instance().GetLibraryNames();
    auto tokenizer = language->Tokenizer();
    auto postProcessLanguage = language.get();
    tokenizer.SetPostLineCallback([this, postProcessLanguage](const Line::Ref &line) {
        postProcessLanguage->OnPostProcessParsedLine(line);
        ApplySemanticNames(*line);
    });
    return tokenizer;
}

//
// The structure pass over the tokens the highlighter left on the lines (no text copy, no lexing). A region
// scan works like the highlighter's: it resumes at the closest line at or before the edit that starts between
// statements (the state stored on the line), and runs past the edit until a line starts in the same state as
// before - the rest of the file is unchanged. Each scanned line's declarations replace the ones it had in the
// counted name table. Returns true when a name's meaning changed.
//
bool TextBuffer::ScanStructure(const std::vector<Line::Ref> &snapshot, size_t idxLineStart, size_t idxLineEnd, bool isFullScan) {
    if (!PrepareStructureScanner() || snapshot.empty()) {
        bool isChanged = !semanticNames.IsEmpty();
        semanticNames.Clear();
        return isChanged;
    }
    std::vector<SemanticDeclaration> removed;
    {
        std::lock_guard<std::mutex> guard(removedDeclarationsLock);
        removed.swap(removedDeclarations);
    }

    size_t idxStart = 0;
    StructureScanState::Ref resumeState = nullptr;
    if (!isFullScan) {
        idxStart = std::min(idxLineStart, snapshot.size() - 1);
        for (; idxStart > 0; idxStart--) {
            auto &structure = snapshot[idxStart]->GetStructure();
            if ((structure != nullptr) && (structure->stateAtStart != nullptr)) {
                resumeState = structure->stateAtStart;
                break;
            }
        }
    }

    auto maxRegionLines = (size_t)Config::Instance()["languages"].GetInt("regionMaxLines", 1000);
    std::vector<Line::Ref> scannedLines;
    std::vector<LineStructure::Ref> scannedStructures;
    structureScanner->Begin(resumeState);
    for (auto idxLine = idxStart; idxLine < snapshot.size(); idxLine++) {
        auto &line = snapshot[idxLine];
        auto stateAtStart = structureScanner->StateAtLineStart();
        auto structure = line->GetStructure();
        bool isPastEdit = !isFullScan && (idxLine >= idxLineEnd) && (idxLine > idxStart);
        if (isPastEdit) {
            bool isConverged = (stateAtStart != nullptr) && (structure != nullptr) && (structure->stateAtStart != nullptr) &&
                               stateAtStart->Equals(*structure->stateAtStart);
            if (isConverged || (scannedLines.size() >= maxRegionLines)) {
                break;
            }
        }
        line->Lock();
        if (structure == nullptr) {
            structure = std::make_shared<LineStructure>();
            line->SetStructure(structure);
        }
        structure->stateAtStart = stateAtStart;
        structureScanner->ScanLine(*line, (uint32_t)idxLine);
        line->Release();
        scannedLines.push_back(line);
        scannedStructures.push_back(structure);
    }
    auto fileStructure = structureScanner->End();

    // The declarations by line (a declaration is on the line of its name)
    std::vector<std::vector<SemanticDeclaration>> declarations(scannedLines.size());
    std::vector<std::vector<CodeSymbol>> symbols(scannedLines.size());
    std::vector<std::vector<CodeEdge>> edges(scannedLines.size());
    for (auto &symbol : fileStructure.symbols) {
        if ((symbol.line < idxStart) || (symbol.line >= idxStart + scannedLines.size())) {
            continue;
        }
        symbols[symbol.line - idxStart].push_back(symbol);
        auto declaration = SemanticNames::DeclarationFor(symbol);
        if (declaration.has_value()) {
            declarations[symbol.line - idxStart].push_back(std::move(*declaration));
        }
    }
    for (auto &edge : fileStructure.edges) {
        if ((edge.line < idxStart) || (edge.line >= idxStart + scannedLines.size())) {
            continue;
        }
        edges[edge.line - idxStart].push_back(edge);
        auto declaration = SemanticNames::DeclarationFor(edge);
        if (declaration.has_value()) {
            declarations[edge.line - idxStart].push_back(std::move(*declaration));
        }
    }

    bool wasEmpty = semanticNames.IsEmpty();
    if (isFullScan) {
        semanticNames.Clear();
    }
    // The names this scan touches, and what they meant before
    std::vector<std::u32string> touchedNames;
    if (!isFullScan) {
        for (auto &declaration : removed) {
            touchedNames.push_back(declaration.name);
        }
        for (size_t i = 0; i < scannedLines.size(); i++) {
            auto &previous = scannedStructures[i]->declarations;
            if (previous == declarations[i]) {
                continue;
            }
            for (auto &declaration : previous) {
                touchedNames.push_back(declaration.name);
            }
            for (auto &declaration : declarations[i]) {
                touchedNames.push_back(declaration.name);
            }
        }
    }
    std::vector<kLanguageTokenClass> meaningsBefore;
    for (auto &name : touchedNames) {
        meaningsBefore.push_back(semanticNames.Lookup(name));
    }

    for (auto &declaration : removed) {
        semanticNames.Remove(declaration);
    }
    for (size_t i = 0; i < scannedLines.size(); i++) {
        auto &line = scannedLines[i];
        line->Lock();
        // A line deleted meanwhile took its (counted) declarations along - see OnLineRemoved
        if (line->GetStructure() == scannedStructures[i]) {
            auto &previous = scannedStructures[i]->declarations;
            if (!isFullScan) {
                for (auto &declaration : previous) {
                    semanticNames.Remove(declaration);
                }
            }
            previous = std::move(declarations[i]);
            for (auto &declaration : previous) {
                semanticNames.Add(declaration);
            }
            scannedStructures[i]->symbols = std::move(symbols[i]);
            scannedStructures[i]->edges = std::move(edges[i]);
        }
        line->Release();
    }

    if (isFullScan) {
        return !wasEmpty || !semanticNames.IsEmpty();
    }
    for (size_t i = 0; i < touchedNames.size(); i++) {
        if (semanticNames.Lookup(touchedNames[i]) != meaningsBefore[i]) {
            return true;
        }
    }
    return false;
}

bool TextBuffer::PrepareStructureScanner() {
    if (structureScannerLanguage != language.get()) {
        structureScanner = StructureScanner::CreateForLanguage(*language);
        structureScannerLanguage = language.get();
    }
    return (structureScanner != nullptr) && language->GetBool("semantic_highlighting", true);
}

// The token lists get the current names - no lexing
void TextBuffer::RecolourSemanticNames() {
    RecolourSemanticNames(*SnapshotLines());
}

void TextBuffer::RecolourSemanticNames(const std::vector<Line::Ref> &snapshot) {
    revision++;
    isRecolourPending = false;
    for (auto &line : snapshot) {
        line->Lock();
        ApplySemanticNames(*line);
        line->Release();
    }
}

void TextBuffer::TakeWorkspaceNames() {
    if (RefreshWorkspaceNames()) {
        RecolourSemanticNames();
        Editor::Instance().TriggerUIRedraw();
    }
}

// True when the lines need recolouring
bool TextBuffer::RefreshWorkspaceNames() {
    WorkspaceNames::Ref current = workspaceNames;
    if ((language == nullptr) || !PrepareStructureScanner()) {
        current = nullptr;
    } else {
        std::lock_guard<std::mutex> guard(structureHandlerLock);
        auto answer = (workspaceNamesSource != nullptr) ? workspaceNamesSource() : nullptr;
        if (answer != nullptr) {
            current = std::move(answer);
        }
    }
    bool isChanged = current != workspaceNames;
    workspaceNames = std::move(current);
    return isChanged;
}

static bool IsIdentifierChar(char32_t ch) {
    return ((ch >= U'a') && (ch <= U'z')) || ((ch >= U'A') && (ch <= U'Z')) || ((ch >= U'0') && (ch <= U'9')) || (ch == U'_');
}

// With the line locked: each 'regular' (or earlier semantic) identifier gets the class the names give it
void TextBuffer::ApplySemanticNames(Line &line) {
    auto &text = line.Buffer();
    for (auto &attrib : line.Attributes()) {
        bool isSemantic = SemanticNames::IsSemanticClass(attrib.tokenClass);
        if (isSemantic && (language != nullptr) && language->IsSyntaxSemanticClass(attrib.tokenClass)) {
            continue;   // the language's own syntax says so (CMake's commands), not a name lookup
        }
        if (!isSemantic && ((attrib.tokenClass != kLanguageTokenClass::kRegular) || (semanticNames.IsEmpty() && (workspaceNames == nullptr) && !isSyntaxColoured))) {
            continue;
        }
        auto idxStart = static_cast<size_t>(attrib.idxOrigString);
        auto idxEnd = idxStart;
        while ((idxEnd < text.size()) && IsIdentifierChar(text[idxEnd])) {
            idxEnd++;
        }
        auto tokenClass = kLanguageTokenClass::kRegular;
        if (idxEnd > idxStart) {
            tokenClass = TokenClassOfName(text, idxStart, text.substr(idxStart, idxEnd - idxStart));
        }
        if (tokenClass == attrib.tokenClass) {
            continue;
        }
        auto [fgColor, bgColor] = Editor::Instance().ColorFromLanguageToken(tokenClass);
        attrib.tokenClass = tokenClass;
        attrib.foregroundColor = fgColor;
        attrib.backgroundColor = bgColor;
        attrib.textAttributes = Editor::Instance().FontStyleFromLanguageToken(tokenClass);
    }
}

// The syntax goes first: it can't be wrong about 'a.size()' or 'std::size', a name can. Then the file's own meaning -
// also when that is 'no single meaning' - the workspace's and last the libraries'.
kLanguageTokenClass TextBuffer::TokenClassOfName(const std::u32string &text, size_t idxName, const std::u32string &name) {
    if (isSyntaxColoured) {
        auto fromSyntax = WorkspaceNames::ClassFromSyntax(text, idxName, idxName + name.size());
        if (fromSyntax != kLanguageTokenClass::kRegular) {
            return fromSyntax;
        }
        if (LibraryNames::IsQualifiedStd(text, idxName)) {
            return libraryNames->LookupQualified(text, idxName, name);
        }
    }
    if (semanticNames.Contains(name)) {
        return semanticNames.Lookup(name);
    }
    if ((workspaceNames != nullptr) && workspaceNames->Contains(name)) {
        return workspaceNames->LookupAt(text, idxName, name);
    }
    return isSyntaxColoured ? libraryNames->LookupBare(text, idxName, name, semanticNames) : kLanguageTokenClass::kRegular;
}

// With the line locked (DeleteLineAt, UI thread): what it declared leaves the names at the next scan
void TextBuffer::OnLineRemoved(Line &line) {
    auto structure = line.GetStructure();
    if (structure == nullptr) {
        return;
    }
    line.SetStructure(nullptr);
    if (structure->declarations.empty()) {
        return;
    }
    std::lock_guard<std::mutex> guard(removedDeclarationsLock);
    removedDeclarations.insert(removedDeclarations.end(), structure->declarations.begin(), structure->declarations.end());
}

void TextBuffer::CopyRegionToString(std::u32string &outText, const Point &start, const Point &end) {
    for (int idxLine=start.y;idxLine<end.y;idxLine++) {
        outText += lines[idxLine]->Buffer();
        outText += U"\n";
    }
}

bool TextBuffer::Load(const std::filesystem::path &pathName) {
    if (!std::filesystem::exists(pathName)) {
        logger->Error("Can't load, file doesn't exists");
        return false;
    }
    if (!std::filesystem::is_regular_file(pathName)) {
        logger->Error("Can't load, not regular file");
        return false;
    }

    if (bufferState != kBuffer_FileRef) {
        return false;
    }

    std::vector<std::u32string> fileLines;
    TextEncoding::kEncoding fileEncoding = TextEncoding::kEncoding::kUTF8;
    FileLineEndings fileEndings;
    if (!ReadLines(pathName, fileLines, &fileEncoding, &fileEndings)) {
        return false;
    }
    encoding = fileEncoding;
    // Clear out any lines before loading - the CTOR add's an empty line (so we can edit directly)
    ClearLines();
    for (auto &text : fileLines) {
        AddLine(text);
    }
    SetFileLineEndings(fileEndings);
    // Change state, do this before UpdateLang - since lang checks if loaded before allowing parse to happen
    ChangeBufferState(kBuffer_Loaded);
    TakeCleanBaseline();
    TakeDiskLines();
//    UpdateLanguageParserFromFilename();
    return true;
}

// The lines as Load gives them - so a reload compares like with like. A line longer than GEDIT_MAX_LINE_LENGTH is split.
// An empty file is one empty line.
// As ReadLines: a line per '\n', converted, trailing white space kept; no line after a last '\n'; at least one line
// A line as the editor holds it: the '\r' dropped, longer than GEDIT_MAX_LINE_LENGTH split
// 'isEnded': a '\n' came after the text - a '\r' before it makes the line a CRLF one (docs/windows-port.md §4.2); the last
// line without a newline has no ending of its own.
static void AppendLine(std::u32string_view text, bool isEnded, std::vector<std::u32string> &outLines,
                       gedit::TextBuffer::FileLineEndings *outEndings) {
    using gedit::kLineEnding;
    auto ending = kLineEnding::kDefault;
    if (isEnded) {
        ending = (!text.empty() && (text.back() == U'\r')) ? kLineEnding::kCRLF : kLineEnding::kLF;
    }
    // The line as written - trailing white space kept (a save writes it back as it was, hitlist #83); only the '\r' of
    // a CRLF (or an old Mac '\r') is the ending, not text
    if (!text.empty() && (text.back() == U'\r')) {
        text.remove_suffix(1);
    }
    const size_t maxLength = GEDIT_MAX_LINE_LENGTH - 1;
    do {
        auto length = std::min(maxLength, text.size());
        std::u32string line(text.substr(0, length));
        outLines.push_back(std::move(line));
        if (outEndings != nullptr) {
            outEndings->endings.push_back(ending);
        }
        text.remove_prefix(length);
    } while (!text.empty());
}

// Split at '\n' - a final '\n' ends the last line, it doesn't start one; an empty text is one empty line. Except in
// UTF-16 a '\n' byte is always a line break, so the bytes are split first and each line decoded on its own - no copy
// of the whole text in UTF-32.
static void DecodeLines(std::string_view bytes, gedit::TextEncoding::kEncoding encoding, std::vector<std::u32string> &outLines,
                        gedit::TextBuffer::FileLineEndings *outEndings = nullptr) {
    using kEncoding = gedit::TextEncoding::kEncoding;
    outLines.clear();
    // Ends with a newline unless the last line says otherwise; an empty file has none
    bool hasFinalNewline = false;
    if (outEndings != nullptr) {
        outEndings->endings.clear();
    }
    if ((encoding == kEncoding::kUTF16LE) || (encoding == kEncoding::kUTF16BE)) {
        auto text = gedit::TextEncoding::Decode(bytes, encoding);
        std::u32string_view rest = text;
        while (!rest.empty()) {
            auto idxEnd = rest.find(U'\n');
            bool isEnded = (idxEnd != std::u32string_view::npos);
            AppendLine(rest.substr(0, idxEnd), isEnded, outLines, outEndings);
            hasFinalNewline = isEnded;
            if (!isEnded) {
                break;
            }
            rest.remove_prefix(idxEnd + 1);
        }
    } else {
        // The mark only at the start - a later EF BB BF is text (a zero-width no-break space)
        auto mark = gedit::TextEncoding::ByteOrderMark(encoding);
        if (!mark.empty() && bytes.starts_with(mark)) {
            bytes.remove_prefix(mark.size());
        }
        auto lineEncoding = (encoding == kEncoding::kUTF8BOM) ? kEncoding::kUTF8 : encoding;
        while (!bytes.empty()) {
            auto idxEnd = bytes.find('\n');
            bool isEnded = (idxEnd != std::string_view::npos);
            AppendLine(gedit::TextEncoding::Decode(bytes.substr(0, idxEnd), lineEncoding), isEnded, outLines, outEndings);
            hasFinalNewline = isEnded;
            if (!isEnded) {
                break;
            }
            bytes.remove_prefix(idxEnd + 1);
        }
    }
    if (outLines.empty()) {
        outLines.emplace_back();
        if (outEndings != nullptr) {
            outEndings->endings.push_back(gedit::kLineEnding::kDefault);
        }
    }
    if (outEndings != nullptr) {
        outEndings->hasFinalNewline = hasFinalNewline;
    }
}

static gedit::TextEncoding::kEncoding EncodingFallback() {
    auto name = Config::Instance()["main"].GetStr("encoding_fallback", "cp1252");
    return gedit::TextEncoding::FromName(name).value_or(gedit::TextEncoding::kEncoding::kCP1252);
}

void TextBuffer::SplitLines(std::string_view text, std::vector<std::u32string> &outLines) {
    auto textEncoding = TextEncoding::Detect(text, EncodingFallback());
    DecodeLines(text, textEncoding, outLines);
}

bool TextBuffer::ReadLines(const std::filesystem::path &pathName, std::vector<std::u32string> &outLines,
                           TextEncoding::kEncoding *outEncoding, FileLineEndings *outEndings) {
    outLines.clear();
    // One read of the whole file - the encoding is a property of all of it, not of a line
    std::ifstream file(pathName, std::ios::binary | std::ios::ate);
    if (!file.is_open()) {
        return false;
    }
    std::string bytes((size_t)file.tellg(), '\0');
    file.seekg(0);
    if (!file.read(bytes.data(), (std::streamsize)bytes.size())) {
        return false;
    }
    auto fileEncoding = TextEncoding::Detect(bytes, EncodingFallback());
    DecodeLines(bytes, fileEncoding, outLines, outEndings);
    if (outEncoding != nullptr) {
        *outEncoding = fileEncoding;
    }
    return true;
}

void TextBuffer::SetEncoding(TextEncoding::kEncoding newEncoding) {
    if (newEncoding == encoding) {
        return;
    }
    encoding = newEncoding;
    editCounter++;
    ChangeBufferState(kBuffer_Changed);
}

void TextBuffer::SetFileLineEndings(const FileLineEndings &fileEndings) {
    lineEndingCounts = {};
    for (size_t idxLine = 0; idxLine < lines.size(); idxLine++) {
        auto ending = (idxLine < fileEndings.endings.size()) ? fileEndings.endings[idxLine] : kLineEnding::kDefault;
        lines[idxLine]->SetLineEnding(ending);
        lineEndingCounts.Add(ending);
    }
    hasFinalNewline = fileEndings.hasFinalNewline;
    isMixedLineEndingsKept = false;
}

kLineEnding TextBuffer::GetDominantLineEnding() const {
    return lineEndingCounts.Dominant(LineEndings::Preferred());
}

void TextBuffer::ConvertLineEndings(kLineEnding ending) {
    lineEndingCounts = {};
    for (auto &line : lines) {
        line->SetLineEnding(ending);
        lineEndingCounts.Add(ending);
    }
    lineEndingsGeneration++;
    editCounter++;
    ChangeBufferState(kBuffer_Changed);
}

void TextBuffer::MarkInSyncWithDisk(TextEncoding::kEncoding diskEncoding) {
    encoding = diskEncoding;
    ChangeBufferState(kBuffer_Loaded);
    TakeCleanBaseline();
    TakeDiskLines();
}

TextBuffer::kTrimTrailing TextBuffer::TrimTrailingPolicy() {
    auto policy = Config::Instance()["main"].GetStr("trim_trailing_whitespace", "edited");
    if (policy == "all") {
        return kTrimTrailing::kAll;
    }
    if (policy == "none") {
        return kTrimTrailing::kNone;
    }
    return kTrimTrailing::kEdited;
}

std::u32string_view TextBuffer::TextToSave(const std::u32string &text, kTrimTrailing policy,
                                           const std::unordered_set<size_t> &diskLines) {
    std::u32string_view view(text);
    if ((policy == kTrimTrailing::kNone) || view.empty() || !IsTrailingBlank(view.back())) {
        return view;
    }
    if ((policy == kTrimTrailing::kEdited) && diskLines.contains(std::hash<std::u32string_view>()(view))) {
        return view;
    }
    while (!view.empty() && IsTrailingBlank(view.back())) {
        view.remove_suffix(1);
    }
    return view;
}

// The file's lines that end in white space - after a load or a reload the lines are what the file holds
void TextBuffer::TakeDiskLines() {
    std::hash<std::u32string_view> hasher;
    diskLinesWithTrailing.clear();
    diskLineHashes.clear();
    diskLineHashes.reserve(lines.size());
    for (auto &line : lines) {
        line->Lock();
        auto &text = line->Buffer();
        if (!text.empty() && IsTrailingBlank(text.back())) {
            diskLinesWithTrailing.insert(hasher(std::u32string_view(text)));
        }
        diskLineHashes.push_back(line->ContentHashLocked());
        line->Release();
    }
}

void TextBuffer::TakeDiskText(const std::vector<std::u32string> &diskLines) {
    std::hash<std::u32string_view> hasher;
    diskLinesWithTrailing.clear();
    std::vector<uint64_t> hashes;
    hashes.reserve(diskLines.size());
    for (auto &text : diskLines) {
        if (!text.empty() && IsTrailingBlank(text.back())) {
            diskLinesWithTrailing.insert(hasher(std::u32string_view(text)));
        }
        hashes.push_back(Line::HashOf(text));
    }
    diskLineHashes = hashes;
    std::lock_guard<std::mutex> guard(cleanBaselineLock);
    cleanBaseline = std::move(hashes);
    cleanBaselineEncoding = encoding;
    cleanBaselineLineEndings = lineEndingsGeneration;
    hasCleanBaseline = true;
}

bool TextBuffer::Save(const std::filesystem::path &pathName) {
    return DoSave(pathName, false);
}
bool TextBuffer::SaveForce(const std::filesystem::path &pathName) {
    return DoSave(pathName, true);
}

bool TextBuffer::DoSave(const std::filesystem::path &pathName, bool skipChangeCheck) {

    // Check if we even have data!
    if ((bufferState == kBuffer_Empty) || (bufferState == kBuffer_FileRef)) {
        return false;
    }
    // No need to save unless changed
    if (!skipChangeCheck && (bufferState != kBuffer_Changed)) {
        return true;
    }

    // Encoded in full before the file is opened: a line the encoding can't hold leaves the file as it was
    auto saveEncoding = encoding.load();
    auto policy = Config::Instance()["main"].GetStr("convert_encoding", "keep");
    if ((policy == "auto") && !TextEncoding::IsUnicode(saveEncoding)) {
        saveEncoding = TextEncoding::kEncoding::kUTF8;
    }
    // Each line its own ending; a line an edit made (kDefault) the most lines' (docs/windows-port.md §4.2). A mixed file
    // is converted here only by 'main.mixed_line_endings: convert' - 'ask' is the save command's question, before this
    LineEndingCounts counts;
    for (auto &line : lines) {
        counts.Add(line->GetLineEnding());
    }
    auto preferred = LineEndings::Preferred();
    if (counts.IsMixed() && !isMixedLineEndingsKept && (LineEndings::MixedPolicy() == LineEndings::kMixedPolicy::kConvert)) {
        ConvertLineEndings(preferred);
        counts = lineEndingCounts;
    }
    auto dominant = counts.Dominant(preferred);

    std::string data(TextEncoding::ByteOrderMark(saveEncoding));
    auto trimPolicy = TrimTrailingPolicy();
    std::unordered_set<size_t> writtenWithTrailing;
    std::vector<uint64_t> writtenHashes;
    writtenHashes.reserve(lines.size());
    std::hash<std::u32string_view> hasher;
    for (size_t idxLine = 0; idxLine < lines.size(); idxLine++) {
        size_t idxFailed = 0;
        auto text = TextToSave(lines[idxLine]->Buffer(), trimPolicy, diskLinesWithTrailing);
        if (!text.empty() && IsTrailingBlank(text.back())) {
            writtenWithTrailing.insert(hasher(text));
        }
        writtenHashes.push_back(Line::HashOf(text));
        auto ending = lines[idxLine]->GetLineEnding();
        bool isLast = ((idxLine + 1) == lines.size());
        const char32_t *endingText = (isLast && !hasFinalNewline) ? U"" : LineEndings::Text((ending == kLineEnding::kDefault) ? dominant : ending);
        if (!TextEncoding::Encode(text, saveEncoding, data, idxFailed) || !TextEncoding::Encode(endingText, saveEncoding, data, idxFailed)) {
            auto message = fmt::format("Not saved: line {} has U+{:04X}, which {} can't hold - '.encoding utf-8' converts the file",
                                       idxLine + 1, (uint32_t)text[idxFailed], TextEncoding::Name(saveEncoding));
            logger->Error("%s (%s)", message.c_str(), pathName.string().c_str());
            RuntimeConfig::Instance().OutputConsole()->WriteLine(UnicodeHelper::utf8to32(message));
            return false;
        }
    }

    logger->Debug("Saving file: %s (%s)", pathName.string().c_str(), TextEncoding::Name(saveEncoding));
    auto f = fopen(pathName.string().c_str(), "wb");
    if (f == nullptr) {
        logger->Error("Failed to save buffer, err: %d:%s", errno, strerror(errno));

        // Best dump this to the console as well..
        std::u32string strError = U"Unable to save file, err: ";
        strError += UnicodeHelper::utf8to32(strerror(errno));
        RuntimeConfig::Instance().OutputConsole()->WriteLine(strError);
        return false;
    }
    bool isWritten = fwrite(data.data(), 1, data.size(), f) == data.size();
    isWritten = (fclose(f) == 0) && isWritten;
    if (!isWritten) {
        logger->Error("Failed to write '%s', err: %d:%s", pathName.string().c_str(), errno, strerror(errno));
        RuntimeConfig::Instance().OutputConsole()->WriteLine(U"Unable to save file - the write failed");
        return false;
    }
    encoding = saveEncoding;
    diskLinesWithTrailing = std::move(writtenWithTrailing);
    diskLineHashes = std::move(writtenHashes);
    // The lines now say what the file has
    lineEndingCounts = {};
    for (size_t idxLine = 0; idxLine < lines.size(); idxLine++) {
        auto &line = lines[idxLine];
        bool isLast = ((idxLine + 1) == lines.size());
        if ((line->GetLineEnding() == kLineEnding::kDefault) && !(isLast && !hasFinalNewline)) {
            line->SetLineEnding(dominant);
        }
        lineEndingCounts.Add(line->GetLineEnding());
    }

    // Go back to 'clean' - i.e. data is loaded...
    ChangeBufferState(kBuffer_Loaded);
    TakeCleanBaseline();
    // Note: we don't trigger UI redraws from change-state, because that would lead to all hell on earth...
    // unless we have somethine like 'DisableRedraw' / 'EnableRedraw'
    Editor::Instance().TriggerUIRedraw();
    return true;
}

// --- TS-5a: text + per-span attribute persistence (docs/terminal-scrollback.md §8.1) ---
//
// Binary layout (native-endian - a same-machine cache, like session.yml):
//   header : magic[4]="GTSB" | version:u32 (sequential, starts at 1) | flags:u32 (reserved=0) | lineCount:u32
//   line   : charCount:u32 | charCount * char32_t text | attribCount:u32 | attrib[attribCount]
//   attrib : idxOrigString:i32 | textAttributes:u32 | fg(4*f32) | bg(4*f32) | tokenClass:u32
//
// A sequential version is bumped by 1 on any incompatible change; LoadWithAttributes rejects any other one (start
// empty, never crash). No logger use - the scrollback buffer has none.
// v2: the terminal stores its default colours as markers (TerminalScreen::ResolveHistoryLine). A v1 file baked the
// theme's colours of the moment into every line - it is dropped rather than drawn in a theme that has moved on.

namespace {
    constexpr char     kAttribFileMagic[4]   = {'G', 'T', 'S', 'B'};
    constexpr uint32_t kAttribFileVersion    = 2;

    template <typename T>
    void WritePod(std::ostream &os, const T &v) {
        os.write(reinterpret_cast<const char *>(&v), sizeof(T));
    }
    template <typename T>
    T ReadPod(std::istream &is) {
        T v{};
        is.read(reinterpret_cast<char *>(&v), sizeof(T));
        return v;
    }
    void WriteColor(std::ostream &os, const ColorRGBA &c) {
        WritePod<float>(os, c.R());
        WritePod<float>(os, c.G());
        WritePod<float>(os, c.B());
        WritePod<float>(os, c.A());
    }
    ColorRGBA ReadColor(std::istream &is) {
        float r = ReadPod<float>(is);
        float g = ReadPod<float>(is);
        float b = ReadPod<float>(is);
        float a = ReadPod<float>(is);
        return ColorRGBA::FromRGBA(r, g, b, a);
    }
}

bool TextBuffer::SaveWithAttributes(const std::filesystem::path &pathName) {
    std::ofstream os(pathName, std::ios::binary | std::ios::trunc);
    if (!os.is_open()) {
        return false;
    }

    os.write(kAttribFileMagic, sizeof(kAttribFileMagic));
    WritePod<uint32_t>(os, kAttribFileVersion);
    WritePod<uint32_t>(os, 0);                               // flags - reserved
    WritePod<uint32_t>(os, static_cast<uint32_t>(lines.size()));

    for (const auto &line : lines) {
        const auto &buffer = line->Buffer();
        WritePod<uint32_t>(os, static_cast<uint32_t>(buffer.size()));
        os.write(reinterpret_cast<const char *>(buffer.data()),
                 static_cast<std::streamsize>(buffer.size() * sizeof(char32_t)));

        const auto &attribs = line->Attributes();
        WritePod<uint32_t>(os, static_cast<uint32_t>(attribs.size()));
        for (const auto &attrib : attribs) {
            WritePod<int32_t>(os, static_cast<int32_t>(attrib.idxOrigString));
            WritePod<uint32_t>(os, static_cast<uint32_t>(attrib.textAttributes));
            WriteColor(os, attrib.foregroundColor);
            WriteColor(os, attrib.backgroundColor);
            WritePod<uint32_t>(os, static_cast<uint32_t>(attrib.tokenClass));
        }
    }
    return os.good();
}

bool TextBuffer::LoadWithAttributes(const std::filesystem::path &pathName) {
    if (!std::filesystem::exists(pathName) || !std::filesystem::is_regular_file(pathName)) {
        return false;
    }
    std::ifstream is(pathName, std::ios::binary);
    if (!is.is_open()) {
        return false;
    }

    char magic[4] = {};
    is.read(magic, sizeof(magic));
    if (!is.good() || (memcmp(magic, kAttribFileMagic, sizeof(magic)) != 0)) {
        return false;       // not our file
    }
    uint32_t version   = ReadPod<uint32_t>(is);
    uint32_t flags     = ReadPod<uint32_t>(is);
    uint32_t lineCount = ReadPod<uint32_t>(is);
    (void)flags;
    if (!is.good() || (version != kAttribFileVersion)) {
        return false;       // truncated header, or an older/newer format
    }

    // Build into a temporary so a corrupt/truncated file mid-read leaves the live buffer untouched.
    std::vector<Line::Ref> loaded;
    loaded.reserve(lineCount);
    for (uint32_t i = 0; i < lineCount; i++) {
        uint32_t charCount = ReadPod<uint32_t>(is);
        if (!is.good()) {
            return false;
        }
        std::u32string text;
        text.resize(charCount);
        is.read(reinterpret_cast<char *>(text.data()),
                static_cast<std::streamsize>(charCount * sizeof(char32_t)));
        if (!is.good() && !is.eof()) {
            return false;
        }

        auto line = Line::Create(text);
        line->Attributes().clear();

        uint32_t attribCount = ReadPod<uint32_t>(is);
        if (!is.good()) {
            return false;
        }
        for (uint32_t a = 0; a < attribCount; a++) {
            Line::LineAttrib attrib;
            attrib.idxOrigString  = ReadPod<int32_t>(is);
            attrib.textAttributes = static_cast<kTextAttributes>(ReadPod<uint32_t>(is));
            attrib.foregroundColor = ReadColor(is);
            attrib.backgroundColor = ReadColor(is);
            attrib.tokenClass     = static_cast<kLanguageTokenClass>(ReadPod<uint32_t>(is));
            line->Attributes().push_back(attrib);
        }
        if (!is.good() && !is.eof()) {
            return false;
        }
        loaded.push_back(line);
    }

    ClearLines();
    for (auto &line : loaded) {
        AddLine(line);
    }
    ChangeBufferState(kBuffer_Loaded);
    return true;
}

void TextBuffer::OnLineChanged(const Line &line) {
    editCounter++;
    ChangeBufferState(kBuffer_Changed);

    auto autoSaveTimeout = Config::Instance()["main"].GetInt("autosave_timeout_ms", 2000);
    // Disabled?
    if (autoSaveTimeout == 0) {
        return;
    }
    Timer::DurationMS duration(autoSaveTimeout);

    // Timer already created?   - just restart it...
    if (autoSaveTimer != nullptr) {
        logger->Debug("Restarting autosave timer!");
        autoSaveTimer->Restart(duration);
        return;
    }
    if (!RuntimeConfig::Instance().HasRootView()) {
        logger->Debug("No rooview (unit testing?) - can't create timer");
        return;

    }

    logger->Debug("Autosave timer is null - creating!");
    autoSaveTimer = Timer::Create(duration, [this]() {
        logger->Debug("AutoSave Timer kicked in - posting message for save on main thread!");

        // Timer kicked in - we are now in the timer-thread context!!!
        // We should NOT do anything here - instead we post ourselves to the editor message queue (which is tied to the UI)
        // this queue is emptied first on each run-loop/redraw iteration, this is the way...
        RuntimeConfig::Instance().GetRootView().PostMessage([this]() {
            // Once here - we can retrieve the workspace node (which knows about the filename) for this TextBuffer
            // this is a bit convoluted but not done very often...
            auto document = Editor::Instance().GetDocumentFromTextBuffer(shared_from_this());
            auto node = Editor::Instance().GetWorkspaceNodeForDocument(document);
            if (node != nullptr) {
                node->AutoSaveData();
            }
        });
        // Trigger main thread...
        logger->Debug("Triggering UI redraw");
        Editor::Instance().TriggerUIRedraw();
    });
}

//
// Flattens a number of lines and adds to 'out' - will insert CRLN at end of each line
//
size_t TextBuffer::Flatten(std::u32string &out, size_t idxFromLine, size_t nLines) {

    size_t linesCopied = 0;
    if (idxFromLine >= NumLines()) {
        return linesCopied;
    }
    if (nLines == 0) {
        nLines = NumLines();
    }
    out.clear();

    for(size_t i=0;i<nLines;i++) {
        auto l = LineAt(i + idxFromLine);
        // Break if we hit an invalid line..
        if (l == nullptr) {
            return linesCopied;
        }
        out += l->Buffer();
        out += U"\n";
//        auto strutf8 = UnicodeHelper::utf32to8(l->Buffer());
//
//        snprintf(&outBuffer[idxBuffer], maxBytes - idxBuffer, "%s\n", l->Buffer().data());
//        idxBuffer += l->Length() + sizeof('\n');
        linesCopied++;
    }
    return linesCopied;
}
