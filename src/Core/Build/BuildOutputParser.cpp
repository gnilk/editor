//
// Reads a build's output and picks out its errors and warnings - see BuildOutputParser.h, docs/build-messages.md §4
//

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <optional>

#include "BuildOutputParser.h"

using namespace gedit;
namespace fs = std::filesystem;

// A panic's message lines before its 'goroutine N [running]:'
static const size_t MAX_GO_PANIC_LINES_BEFORE_TRACE = 8;
// A Java stack trace's lines kept as detail - a framework's trace runs to hundreds
static const size_t MAX_JAVA_TRACE_LINES = 50;

static bool StartsWith(std::string_view text, std::string_view prefix) {
    return text.substr(0, prefix.size()) == prefix;
}

static bool EndsWith(std::string_view text, std::string_view suffix) {
    return (text.size() >= suffix.size()) && (text.substr(text.size() - suffix.size()) == suffix);
}

static bool IsIndented(std::string_view line) {
    return !line.empty() && ((line[0] == ' ') || (line[0] == '\t'));
}

static std::string Trim(std::string_view text) {
    size_t start = 0;
    while ((start < text.size()) && std::isspace((unsigned char)text[start])) {
        start++;
    }
    size_t end = text.size();
    while ((end > start) && std::isspace((unsigned char)text[end - 1])) {
        end--;
    }
    return std::string(text.substr(start, end - start));
}

static bool IsAllDigits(std::string_view text) {
    return !text.empty() && std::all_of(text.begin(), text.end(), [](char ch) { return std::isdigit((unsigned char)ch); });
}

// 'path:line:col', 'path:line' or 'path' - the numbers taken off the end
static void SplitLocation(std::string_view location, std::string &path, uint32_t &line, uint32_t &column) {
    uint32_t numbers[2] = {0, 0};
    int count = 0;
    while (count < 2) {
        auto colon = location.rfind(':');
        if ((colon == std::string_view::npos) || !IsAllDigits(location.substr(colon + 1))) {
            break;
        }
        numbers[count++] = (uint32_t)std::stoul(std::string(location.substr(colon + 1)));
        location = location.substr(0, colon);
    }
    path = std::string(location);
    line = (count == 2) ? numbers[1] : numbers[0];
    column = (count == 2) ? numbers[0] : 0;
}

// The first severity marker on the line is 'note:'
static bool IsNote(std::string_view line) {
    auto note = line.find(": note: ");
    if (note == std::string_view::npos) {
        return false;
    }
    for (auto marker : {": error: ", ": fatal error: ", ": warning: "}) {
        if (line.find(marker) < note) {
            return false;
        }
    }
    return true;
}

// A source line with clang's / gcc's line-number gutter ('  318 |   foo();') or its caret line ('      |   ^~~')
static bool IsSourceGutter(std::string_view line) {
    auto text = Trim(line);
    size_t digits = 0;
    while ((digits < text.size()) && std::isdigit((unsigned char)text[digits])) {
        digits++;
    }
    auto rest = Trim(std::string_view(text).substr(digits));
    return StartsWith(rest, "|");
}

// Clang wraps a message to the terminal's width (-fmessage-length follows the pty's columns): the rest comes on
// lines indented by 6 - all of it when the place alone filled the line ('a/long/path.cpp:3:4: warning:'). An empty
// message takes any indented line that isn't source.
static bool IsWrappedMessage(std::string_view line, bool isMessageEmpty) {
    if (!IsIndented(line) || IsSourceGutter(line)) {
        return false;
    }
    if (isMessageEmpty) {
        return true;
    }
    return StartsWith(line, "      ") && (line.size() > 6) && !std::isspace((unsigned char)line[6]);
}

// Take off the quotes make / ninja put around a directory: `x', 'x', and the UTF-8 ‘x’ of a localised make
static std::string Unquote(std::string_view text) {
    static const std::string_view openQuotes[] = {"`", "'", "\"", "\xE2\x80\x98"};
    static const std::string_view closeQuotes[] = {"'", "\"", "\xE2\x80\x99"};
    for (auto quote : openQuotes) {
        if (StartsWith(text, quote)) {
            text.remove_prefix(quote.size());
            break;
        }
    }
    for (auto quote : closeQuotes) {
        if ((text.size() >= quote.size()) && (text.substr(text.size() - quote.size()) == quote)) {
            text.remove_suffix(quote.size());
            break;
        }
    }
    return std::string(text);
}

void BuildOutputParser::Feed(std::string_view bytes) {
    for (auto ch : bytes) {
        AcceptByte(ch);
    }
}

void BuildOutputParser::Finish() {
    if (!current.empty()) {
        EndLine();
    }
    if (isInGoPanic) {
        EndGoPanic();
    }
    if (isInJavaTrace) {
        EndJavaTrace();
    }
    gradleTestCase.clear();
    previousLine.clear();
    goTestPending.clear();
    isInGoTestFail = false;
    escState = kEscState::kText;
    isPendingCR = false;
    continuation = kContinuation::kNone;
    pendingContext.clear();
    isInPythonTraceback = false;
    pythonFrames.clear();
    javacLine = kJavacLine::kSource;
    previousLine.clear();
    isInJavaTrace = false;
    javaCauses.clear();
    javaTraceLines.clear();
    gradleTestCase.clear();
    gradleTestClass.clear();
}

void BuildOutputParser::Reset() {
    messages.clear();
    seen.clear();
    numLines = 0;
    current.clear();
    escState = kEscState::kText;
    isPendingCR = false;
    directories.clear();
    pendingContext.clear();
    continuation = kContinuation::kNone;
    isSkippingRepeat = false;
    isCMakeAwaitingText = false;
    isMessageWrapOpen = false;
    trunCase.clear();
    goTestPending.clear();
    isInGoTestFail = false;
    goTestPackageStart = 0;
    isInGoPanic = false;
    goPanicFrames.clear();
    isInPythonTraceback = false;
    pythonFrames.clear();
}

size_t BuildOutputParser::NumErrors() const {
    return std::count_if(messages.begin(), messages.end(), [](const BuildMessage &message) { return message.IsError(); });
}

size_t BuildOutputParser::NumWarnings() const {
    return std::count_if(messages.begin(), messages.end(), [](const BuildMessage &message) { return message.IsWarning(); });
}

