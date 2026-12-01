//
// Created by gnilk on 29.08.23.
//

#ifndef GOATEDIT_MACOSFOLDERMONITOR_H
#define GOATEDIT_MACOSFOLDERMONITOR_H

#include <memory>
#include <string>
#include <filesystem>
#include <vector>

#include <CoreServices/CoreServices.h>
#include <dispatch/dispatch.h>

#include "Core/FolderMonitor.h"

namespace gedit {

    //
    // FSEvents backend. The stream runs on a private serial dispatch queue (not the main queue - nothing
    // depends on SDL pumping GCD) and feeds every reported path to OnRawEvent; the flags are not trusted
    // beyond "events were lost". The base filters, coalesces and posts to the main thread.
    //
    class MacOSFolderMonitorPoint : public FolderMonitor::MonitorPoint {
    public:
        using Ref = std::shared_ptr<MacOSFolderMonitorPoint>;
    public:
        explicit MacOSFolderMonitorPoint(const std::filesystem::path &newPathToMonitor) : FolderMonitor::MonitorPoint(newPathToMonitor) {

        }
        virtual ~MacOSFolderMonitorPoint();
        static Ref Create(const std::filesystem::path &newPathToMonitor) {
            return std::make_shared<MacOSFolderMonitorPoint>(newPathToMonitor);
        }

        bool Start() override;
        bool Stop() override;

        // Called on the stream's queue (by the C callback)
        void OnFSEvents(size_t numEvents, const char **paths, const FSEventStreamEventFlags eventFlags[]);
    protected:
        MacOSFolderMonitorPoint() = default;
        // An ignored folder listed in the tree: if the stream leaves it out, start it again without - from the event
        // it stopped at, so nothing in between is missed (open-bugs #40)
        void OnWatchIgnored(const std::filesystem::path &folder) override;
        // The excluded top-level folders as concrete paths (FSEvents takes no globs, at most 8) - not one the tree
        // lists (WatchIgnored)
        void SetOSExclusionPaths();
        bool StartStream(FSEventStreamEventId sinceWhen);
    protected:
        std::vector<std::filesystem::path> osExcludedPaths = {};
        FSEventStreamContext fsContext = {};
        FSEventStreamRef fsEventStream = nullptr;
        dispatch_queue_t dispatchQueue = nullptr;
    };


    class MacOSFolderMonitor : public FolderMonitor {
    public:
        MacOSFolderMonitor() = default;
        virtual ~MacOSFolderMonitor() = default;

        MonitorPoint::Ref CreateMonitorPoint(const std::filesystem::path &pathToMonitor) override;
    };
}


#endif //GOATEDIT_MACOSFOLDERMONITOR_H
