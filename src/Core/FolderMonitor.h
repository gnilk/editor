//
// Created by gnilk on 29.08.23.
//

#ifndef GOATEDIT_FOLDERMONITOR_H
#define GOATEDIT_FOLDERMONITOR_H

#include <string>
#include <vector>
#include <set>
#include <mutex>
#include <atomic>
#include <chrono>
#include <memory>
#include <functional>
#include <filesystem>

#include "Core/FileSystem/ExclusionRules.h"

namespace gedit {

    //
    // Monitors a directory tree and reports which FOLDERS may differ from what was last read - a dirty-
    // directory signal, not a change description (see docs/foldermonitor_fixes.md §2). The consumer
    // re-reads (reconciles) those folders. Renames, moves, atomic saves and coalesced OS events are then
    // all the same case.
    //
    // 1) Create a point for the tree root:  auto monitor = folderMonitor.CreateMonitorPoint("/some/path");
    // 2) Set the exclude filter, the main-thread poster and the dirty handler
    // 3) monitor->Start();
    //
    // The OS backend calls OnRawEvent / OnLostEvents from its own thread. The base canonicalizes and
    // filters the path, collects the dirty folders, and posts ONE flush to the main thread until that
    // flush has run - a burst of events becomes one call to the dirty handler.
    //
    class FolderMonitor {
    public:
        class MonitorPoint : public std::enable_shared_from_this<MonitorPoint> {
        public:
            using Ref = std::shared_ptr<MonitorPoint>;
            // Runs a closure on the main thread - injected, the monitor knows nothing about the runloop/UI
            using PostDelegate = std::function<void(std::function<void()>)>;
            // Main thread: the folders that may differ from the tree since the last call. 'isLostEvents' when
            // the OS dropped events - everything loaded below the root may be stale.
            using DirtyDelegate = std::function<void(const std::set<std::filesystem::path> &dirtyFolders, bool isLostEvents)>;
            using Clock = std::chrono::steady_clock;

            // What it has done, for '.ps' (hitlist #119): plain counts and times, taken under its locks
            struct Status {
                std::filesystem::path root;
                bool isRunning = false;
                size_t numEvents = 0;           // heard from the OS
                size_t numLeftOut = 0;          // ... of them on a path the rules leave out (no folder made dirty)
                size_t numLost = 0;             // times the OS said events were lost (a full rescan)
                size_t numFlushes = 0;          // calls to the dirty handler
                size_t numFoldersFlushed = 0;   // dirty folders handed over, all flushes
                bool isFlushPending = false;
                Clock::time_point lastEvent = {};   // {} when none yet
                Clock::time_point lastFlush = {};
                size_t numWatchedIgnored = 0;   // ignored folders the tree has open, watched too
            };
        public:
            explicit MonitorPoint(const std::filesystem::path &path);
            virtual ~MonitorPoint() = default;

            static Ref Create(const std::filesystem::path &pathToMonitor) {
                return std::make_shared<MonitorPoint>(pathToMonitor);
            }

            virtual bool Start() {
                return false;
            }
            virtual bool Stop() {
                return false;
            }

            bool IsRunning() {
                return isRunning;
            }

            const std::filesystem::path &GetRootPath() const {
                return pathToMonitor;
            }

            // Set these before Start - the OS thread reads the filter without a lock
            void SetExclusionRules(ExclusionRules::Ref newRules);
            void SetPostToMain(PostDelegate newPostToMain);
            void SetDirtyHandler(DirtyDelegate newDirtyHandler);

            // True for a path nobody listens for: outside the root, or excluded / ignored (any component -
            // 'cmake-build-debug/x/y.o'). An ignored path is heard when it is, or is an entry of, a folder given to
            // WatchIgnored. Takes canonical paths.
            bool IsPathExcluded(const std::filesystem::path &path) const;

            // Main thread: an ignored folder is listed in the tree - keep it current until the session ends
            // (open-bugs #40; '.gitignore' also keeps private files out of a repository, and those are worked in).
            // Its entries are heard, deeper levels when they are listed in turn. Any time, before or after Start.
            void WatchIgnored(const std::filesystem::path &folder);

            Status GetStatus();

        protected:
            MonitorPoint() = default;
            // For OS-level exclusion (an optimisation only - OnRawEvent applies the filter regardless)
            const ExclusionRules::Ref &GetExclusionRules() const {
                return exclusionRules;
            }
            // Any thread: something happened at 'path' (a file or a folder)
            void OnRawEvent(const std::filesystem::path &path);
            // Any thread: the OS dropped events
            void OnLostEvents();
            // Main thread: WatchIgnored added 'folder' (canonical) while running - a backend that doesn't hear ignored
            // folders at the OS level starts to. The filter already lets its events through.
            virtual void OnWatchIgnored(const std::filesystem::path &folder) {
            }
            bool IsWatchedIgnored(const std::filesystem::path &folder) const;
            // Ignored, in a folder that isn't: the folder lists it (dimmed), so a new one makes that folder dirty
            bool IsIgnoredEntryOfListedFolder(const std::filesystem::path &path) const;
            // 'folder' or something below it is watched though ignored - an OS-level exclusion of it would deafen that
            bool HasWatchedIgnoredAtOrBelow(const std::filesystem::path &folder) const;
        private:
            // Caller holds dataGuard
            void PostFlush();
            // Main thread
            void Flush();
        protected:
            std::atomic_bool isRunning = false;
            std::mutex dataGuard;
            std::filesystem::path pathToMonitor = {};
        private:
            ExclusionRules::Ref exclusionRules = nullptr;
            PostDelegate postToMain = {};
            DirtyDelegate dirtyHandler = {};
            std::set<std::filesystem::path> dirtyFolders = {};
            bool isLostEvents = false;
            bool isFlushPending = false;
            std::atomic<size_t> numEvents = 0;
            std::atomic<size_t> numLeftOut = 0;
            size_t numLost = 0;                 // dataGuard, as the rest below
            size_t numFlushes = 0;
            size_t numFoldersFlushed = 0;
            Clock::time_point lastEvent = {};
            Clock::time_point lastFlush = {};
            // Read on the OS thread (the filter), written on the main thread
            mutable std::mutex watchGuard;
            std::set<std::filesystem::path> watchedIgnored = {};
        };

    public:
        using Ref = std::shared_ptr<FolderMonitor>;

        // The platform's monitor. Defined by the platform's source file (macOS/MacOSFolderMonitor.cpp,
        // Linux/LinuxFolderMonitor.cpp, windows/FolderMonitorWindows.cpp), so this header names no platform class and the build picks it
        static Ref Create();

        FolderMonitor() = default;
        virtual ~FolderMonitor() = default;

        // The caller owns the point; the base implementation never starts (no OS backend)
        virtual MonitorPoint::Ref CreateMonitorPoint(const std::filesystem::path &pathToMonitor);
        // config 'foldermonitor.enabled'
        bool IsEnabled();
    };
}

#endif //GOATEDIT_FOLDERMONITOR_H