// The byte stream -> complete lines. Escapes (CSI colours, OSC titles) are dropped; a '\r' not followed by '\n'
// starts the line over, as the terminal draws it (ninja's '[3/40] Building ...' progress line).
void BuildOutputParser::AcceptByte(char ch) {
    switch (escState) {
        case kEscState::kText :
            break;
        case kEscState::kEsc :
            if (ch == '[') {
                escState = kEscState::kCsi;
            } else if ((ch == ']') || (ch == 'P') || (ch == '_') || (ch == '^')) {
                escState = kEscState::kString;
            } else if ((ch < 0x20) || (ch > 0x2f)) {
                // Not an intermediate byte ('(' in 'ESC ( B'): the escape is complete
                escState = kEscState::kText;
            }
            return;
        case kEscState::kCsi :
            if ((ch >= 0x40) && (ch <= 0x7e)) {
                escState = kEscState::kText;
            }
            return;
        case kEscState::kString :
            if (ch == 0x07) {
                escState = kEscState::kText;
            } else if (ch == 0x1b) {
                escState = kEscState::kStringEsc;
            }
            return;
        case kEscState::kStringEsc :
            escState = (ch == '\\') ? kEscState::kText : kEscState::kString;
            return;
    }

    if (ch == '\n') {
        isPendingCR = false;
        EndLine();
        return;
    }
    if (ch == '\r') {
        isPendingCR = true;
        return;
    }
    if (isPendingCR) {
        current.clear();
        isPendingCR = false;
    }
    if (ch == 0x1b) {
        escState = kEscState::kEsc;
        return;
    }
    if (((unsigned char)ch < 0x20) && (ch != '\t')) {
        return;
    }
    current.push_back(ch);
}

void BuildOutputParser::EndLine() {
    auto end = current.find_last_not_of(" \t");
    current.resize((end == std::string::npos) ? 0 : end + 1);
    ParseLine(current);
    previousLine = std::move(current);
    current.clear();
    numLines++;
}

void BuildOutputParser::ParseLine(const std::string &line) {
    if (ParseDirectory(line)) {
        continuation = kContinuation::kNone;
        return;
    }
    // A traceback's lines are its own - also right after a message whose continuation would take indented lines
    if (ParsePython(line) || ParseGoPanic(line) || ParseJavaTrace(line)) {
        continuation = kContinuation::kNone;
        return;
    }
    // A test's message is indented - before a message's continuation would take it as detail
    if (ParseGoTest(line) || ParseGradleTest(line)) {
        continuation = kContinuation::kNone;
        return;
    }
    if ((continuation != kContinuation::kNone) && ParseContinuation(line)) {
        return;
    }
    continuation = kContinuation::kNone;
    isSkippingRepeat = false;
    if (ParseTrun(line) || ParseCMake(line) || ParseRust(line) || ParsePythonWarning(line) || ParseGo(line) ||
        ParseMaven(line) || ParseLinker(line) || ParseCompiler(line) || ParseIncludeContext(line)) {
        return;
    }
    pendingContext.clear();
}

// 'make[2]: Entering directory '/x'', 'ninja: Entering directory `build'' - relative paths are relative to it
bool BuildOutputParser::ParseDirectory(const std::string &line) {
    static const std::string_view entering = ": Entering directory ";
    static const std::string_view leaving = ": Leaving directory ";
    auto pos = line.find(entering);
    bool isEntering = (pos != std::string::npos);
    if (!isEntering) {
        pos = line.find(leaving);
        if (pos == std::string::npos) {
            return false;
        }
    }
    auto tool = std::string_view(line).substr(0, pos);
    if ((tool.find("make") == std::string_view::npos) && (tool.find("ninja") == std::string_view::npos)) {
        return false;
    }
    auto directory = Unquote(std::string_view(line).substr(pos + (isEntering ? entering.size() : leaving.size())));
    if (isEntering) {
        directories.push_back(directory);
        return true;
    }
    // With -j the directories interleave: leave the one named, wherever it is
    auto it = std::find(directories.rbegin(), directories.rend(), directory);
    if (it != directories.rend()) {
        directories.erase(std::next(it).base());
    } else if (!directories.empty()) {
        directories.pop_back();
    }
    return true;
}

// The lines after a message that belong to it. True when the line was taken.
bool BuildOutputParser::ParseContinuation(const std::string &line) {
    auto addDetail = [this](std::string text) {
        if (!isSkippingRepeat && !messages.empty()) {
            messages.back().detail.push_back(std::move(text));
        }
    };

    if (continuation == kContinuation::kCompiler) {
        if (isMessageWrapOpen && IsWrappedMessage(line, isSkippingRepeat || messages.empty() || messages.back().message.empty())) {
            AppendWrapped(Trim(line));
            return true;
        }
        isMessageWrapOpen = false;
        // The source line and its caret ('   12 |   foo();' / '      |   ^~~'), clang's quoted source
        if (IsIndented(line)) {
            addDetail(line);
            return true;
        }
        // 'note:' with a place of its own belongs to the message above
        if (IsNote(line)) {
            addDetail(line);
            return true;
        }
        // lld: '>>> referenced by main.cpp:7 (/work/main.cpp:7)' - the place of an 'undefined symbol'
        if (StartsWith(line, ">>> ")) {
            ParseLinkerReference(line);
            addDetail(line);
            return true;
        }
        return false;
    }

    if (continuation == kContinuation::kJavac) {
        // The source line as it is in the file - not indented at the top level ('import java.util.Lisst;')
        if (javacLine == kJavacLine::kSource) {
            addDetail(line);
            javacLine = kJavacLine::kCaret;
            return true;
        }
        // The caret under it, tabs as in the source: its place is the column
        if (javacLine == kJavacLine::kCaret) {
            javacLine = kJavacLine::kNotes;
            auto caret = line.find_first_not_of(" \t");
            if ((caret != std::string::npos) && (line[caret] == '^') && (caret + 1 == line.size())) {
                if (!isSkippingRepeat && !messages.empty()) {
                    messages.back().column = (uint32_t)caret + 1;
                }
                addDetail(line);
                return true;
            }
        }
        // '  symbol:   variable missing', '  location: class App', '  where E is a type-variable:'
        if (IsIndented(line)) {
            addDetail(line);
            return true;
        }
        return false;
    }

    if (continuation == kContinuation::kMaven) {
        // In the build's own listing the lines are javac's; in the summary at the end each is an '[ERROR]   ' line
        for (auto prefix : {"[ERROR]   ", "[WARNING]   "}) {
            if (StartsWith(line, prefix)) {
                addDetail(Trim(std::string_view(line).substr(std::string_view(prefix).size())));
                return true;
            }
        }
        if (IsIndented(line)) {
            addDetail(Trim(line));
            return true;
        }
        return false;
    }

    if (continuation == kContinuation::kRust) {
        auto text = Trim(line);
        // ' --> src/main.rs:4:20' - the message's place; a later one (a note's) is only detail
        if (StartsWith(text, "--> ")) {
            if (!isSkippingRepeat && !messages.empty() && messages.back().path.empty()) {
                auto &message = messages.back();
                SplitLocation(Trim(std::string_view(text).substr(4)), message.path, message.line, message.column);
            }
            addDetail(line);
            return true;
        }
        // The source with its gutter ('4 |     println!', '  |  ^'), '  = note:', a note / help of its own, '...'
        if (IsIndented(line) || IsSourceGutter(line) || StartsWith(text, "|") || StartsWith(line, "note: ") ||
            StartsWith(line, "help: ") || (text == "...")) {
            addDetail(line);
            return true;
        }
        return false;
    }

    // CMake: the message is on the indented lines after the header, blank lines inside; then 'Call Stack ...'
    if (line.empty()) {
        return true;
    }
    if (IsIndented(line)) {
        auto text = Trim(line);
        if (isCMakeAwaitingText && !messages.empty()) {
            messages.back().message = text;
            isCMakeAwaitingText = false;
        } else {
            addDetail(text);
        }
        return true;
    }
    if (StartsWith(line, "Call Stack (most recent call first):")) {
        addDetail(line);
        return true;
    }
    isCMakeAwaitingText = false;
    return false;
}

