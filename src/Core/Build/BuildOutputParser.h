//
// Reads a build's output and picks out its errors and warnings (docs/build-messages.md, hitlist #52).
//
// Streaming: Feed() takes the bytes as they come off the pty - colour escapes, '\r' progress lines, a line split
// across two reads - and a message is listed as soon as its line is complete. The same parser reads a finished
// command's output after the fact (Feed it all, then Finish()). No terminal, no editor: text in, messages out.
//
// The tools it knows are built in (§9.2): gcc / clang, MSVC / clang-cl (also through make, ninja, cmake --build), CMake's own
// messages, trun's test failures, rustc / cargo, GNU ld / lld, Python's tracebacks and warnings, Go's compiler / vet
// lines, test failures and panics, javac (also through Gradle) and Maven, Java's stack traces and Gradle's failed tests,
// and make's / ninja's 'Entering directory' (what relative paths are relative to).
//

#ifndef GEDIT_BUILDOUTPUTPARSER_H
#define GEDIT_BUILDOUTPUTPARSER_H

#include <string>
#include <string_view>
#include <vector>
#include <memory>
#include <set>

#include "BuildMessage.h"

namespace gedit {
    class BuildOutputParser {
    public:
        using Ref = std::shared_ptr<BuildOutputParser>;

    public:
        BuildOutputParser() = default;
        virtual ~BuildOutputParser() = default;

        // Bytes from the output, any length, UTF-8; escapes and '\r' are handled here
        void Feed(std::string_view bytes);
        // The output ended: a last line without its '\n' is read too
        void Finish();
        // Back to nothing read - a new run
        void Reset();

        const std::vector<BuildMessage> &Messages() const { return messages; }
        size_t NumErrors() const;
        size_t NumWarnings() const;
        // Complete lines read so far
        size_t NumLines() const { return numLines; }

    protected:
        // One complete line, escapes stripped, no line end
        void ParseLine(const std::string &line);

    private:
        enum class kEscState {
            kText,
            kEsc,       // after ESC
            kCsi,       // ESC [ ... final byte
            kString,    // ESC ] / P / _ / ^ ... BEL or ESC '\'
            kStringEsc, // ESC inside a string - '\' ends it
        };
        // What the lines after a message are
        enum class kContinuation {
            kNone,
            kCompiler,  // gcc / clang: indented lines (source, caret), 'note:' lines
            kCMake,     // CMake: the indented message lines, blank lines inside
            kRust,      // rustc: ' --> path:line:col' (the place), the '  |' source lines, '  = note:', up to a blank line
            kJavac,     // javac: the source line (indented or not), the caret under it (the column), '  symbol:' lines
            kMaven,     // Maven: javac's '  symbol:' lines, bare or as '[ERROR]   symbol:'
        };
        // What a javac message's next line is
        enum class kJavacLine {
            kSource,
            kCaret,
            kNotes,
        };
        // Where a compiler line's severity marker is: the location ends at 'location', the message starts at 'textStart'
        struct SeverityMarker {
            size_t location = std::string::npos;
            size_t textStart = 0;
            BuildMessage::kSeverity severity = BuildMessage::kSeverity::kError;
            std::string code;   // MSVC's 'C2065', 'LNK2019'; empty for gcc / clang
        };
        // One 'File "path", line N, in f' of a Python traceback, with the source lines under it
        struct PythonFrame {
            std::string path;
            uint32_t line = 0;
            std::vector<std::string> lines;
        };
        // A Java stack trace's exception ('java.lang.X: msg', then each 'Caused by: ...') and where its frames are
        struct JavaCause {
            std::string header;
            bool isSuppressed = false;      // 'Suppressed: ...' - never the place
            std::vector<std::pair<std::string, uint32_t>> frames;   // 'com/example/App.java', line - top first
            std::vector<bool> isLibraryFrame;
        };

    private:
        void AcceptByte(char ch);
        void EndLine();

