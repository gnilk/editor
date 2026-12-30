//
// '.ps' (hitlist #119): the health report's lines from plain status records - nothing runs, the times are made up
//
#include <algorithm>
#include <string>
#include <testinterface.h>

#include "Core/Editor/HealthReport.h"

using namespace gedit;
using namespace std::chrono_literals;

extern "C" {
DLL_EXPORT int test_healthreport(ITesting *t);
DLL_EXPORT int test_healthreport_ago(ITesting *t);
DLL_EXPORT int test_healthreport_lines(ITesting *t);
DLL_EXPORT int test_healthreport_busy(ITesting *t);
DLL_EXPORT int test_healthreport_empty(ITesting *t);
}

namespace {
    bool Has(const std::vector<std::string> &lines, const std::string &text) {
        return std::any_of(lines.begin(), lines.end(), [&text](const std::string &line) {
            return line.find(text) != std::string::npos;
        });
    }
}

DLL_EXPORT int test_healthreport(ITesting *t) {
    return kTR_Pass;
}

DLL_EXPORT int test_healthreport_ago(ITesting *t) {
    auto now = HealthReport::Clock::now();
    TR_ASSERT(t, HealthReport::Ago({}, now) == "never");
    TR_ASSERT(t, HealthReport::Ago(now - 200ms, now) == "just now");
    TR_ASSERT(t, HealthReport::Ago(now - 3s, now) == "3 s ago");
    TR_ASSERT(t, HealthReport::Ago(now - 5min, now) == "5 min ago");
    TR_ASSERT(t, HealthReport::Ago(now - 3h, now) == "3 h ago");
    return kTR_Pass;
}

// A root watched and in git, the index idle, a live graph: what each did and when
DLL_EXPORT int test_healthreport_lines(ITesting *t) {
    auto now = HealthReport::Clock::now();
    HealthReport::Snapshot snapshot;
    HealthReport::Root root;
    root.path = "/p/raytracer";
    FolderMonitor::MonitorPoint::Status monitor;
    monitor.isRunning = true;
    monitor.numEvents = 120;
    monitor.numLeftOut = 80;
    monitor.numFlushes = 9;
    monitor.numFoldersFlushed = 14;
    monitor.lastEvent = now - 3s;
    monitor.lastFlush = now - 3s;
    monitor.numWatchedIgnored = 1;
    root.monitor = monitor;
    RepoMonitor::Status repo;
    repo.numQueries = 7;
    repo.lastAnswer = now - 2s;
    root.repo = repo;
    snapshot.roots.push_back(root);
    snapshot.hasIndex = true;
    snapshot.index.isIdle = true;
    snapshot.numIndexedFiles = 42;
    snapshot.numSymbols = 900;
    snapshot.tool.live = {"/p/raytracer/.goatedit/runs/featurediff.svg"};
    auto lines = HealthReport::Format(snapshot, now);
    TR_ASSERT(t, Has(lines, "/p/raytracer"));
    TR_ASSERT(t, Has(lines, "running - 120 events (80 left out, 0 lost), last 3 s ago"));
    TR_ASSERT(t, Has(lines, "9 flushes (14 folders handed on), last 3 s ago, 1 ignored folder watched"));
    TR_ASSERT(t, Has(lines, "7 runs - idle, last answer 2 s ago"));
    TR_ASSERT(t, Has(lines, "idle - 42 files, 900 symbols"));
    TR_ASSERT(t, Has(lines, "nothing runs"));
    TR_ASSERT(t, Has(lines, "live         featurediff.svg"));
    return kTR_Pass;
}

// In flight past kStuck: BUSY - a git status, a tool; a stopped monitor and an unmonitored root said plainly
DLL_EXPORT int test_healthreport_busy(ITesting *t) {
    auto now = HealthReport::Clock::now();
    HealthReport::Snapshot snapshot;
    HealthReport::Root stopped;
    stopped.path = "/p/a";
    stopped.monitor = FolderMonitor::MonitorPoint::Status{};
    RepoMonitor::Status repo;
    repo.numQueries = 1;
    repo.isQueryRunning = true;
    repo.isQueryPending = true;
    repo.queryStarted = now - 3min;
    stopped.repo = repo;
    snapshot.roots.push_back(stopped);
    HealthReport::Root bare;
    bare.path = "/p/b";
    snapshot.roots.push_back(bare);
    snapshot.hasIndex = true;
    snapshot.index.isIdle = false;
    snapshot.index.numDone = 30;
    snapshot.index.numTotal = 812;
    snapshot.tool.running = "featurediff base";
    snapshot.tool.started = now - 4s;
    auto lines = HealthReport::Format(snapshot, now);
    TR_ASSERT(t, Has(lines, "STOPPED"));
    TR_ASSERT(t, Has(lines, "1 run - BUSY for 3 min, one more asked"));
    TR_ASSERT(t, Has(lines, "monitor      none"));
    TR_ASSERT(t, Has(lines, "indexing - 30 of 812 done"));
    TR_ASSERT(t, Has(lines, "'.run featurediff base' running for 4 s"));
    snapshot.tool.started = now - 20s;
    TR_ASSERT(t, Has(HealthReport::Format(snapshot, now), "'.run featurediff base' BUSY for 20 s"));
    return kTR_Pass;
}

DLL_EXPORT int test_healthreport_empty(ITesting *t) {
    auto lines = HealthReport::Format({}, HealthReport::Clock::now());
    TR_ASSERT(t, Has(lines, "no folder is open"));
    TR_ASSERT(t, Has(lines, "code index     off"));
    return kTR_Pass;
}