// trun (gnilk/testrunner), sequential or forked - the case, then its failure; the summary at the end names them again:
//   === RUN  \t_test_demo_assert
//   *** ASSERT ERROR: src/test_demo.cpp:5\t'a == 2'          (also GENERAL ERROR, FATAL ERROR)
//   [Tma]: _test_demo_assert, src/test_demo.cpp:5, a == 2    (the summary - the same message, so a repeat)
//   [Tma]: _test_other_returnfail,                           (failed with no assert: no place)
bool BuildOutputParser::ParseTrun(const std::string &line) {
    // macOS' symbols have a leading '_'
    auto caseName = [](std::string_view text) {
        auto name = Trim(text);
        return StartsWith(name, "_test_") ? name.substr(1) : name;
    };
    auto unquote = [](std::string text) {
        if ((text.size() >= 2) && (text.front() == '\'') && (text.back() == '\'')) {
            return text.substr(1, text.size() - 2);
        }
        return text;
    };
    auto add = [this](const std::string &name, std::string_view location, const std::string &text) {
        BuildMessage message;
        SplitLocation(Trim(location), message.path, message.line, message.column);
        if (message.line == 0) {
            message.path.clear();
        }
        message.message = name.empty() ? text : name + ": " + (text.empty() ? std::string("failed") : text);
        Add(std::move(message), kContinuation::kNone, true);
    };

    if (StartsWith(line, "=== RUN")) {
        trunCase = caseName(std::string_view(line).substr(7));
        return true;
    }
    for (auto marker : {"*** ASSERT ERROR: ", "*** GENERAL ERROR: ", "*** FATAL ERROR: "}) {
        if (!StartsWith(line, marker)) {
            continue;
        }
        auto rest = std::string_view(line).substr(std::string_view(marker).size());
        auto tab = rest.find('\t');
        auto location = rest.substr(0, tab);
        auto text = (tab == std::string_view::npos) ? std::string() : unquote(Trim(rest.substr(tab + 1)));
        add(trunCase, location, text);
        return true;
    }
    // '  [Tma]: name, place, message'
    if ((line.size() > 9) && StartsWith(line, "  [") && (line.compare(6, 3, "]: ") == 0)) {
        // The line's trailing blank is gone: '_test_x,' when there is no place
        auto text = line.substr(9) + " ";
        auto rest = std::string_view(text);
        auto comma = rest.find(", ");
        auto name = caseName(rest.substr(0, comma));
        if ((comma == std::string_view::npos) || !StartsWith(name, "test_")) {
            return false;
        }
        rest = rest.substr(comma + 2);
        comma = rest.find(", ");
        auto location = rest.substr(0, comma);
        add(name, location, (comma == std::string_view::npos) ? std::string() : Trim(rest.substr(comma + 2)));
        return true;
    }
    return false;
}

// Python's traceback - the frames, then the exception; one message at the frame that is the program's own (the last
// one not in Python's library or an installed package), the frames as its detail:
//   Traceback (most recent call last):
//     File "/work/main.py", line 11, in <module>
//       divide(1, 0)
//     File "/work/lib.py", line 2, in divide
//   ZeroDivisionError: division by zero
// A SyntaxError has no 'Traceback' line, only the 'File' line, the source and the caret.
bool BuildOutputParser::ParsePython(const std::string &line) {
    static const std::string_view fileMarker = "  File \"";
    static const std::string_view lineMarker = "\", line ";
    if (line == "Traceback (most recent call last):") {
        isInPythonTraceback = true;
        pythonFrames.clear();
        return true;
    }
    if (StartsWith(line, fileMarker)) {
        auto rest = std::string_view(line).substr(fileMarker.size());
        auto quote = rest.find(lineMarker);
        if (quote != std::string_view::npos) {
            auto number = rest.substr(quote + lineMarker.size());
            number = number.substr(0, number.find(','));
            if (IsAllDigits(number)) {
                PythonFrame frame;
                frame.path = std::string(rest.substr(0, quote));
                frame.line = (uint32_t)std::stoul(std::string(number));
                frame.lines.push_back(line);
                pythonFrames.push_back(std::move(frame));
                isInPythonTraceback = true;
                return true;
            }
        }
    }
    if (!isInPythonTraceback) {
        return false;
    }
    // The source under a frame, its carets, '[Previous line repeated 996 more times]'
    if (IsIndented(line)) {
        if (!pythonFrames.empty()) {
            pythonFrames.back().lines.push_back(line);
        }
        return true;
    }
    isInPythonTraceback = false;
    if (line.empty() || pythonFrames.empty()) {
        pythonFrames.clear();
        return false;
    }
    // The exception: 'ZeroDivisionError: division by zero', 'KeyboardInterrupt'
    auto isLibrary = [](const std::string &path) {
        return path.empty() || (path[0] == '<') || (path.find("/lib/python") != std::string::npos) ||
               (path.find("site-packages") != std::string::npos) || (path.find("\\Lib\\") != std::string::npos);
    };
    auto it = std::find_if(pythonFrames.rbegin(), pythonFrames.rend(), [&isLibrary](const PythonFrame &frame) {
        return !isLibrary(frame.path);
    });
    auto &frame = (it != pythonFrames.rend()) ? *it : pythonFrames.back();
    BuildMessage message;
    message.path = frame.path;
    message.line = frame.line;
    message.message = line;
    for (auto &each : pythonFrames) {
        message.detail.insert(message.detail.end(), each.lines.begin(), each.lines.end());
    }
    pythonFrames.clear();
    pendingContext.clear();
    Add(std::move(message), kContinuation::kNone, true);
    return true;
}

// Python's warnings module: '/work/main.py:5: DeprecationWarning: old api', the source line indented under it
bool BuildOutputParser::ParsePythonWarning(const std::string &line) {
    if (IsIndented(line)) {
        return false;
    }
    for (auto pos = line.find("Warning: "); pos != std::string::npos; pos = line.find("Warning: ", pos + 1)) {
        // ': <Category>Warning: ' - the category is one word
        auto start = line.rfind(": ", pos);
        if (start == std::string::npos) {
            continue;
        }
        auto category = std::string_view(line).substr(start + 2, pos - start - 2);
        if (!std::all_of(category.begin(), category.end(), [](char ch) { return std::isalnum((unsigned char)ch) || (ch == '_'); })) {
            continue;
        }
        BuildMessage message;
        SplitLocation(std::string_view(line).substr(0, start), message.path, message.line, message.column);
        if ((message.line == 0) || (message.column != 0) || message.path.empty()) {
            return false;
        }
        message.severity = BuildMessage::kSeverity::kWarning;
        message.message = line.substr(start + 2);
        Add(std::move(message), kContinuation::kCompiler, true);
        return true;
    }
    return false;
}

