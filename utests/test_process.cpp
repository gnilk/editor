//
// Process (docs/usability-round.md §0), through Process::Create - ProcessUnix on macOS and Linux, ProcessWindows on
// Windows. Real children - 'sh', 'true', 'false', 'sleep' - since what is tested is the spawning, the pipes and the
// waiting; on Windows they come from Git for Windows' or MSYS2's 'usr\bin', which must be on PATH. The terminal's shell
// next to our children (unix only): test_process_pty.cpp.
//
#include <testinterface.h>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "Core/Process.h"

using namespace gedit;
namespace fs = std::filesystem;
using kState = Process::kState;

extern "C" {
    DLL_EXPORT int test_process(ITesting *t);
    DLL_EXPORT int test_process_exitcode(ITesting *t);
    DLL_EXPORT int test_process_stdout(ITesting *t);
    DLL_EXPORT int test_process_stderr(ITesting *t);
    DLL_EXPORT int test_process_largeoutput(ITesting *t);
    DLL_EXPORT int test_process_workingdir(ITesting *t);
    DLL_EXPORT int test_process_arguments(ITesting *t);
    DLL_EXPORT int test_process_nosuchcommand(ITesting *t);
    DLL_EXPORT int test_process_kill(ITesting *t);
    DLL_EXPORT int test_process_async(ITesting *t);
    DLL_EXPORT int test_process_dropref(ITesting *t);
    DLL_EXPORT int test_process_stdin(ITesting *t);
    DLL_EXPORT int test_process_inheritedpipe(ITesting *t);
    DLL_EXPORT int test_process_startonce(ITesting *t);
    DLL_EXPORT int test_process_stopall(ITesting *t);
    DLL_EXPORT int test_process_stopall_atexit(ITesting *t);
    DLL_EXPORT int test_process_stopall_chained(ITesting *t);
}

namespace {
    struct Captured {
        std::mutex lock;
        std::string out;
        std::string err;
    };

    Process::Ref ShellScript(const std::string &script, Captured &captured) {
        auto process = Process::Create("sh", {"-c", script});
        process->SetOnStdOut([&captured](const std::string &data) {
            std::lock_guard<std::mutex> guard(captured.lock);
            captured.out += data;
        });
        process->SetOnStdErr([&captured](const std::string &data) {
            std::lock_guard<std::mutex> guard(captured.lock);
            captured.err += data;
        });
        return process;
    }

    // Built next to the test library, run from the build dir; '.exe' is added on Windows by Process
    fs::path HelperPath() {
        return fs::current_path() / "process-exit-helper";
    }

    // The lines of a child's output - a Windows child's stdio writes "\r\n"
    std::vector<std::string> OutputLines(const std::string &out) {
        std::vector<std::string> lines;
        size_t start = 0;
        while (start < out.size()) {
            auto end = out.find('\n', start);
            if (end == std::string::npos) {
                end = out.size();
            }
            auto line = out.substr(start, end - start);
            if (!line.empty() && (line.back() == '\r')) {
                line.pop_back();
            }
            lines.push_back(line);
            start = end + 1;
        }
        return lines;
    }
}

DLL_EXPORT int test_process(ITesting *t) {
    return kTR_Pass;
}

DLL_EXPORT int test_process_exitcode(ITesting *t) {
    auto ok = Process::Create("true")->Run();
    TR_ASSERT(t, ok.state == kState::kExited);
    TR_ASSERT(t, ok.exitCode == 0);
    TR_ASSERT(t, ok.IsSuccess());

    auto failed = Process::Create("false")->Run();
    TR_ASSERT(t, failed.state == kState::kExited);
    TR_ASSERT(t, failed.exitCode == 1);
    TR_ASSERT(t, !failed.IsSuccess());

    auto code = Process::Create("sh", {"-c", "exit 42"})->Run();
    TR_ASSERT(t, code.exitCode == 42);
    return kTR_Pass;
}

DLL_EXPORT int test_process_stdout(ITesting *t) {
    Captured captured;
    // The arguments reach the child as they are, one each - no shell between
    auto process = Process::Create("printf", {"%s|%s", "a b", "c"});
    process->SetOnStdOut([&captured](const std::string &data) {
        captured.out += data;
    });
    auto result = process->Run();
    TR_ASSERT(t, result.IsSuccess());
    TR_ASSERT(t, captured.out == "a b|c");
    return kTR_Pass;
}

DLL_EXPORT int test_process_stderr(ITesting *t) {
    Captured captured;
    auto result = ShellScript("echo out; echo err 1>&2; exit 3", captured)->Run();
    TR_ASSERT(t, result.exitCode == 3);
    TR_ASSERT(t, captured.out == "out\n");
    TR_ASSERT(t, captured.err == "err\n");
    return kTR_Pass;
}

