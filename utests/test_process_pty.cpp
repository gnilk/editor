//
// The terminal's shell (UnixPty) next to Process's children - module 'process', unix only (test_process.cpp has the rest).
//
#include <testinterface.h>

#include <atomic>
#include <chrono>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

#include <signal.h>

#include "Core/Process.h"
#include "Core/unix/UnixPty.h"

using namespace gedit;

extern "C" {
    DLL_EXPORT int test_process_shellsurvives(ITesting *t);
    DLL_EXPORT int test_process_shellclose(ITesting *t);
    DLL_EXPORT int test_process_shellexit(ITesting *t);
    DLL_EXPORT int test_process_shellclose_ignoreshup(ITesting *t);
    DLL_EXPORT int test_process_shellclose_output_on_hup(ITesting *t);
    DLL_EXPORT int test_process_shellclose_second_shell(ITesting *t);
    DLL_EXPORT int test_process_shellenv(ITesting *t);
    DLL_EXPORT int test_process_shelltabenv(ITesting *t);
}

// The embedded terminal's shell keeps delivering output after one of OUR children exits. A SIGCHLD handler
// (Linux only) set the shell to kTerminate on any child's exit - the first 'git rev-parse' after opening a folder
// stopped the pty reader, and the terminal showed nothing from then on while the shell still ran the commands.
DLL_EXPORT int test_process_shellsurvives(ITesting *t) {
    // Static, so the delegate's locals are gone before it is - the shell has exited by then (see the end)
    static UnixPty shell;
    std::mutex lock;
    std::string output;
    shell.SetOutputDelegate([&lock, &output](const uint8_t *buffer, size_t length) {
        std::lock_guard<std::mutex> guard(lock);
        output.append(reinterpret_cast<const char *>(buffer), length);
    });
    TR_ASSERT(t, shell.Begin("/bin/sh", "-i", {}));
    auto tEnd = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while ((shell.GetState() != PtySession::State::kRunning) && (std::chrono::steady_clock::now() < tEnd)) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    TR_ASSERT(t, shell.GetState() == PtySession::State::kRunning);

    // One of the editor's own children comes and goes
    TR_ASSERT(t, Process::Create("true", {})->Run().exitCode == 0);
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    TR_ASSERT(t, shell.GetState() == PtySession::State::kRunning);

    std::u32string cmd = U"echo goat_$((40+2))\n";
    shell.SendCmd(cmd);
    bool isSeen = false;
    tEnd = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (!isSeen && (std::chrono::steady_clock::now() < tEnd)) {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        std::lock_guard<std::mutex> guard(lock);
        isSeen = (output.find("goat_42") != std::string::npos);
    }

    // Done with it: the shell exits, the reader sees EIO and stops (and stops calling into our locals)
    std::u32string exitCmd = U"exit\n";
    shell.SendCmd(exitCmd);
    tEnd = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while ((shell.GetState() != PtySession::State::kTerminated) && (std::chrono::steady_clock::now() < tEnd)) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    shell.SetOutputDelegate(nullptr);

    TR_ASSERT(t, isSeen);
    return kTR_Pass;
}


namespace {
    bool WaitForShellState(const PtySession &shell, PtySession::State state, int timeoutMs) {
        auto tEnd = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
        while ((shell.GetState() != state) && (std::chrono::steady_clock::now() < tEnd)) {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        return shell.GetState() == state;
    }
}

// The crash on quit (2026-11-17, Mac): the pty reader was a detached thread holding the Shell's 'this', and
// nothing waited for it - the TerminalController (and its Shell) went away while the reader was still in poll().
// Close() must return only when the reader is gone, so the Shell can be destroyed right after.
DLL_EXPORT int test_process_shellclose(ITesting *t) {
    auto shell = std::make_unique<UnixPty>();
    std::atomic<size_t> nBytes { 0 };
    shell->SetOutputDelegate([&nBytes](const uint8_t *, size_t length) {
        nBytes += length;
    });
    TR_ASSERT(t, shell->Begin("/bin/sh", "-i", {}));
    TR_ASSERT(t, WaitForShellState(*shell, PtySession::State::kRunning, 3000));

    auto tStart = std::chrono::steady_clock::now();
    shell->Close();
    auto msClose = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - tStart).count();
    bool isStopped = (shell->GetState() == PtySession::State::kTerminated);
    if (!isStopped) {
        // The reader is still running and holds 'this' - destroying the Shell now would be the crash itself
        shell.release();
    }
    TR_ASSERT(t, isStopped);
    TR_ASSERT(t, msClose < 1000);
    shell.reset();
    return kTR_Pass;
}