// 'path.go:line:col' at the start of 'text' (also 'path.go:line') - where it ends, npos when it isn't one. A blank in
// the path only where the whole line is the place (a panic's frame)
static size_t GoLocationEnd(std::string_view text, bool isBlankAllowed = false) {
    auto dotGo = isBlankAllowed ? text.rfind(".go:") : text.find(".go:");
    if ((dotGo == std::string_view::npos) || (dotGo == 0) ||
        (!isBlankAllowed && (text.substr(0, dotGo).find(' ') != std::string_view::npos))) {
        return std::string_view::npos;
    }
    auto pos = dotGo + 3;
    for (int count = 0; count < 2; count++) {
        if ((pos >= text.size()) || (text[pos] != ':') || (pos + 1 >= text.size()) || !std::isdigit((unsigned char)text[pos + 1])) {
            break;
        }
        pos++;
        while ((pos < text.size()) && std::isdigit((unsigned char)text[pos])) {
            pos++;
        }
    }
    return (pos > dotGo + 3) ? pos : std::string_view::npos;
}

// go build / go vet (and gopls, staticcheck): 'path.go:12:5: message' - no 'error:' word; vet may say 'vet: ' first.
// The '# example.com/pkg' line above names the package, not a place. Indented lines under it ('\thave (string)') are
// its detail.
bool BuildOutputParser::ParseGo(const std::string &line) {
    if (IsIndented(line)) {
        return false;
    }
    auto text = std::string_view(line);
    if (StartsWith(text, "vet: ")) {
        text.remove_prefix(5);
    }
    auto end = GoLocationEnd(text);
    if ((end == std::string_view::npos) || (text.substr(end, 2) != ": ")) {
        return false;
    }
    BuildMessage message;
    SplitLocation(text.substr(0, end), message.path, message.line, message.column);
    message.message = Trim(text.substr(end + 2));
    Add(std::move(message), kContinuation::kCompiler, true);
    return true;
}

// go test: the case's lines are indented under '--- FAIL: TestX (0.00s)' ('go test'), or come before it, interleaved
// with '=== RUN' ('go test -v' - and then a passing case's t.Log lines are there too: dropped at its '--- PASS'):
//   --- FAIL: TestSub (0.00s)
//       --- FAIL: TestSub/inner (0.00s)
//           x_test.go:18: inner failed
//               second line
// The path is the file's name only, relative to the package's folder.
bool BuildOutputParser::ParseGoTest(const std::string &line) {
    auto text = std::string_view(line);
    while (!text.empty() && ((text[0] == ' ') || (text[0] == '\t'))) {
        text.remove_prefix(1);
    }
    auto indent = line.size() - text.size();
    auto caseName = [](std::string_view rest) {
        return std::string(rest.substr(0, rest.find(" (")));
    };
    if (StartsWith(text, "--- FAIL: ")) {
        auto name = caseName(text.substr(10));
        for (auto &message : goTestPending) {
            message.message = name + ": " + message.message;
            Add(std::move(message), kContinuation::kNone, true);
        }
        goTestPending.clear();
        isInGoTestFail = true;
        trunCase = name;
        return true;
    }
    if (StartsWith(text, "--- PASS: ") || StartsWith(text, "--- SKIP: ")) {
        goTestPending.clear();
        isInGoTestFail = false;
        return true;
    }
    if (indent == 0) {
        // 'FAIL', 'ok  \tpkg', '=== RUN' (trun's too): the block is over
        isInGoTestFail = false;
        // 'FAIL\texample.com/app/store\t0.01s': the package's messages are in its folder (BuildMessages finds the
        // folder from the import path's tail)
        if (StartsWith(text, "FAIL\t") || StartsWith(text, "ok  \t")) {
            auto package = text.substr(text.find('\t') + 1);
            package = package.substr(0, package.find('\t'));
            auto isFailed = StartsWith(text, "FAIL");
            for (auto idx = goTestPackageStart; isFailed && (idx < messages.size()); idx++) {
                auto &message = messages[idx];
                if (message.directory.empty() && (message.path.find('/') == std::string::npos) &&
                    message.path.ends_with("_test.go")) {
                    message.directory = std::string(package);
                }
            }
            goTestPackageStart = messages.size();
            return true;
        }
        return false;
    }
    auto end = GoLocationEnd(text);
    if ((end == std::string_view::npos) || (text.substr(end, 2) != ": ") ||
        (text.substr(0, end).find("_test.go:") == std::string_view::npos)) {
        // A message's second line, indented deeper: its detail
        if (!isInGoTestFail && goTestPending.empty()) {
            return false;
        }
        if (!goTestPending.empty()) {
            goTestPending.back().detail.push_back(Trim(text));
        } else if (!messages.empty() && !isSkippingRepeat) {
            messages.back().detail.push_back(Trim(text));
        }
        return true;
    }
    BuildMessage message;
    SplitLocation(text.substr(0, end), message.path, message.line, message.column);
    message.message = Trim(text.substr(end + 2));
    if (isInGoTestFail) {
        message.message = trunCase + ": " + message.message;
        Add(std::move(message), kContinuation::kNone, true);
    } else {
        goTestPending.push_back(std::move(message));
    }
    return true;
}

