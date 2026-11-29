//
// What only ProcessWindows does - module 'process', Windows only (test_process.cpp has the rest): a '.cmd' runs through
// cmd.exe and is found on PATH by its plain name (npm's 'claude.cmd'); an argument cmd would read itself is refused.
//
#include <testinterface.h>

#include <filesystem>
#include <fstream>
#include <string>

#include "Core/Platform.h"
#include "Core/Process.h"

using namespace gedit;
namespace fs = std::filesystem;
using kState = Process::kState;

extern "C" {
    DLL_EXPORT int test_process_batchfile(ITesting *t);
    DLL_EXPORT int test_process_batchfile_onpath(ITesting *t);
    DLL_EXPORT int test_process_batchfile_unsafe(ITesting *t);
}

namespace {
    fs::path MakeBatchFile(const std::string &caseName) {
        auto dir = fs::temp_directory_path() / ("goatedit_process_" + caseName);
        fs::remove_all(dir);
        fs::create_directories(dir);
        auto file = dir / "goat_echo.cmd";
        // '%1', not '%~1': with its quotes an argument stays text in the echo line too
        std::ofstream(file) << "@echo [%1] [%2]\r\n";
        return file;
    }

    Process::Result RunCapturing(Process::Ref process, std::string &out) {
        process->SetOnStdOut([&out](const std::string &data) {
            out += data;
        });
        return process->Run();
    }
}

DLL_EXPORT int test_process_batchfile(ITesting *t) {
    auto file = MakeBatchFile("batchfile");
    std::string out;
    auto result = RunCapturing(Process::Create(file.string(), {"a b", "c&d"}), out);
    TR_ASSERT(t, result.IsSuccess());
    // '&' inside quotes is text to cmd, not 'and then': it reaches the batch file whole, quoted as Process sent it
    TR_ASSERT(t, out == "[\"a b\"] [\"c&d\"]\r\n");
    fs::remove_all(file.parent_path());
    return kTR_Pass;
}

DLL_EXPORT int test_process_batchfile_onpath(ITesting *t) {
    auto file = MakeBatchFile("batchfile_onpath");
    auto oldPath = Platform::GetEnvOr("PATH", "");
    Platform::SetEnv("PATH", file.parent_path().string() + ";" + oldPath);
    std::string out;
    auto result = RunCapturing(Process::Create("goat_echo", {"x"}), out);
    Platform::SetEnv("PATH", oldPath);
    TR_ASSERT(t, result.IsSuccess());
    TR_ASSERT(t, out == "[\"x\"] []\r\n");
    fs::remove_all(file.parent_path());
    return kTR_Pass;
}

DLL_EXPORT int test_process_batchfile_unsafe(ITesting *t) {
    auto file = MakeBatchFile("batchfile_unsafe");
    for (auto argument : {"50%", "say \"hi\"", "wow!", "two\nlines"}) {
        auto result = Process::Create(file.string(), {argument})->Run();
        TR_ASSERT(t, result.state == kState::kFailedToStart);
        TR_ASSERT(t, !result.error.empty());
    }
    fs::remove_all(file.parent_path());
    return kTR_Pass;
}
