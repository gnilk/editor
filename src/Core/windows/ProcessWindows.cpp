//
// Process on Windows (docs/windows-port.md §4.6): CreateProcessW with a pipe each for stdout and stderr, stdin from NUL,
// in a job object of its own so Kill() takes the whole tree (a 'sh -c' and what it started), and a thread that reads the
// pipes and waits for the exit. Made by Process::Create - use it through Process.
//
// Unlike posix_spawn, the child inherits only the handles named for it (PROC_THREAD_ATTRIBUTE_HANDLE_LIST): a pipe can't
// leak into another child started meanwhile (the terminal's shell). A grandchild that outlives the child still holds the
// pipes, so the reader stops at the child's exit once the pipes are empty - as on unix.
//
// No console: CREATE_NO_WINDOW - the window version has given its console back (Platform::ReleaseOwnConsole), and a
// console program started without one would get a window of its own.
//
// A '.cmd' / '.bat' (npm's 'claude.cmd') runs through 'cmd.exe /c'. cmd reads '%' and '"' in its own way whatever the
// quoting, so such a command with an argument holding '"', '%', '!' or a line break is refused rather than misread.
//

#include <algorithm>
#include <chrono>
#include <cwctype>
#include <string>
#include <thread>
#include <vector>

#include "WinString.h"
#include "Core/Platform.h"
#include "Core/Process.h"

namespace gedit {
    class ProcessWindows : public Process {
    public:
        ProcessWindows(std::string newCommand, std::vector<std::string> newArguments);
        virtual ~ProcessWindows();
    protected:
        bool DoStart() override;
        bool DoKill() override;
    private:
        void RunLoop(HANDLE readStdOut, HANDLE readStdErr);
    private:
        HANDLE processHandle = nullptr;
        HANDLE jobHandle = nullptr;
        bool isExited = false;          // a job with nothing left in it still 'terminates' - Kill() after the exit says no
        bool isKilled = false;
        std::thread thread;
    };
}

using namespace gedit;
using namespace gedit::winstring;

namespace {
    // While the child runs and both pipes are empty, how long to wait for the exit before looking at them again
    constexpr DWORD POLL_TIMEOUT_MS = 10;
    // Bigger than the default (4 KB): a chatty child ('git status' in a large repo) blocks less often
    constexpr DWORD PIPE_SIZE = 64 * 1024;

    std::string ErrorText(DWORD error) {
        wchar_t *buffer = nullptr;
        auto length = FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
                                     nullptr, error, 0, reinterpret_cast<wchar_t *>(&buffer), 0, nullptr);
        if ((length == 0) || (buffer == nullptr)) {
            return "error " + std::to_string(error);
        }
        std::wstring text(buffer, length);
        LocalFree(buffer);
        while (!text.empty() && std::iswspace(text.back())) {
            text.pop_back();
        }
        return Narrow(text);
    }

    void CloseHandleOf(HANDLE &handle) {
        if (handle != nullptr) {
            CloseHandle(handle);
        }
        handle = nullptr;
    }

    // The executable 'command' names: a plain name on PATH (with PATHEXT's extensions), or a path - as is, else with '.exe'
    std::filesystem::path ResolveCommand(const std::string &command) {
        if (command.find_first_of("/\\:") == std::string::npos) {
            auto found = Platform::FindExecutable(command, Platform::GetEnvOr("PATH", ""));
            return found ? *found : std::filesystem::path();
        }
        std::filesystem::path path(Widen(command));
        std::error_code ec;
        if (std::filesystem::is_regular_file(path, ec)) {
            return path;
        }
        auto withExe = path;
        withExe += L".exe";
        if (std::filesystem::is_regular_file(withExe, ec)) {
            return withExe;
        }
        return {};
    }

    bool IsBatchFile(const std::filesystem::path &path) {
        auto extension = path.extension().wstring();
        std::transform(extension.begin(), extension.end(), extension.begin(), [](wchar_t c) { return (wchar_t)std::towlower(c); });
        return (extension == L".cmd") || (extension == L".bat");
    }

    // One argument as the C runtime's argv parser reads it back (CommandLineToArgvW's rules): quoted when it has a blank or
    // a quote, a quote escaped with '\', and the backslashes before a quote - or before the closing one - doubled
    std::wstring QuoteArgument(const std::wstring &argument, bool isAlwaysQuoted = false) {
        if (!isAlwaysQuoted && !argument.empty() && (argument.find_first_of(L" \t\n\v\"") == std::wstring::npos)) {
            return argument;
        }
        std::wstring quoted = L"\"";
        size_t numBackslashes = 0;
        for (auto c : argument) {
            if (c == L'\\') {
                numBackslashes++;
                continue;
            }
            if (c == L'"') {
                quoted.append(numBackslashes * 2 + 1, L'\\');
            } else {
                quoted.append(numBackslashes, L'\\');
            }
            numBackslashes = 0;
            quoted.push_back(c);
        }
        quoted.append(numBackslashes * 2, L'\\');
        quoted.push_back(L'"');
        return quoted;
    }

    bool IsSafeForCmd(const std::string &argument) {
        return argument.find_first_of("\"%!\r\n") == std::string::npos;
    }

    // stdin: nothing to read - a command that asks (a credentials prompt) gets the end of input instead of waiting forever
    HANDLE OpenNulForReading() {
        SECURITY_ATTRIBUTES attributes = {sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
        auto handle = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &attributes, OPEN_EXISTING, 0, nullptr);
        return (handle == INVALID_HANDLE_VALUE) ? nullptr : handle;
    }

    // The read end stays ours (not inheritable), the write end is the child's
    bool MakePipe(HANDLE &readEnd, HANDLE &writeEnd) {
        SECURITY_ATTRIBUTES attributes = {sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
        if (!CreatePipe(&readEnd, &writeEnd, &attributes, PIPE_SIZE)) {
            readEnd = nullptr;
            writeEnd = nullptr;
            return false;
        }
        SetHandleInformation(readEnd, HANDLE_FLAG_INHERIT, 0);
        return true;
    }

    // What is in the pipe now, without waiting for more; false at its end (the writers have all gone)
    bool ReadAvailable(HANDLE pipe, std::string &buffer, std::string &outData) {
        outData.clear();
        DWORD numAvailable = 0;
        if (!PeekNamedPipe(pipe, nullptr, 0, nullptr, &numAvailable, nullptr)) {
            return false;
        }
        if (numAvailable == 0) {
            return true;
        }
        DWORD numRead = 0;
        auto numToRead = std::min<DWORD>(numAvailable, (DWORD)buffer.size());
        if (!ReadFile(pipe, buffer.data(), numToRead, &numRead, nullptr)) {
            return false;
        }
        outData.assign(buffer.data(), numRead);
        return true;
    }
}