// A Go panic (or the runtime's 'fatal error: all goroutines are asleep'), then the goroutines - the one that panicked
// first, its frames top first; listed at the first frame that is the program's own (not the Go installation's, not
// the module cache), the trace as its detail:
//   panic: runtime error: index out of range [5] with length 3
//   <blank>
//   goroutine 1 [running]:
//   main.index(...)
//   <tab>/work/pan/main.go:4
//   main.main()
//   <tab>/work/pan/main.go:9 +0x20
//   exit status 2
bool BuildOutputParser::ParseGoPanic(const std::string &line) {
    if (!isInGoPanic) {
        if (!StartsWith(line, "panic: ") && !StartsWith(line, "fatal error: ")) {
            return false;
        }
        isInGoPanic = true;
        isGoPanicTraceSeen = false;
        isGoPanicFirstGoroutine = false;
        goPanic = BuildMessage();
        goPanic.message = line;
        goPanicFrames.clear();
        return true;
    }
    auto isGoroutine = StartsWith(line, "goroutine ") && !line.empty() && (line.back() == ':');
    if (isGoroutine) {
        isGoPanicFirstGoroutine = !isGoPanicTraceSeen;
        isGoPanicTraceSeen = true;
        goPanic.detail.push_back(line);
        return true;
    }
    if (line.empty()) {
        return true;
    }
    if (!isGoPanicTraceSeen) {
        // '[signal SIGSEGV: ...]', a 'panic: ... [recovered]' before it, the message's own lines - a few; then it was
        // no Go panic, only a line that started like one
        if (goPanic.detail.size() >= MAX_GO_PANIC_LINES_BEFORE_TRACE) {
            isInGoPanic = false;
            return false;
        }
        goPanic.detail.push_back(line);
        return true;
    }
    // '\t/work/main.go:9 +0x20'
    if (line[0] == '\t') {
        auto text = std::string_view(line).substr(1);
        auto end = GoLocationEnd(text.substr(0, text.rfind(" +0x")), true);
        if (isGoPanicFirstGoroutine && (end != std::string_view::npos)) {
            std::string path;
            uint32_t lineNumber = 0;
            uint32_t column = 0;
            SplitLocation(text.substr(0, end), path, lineNumber, column);
            goPanicFrames.emplace_back(path, lineNumber);
        }
        if (isGoPanicFirstGoroutine) {
            goPanic.detail.push_back(line);
        }
        return true;
    }
    // 'main.main()', 'regexp.MustCompile({0x102cbdd00, 0x1})', 'created by main.main in goroutine 1', '...'
    if ((line.back() == ')') || StartsWith(line, "created by ") || StartsWith(line, "...")) {
        if (isGoPanicFirstGoroutine) {
            goPanic.detail.push_back(line);
        }
        return true;
    }
    // 'exit status 2', 'FAIL\tpkg' - the trace is over; the line is read as any other
    EndGoPanic();
    return false;
}

void BuildOutputParser::EndGoPanic() {
    isInGoPanic = false;
    if (goPanicFrames.empty()) {
        return;
    }
    // The Go installation ('/usr/local/go/src/', Homebrew's '.../libexec/src/', 'C:/Program Files/Go/src/') and the
    // module cache are not the program's
    auto isLibrary = [](const std::string &path) {
        auto lower = path;
        std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char ch) { return (char)std::tolower(ch); });
        std::replace(lower.begin(), lower.end(), '\\', '/');
        return (lower.find("/go/src/") != std::string::npos) || (lower.find("/libexec/src/") != std::string::npos) ||
               (lower.find("/pkg/mod/") != std::string::npos) || (lower.find("/src/runtime/") != std::string::npos);
    };
    auto it = std::find_if(goPanicFrames.begin(), goPanicFrames.end(), [&isLibrary](const auto &frame) {
        return !isLibrary(frame.first);
    });
    auto &frame = (it != goPanicFrames.end()) ? *it : goPanicFrames.front();
    goPanic.path = frame.first;
    goPanic.line = frame.second;
    goPanicFrames.clear();
    pendingContext.clear();
    Add(std::move(goPanic), kContinuation::kNone, true);
}

// Maven (maven-compiler-plugin) - javac's messages with the place in brackets:
//   [ERROR] /work/app/src/main/java/com/example/App.java:[8,17] cannot find symbol
//     symbol:   variable missing
//   [WARNING] C:\work\app\src\main\java\App.java:[11,16] unchecked call to add(E) ...
// The summary after 'BUILD FAILURE' lists them again, each line '[ERROR] '-prefixed - repeats.
bool BuildOutputParser::ParseMaven(const std::string &line) {
    BuildMessage message;
    std::string_view rest;
    if (StartsWith(line, "[ERROR] ")) {
        rest = std::string_view(line).substr(8);
    } else if (StartsWith(line, "[WARNING] ")) {
        rest = std::string_view(line).substr(10);
        message.severity = BuildMessage::kSeverity::kWarning;
    } else {
        return false;
    }
    auto open = rest.find(":[");
    if ((open == std::string_view::npos) || (open == 0)) {
        return false;
    }
    auto close = rest.find(']', open);
    if (close == std::string_view::npos) {
        return false;
    }
    auto numbers = rest.substr(open + 2, close - open - 2);
    auto comma = numbers.find(',');
    auto lineText = numbers.substr(0, comma);
    auto columnText = (comma == std::string_view::npos) ? std::string_view() : numbers.substr(comma + 1);
    if (!IsAllDigits(lineText) || (!columnText.empty() && !IsAllDigits(columnText))) {
        return false;
    }
    message.path = std::string(rest.substr(0, open));
    message.line = (uint32_t)std::stoul(std::string(lineText));
    message.column = columnText.empty() ? 0 : (uint32_t)std::stoul(std::string(columnText));
    message.message = Trim(rest.substr(close + 1));
    Add(std::move(message), kContinuation::kMaven, true);
    return true;
}

namespace {
    // A stack trace's frame: '\tat com.example.App.run(App.java:42)' - also with a module or class loader before the
    // class ('java.base/java.lang.Thread.run(...)', 'app//com.example.App.main(...)'), and logback's '~[app.jar:1.0]'
    // after it. The class and its file:line; no line for '(Native Method)' / '(Unknown Source)'.
    struct JavaFrame {
        std::string className;
        std::string file;
        uint32_t line = 0;
    };

    std::optional<JavaFrame> ParseJavaFrameLine(std::string_view line) {
        auto start = line.find_first_not_of(" \t");
        if ((start == std::string_view::npos) || (start == 0) || (line.substr(start, 3) != "at ")) {
            return std::nullopt;
        }
        auto text = line.substr(start + 3);
        auto open = text.find('(');
        auto close = (open == std::string_view::npos) ? std::string_view::npos : text.find(')', open);
        if ((open == std::string_view::npos) || (close == std::string_view::npos) || (open == 0)) {
            return std::nullopt;
        }
        auto method = text.substr(0, open);
        if (method.find(' ') != std::string_view::npos) {
            return std::nullopt;
        }
        auto slash = method.rfind('/');
        if (slash != std::string_view::npos) {
            method = method.substr(slash + 1);
        }
        JavaFrame frame;
        auto dot = method.rfind('.');
        frame.className = std::string(method.substr(0, (dot == std::string_view::npos) ? 0 : dot));
        auto place = text.substr(open + 1, close - open - 1);
        auto colon = place.rfind(':');
        if ((colon != std::string_view::npos) && IsAllDigits(place.substr(colon + 1))) {
            frame.file = std::string(place.substr(0, colon));
            frame.line = (uint32_t)std::stoul(std::string(place.substr(colon + 1)));
        }
        return frame;
    }

    // 'java.lang.IllegalStateException: load failed', 'org.opentest4j.AssertionFailedError', 'Exception in thread
    // "main" java.lang.X: msg' - a qualified class name first
    bool IsJavaExceptionHeader(std::string_view line) {
        auto text = Trim(line);
        if (StartsWith(text, "Exception in thread \"")) {
            return true;
        }
        auto end = text.find(": ");
        auto name = std::string_view(text).substr(0, end);
        if (name.empty() || (name.find('.') == std::string_view::npos)) {
            return false;
        }
        bool isPartStart = true;
        for (auto ch : name) {
            if (ch == '.') {
                if (isPartStart) {
                    return false;
                }
                isPartStart = true;
                continue;
            }
            auto isLetter = std::isalpha((unsigned char)ch) || (ch == '_') || (ch == '$');
            if (!isLetter && (isPartStart || !std::isdigit((unsigned char)ch))) {
                return false;
            }
            isPartStart = false;
        }
        return !isPartStart;
    }

