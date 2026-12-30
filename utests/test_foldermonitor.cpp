//
// Folder monitor - the OS backend against a real filesystem. The base (filter, coalescing, flush) is covered
// OS-independently in test_workspace with a fake monitor point; this only checks that the platform stream
// delivers - FSEvents on macOS, inotify on Linux, ReadDirectoryChangesW on Windows, the same cases for all.
//
#include <testinterface.h>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <functional>
#include <mutex>
#include <set>
#include <thread>
#include <vector>
#include "Core/FolderMonitor.h"
#include "Core/PathUtil.h"

using namespace gedit;
using namespace std::chrono_literals;

extern "C" {
DLL_EXPORT int test_foldermonitor(ITesting *t);
DLL_EXPORT int test_foldermonitor_fsevents(ITesting *t);
DLL_EXPORT int test_foldermonitor_stopinflight(ITesting *t);
DLL_EXPORT int test_foldermonitor_repeat(ITesting *t);
DLL_EXPORT int test_foldermonitor_watchignored(ITesting *t);
DLL_EXPORT int test_foldermonitor_watchignored_move(ITesting *t);
DLL_EXPORT int test_foldermonitor_ignoredcreated(ITesting *t);
}

DLL_EXPORT int test_foldermonitor(ITesting *t) {
    return kTR_Pass;
}

static FolderMonitor::MonitorPoint::Ref CreatePlatformPoint(const std::filesystem::path &root) {
    return FolderMonitor::Create()->CreateMonitorPoint(root);
}

// Posts arrive on the stream's queue; the test thread plays the main thread
struct PostCollector {
    std::mutex lock;
    std::vector<std::function<void()>> posted = {};

    void Post(std::function<void()> callback) {
        std::lock_guard<std::mutex> guard(lock);
        posted.push_back(std::move(callback));
    }
    // Wait for at least one post, then run what's there. False on timeout.
    bool WaitAndRun(std::chrono::milliseconds timeout) {
        auto tEnd = std::chrono::steady_clock::now() + timeout;
        while (std::chrono::steady_clock::now() < tEnd) {
            std::vector<std::function<void()>> toRun;
            {
                std::lock_guard<std::mutex> guard(lock);
                toRun.swap(posted);
            }
            if (!toRun.empty()) {
                for (auto &callback : toRun) {
                    callback();
                }
                return true;
            }
            std::this_thread::sleep_for(20ms);
        }
        return false;
    }
    // Run posts as they come until 'isDone' holds - the stream may deliver one change's paths in more than one batch
    // (a rename's two folders, under load). False on timeout.
    bool RunUntil(const std::function<bool()> &isDone, std::chrono::milliseconds timeout) {
        auto tEnd = std::chrono::steady_clock::now() + timeout;
        while (std::chrono::steady_clock::now() < tEnd) {
            auto left = std::chrono::duration_cast<std::chrono::milliseconds>(tEnd - std::chrono::steady_clock::now());
            WaitAndRun(std::max(left, std::chrono::milliseconds(1)));
            if (isDone()) {
                return true;
            }
        }
        return isDone();
    }
};