Process::Ref Process::Create(std::string command, std::vector<std::string> arguments) {
    return std::make_shared<ProcessWindows>(std::move(command), std::move(arguments));
}

ProcessWindows::ProcessWindows(std::string newCommand, std::vector<std::string> newArguments) :
    Process(std::move(newCommand), std::move(newArguments)) {
}

ProcessWindows::~ProcessWindows() {
    // The thread holds a Ref until its last callback, so it is either done or this is it, letting go of the last Ref
    if (thread.joinable()) {
        if (thread.get_id() == std::this_thread::get_id()) {
            thread.detach();
        } else {
            thread.join();
        }
    }
    CloseHandleOf(processHandle);
    CloseHandleOf(jobHandle);
}

bool ProcessWindows::DoStart() {
    auto executable = ResolveCommand(command);
    if (executable.empty()) {
        Finish(FailedToStart(command, "not found"));
        return false;
    }

    // argv[0] as the command was given; the program itself is named by lpApplicationName
    std::wstring commandLine = QuoteArgument(Widen(command));
    for (auto &argument : arguments) {
        commandLine += L" " + QuoteArgument(Widen(argument));
    }
    std::wstring applicationName = executable.wstring();
    if (IsBatchFile(executable)) {
        for (auto &argument : arguments) {
            if (!IsSafeForCmd(argument)) {
                Finish(FailedToStart(command, "an argument holds a character cmd.exe would read itself (\" % ! or a line break)"));
                return false;
            }
        }
        // '/s': cmd takes what is inside the outer quotes as it is. '/d': no AutoRun from the registry
        // Every argument quoted: outside quotes cmd reads '&', '|', '<', '>', '^', '(' and ')' itself
        commandLine = L"cmd.exe /d /s /c \"" + QuoteArgument(executable.wstring(), true);
        for (auto &argument : arguments) {
            commandLine += L" " + QuoteArgument(Widen(argument), true);
        }
        commandLine += L"\"";
        wchar_t systemDir[MAX_PATH] = {};
        GetSystemDirectoryW(systemDir, MAX_PATH);
        applicationName = std::wstring(systemDir) + L"\\cmd.exe";
    }

    HANDLE readStdOut = nullptr, writeStdOut = nullptr;
    HANDLE readStdErr = nullptr, writeStdErr = nullptr;
    HANDLE stdIn = OpenNulForReading();
    auto closeAll = [&]() {
        CloseHandleOf(readStdOut);
        CloseHandleOf(writeStdOut);
        CloseHandleOf(readStdErr);
        CloseHandleOf(writeStdErr);
        CloseHandleOf(stdIn);
    };
    if ((stdIn == nullptr) || !MakePipe(readStdOut, writeStdOut) || !MakePipe(readStdErr, writeStdErr)) {
        auto error = GetLastError();
        closeAll();
        Finish(FailedToStart("pipe", ErrorText(error)));
        return false;
    }

    // Only these three are inherited
    HANDLE inherited[3] = {stdIn, writeStdOut, writeStdErr};
    SIZE_T attributeSize = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &attributeSize);
    std::vector<uint8_t> attributeBuffer(attributeSize);
    auto attributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attributeBuffer.data());
    if (!InitializeProcThreadAttributeList(attributeList, 1, 0, &attributeSize) ||
        !UpdateProcThreadAttribute(attributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherited, sizeof(inherited), nullptr, nullptr)) {
        auto error = GetLastError();
        closeAll();
        Finish(FailedToStart("attributes", ErrorText(error)));
        return false;
    }

    STARTUPINFOEXW startupInfo = {};
    startupInfo.StartupInfo.cb = sizeof(startupInfo);
    startupInfo.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    startupInfo.StartupInfo.hStdInput = stdIn;
    startupInfo.StartupInfo.hStdOutput = writeStdOut;
    startupInfo.StartupInfo.hStdError = writeStdErr;
    startupInfo.lpAttributeList = attributeList;

    std::wstring workingDir = workingDirectory.empty() ? std::wstring() : workingDirectory.wstring();
    PROCESS_INFORMATION processInfo = {};
    // Suspended until it is in the job, so nothing it starts escapes the job
    DWORD flags = CREATE_SUSPENDED | CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT | EXTENDED_STARTUPINFO_PRESENT;
    BOOL isCreated = CreateProcessW(applicationName.c_str(), commandLine.data(), nullptr, nullptr, TRUE, flags, nullptr,
                                    workingDir.empty() ? nullptr : workingDir.c_str(), &startupInfo.StartupInfo, &processInfo);
    auto createError = GetLastError();
    DeleteProcThreadAttributeList(attributeList);
    // The child has its own copies; with ours open the reader would never see the end
    CloseHandleOf(writeStdOut);
    CloseHandleOf(writeStdErr);
    CloseHandleOf(stdIn);
    if (!isCreated) {
        closeAll();
        Finish(FailedToStart(command, ErrorText(createError)));
        return false;
    }

    auto job = CreateJobObjectW(nullptr, nullptr);
    if ((job == nullptr) || !AssignProcessToJobObject(job, processInfo.hProcess)) {
        // Without a job a kill takes the child only - still worth running
        CloseHandleOf(job);
    }
    ResumeThread(processInfo.hThread);
    CloseHandle(processInfo.hThread);

    {
        std::lock_guard<std::mutex> guard(lock);
        processHandle = processInfo.hProcess;
        jobHandle = job;
    }
    auto self = std::static_pointer_cast<ProcessWindows>(shared_from_this());
    thread = std::thread([self, readStdOut, readStdErr]() {
        self->RunLoop(readStdOut, readStdErr);
    });
    return true;
}

