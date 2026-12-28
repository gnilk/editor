//
// GitCommand - see GitCommand.h
//
#include <memory>

#include "Core/Process.h"
#include "GitCommand.h"

using namespace gedit;

void GitCommand::Run(const std::string &dir, const std::vector<std::string> &arguments, DoneDelegate onDone) {
    std::vector<std::string> argv = {"--no-optional-locks", "-C", dir};
    argv.insert(argv.end(), arguments.begin(), arguments.end());
    auto out = std::make_shared<std::string>();
    auto process = Process::Create("git", argv);
    process->SetOnStdOut([out](const std::string &data) {
        *out += data;
    });
    process->SetOnExit([out, onDone](const Process::Result &result) {
        onDone(result.IsSuccess(), *out);
    });
    process->Start();
}