DLL_EXPORT int test_foldermonitor_fsevents(ITesting *t) {
    namespace fs = std::filesystem;
    // Under /var/folders -> /private/var/...: the stream reports real paths, the point is canonical
    auto root = pathutil::CanonicalPath(fs::temp_directory_path() / "goat_fm_fsevents");
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root / "src");
    fs::create_directories(root / "cmake-build-debug");     // exists at Start -> also excluded at the OS level

    PostCollector collector;
    std::set<fs::path> dirty;
    bool isLost = false;

    auto monitor = CreatePlatformPoint(fs::temp_directory_path() / "goat_fm_fsevents");
    monitor->SetExclusionRules(ExclusionRules::Create(fs::temp_directory_path() / "goat_fm_fsevents", {"cmake-build-*"}, false));
    monitor->SetPostToMain([&collector](std::function<void()> callback) { collector.Post(std::move(callback)); });
    monitor->SetDirtyHandler([&dirty, &isLost](const std::set<fs::path> &folders, bool isLostEvents) {
        dirty.insert(folders.begin(), folders.end());
        isLost |= isLostEvents;
    });
    TR_ASSERT(t, monitor->Start());
    TR_ASSERT(t, monitor->IsRunning());

    { std::ofstream(root / "src" / "a.txt") << "x\n"; }
    TR_ASSERT(t, collector.RunUntil([&dirty, &root]() { return dirty.contains(root / "src"); }, 3000ms));
    TR_ASSERT(t, !isLost);

    // A rename: both names' folder is dirty, no matter what the flags claim
    dirty.clear();
    fs::rename(root / "src" / "a.txt", root / "b.txt");
    TR_ASSERT(t, collector.RunUntil([&dirty, &root]() { return dirty.contains(root / "src") && dirty.contains(root); }, 3000ms));

    // A build: nothing reaches the main thread (latency 0.3 s - a second is plenty)
    dirty.clear();
    fs::create_directories(root / "cmake-build-debug" / "CMakeFiles");
    { std::ofstream(root / "cmake-build-debug" / "CMakeFiles" / "y.o") << "x\n"; }
    fs::create_directories(root / "cmake-build-release");                 // created later: the filter's job
    { std::ofstream(root / "cmake-build-release" / "z.o") << "x\n"; }
    TR_ASSERT(t, !collector.WaitAndRun(1000ms));
    TR_ASSERT(t, dirty.empty());

    TR_ASSERT(t, monitor->Stop());
    TR_ASSERT(t, !monitor->IsRunning());
    // Stopped: nothing more arrives
    { std::ofstream(root / "c.txt") << "x\n"; }
    TR_ASSERT(t, !collector.WaitAndRun(1000ms));

    fs::remove_all(root, ec);
    return kTR_Pass;
}

// Stop/destroy while the stream is busy - the callback holds a raw 'this', Stop must drain it
DLL_EXPORT int test_foldermonitor_stopinflight(ITesting *t) {
    namespace fs = std::filesystem;
    auto root = pathutil::CanonicalPath(fs::temp_directory_path() / "goat_fm_inflight");
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root);

    PostCollector collector;
    for (int round = 0; round < 5; round++) {
        auto monitor = CreatePlatformPoint(root);
        monitor->SetPostToMain([&collector](std::function<void()> callback) { collector.Post(std::move(callback)); });
        TR_ASSERT(t, monitor->Start());
        for (int i = 0; i < 200; i++) {
            std::ofstream(root / ("f" + std::to_string(i) + ".txt")) << round << "\n";
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(round * 100));
        // destroyed here - the destructor stops it
    }
    // Flushes queued for dead points do nothing
    collector.WaitAndRun(200ms);

    fs::remove_all(root, ec);
    return kTR_Pass;
}