bool ProcessWindows::DoKill() {
    if (isExited || (processHandle == nullptr)) {
        return false;
    }
    bool isDone = false;
    if (jobHandle != nullptr) {
        isDone = TerminateJobObject(jobHandle, 1) != 0;
    }
    if (!isDone) {
        isDone = TerminateProcess(processHandle, 1) != 0;
    }
    if (isDone) {
        isKilled = true;
    }
    return isDone;
}

void ProcessWindows::RunLoop(HANDLE readStdOut, HANDLE readStdErr) {
    Platform::SetThreadName("process");
    std::string buffer(PIPE_SIZE, '\0');
    std::string data;
    bool hasExited = false;

    // To the end of both pipes - or, once the child has exited, to the end of what is in them: a grandchild holding a
    // pipe would keep it from ending
    while ((readStdOut != nullptr) || (readStdErr != nullptr)) {
        bool hasRead = false;
        if (readStdOut != nullptr) {
            if (!ReadAvailable(readStdOut, buffer, data)) {
                CloseHandleOf(readStdOut);
            } else if (!data.empty()) {
                DeliverStdOut(data);
                hasRead = true;
            }
        }
        if (readStdErr != nullptr) {
            if (!ReadAvailable(readStdErr, buffer, data)) {
                CloseHandleOf(readStdErr);
            } else if (!data.empty()) {
                DeliverStdErr(data);
                hasRead = true;
            }
        }
        if (hasRead) {
            continue;
        }
        // Both empty: after the exit that is all there will be from the child itself
        if (hasExited) {
            break;
        }
        hasExited = WaitForSingleObject(processHandle, POLL_TIMEOUT_MS) == WAIT_OBJECT_0;
    }
    CloseHandleOf(readStdOut);
    CloseHandleOf(readStdErr);

    WaitForSingleObject(processHandle, INFINITE);
    DWORD exitCode = 0;
    GetExitCodeProcess(processHandle, &exitCode);

    Result exitResult;
    {
        std::lock_guard<std::mutex> guard(lock);
        isExited = true;
        if (isKilled) {
            // No signals on Windows: a kill is TerminateJobObject - reported as unix reports SIGKILL
            exitResult.state = kState::kSignalled;
            exitResult.signal = 9;
        } else {
            exitResult.state = kState::kExited;
            exitResult.exitCode = (int)exitCode;
        }
    }
    Finish(exitResult);
}
