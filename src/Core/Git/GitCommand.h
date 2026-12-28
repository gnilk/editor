//
// One git call in the background: its stdout, and whether it ended well, to 'onDone' on the process's thread - the
// caller posts to the main thread. Shared by GitBase and GitRevision. Built on Process (no shell between).
//
#ifndef GOATEDIT_GITCOMMAND_H
#define GOATEDIT_GITCOMMAND_H

#include <functional>
#include <string>
#include <vector>

namespace gedit {
    class GitCommand {
    public:
        using DoneDelegate = std::function<void(bool isSuccess, const std::string &out)>;
    public:
        // 'git --no-optional-locks -C <dir> <arguments>' - the lock option keeps a background call from taking the
        // index lock while an agent runs git in the terminal
        static void Run(const std::string &dir, const std::vector<std::string> &arguments, DoneDelegate onDone);
    };
}

#endif //GOATEDIT_GITCOMMAND_H