// A shell that ends by itself is told about, once, and a new one can be started in its place (hitlist #82); one that
// Close() ended is not
DLL_EXPORT int test_process_shellexit(ITesting *t) {
    UnixPty shell;
    std::atomic<int> nExits { 0 };
    std::atomic<bool> isTerminatedAtExit { false };
    shell.SetOutputDelegate([](const uint8_t *, size_t) {});
    shell.SetExitDelegate([&shell, &nExits, &isTerminatedAtExit]() {
        isTerminatedAtExit = (shell.GetState() == PtySession::State::kTerminated);
        nExits++;
    });
    std::u32string cmd = U"exit\n";
    for (int round = 1; round <= 2; round++) {
        TR_ASSERT(t, shell.Begin("/bin/sh", "-i", {}));
        TR_ASSERT(t, WaitForShellState(shell, PtySession::State::kRunning, 3000));
        shell.SendCmd(cmd);
        TR_ASSERT(t, WaitForShellState(shell, PtySession::State::kTerminated, 3000));
        // Joins the reader: the delegate has returned
        shell.Close();
        TR_ASSERT(t, nExits == round);
        TR_ASSERT(t, isTerminatedAtExit);
    }
    TR_ASSERT(t, shell.Begin("/bin/sh", "-i", {}));
    TR_ASSERT(t, WaitForShellState(shell, PtySession::State::kRunning, 3000));
    shell.Close();
    TR_ASSERT(t, nExits == 2);
    return kTR_Pass;
}

// A shell (or a job) that ignores the hangup must not hang the quit: Close() ends it anyway, in bounded time
DLL_EXPORT int test_process_shellclose_ignoreshup(ITesting *t) {
    auto shell = std::make_unique<UnixPty>();
    std::mutex lock;
    std::string output;
    shell->SetOutputDelegate([&lock, &output](const uint8_t *buffer, size_t length) {
        std::lock_guard<std::mutex> guard(lock);
        output.append(reinterpret_cast<const char *>(buffer), length);
    });
    TR_ASSERT(t, shell->Begin("/bin/sh", "-i", {}));
    TR_ASSERT(t, WaitForShellState(*shell, PtySession::State::kRunning, 3000));
    std::u32string cmd = U"trap '' HUP; echo trap_$((1+1))\n";
    shell->SendCmd(cmd);
    bool isTrapped = false;
    auto tEnd = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (!isTrapped && (std::chrono::steady_clock::now() < tEnd)) {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        std::lock_guard<std::mutex> guard(lock);
        isTrapped = (output.find("trap_2") != std::string::npos);
    }
    TR_ASSERT(t, isTrapped);

    auto tStart = std::chrono::steady_clock::now();
    shell->Close();
    auto msClose = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - tStart).count();
    bool isStopped = (shell->GetState() == PtySession::State::kTerminated);
    if (!isStopped) {
        shell.release();
    }
    TR_ASSERT(t, isStopped);
    TR_ASSERT(t, msClose < 2000);
    shell.reset();
    return kTR_Pass;
}