DLL_EXPORT int test_process_largeoutput(ITesting *t) {
    // More than a pipe holds (64 KB) and more than one read: a reader that waited for the exit first would deadlock
    Captured captured;
    auto result = ShellScript("i=0; while [ $i -lt 20000 ]; do echo 0123456789; i=$((i+1)); done", captured)->Run();
    TR_ASSERT(t, result.IsSuccess());
    TR_ASSERT(t, captured.out.size() == 20000 * 11);
    return kTR_Pass;
}

DLL_EXPORT int test_process_workingdir(ITesting *t) {
    auto dir = fs::canonical(fs::temp_directory_path());
    std::string out;
    auto process = Process::Create(HelperPath().string(), {"cwd"});
    process->SetOnStdOut([&out](const std::string &data) {
        out += data;
    });
    process->SetWorkingDirectory(dir);
    TR_ASSERT(t, process->Run().IsSuccess());
    TR_ASSERT(t, fs::canonical(OutputLines(out).at(0)) == dir);
    return kTR_Pass;
}

DLL_EXPORT int test_process_arguments(ITesting *t) {
    // Each argument arrives as it was given: Windows has one command line, quoted by Process and split again by the
    // child's C runtime - blanks, quotes, backslashes before a quote and at the end, an empty one
    std::vector<std::string> arguments = {"a b", "c\"d", "e\\", "f\\\"g", "", "h\\i j", "\\\\server\\share"};
    std::vector<std::string> helperArguments = {"args"};
    helperArguments.insert(helperArguments.end(), arguments.begin(), arguments.end());
    std::string out;
    auto process = Process::Create(HelperPath().string(), helperArguments);
    process->SetOnStdOut([&out](const std::string &data) {
        out += data;
    });
    TR_ASSERT(t, process->Run().IsSuccess());
    auto lines = OutputLines(out);
    TR_ASSERT(t, lines.size() == arguments.size());
    for (size_t i = 0; i < arguments.size(); i++) {
        TR_ASSERT(t, lines[i] == "[" + arguments[i] + "]");
    }
    return kTR_Pass;
}

DLL_EXPORT int test_process_nosuchcommand(ITesting *t) {
    bool isExitCalled = false;
    auto process = Process::Create("goatedit-no-such-command");
    process->SetOnExit([&isExitCalled](const Process::Result &result) {
        isExitCalled = (result.state == kState::kFailedToStart);
    });
    TR_ASSERT(t, !process->Start());
    TR_ASSERT(t, isExitCalled);
    auto result = process->WaitFor();
    TR_ASSERT(t, result.state == kState::kFailedToStart);
    TR_ASSERT(t, !result.error.empty());
    TR_ASSERT(t, !process->IsRunning());
    return kTR_Pass;
}

DLL_EXPORT int test_process_kill(ITesting *t) {
    auto process = Process::Create("sleep", {"30"});
    auto timeStart = std::chrono::steady_clock::now();
    TR_ASSERT(t, process->Start());
    TR_ASSERT(t, process->IsRunning());
    TR_ASSERT(t, process->Kill());
    auto result = process->WaitFor();
    TR_ASSERT(t, result.state == kState::kSignalled);
    TR_ASSERT(t, std::chrono::steady_clock::now() - timeStart < std::chrono::seconds(5));
    // Reaped: its pid may be someone else's now
    TR_ASSERT(t, !process->Kill());
    return kTR_Pass;
}

DLL_EXPORT int test_process_async(ITesting *t) {
    // Start() returns while the child runs; the callbacks come from another thread, output before the exit
    Captured captured;
    std::atomic<bool> isExited = false;
    std::atomic<bool> isOutputFirst = false;
    std::thread::id idCallback;
    auto process = ShellScript("sleep 0.2; echo done", captured);
    process->SetOnExit([&](const Process::Result &result) {
        std::lock_guard<std::mutex> guard(captured.lock);
        isOutputFirst = (captured.out == "done\n");
        idCallback = std::this_thread::get_id();
        isExited = true;
    });
    TR_ASSERT(t, process->Start());
    TR_ASSERT(t, !isExited);
    TR_ASSERT(t, process->WaitFor().IsSuccess());
    TR_ASSERT(t, isExited);
    TR_ASSERT(t, isOutputFirst);
    TR_ASSERT(t, idCallback != std::this_thread::get_id());
    return kTR_Pass;
}