        bool ParseDirectory(const std::string &line);
        bool ParseTrun(const std::string &line);
        bool ParsePython(const std::string &line);
        bool ParsePythonWarning(const std::string &line);
        bool ParseRust(const std::string &line);
        bool ParseGo(const std::string &line);
        bool ParseGoTest(const std::string &line);
        bool ParseGoPanic(const std::string &line);
        void EndGoPanic();
        bool ParseMaven(const std::string &line);
        bool ParseJavaTrace(const std::string &line);
        void EndJavaTrace();
        bool ParseGradleTest(const std::string &line);
        bool ParseLinker(const std::string &line);
        void ParseLinkerReference(const std::string &line);
        bool ParseCompiler(const std::string &line);
        static SeverityMarker FindSeverity(std::string_view text);
        static bool SplitMSVCLocation(std::string_view location, std::string &path, uint32_t &line, uint32_t &column);
        static std::string StripMSBuildProject(const std::string &line);
        bool ParseCMake(const std::string &line);
        bool ParseContinuation(const std::string &line);
        bool ParseIncludeContext(const std::string &line);

        void Add(BuildMessage message, kContinuation nextContinuation, bool isRepeatChecked);
        void AppendWrapped(const std::string &text);
        static std::string RepeatKey(const BuildMessage &message);
        const std::string &CurrentDirectory() const;

    private:
        std::vector<BuildMessage> messages;
        std::set<std::string> seen;     // RepeatKey of every message listed
        size_t numLines = 0;

        // The line being read
        std::string current;
        kEscState escState = kEscState::kText;
        bool isPendingCR = false;

        // make / ninja 'Entering directory', innermost last
        std::vector<std::string> directories;
        // 'In file included from ...' / 'In function ...' - for the message that follows
        std::vector<std::string> pendingContext;
        kContinuation continuation = kContinuation::kNone;
        // The last message was a repeat (a header's warning once per translation unit): its lines are dropped too
        bool isSkippingRepeat = false;
        // CMake: the message text is on the indented line after the header
        bool isCMakeAwaitingText = false;
        // Clang wrapped the message: its indented lines right after it are its text, not detail
        bool isMessageWrapOpen = false;
        // trun: the case running ('=== RUN'), named in its failure's message
        std::string trunCase;
        // Go: the test messages read before their case's '--- FAIL' / '--- PASS' ('go test -v' prints them first), and
        // inside a '--- FAIL' block (they follow it)
        std::vector<BuildMessage> goTestPending;
        bool isInGoTestFail = false;
        // The first message of the package 'go test' is in - its 'FAIL\t<import path>' line comes after them
        size_t goTestPackageStart = 0;
        // Go: a 'panic: ' / 'fatal error: ' and its goroutine trace - listed when the trace ends
        bool isInGoPanic = false;
        bool isGoPanicTraceSeen = false;    // the first 'goroutine N [...]:' read
        bool isGoPanicFirstGoroutine = false;   // reading the first goroutine's frames (the one that panicked)
        BuildMessage goPanic;
        std::vector<std::pair<std::string, uint32_t>> goPanicFrames;   // the first goroutine's 'path:line', top first
        // Python: inside a traceback ('Traceback (most recent call last):' or a SyntaxError's 'File' line), its frames
        bool isInPythonTraceback = false;
        std::vector<PythonFrame> pythonFrames;
        // javac: what the next line of its message is
        kJavacLine javacLine = kJavacLine::kSource;
        // The line before this one - a Java stack trace's exception is only known as one when its first 'at' comes
        std::string previousLine;
        // Java: inside a stack trace, its exceptions; the lines, as detail
        bool isInJavaTrace = false;
        std::vector<JavaCause> javaCauses;
        std::vector<std::string> javaTraceLines;
        // Gradle: 'AppTest > adds() FAILED' read - its exception's 'X at AppTest.java:15' comes on the next line
        std::string gradleTestCase;
        std::string gradleTestClass;
    };
}

#endif //GEDIT_BUILDOUTPUTPARSER_H