// The hang on quit with bash 5 (2026-11-19, Mac): a shell that writes on the hangup and exits, its output still
// queued for us. The reader has stopped reading by then (it waits for the shell) - and on macOS the exiting shell
// waits in the kernel for that output to drain, SIGKILL or not. Our end of the pty closes before the wait.
DLL_EXPORT int test_process_shellclose_output_on_hup(ITesting *t) {
    auto shell = std::make_unique<UnixPty>();
    std::mutex lock;
    std::string output;
    shell->SetOutputDelegate([&lock, &output](const uint8_t *buffer, size_t length) {
        std::lock_guard<std::mutex> guard(lock);
        output.append(reinterpret_cast<const char *>(buffer), length);
    });
    TR_ASSERT(t, shell->Begin("/bin/sh", "-i", {}));
    TR_ASSERT(t, WaitForShellState(*shell, PtySession::State::kRunning, 3000));
    std::u32string cmd = U"trap 'head -c 4000 /dev/zero | tr \"\\0\" x; exit' HUP; echo trap_$((1+1))\n";
    shell->SendCmd(cmd);
    bool isTrapped = false;
    auto tEnd = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (!isTrapped && (std::chrono::steady_clock::now() < tEnd)) {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        std::lock_guard<std::mutex> guard(lock);
        isTrapped = (output.find("trap_2") != std::string::npos);
    }
    TR_ASSERT(t, isTrapped);

    // On a thread: before the fix Close() never returned
    std::atomic<bool> isClosed = false;
    std::thread closer([&shell, &isClosed]() {
        shell->Close();
        isClosed = true;
    });
    tEnd = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (!isClosed && (std::chrono::steady_clock::now() < tEnd)) {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    if (!isClosed) {
        // Stuck for good: leave the thread and the Shell behind rather than hang the run
        closer.detach();
        shell.release();
    }
    TR_ASSERT(t, isClosed);
    closer.join();
    TR_ASSERT(t, shell->GetState() == PtySession::State::kTerminated);
    shell.reset();
    return kTR_Pass;
}

// The hang on quit with agent tabs (2026-11-24, Mac, open-bugs #36): the pty master wasn't close-on-exec, so a shell
// started later held an earlier one's master open. Closing our end then didn't close the pty: a job in the first shell
// that outlives the hangup (an agent) kept writing into a pty nobody reads, the dying shell waited in the kernel, and
// Close() never returned. With a second shell running, closing the first must end in bounded time - and its job with it.
DLL_EXPORT int test_process_shellclose_second_shell(ITesting *t) {
    auto first = std::make_unique<UnixPty>();
    std::mutex lock;
    std::string output;
    first->SetOutputDelegate([&lock, &output](const uint8_t *buffer, size_t length) {
        std::lock_guard<std::mutex> guard(lock);
        if (output.size() < 4096) {
            output.append(reinterpret_cast<const char *>(buffer), length);
        }
    });
    TR_ASSERT(t, first->Begin("/bin/sh", "-i", {}));
    TR_ASSERT(t, WaitForShellState(*first, PtySession::State::kRunning, 3000));
    // The job ignores SIGHUP (kept across exec) and writes for ever
    std::u32string cmd = U"sh -c 'echo job_pid=$$; trap \"\" HUP; exec yes'\n";
    first->SendCmd(cmd);
    pid_t jobPid = 0;
    auto tEnd = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while ((jobPid == 0) && (std::chrono::steady_clock::now() < tEnd)) {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        std::lock_guard<std::mutex> guard(lock);
        // The output, not the echo of the command ('job_pid=$$')
        for (auto at = output.find("job_pid="); at != std::string::npos; at = output.find("job_pid=", at + 1)) {
            if (std::isdigit((unsigned char)output[at + 8]) && (output.find_first_of("\r\n", at) != std::string::npos)) {
                jobPid = (pid_t)std::atoi(output.c_str() + at + 8);
                break;
            }
        }
    }
    TR_ASSERT(t, jobPid > 0);

    // The second shell - forked while the first's master is open in this process
    auto second = std::make_unique<UnixPty>();
    second->SetOutputDelegate([](const uint8_t *, size_t) {});
    TR_ASSERT(t, second->Begin("/bin/sh", "-i", {}));
    TR_ASSERT(t, WaitForShellState(*second, PtySession::State::kRunning, 3000));

    std::atomic<bool> isClosed = false;
    std::thread closer([&first, &isClosed]() {
        first->Close();
        isClosed = true;
    });
    tEnd = std::chrono::steady_clock::now() + std::chrono::seconds(4);
    while (!isClosed && (std::chrono::steady_clock::now() < tEnd)) {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    // The pty really closed: the job's writes fail, it ends - given a moment
    bool isJobGone = false;
    tEnd = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while (isClosed && !isJobGone && (std::chrono::steady_clock::now() < tEnd)) {
        isJobGone = (kill(jobPid, 0) != 0);
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    // Whatever happened: no job left behind, then the second shell
    kill(jobPid, SIGKILL);
    second->Close();
    if (!isClosed) {
        // Stuck for good: leave the thread and the Shell behind rather than hang the run
        closer.detach();
        first.release();
        TR_ASSERT(t, isClosed);
    }
    closer.join();
    TR_ASSERT(t, first->GetState() == PtySession::State::kTerminated);
    TR_ASSERT(t, isJobGone);
    return kTR_Pass;
}


// usability §24: the tab's shell doesn't get the variables of the terminal the editor runs in - only a pty's TERM
DLL_EXPORT int test_process_shellenv(ITesting *t) {
    TR_ASSERT(t, PtySession::IsHostTerminalVariable("TERM_PROGRAM"));
    TR_ASSERT(t, PtySession::IsHostTerminalVariable("GHOSTTY_RESOURCES_DIR"));
    TR_ASSERT(t, PtySession::IsHostTerminalVariable("TMUX"));
    TR_ASSERT(t, !PtySession::IsHostTerminalVariable("TERM"));
    TR_ASSERT(t, !PtySession::IsHostTerminalVariable("TERM_PROGRAMS"));
    TR_ASSERT(t, !PtySession::IsHostTerminalVariable("PATH"));

    ::setenv("TERM_PROGRAM", "ghostty", 1);
    ::setenv("GHOSTTY_BIN_DIR", "/nowhere", 1);
    static UnixPty shell;
    std::mutex lock;
    std::string output;
    shell.SetOutputDelegate([&lock, &output](const uint8_t *buffer, size_t length) {
        std::lock_guard<std::mutex> guard(lock);
        output.append(reinterpret_cast<const char *>(buffer), length);
    });
    bool isBegun = shell.Begin("/bin/sh", "-i", {});
    ::unsetenv("TERM_PROGRAM");
    ::unsetenv("GHOSTTY_BIN_DIR");
    TR_ASSERT(t, isBegun);

    std::u32string cmd = U"echo \"env:[$TERM_PROGRAM][$GHOSTTY_BIN_DIR][$TERM]\"\n";
    shell.SendCmd(cmd);
    bool isSeen = false;
    auto tEnd = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (!isSeen && (std::chrono::steady_clock::now() < tEnd)) {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        std::lock_guard<std::mutex> guard(lock);
        isSeen = (output.find("env:[][][xterm-256color]") != std::string::npos);
    }
    std::u32string exitCmd = U"exit\n";
    shell.SendCmd(exitCmd);
    tEnd = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while ((shell.GetState() != PtySession::State::kTerminated) && (std::chrono::steady_clock::now() < tEnd)) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    shell.SetOutputDelegate(nullptr);
    TR_ASSERT(t, isSeen);
    return kTR_Pass;
}

// hitlist #98: the tab's 'env:' is set for its shell - after the host terminal's variables are dropped, so a tab can
// say TERM_PROGRAM itself
DLL_EXPORT int test_process_shelltabenv(ITesting *t) {
    ::setenv("TERM_PROGRAM", "Apple_Terminal", 1);
    static UnixPty shell;
    std::mutex lock;
    std::string output;
    shell.SetOutputDelegate([&lock, &output](const uint8_t *buffer, size_t length) {
        std::lock_guard<std::mutex> guard(lock);
        output.append(reinterpret_cast<const char *>(buffer), length);
    });
    shell.SetEnvironment({{"TERM_PROGRAM", "ghostty"}, {"GOAT_TAB", "agent tab"}});
    bool isBegun = shell.Begin("/bin/sh", "-i", {});
    ::unsetenv("TERM_PROGRAM");
    TR_ASSERT(t, isBegun);

    std::u32string cmd = U"echo \"tabenv:[$TERM_PROGRAM][$GOAT_TAB]\"\n";
    shell.SendCmd(cmd);
    bool isSeen = false;
    auto tEnd = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (!isSeen && (std::chrono::steady_clock::now() < tEnd)) {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        std::lock_guard<std::mutex> guard(lock);
        isSeen = (output.find("tabenv:[ghostty][agent tab]") != std::string::npos);
    }
    std::u32string exitCmd = U"exit\n";
    shell.SendCmd(exitCmd);
    tEnd = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while ((shell.GetState() != PtySession::State::kTerminated) && (std::chrono::steady_clock::now() < tEnd)) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    shell.SetOutputDelegate(nullptr);
    TR_ASSERT(t, isSeen);
    return kTR_Pass;
}