// The same folder keeps reporting, and a write, a new folder (and what lands in it right away) and a delete
// all arrive - an inotify watch made IN_ONESHOT reports once and goes deaf
DLL_EXPORT int test_foldermonitor_repeat(ITesting *t) {
    namespace fs = std::filesystem;
    auto root = pathutil::CanonicalPath(fs::temp_directory_path() / "goat_fm_repeat");
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root / "src");
    { std::ofstream(root / "src" / "existing.txt") << "x\n"; }

    PostCollector collector;
    std::set<fs::path> dirty;
    bool isLost = false;
    auto monitor = CreatePlatformPoint(root);
    monitor->SetPostToMain([&collector](std::function<void()> callback) { collector.Post(std::move(callback)); });
    monitor->SetDirtyHandler([&dirty, &isLost](const std::set<fs::path> &folders, bool isLostEvents) {
        dirty.insert(folders.begin(), folders.end());
        isLost |= isLostEvents;
    });
    TR_ASSERT(t, monitor->Start());
    // The backend may still be setting up its watches (Linux walks the tree on its own thread)
    std::this_thread::sleep_for(300ms);
    // Each step waits for the folder it expects, not just any event: a step's events may come in more than one batch,
    // and a late one from the step before used to end the wait early (open-bugs #35, seen once on Linux)
    auto waitForDirty = [&](const fs::path &folder) {
        auto deadline = std::chrono::steady_clock::now() + 3000ms;
        while (!dirty.contains(folder) && (std::chrono::steady_clock::now() < deadline)) {
            collector.WaitAndRun(100ms);
        }
        return dirty.contains(folder);
    };

    for (int i = 0; i < 3; i++) {
        dirty.clear();
        { std::ofstream(root / "src" / ("new" + std::to_string(i) + ".txt")) << "x\n"; }
        TR_ASSERT(t, waitForDirty(root / "src"));
    }

    // A write to a file that exists - what reload and the change set listen for
    dirty.clear();
    { std::ofstream(root / "src" / "existing.txt", std::ios::app) << "more\n"; }
    TR_ASSERT(t, waitForDirty(root / "src"));

    // A new folder, then a file in it, then a file in that folder later on
    dirty.clear();
    fs::create_directories(root / "src" / "sub");
    { std::ofstream(root / "src" / "sub" / "a.txt") << "x\n"; }
    TR_ASSERT(t, waitForDirty(root / "src"));
    std::this_thread::sleep_for(300ms);
    collector.WaitAndRun(100ms);
    dirty.clear();
    { std::ofstream(root / "src" / "sub" / "b.txt") << "x\n"; }
    TR_ASSERT(t, waitForDirty(root / "src" / "sub"));

    // A delete
    dirty.clear();
    fs::remove(root / "src" / "existing.txt");
    TR_ASSERT(t, waitForDirty(root / "src"));
    TR_ASSERT(t, !isLost);

    monitor->Stop();
    fs::remove_all(root, ec);
    return kTR_Pass;
}


// open-bugs #40: a '.gitignore'd folder the tree lists (WatchIgnored) is heard by the OS backend too - on macOS it was
// left out of the stream at Start (FSEvents exclusion paths), on Linux it had no inotify watch. One never listed stays
// unheard.
DLL_EXPORT int test_foldermonitor_watchignored(ITesting *t) {
    namespace fs = std::filesystem;
    auto root = pathutil::CanonicalPath(fs::temp_directory_path() / "goat_fm_watchignored");
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root / "private");           // exists at Start -> left out at the OS level
    fs::create_directories(root / "out");
    { std::ofstream(root / ".gitignore") << "/private/\n/out/\n"; }

    PostCollector collector;
    std::set<fs::path> dirty;
    auto monitor = CreatePlatformPoint(root);
    monitor->SetExclusionRules(ExclusionRules::Create(root, {}, true));
    monitor->SetPostToMain([&collector](std::function<void()> callback) { collector.Post(std::move(callback)); });
    monitor->SetDirtyHandler([&dirty](const std::set<fs::path> &folders, bool) {
        dirty.insert(folders.begin(), folders.end());
    });
    TR_ASSERT(t, monitor->Start());
    std::this_thread::sleep_for(300ms);

    // Listed while running
    monitor->WatchIgnored(root / "private");
    std::this_thread::sleep_for(300ms);
    fs::create_directories(root / "private" / "domain");
    TR_ASSERT(t, collector.RunUntil([&dirty, &root]() { return dirty.contains(root / "private"); }, 3000ms));

    // Its new folder, listed in turn: a file made in it
    monitor->WatchIgnored(root / "private" / "domain");
    std::this_thread::sleep_for(300ms);
    dirty.clear();
    { std::ofstream(root / "private" / "domain" / "qa.md") << "x\n"; }
    TR_ASSERT(t, collector.RunUntil([&dirty, &root]() { return dirty.contains(root / "private" / "domain"); }, 3000ms));

    // Never listed: nothing
    collector.WaitAndRun(500ms);
    dirty.clear();
    { std::ofstream(root / "out" / "x.o") << "x\n"; }
    collector.WaitAndRun(1000ms);
    TR_ASSERT(t, !dirty.contains(root / "out"));

    TR_ASSERT(t, monitor->Stop());
    fs::remove_all(root, ec);
    return kTR_Pass;
}

