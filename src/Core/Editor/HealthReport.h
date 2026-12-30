//
// '.ps' (hitlist #119): what runs in the background and when it last did something - a line or two per subsystem: the
// folder monitor of each root (events heard / left out / lost, flushes, the last of each, the ignored folders watched),
// git status per root (runs, in flight and for how long, the last answer), the code index (idle or how far), and the
// '.run' tool (what runs, for how long; the live graphs). Something in flight for longer than kStuck reads
// 'busy for 3 min'.
//
// Each subsystem hands a plain status record (FolderMonitor::MonitorPoint::Status, RepoMonitor::Status,
// Indexer::Progress, ToolRun::Status) - Take gathers them on the main thread, Format writes the lines; nothing runs
// until asked. Why (2026-12-30, the raytracer trial): a gitignored 'bld/' made while running never showed in the tree,
// and nothing said where it was lost - the monitor's 'left out' count would have.
//
#ifndef GEDIT_HEALTHREPORT_H
#define GEDIT_HEALTHREPORT_H

#include <chrono>
#include <optional>
#include <string>
#include <vector>

#include "Core/Editor/ToolRun.h"
#include "Core/FolderMonitor.h"
#include "Core/Git/RepoMonitor.h"
#include "Core/Index/CodeIndex.h"
#include "Core/Index/Indexer.h"

namespace gedit {
    class HealthReport {
    public:
        using Clock = std::chrono::steady_clock;
        // In flight longer than this: said as busy
        static constexpr std::chrono::seconds kStuck = std::chrono::seconds(10);

        struct Root {
            std::filesystem::path path;
            std::optional<FolderMonitor::MonitorPoint::Status> monitor;    // none: not monitored
            std::optional<RepoMonitor::Status> repo;                        // none: no git status
        };
        struct Snapshot {
            std::vector<Root> roots;
            bool hasIndex = false;
            Indexer::Progress index;
            size_t numIndexedFiles = 0;
            size_t numSymbols = 0;
            ToolRun::Status tool;
        };
    public:
        // From the editor - main thread
        static Snapshot Take();
        static std::vector<std::string> Format(const Snapshot &snapshot, Clock::time_point now);
        // 'never', 'just now', '3 s ago', '4 min ago', '2 h ago'
        static std::string Ago(Clock::time_point then, Clock::time_point now);
        // '3 s', '4 min', '2 h'
        static std::string Duration(Clock::duration duration);
    };
}

#endif //GEDIT_HEALTHREPORT_H