DLL_EXPORT int test_process_dropref(ITesting *t) {
    // Dropping the last Ref doesn't stop it: the exit still arrives
    std::atomic<bool> isExited = false;
    {
        auto process = Process::Create("sh", {"-c", "sleep 0.1"});
        process->SetOnExit([&isExited](const Process::Result &result) {
            isExited = result.IsSuccess();
        });
        TR_ASSERT(t, process->Start());
    }
    for (int i = 0; (i < 100) && !isExited; i++) {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    TR_ASSERT(t, isExited);
    return kTR_Pass;
}

DLL_EXPORT int test_process_stdin(ITesting *t) {
    // Nothing on stdin: a command that reads gets the end at once instead of waiting for the editor's input
    Captured captured;
    auto result = ShellScript("cat; echo end", captured)->Run();
    TR_ASSERT(t, result.IsSuccess());
    TR_ASSERT(t, captured.out == "end\n");
    return kTR_Pass;
}

DLL_EXPORT int test_process_inheritedpipe(ITesting *t) {
    // A grandchild that outlives the child holds the pipe open: the reader stops at the child's exit, not at a pipe
    // that ends 3 seconds later. The same holds for a pipe another spawn inherited (Process.cpp, MakePipe).
    Captured captured;
    auto timeStart = std::chrono::steady_clock::now();
    auto result = ShellScript("echo start; sleep 3 & exit 0", captured)->Run();
    TR_ASSERT(t, result.IsSuccess());
    TR_ASSERT(t, captured.out == "start\n");
    TR_ASSERT(t, std::chrono::steady_clock::now() - timeStart < std::chrono::seconds(2));
    return kTR_Pass;
}

DLL_EXPORT int test_process_startonce(ITesting *t) {
    auto process = Process::Create("true");
    TR_ASSERT(t, process->Start());
    TR_ASSERT(t, !process->Start());
    TR_ASSERT(t, process->WaitFor().IsSuccess());
    return kTR_Pass;
}

DLL_EXPORT int test_process_stopall(ITesting *t) {
    // Two running, their Refs dropped: StopAll kills both and returns after both exit callbacks have run
    std::atomic<int> numExited = 0;
    for (int i = 0; i < 2; i++) {
        auto process = Process::Create("sleep", {"30"});
        process->SetOnExit([&numExited](const Process::Result &result) {
            numExited++;
        });
        TR_ASSERT(t, process->Start());
    }
    auto timeStart = std::chrono::steady_clock::now();
    TR_ASSERT(t, Process::StopAll() == 2);
    TR_ASSERT(t, numExited == 2);
    TR_ASSERT(t, std::chrono::steady_clock::now() - timeStart < std::chrono::seconds(2));
    // Nothing left
    TR_ASSERT(t, Process::StopAll() == 0);
    return kTR_Pass;
}

// open-bugs #32: a process still running at exit() must finish (killed, its exit callback run) before the statics its
// callback reaches are destroyed. process-exit-helper (built next to libutests, run from the build dir) returns from
// main with a 'sleep 30' running and reports from the callback: 'K' = the statics were still there.
DLL_EXPORT int test_process_stopall_atexit(ITesting *t) {
    auto helper = HelperPath();
    std::string out;
    auto process = Process::Create(helper.string());
    process->SetOnStdOut([&out](const std::string &data) {
        out += data;
    });
    auto timeStart = std::chrono::steady_clock::now();
    auto result = process->Run();
    TR_ASSERT(t, result.IsSuccess());
    // Before the fix nothing ran the callback before the helper was gone: no report at all
    TR_ASSERT(t, out == "K");
    TR_ASSERT(t, std::chrono::steady_clock::now() - timeStart < std::chrono::seconds(5));
    return kTR_Pass;
}

// The Linux ASan run of #32 after the first fix: StopAll killed 'git show', whose exit callback started 'git status' -
// not in StopAll's list, still running when the statics went. A process started from a callback during the stop must
// end inside it too: here and in the helper's real exit.
DLL_EXPORT int test_process_stopall_chained(ITesting *t) {
    std::atomic<bool> isNextDone = false;
    Process::Ref next;
    auto first = Process::Create("sleep", {"30"});
    first->SetOnExit([&](const Process::Result &result) {
        next = Process::Create("sleep", {"30"});
        next->SetOnExit([&isNextDone](const Process::Result &nextResult) {
            isNextDone = true;
        });
        next->Start();
    });
    TR_ASSERT(t, first->Start());
    auto timeStart = std::chrono::steady_clock::now();
    Process::StopAll();
    TR_ASSERT(t, isNextDone);
    TR_ASSERT(t, (next != nullptr) && !next->IsRunning());
    TR_ASSERT(t, std::chrono::steady_clock::now() - timeStart < std::chrono::seconds(2));
    // A plain StopAll doesn't keep refusing: a process starts afterwards
    auto after = Process::Create("sh", {"-c", "exit 0"});
    TR_ASSERT(t, after->Run().IsSuccess());

    auto helper = HelperPath();
    std::string out;
    auto process = Process::Create(helper.string(), {"chain"});
    process->SetOnStdOut([&out](const std::string &data) {
        out += data;
    });
    TR_ASSERT(t, process->Run().IsSuccess());
    TR_ASSERT(t, out == "KK");
    return kTR_Pass;
}