    // The JDK's, the build tools' and the test frameworks' classes - not the program's own
    bool IsJavaLibraryClass(std::string_view className) {
        static const std::string_view prefixes[] = {"java.", "javax.", "jdk.", "sun.", "com.sun.", "org.junit.", "junit.",
                                                    "org.opentest4j.", "org.apache.maven.", "org.gradle.", "worker.org.gradle.",
                                                    "kotlin.", "kotlinx.", "scala."};
        return std::any_of(std::begin(prefixes), std::end(prefixes), [className](std::string_view prefix) {
            return StartsWith(className, prefix);
        });
    }

    // A source file as its class's package lays it out: 'com.example.App' + 'App.java' -> 'com/example/App.java'
    std::string JavaPathOf(const std::string &className, const std::string &file) {
        auto dot = className.rfind('.');
        if (dot == std::string::npos) {
            return file;
        }
        auto package = className.substr(0, dot);
        std::replace(package.begin(), package.end(), '.', '/');
        return package + "/" + file;
    }
}

// A Java stack trace - the JVM's for an uncaught exception, a test runner's, printStackTrace's:
//   Exception in thread "main" java.lang.IllegalStateException: load failed
//   <tab>at com.example.Main.load(Main.java:11)
//   Caused by: java.io.IOException: disk gone: a.txt
//   <tab>at com.example.store.Store.read(Store.java:8)
//   <tab>... 2 more
// Its exception is only known as one when the first 'at' comes - the line before it. The place is the program's own
// frame (not the JDK's, a build tool's or a test framework's) of the deepest cause that has one: the root cause.
bool BuildOutputParser::ParseJavaTrace(const std::string &line) {
    auto frame = ParseJavaFrameLine(line);
    if (!isInJavaTrace) {
        if (!frame.has_value() || !IsJavaExceptionHeader(previousLine)) {
            return false;
        }
        isInJavaTrace = true;
        javaCauses.clear();
        javaTraceLines.clear();
        JavaCause cause;
        cause.header = Trim(previousLine);
        javaCauses.push_back(std::move(cause));
        javaTraceLines.push_back(previousLine);
    }
    auto keepLine = [this](const std::string &text) {
        if (javaTraceLines.size() < MAX_JAVA_TRACE_LINES) {
            javaTraceLines.push_back(text);
        }
    };
    if (frame.has_value()) {
        if (frame->line > 0) {
            auto &cause = javaCauses.back();
            cause.frames.emplace_back(JavaPathOf(frame->className, frame->file), frame->line);
            cause.isLibraryFrame.push_back(IsJavaLibraryClass(frame->className));
        }
        keepLine(line);
        return true;
    }
    auto text = Trim(line);
    if (StartsWith(text, "Caused by: ") || StartsWith(text, "Suppressed: ")) {
        JavaCause cause;
        cause.isSuppressed = StartsWith(text, "Suppressed: ");
        cause.header = text.substr(cause.isSuppressed ? 12 : 11);
        javaCauses.push_back(std::move(cause));
        keepLine(line);
        return true;
    }
    // '... 2 more', logback's '... 12 common frames omitted'
    if (StartsWith(text, "... ") && (EndsWith(text, " more") || EndsWith(text, " omitted"))) {
        keepLine(line);
        return true;
    }
    // The trace is over; the line is read as any other
    EndJavaTrace();
    return false;
}

void BuildOutputParser::EndJavaTrace() {
    isInJavaTrace = false;
    // The deepest cause with a frame of the program's own; else the first frame of all
    const JavaCause *chosen = nullptr;
    size_t idxFrame = 0;
    for (auto it = javaCauses.rbegin(); (it != javaCauses.rend()) && (chosen == nullptr); ++it) {
        if (it->isSuppressed) {
            continue;
        }
        for (size_t idx = 0; idx < it->frames.size(); idx++) {
            if (!it->isLibraryFrame[idx]) {
                chosen = &(*it);
                idxFrame = idx;
                break;
            }
        }
    }
    if (chosen == nullptr) {
        auto it = std::find_if(javaCauses.begin(), javaCauses.end(), [](const JavaCause &cause) {
            return !cause.isSuppressed && !cause.frames.empty();
        });
        if (it == javaCauses.end()) {
            javaCauses.clear();
            javaTraceLines.clear();
            return;
        }
        chosen = &(*it);
        idxFrame = 0;
    }
    BuildMessage message;
    message.path = chosen->frames[idxFrame].first;
    message.line = chosen->frames[idxFrame].second;
    message.message = chosen->header;
    message.detail = std::move(javaTraceLines);
    javaCauses.clear();
    javaTraceLines.clear();
    pendingContext.clear();
    Add(std::move(message), kContinuation::kNone, true);
}

// Gradle's failed test, its exception and where on the next line:
//   AppTest > adds() FAILED                              (or 'com.example.AppTest > adds FAILED')
//       org.opentest4j.AssertionFailedError at AppTest.java:15
// With 'exceptionFormat = full' a whole stack trace follows instead - read as one.
bool BuildOutputParser::ParseGradleTest(const std::string &line) {
    if (!gradleTestCase.empty()) {
        auto testCase = std::move(gradleTestCase);
        gradleTestCase.clear();
        if (IsIndented(line)) {
            auto text = Trim(line);
            auto at = text.rfind(" at ");
            if (at != std::string::npos) {
                BuildMessage message;
                std::string file;
                SplitLocation(std::string_view(text).substr(at + 4), file, message.line, message.column);
                if ((message.line > 0) && EndsWith(file, ".java")) {
                    message.path = JavaPathOf(gradleTestClass, file);
                    message.message = testCase + ": " + text.substr(0, at);
                    Add(std::move(message), kContinuation::kNone, true);
                    return true;
                }
            }
        }
        return false;
    }
    if (IsIndented(line) || StartsWith(line, "> ") || !EndsWith(line, " FAILED")) {
        return false;
    }
    auto separator = line.find(" > ");
    if ((separator == std::string::npos) || (separator == 0)) {
        return false;
    }
    gradleTestCase = line.substr(0, line.size() - 7);
    gradleTestClass = line.substr(0, separator);
    return true;
}

