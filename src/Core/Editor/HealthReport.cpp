//
// See HealthReport.h
//
#include <fmt/format.h>

#include "HealthReport.h"
#include "Core/Editor.h"

using namespace gedit;

namespace {
    std::string Plural(size_t count, const char *one, const char *many) {
        return fmt::format("{} {}", count, (count == 1) ? one : many);
    }
}

HealthReport::Snapshot HealthReport::Take() {
    auto &editor = Editor::Instance();
    Snapshot snapshot;
    if (auto workspace = editor.GetWorkspace(); workspace != nullptr) {
        for (auto &projectRoot : workspace->GetProjectRoots()) {
            if (projectRoot == nullptr) {
                continue;
            }
            Root root;
            root.path = projectRoot->GetRootPath();
            if (auto monitor = projectRoot->GetFolderMonitor(); monitor != nullptr) {
                root.monitor = monitor->GetStatus();
            }
            if (auto repo = projectRoot->GetRepoMonitor(); repo != nullptr) {
                root.repo = repo->GetStatus();
            }
            snapshot.roots.push_back(std::move(root));
        }
    }
    if (auto indexer = editor.GetIndexer(); indexer != nullptr) {
        snapshot.hasIndex = true;
        snapshot.index = indexer->GetProgress();
        if (auto index = editor.GetCodeIndex(); index != nullptr) {
            auto stats = index->GetStats();
            snapshot.numIndexedFiles = stats.numFiles;
            snapshot.numSymbols = stats.numSymbols;
        }
    }
    snapshot.tool = editor.GetToolRun().GetStatus();
    return snapshot;
}

std::vector<std::string> HealthReport::Format(const Snapshot &snapshot, Clock::time_point now) {
    std::vector<std::string> lines;
    if (snapshot.roots.empty()) {
        lines.emplace_back("roots          none - no folder is open");
    }
    for (auto &root : snapshot.roots) {
        lines.push_back("root           " + root.path.string());
        if (!root.monitor.has_value()) {
            lines.emplace_back("  monitor      none - changes on disk aren't seen (a launch with a file, or monitoring off)");
        } else {
            auto &monitor = *root.monitor;
            lines.push_back(fmt::format("  monitor      {} - {} ({} left out, {} lost), last {}",
                                        monitor.isRunning ? "running" : "STOPPED", Plural(monitor.numEvents, "event", "events"),
                                        monitor.numLeftOut, monitor.numLost, Ago(monitor.lastEvent, now)));
            lines.push_back(fmt::format("               {} ({} handed on), last {}{}{}", Plural(monitor.numFlushes, "flush", "flushes"),
                                        Plural(monitor.numFoldersFlushed, "folder", "folders"), Ago(monitor.lastFlush, now),
                                        monitor.isFlushPending ? " - one waiting for the main thread" : "",
                                        (monitor.numWatchedIgnored > 0) ? ", " + Plural(monitor.numWatchedIgnored, "ignored folder", "ignored folders") + " watched" : ""));
        }
        if (!root.repo.has_value()) {
            lines.emplace_back("  git status   none");
        } else if (!root.repo->isRepository) {
            lines.emplace_back("  git status   not a repository");
        } else {
            auto &repo = *root.repo;
            std::string state;
            if (repo.isQueryRunning) {
                auto running = now - repo.queryStarted;
                state = ((running >= kStuck) ? "BUSY for " : "running for ") + Duration(running) + (repo.isQueryPending ? ", one more asked" : "");
            } else {
                state = "idle, last answer " + Ago(repo.lastAnswer, now);
            }
            lines.push_back(fmt::format("  git status   {} - {}{}", Plural(repo.numQueries, "run", "runs"), state,
                                        repo.lastError.empty() ? "" : " - error: " + repo.lastError.substr(0, repo.lastError.find('\n'))));
        }
    }
    if (!snapshot.hasIndex) {
        lines.emplace_back("code index     off");
    } else if (snapshot.index.isIdle) {
        lines.push_back(fmt::format("code index     idle - {}, {}", Plural(snapshot.numIndexedFiles, "file", "files"),
                                    Plural(snapshot.numSymbols, "symbol", "symbols")));
    } else {
        lines.push_back(fmt::format("code index     indexing - {} of {} done", snapshot.index.numDone, snapshot.index.numTotal));
    }
    auto &tool = snapshot.tool;
    if (tool.running.empty()) {
        lines.emplace_back("tool run       nothing runs");
    } else {
        auto running = now - tool.started;
        lines.push_back(fmt::format("tool run       '.run {}' {}{}", tool.running, ((running >= kStuck) ? "BUSY for " : "running for ") + Duration(running),
                                    tool.isLiveRun ? " (live)" : ""));
    }
    if (!tool.live.empty()) {
        std::string names;
        for (auto &path : tool.live) {
            names += (names.empty() ? "" : ", ") + path.filename().string();
        }
        lines.push_back("  live         " + names + (tool.isLivePending ? " - a change waits for the run" : ""));
    }
    return lines;
}

std::string HealthReport::Ago(Clock::time_point then, Clock::time_point now) {
    if (then == Clock::time_point{}) {
        return "never";
    }
    if (now - then < std::chrono::seconds(1)) {
        return "just now";
    }
    return Duration(now - then) + " ago";
}

std::string HealthReport::Duration(Clock::duration duration) {
    auto seconds = std::chrono::duration_cast<std::chrono::seconds>(duration).count();
    if (seconds < 120) {
        return fmt::format("{} s", seconds);
    }
    if (seconds < 2 * 3600) {
        return fmt::format("{} min", seconds / 60);
    }
    return fmt::format("{} h", seconds / 3600);
}