// A file moved from one listed ignored folder to another (a nested one, a top-level one): both folders are dirty
DLL_EXPORT int test_foldermonitor_watchignored_move(ITesting *t) {
    namespace fs = std::filesystem;
    auto root = pathutil::CanonicalPath(fs::temp_directory_path() / "goat_fm_watchignored_move");
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root / "private");
    fs::create_directories(root / "docs" / "seeding");
    { std::ofstream(root / ".gitignore") << "/private/\ndocs/seeding/\n"; }
    { std::ofstream(root / "docs" / "seeding" / "scratch.txt") << "x\n"; }

    PostCollector collector;
    std::set<fs::path> dirty;
    auto monitor = CreatePlatformPoint(root);
    monitor->SetExclusionRules(ExclusionRules::Create(root, {}, true));
    monitor->SetPostToMain([&collector](std::function<void()> callback) { collector.Post(std::move(callback)); });
    monitor->SetDirtyHandler([&dirty](const std::set<fs::path> &folders, bool) {
        dirty.insert(folders.begin(), folders.end());
    });
    monitor->WatchIgnored(root / "docs" / "seeding");
    monitor->WatchIgnored(root / "private");
    TR_ASSERT(t, monitor->Start());
    std::this_thread::sleep_for(300ms);

    fs::rename(root / "docs" / "seeding" / "scratch.txt", root / "private" / "scratch.txt");
    collector.RunUntil([&dirty, &root]() {
        return dirty.contains(root / "private") && dirty.contains(root / "docs" / "seeding");
    }, 3000ms);
    TR_ASSERT(t, dirty.contains(root / "docs" / "seeding"));
    TR_ASSERT(t, dirty.contains(root / "private"));

    TR_ASSERT(t, monitor->Stop());
    fs::remove_all(root, ec);
    return kTR_Pass;
}

// A folder .gitignore covers, made while running ('bld/' by a cmake configure): the folder it is in lists it, so that
// folder is dirty - the tree shows the new entry, dimmed. What is written inside it (the build) stays unheard.
DLL_EXPORT int test_foldermonitor_ignoredcreated(ITesting *t) {
    namespace fs = std::filesystem;
    auto root = pathutil::CanonicalPath(fs::temp_directory_path() / "goat_fm_ignoredcreated");
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root / "src");
    fs::create_directories(root / ".git");      // a repository: its .gitignore counts
    { std::ofstream(root / ".gitignore") << "bld/\n"; }

    PostCollector collector;
    std::set<fs::path> dirty;
    auto monitor = CreatePlatformPoint(root);
    monitor->SetExclusionRules(ExclusionRules::Create(root, {}, true));
    monitor->SetPostToMain([&collector](std::function<void()> callback) { collector.Post(std::move(callback)); });
    monitor->SetDirtyHandler([&dirty](const std::set<fs::path> &folders, bool) {
        dirty.insert(folders.begin(), folders.end());
    });
    TR_ASSERT(t, monitor->Start());
    // What the setup above wrote may still arrive - not the change looked at
    collector.RunUntil([]() { return false; }, 800ms);
    dirty.clear();

    fs::create_directories(root / "bld");
    TR_ASSERT(t, collector.RunUntil([&dirty, &root]() { return dirty.contains(root); }, 3000ms));

    // The build writing in it: neither it nor the root is dirty again
    dirty.clear();
    fs::create_directories(root / "bld" / "CMakeFiles");
    { std::ofstream(root / "bld" / "CMakeCache.txt") << "x\n"; }
    collector.RunUntil([]() { return false; }, 800ms);
    TR_ASSERT(t, !dirty.contains(root / "bld"));
    TR_ASSERT(t, !dirty.contains(root));

    monitor->Stop();
    fs::remove_all(root, ec);
    return kTR_Pass;
}