// rustc / cargo: 'error[E0308]: mismatched types' / 'warning: unused variable: `x`', the place on the ' --> ' line
// under it. Cargo's own summaries ('could not compile', 'generated 1 warning') are not messages.
bool BuildOutputParser::ParseRust(const std::string &line) {
    BuildMessage message;
    std::string_view rest;
    if (StartsWith(line, "error")) {
        rest = std::string_view(line).substr(5);
        message.severity = BuildMessage::kSeverity::kError;
    } else if (StartsWith(line, "warning")) {
        rest = std::string_view(line).substr(7);
        message.severity = BuildMessage::kSeverity::kWarning;
    } else {
        return false;
    }
    std::string code;
    if (StartsWith(rest, "[")) {
        auto close = rest.find(']');
        if (close == std::string_view::npos) {
            return false;
        }
        code = std::string(rest.substr(1, close - 1));
        rest = rest.substr(close + 1);
    }
    if (!StartsWith(rest, ": ")) {
        return false;
    }
    auto text = Trim(rest.substr(2));
    static const std::string_view summaries[] = {"could not compile ", "aborting due to ", "build failed"};
    for (auto summary : summaries) {
        if (StartsWith(text, summary)) {
            return true;
        }
    }
    if ((text.find(") generated ") != std::string::npos) && (text.find(" warning") != std::string::npos)) {
        return true;
    }
    message.message = code.empty() ? text : text + " [" + code + "]";
    Add(std::move(message), kContinuation::kRust, false);
    return true;
}

// GNU ld / gold: '/usr/bin/ld: main.cpp:(.text+0x9): undefined reference to `foo()'', with -g the line instead of
// the section ('/work/main.cpp:5:'), an object before the source ('b.o:/work/b.cpp:1: multiple definition of ...').
// An object file is no place to go to: the message is listed without one.
bool BuildOutputParser::ParseLinker(const std::string &line) {
    static const std::string_view markers[] = {": undefined reference to ", ": multiple definition of "};
    if (IsIndented(line)) {
        return false;
    }
    auto pos = std::string::npos;
    for (auto marker : markers) {
        pos = std::min(pos, line.find(marker));
    }
    if (pos == std::string::npos) {
        return false;
    }
    auto location = std::string_view(line).substr(0, pos);
    // '/usr/bin/ld: ' - the tool
    auto toolEnd = location.rfind(": ");
    if (toolEnd != std::string_view::npos) {
        location = location.substr(toolEnd + 2);
    }
    for (std::string_view object : {".o:", ".obj:"}) {
        auto objectEnd = location.find(object);
        if (objectEnd != std::string_view::npos) {
            location = location.substr(objectEnd + object.size());
            break;
        }
    }
    // ':(.text+0x9)' - the section
    auto section = location.find(":(");
    if (section != std::string_view::npos) {
        location = location.substr(0, section);
    }
    BuildMessage message;
    SplitLocation(location, message.path, message.line, message.column);
    auto extension = fs::path(message.path).extension().string();
    if ((extension == ".o") || (extension == ".obj") || (extension == ".a") || (extension == ".so") ||
        (message.path.find('(') != std::string::npos)) {
        message.path.clear();
        message.line = 0;
        message.column = 0;
    }
    message.message = line.substr(pos + 2);
    Add(std::move(message), kContinuation::kNone, true);
    return true;
}

// lld's '>>> referenced by main.cpp:7 (/work/main.cpp:7)' - the place of the 'undefined symbol' above, the absolute
// one in the parentheses when there is one
void BuildOutputParser::ParseLinkerReference(const std::string &line) {
    static const std::string_view referenced = ">>> referenced by ";
    if (isSkippingRepeat || messages.empty() || !messages.back().path.empty() || !StartsWith(line, referenced)) {
        return;
    }
    auto rest = std::string_view(line).substr(referenced.size());
    auto open = rest.find(" (");
    if ((open != std::string_view::npos) && (rest.back() == ')')) {
        rest = rest.substr(open + 2, rest.size() - open - 3);
    }
    auto &message = messages.back();
    SplitLocation(Trim(rest), message.path, message.line, message.column);
    if (message.line == 0) {
        message.path.clear();
    }
}

// 'CMake Error at CMakeLists.txt:12 (add_executable):', 'CMake Warning (dev) in x.cmake:', 'CMake Error: msg'
bool BuildOutputParser::ParseCMake(const std::string &line) {
    static const std::pair<std::string_view, BuildMessage::kSeverity> headers[] = {
        {"CMake Error", BuildMessage::kSeverity::kError},
        {"CMake Warning", BuildMessage::kSeverity::kWarning},
        {"CMake Deprecation Error", BuildMessage::kSeverity::kError},
        {"CMake Deprecation Warning", BuildMessage::kSeverity::kWarning},
    };
    std::string_view rest;
    BuildMessage message;
    bool isMatch = false;
    for (auto &[header, severity] : headers) {
        if (StartsWith(line, header)) {
            rest = std::string_view(line).substr(header.size());
            message.severity = severity;
            isMatch = true;
            break;
        }
    }
    if (!isMatch) {
        return false;
    }
    if (StartsWith(rest, " (dev)")) {
        rest.remove_prefix(6);
    }
    if (StartsWith(rest, ":")) {
        message.message = Trim(rest.substr(1));
        isCMakeAwaitingText = message.message.empty();
        Add(std::move(message), kContinuation::kCMake, false);
        return true;
    }
    if (!StartsWith(rest, " at ") && !StartsWith(rest, " in ")) {
        return false;
    }
    rest.remove_prefix(4);
    // 'path:line (command):' - the command is not part of the place
    auto end = rest.find(" (");
    if (end == std::string_view::npos) {
        end = rest.rfind(':');
    }
    if (end == std::string_view::npos) {
        return false;
    }
    SplitLocation(rest.substr(0, end), message.path, message.line, message.column);
    isCMakeAwaitingText = true;
    Add(std::move(message), kContinuation::kCMake, false);
    return true;
}

// gcc / clang: 'path:line:col: error: msg' ('warning:', 'fatal error:', 'note:'); a tool's own 'clang: error: ...'.
// MSVC and clang-cl: 'path(line): error C2065: msg', 'path(line,col): warning: msg', 'x.obj : error LNK2019: msg',
// 'cl : Command line warning D9002 : msg' - the code goes at the end of the message, as clang's '[-Wflag]'
bool BuildOutputParser::ParseCompiler(const std::string &line) {
    if (IsIndented(line)) {
        return false;
    }
    // The line's trailing blanks are gone: 'x.cpp:3:4: warning:' when clang wrapped all of the message
    auto text = StripMSBuildProject(line) + " ";
    auto header = FindSeverity(text);
    if ((header.location == std::string::npos) || (header.location == 0)) {
        return false;
    }
    BuildMessage message;
    message.severity = header.severity;
    message.message = Trim(std::string_view(text).substr(header.textStart));
    if (!header.code.empty()) {
        message.message += message.message.empty() ? "[" + header.code + "]" : " [" + header.code + "]";
    }
    // 'x.obj : error' - MSVC's tools put a blank before the colon
    auto location = std::string_view(text).substr(0, header.location);
    while (!location.empty() && (location.back() == ' ')) {
        location.remove_suffix(1);
    }
    if (!SplitMSVCLocation(location, message.path, message.line, message.column)) {
        SplitLocation(location, message.path, message.line, message.column);
    }
    if (message.line == 0) {
        // No place: only a tool's own line counts ('clang: error: linker command failed', 'ld: warning: ...'), so
        // a sentence that happens to hold ': error: ' doesn't
        if (location.empty() || (location.find(' ') != std::string_view::npos)) {
            return false;
        }
        message.message = std::string(location) + ": " + message.message;
        message.path.clear();
    }
    // javac ('App.java:8: error: cannot find symbol'): its source line and caret follow, the column is the caret's
    auto isJavac = EndsWith(message.path, ".java") && (message.line > 0) && (message.column == 0);
    Add(std::move(message), isJavac ? kContinuation::kJavac : kContinuation::kCompiler, true);
    javacLine = kJavacLine::kSource;
    isMessageWrapOpen = !isJavac;
    return true;
}

// The first severity marker on the line: ': error: ' (gcc / clang) or ': error C2065: ' / ' : error LNK2019: ' /
// ': Command line warning D9002 : ' (MSVC) - where the location ends and the message starts
BuildOutputParser::SeverityMarker BuildOutputParser::FindSeverity(std::string_view text) {
    static const std::pair<std::string_view, BuildMessage::kSeverity> markers[] = {
        {": fatal error", BuildMessage::kSeverity::kError},
        {": error", BuildMessage::kSeverity::kError},
        {": warning", BuildMessage::kSeverity::kWarning},
        {": note", BuildMessage::kSeverity::kNote},
        {": Command line error", BuildMessage::kSeverity::kError},
        {": Command line warning", BuildMessage::kSeverity::kWarning},
    };
    SeverityMarker best;
    for (auto &[marker, severity] : markers) {
        size_t from = 0;
        while (from < text.size()) {
            auto found = text.find(marker, from);
            if ((found == std::string_view::npos) || (found >= best.location)) {
                break;
            }
            from = found + 1;
            auto end = found + marker.size();
            std::string code;
            // MSVC's code: ' C2065', 'LNK2019', 'D9002' - letters then digits
            if ((end < text.size()) && (text[end] == ' ')) {
                auto start = end + 1;
                auto pos = start;
                while ((pos < text.size()) && std::isupper((unsigned char)text[pos])) {
                    pos++;
                }
                auto digits = pos;
                while ((pos < text.size()) && std::isdigit((unsigned char)text[pos])) {
                    pos++;
                }
                if ((digits == start) || (pos == digits)) {
                    continue;
                }
                code = std::string(text.substr(start, pos - start));
                end = pos;
                if ((end < text.size()) && (text[end] == ' ')) {
                    end++;
                }
            }
            if ((end + 1 >= text.size()) || (text[end] != ':') || (text[end + 1] != ' ')) {
                continue;
            }
            best.location = found;
            best.textStart = end + 2;
            best.severity = severity;
            best.code = std::move(code);
            break;
        }
    }
    return best;
}

// MSVC's 'path(line)' / 'path(line,col)' - false when the location isn't one
bool BuildOutputParser::SplitMSVCLocation(std::string_view location, std::string &path, uint32_t &line, uint32_t &column) {
    if (location.empty() || (location.back() != ')')) {
        return false;
    }
    auto open = location.rfind('(');
    if ((open == std::string_view::npos) || (open == 0)) {
        return false;
    }
    auto inside = location.substr(open + 1, location.size() - open - 2);
    auto comma = inside.find(',');
    auto lineText = inside.substr(0, comma);
    auto columnText = (comma == std::string_view::npos) ? std::string_view() : inside.substr(comma + 1);
    if (!IsAllDigits(lineText) || (!columnText.empty() && !IsAllDigits(columnText)) ||
        ((comma != std::string_view::npos) && columnText.empty())) {
        return false;
    }
    path = std::string(location.substr(0, open));
    line = (uint32_t)std::stoul(std::string(lineText));
    column = columnText.empty() ? 0 : (uint32_t)std::stoul(std::string(columnText));
    return true;
}

// MSBuild ends every line with the project it builds: 'a.cpp(3): error C2065: msg [C:\src\x.vcxproj]'
std::string BuildOutputParser::StripMSBuildProject(const std::string &line) {
    static const std::string_view suffix = "proj]";
    if ((line.size() < suffix.size()) || (line.compare(line.size() - suffix.size(), suffix.size(), suffix) != 0)) {
        return line;
    }
    auto open = line.rfind(" [");
    if (open == std::string::npos) {
        return line;
    }
    return line.substr(0, open);
}

// 'In file included from a.h:3,' / '                 from b.cpp:1:' / 'x.cpp: In function 'int f()':' - kept for
// the message that follows
bool BuildOutputParser::ParseIncludeContext(const std::string &line) {
    if (StartsWith(line, "In file included from ")) {
        pendingContext.clear();
        pendingContext.push_back(line);
        return true;
    }
    if (!pendingContext.empty() && IsIndented(line) && StartsWith(Trim(line), "from ")) {
        pendingContext.push_back(line);
        return true;
    }
    // gcc's 'x.cpp: In function', ld's '/usr/bin/ld: main.o: in function `main':'
    if (!line.empty() && (line.back() == ':') && !IsIndented(line) &&
        ((line.find(": In ") != std::string::npos) || (line.find(": At global scope") != std::string::npos) ||
         (line.find(": in function `") != std::string::npos))) {
        pendingContext.push_back(line);
        return true;
    }
    return false;
}

void BuildOutputParser::Add(BuildMessage message, kContinuation nextContinuation, bool isRepeatChecked) {
    continuation = nextContinuation;
    message.directory = CurrentDirectory();
    message.outputLine = numLines;
    if (isRepeatChecked) {
        // The same header warning comes once per translation unit
        auto key = RepeatKey(message);
        if (!seen.insert(key).second) {
            isSkippingRepeat = true;
            pendingContext.clear();
            return;
        }
    }
    isSkippingRepeat = false;
    message.detail.insert(message.detail.begin(), pendingContext.begin(), pendingContext.end());
    pendingContext.clear();
    messages.push_back(std::move(message));
}

// The rest of a wrapped message: its repeat check is redone with the whole text
void BuildOutputParser::AppendWrapped(const std::string &text) {
    if (isSkippingRepeat || messages.empty()) {
        return;
    }
    auto &message = messages.back();
    seen.erase(RepeatKey(message));
    message.message += message.message.empty() ? text : " " + text;
    if (!seen.insert(RepeatKey(message)).second) {
        messages.pop_back();
        isSkippingRepeat = true;
    }
}

std::string BuildOutputParser::RepeatKey(const BuildMessage &message) {
    return std::to_string((int)message.severity) + "\x1f" + message.directory + "\x1f" + message.path + "\x1f" +
           std::to_string(message.line) + "\x1f" + std::to_string(message.column) + "\x1f" + message.message;
}

const std::string &BuildOutputParser::CurrentDirectory() const {
    static const std::string none;
    return directories.empty() ? none : directories.back();
}
