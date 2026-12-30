//
// Created by gnilk on 29.08.23.
//
#include "FolderMonitor.h"
#include "PathUtil.h"
#include "Core/Config/Config.h"

static std::string cfgSectionName = "foldermonitor";

using namespace gedit;

FolderMonitor::MonitorPoint::Ref FolderMonitor::CreateMonitorPoint(const std::filesystem::path &pathToMonitor) {
    return MonitorPoint::Create(pathToMonitor);
}

// Canonical, like the workspace tree - the OS reports real paths
FolderMonitor::MonitorPoint::MonitorPoint(const std::filesystem::path &path) : pathToMonitor(pathutil::CanonicalPath(path)) {

}

void FolderMonitor::MonitorPoint::SetExclusionRules(ExclusionRules::Ref newRules) {
    std::lock_guard<std::mutex> guard(dataGuard);
    exclusionRules = std::move(newRules);
}

void FolderMonitor::MonitorPoint::SetPostToMain(PostDelegate newPostToMain) {
    std::lock_guard<std::mutex> guard(dataGuard);
    postToMain = std::move(newPostToMain);
}

void FolderMonitor::MonitorPoint::SetDirtyHandler(DirtyDelegate newDirtyHandler) {
    std::lock_guard<std::mutex> guard(dataGuard);
    dirtyHandler = std::move(newDirtyHandler);
}

bool FolderMonitor::MonitorPoint::IsPathExcluded(const std::filesystem::path &path) const {
    auto relPath = path.lexically_normal().lexically_relative(pathToMonitor);
    if (relPath.empty() || (*relPath.begin() == "..")) {
        return true;
    }
    // The root itself
    if (relPath == ".") {
        return false;
    }
    if (exclusionRules == nullptr) {
        return false;
    }
    std::error_code error;
    auto verdict = exclusionRules->Check(path, std::filesystem::is_directory(path, error));
    if (verdict != ExclusionRules::kVerdict::kIgnored) {
        return verdict == ExclusionRules::kVerdict::kExcluded;
    }
    // Ignored - unless the tree lists it: the folder itself, or an entry of one (open-bugs #40)
    auto normal = path.lexically_normal();
    return !IsWatchedIgnored(normal) && !IsWatchedIgnored(normal.parent_path());
}

bool FolderMonitor::MonitorPoint::IsIgnoredEntryOfListedFolder(const std::filesystem::path &path) const {
    if (exclusionRules == nullptr) {
        return false;
    }
    auto parent = path.lexically_normal().parent_path();
    if ((parent != pathToMonitor) && IsPathExcluded(parent)) {
        return false;
    }
    std::error_code error;
    return exclusionRules->Check(path, std::filesystem::is_directory(path, error)) == ExclusionRules::kVerdict::kIgnored;
}

void FolderMonitor::MonitorPoint::WatchIgnored(const std::filesystem::path &folder) {
    auto canonical = pathutil::CanonicalPath(folder).lexically_normal();
    {
        std::lock_guard<std::mutex> guard(watchGuard);
        if (!watchedIgnored.insert(canonical).second) {
            return;
        }
    }
    if (isRunning) {
        OnWatchIgnored(canonical);
    }
}

FolderMonitor::MonitorPoint::Status FolderMonitor::MonitorPoint::GetStatus() {
    Status status;
    status.root = pathToMonitor;
    status.isRunning = isRunning;
    status.numEvents = numEvents;
    status.numLeftOut = numLeftOut;
    {
        std::lock_guard<std::mutex> guard(dataGuard);
        status.numLost = numLost;
        status.numFlushes = numFlushes;
        status.numFoldersFlushed = numFoldersFlushed;
        status.isFlushPending = isFlushPending;
        status.lastEvent = lastEvent;
        status.lastFlush = lastFlush;
    }
    std::lock_guard<std::mutex> guard(watchGuard);
    status.numWatchedIgnored = watchedIgnored.size();
    return status;
}

bool FolderMonitor::MonitorPoint::IsWatchedIgnored(const std::filesystem::path &folder) const {
    std::lock_guard<std::mutex> guard(watchGuard);
    return watchedIgnored.contains(folder);
}

bool FolderMonitor::MonitorPoint::HasWatchedIgnoredAtOrBelow(const std::filesystem::path &folder) const {
    auto normal = folder.lexically_normal();
    std::lock_guard<std::mutex> guard(watchGuard);
    for (auto &watched : watchedIgnored) {
        auto rel = watched.lexically_relative(normal);
        if (!rel.empty() && (*rel.begin() != "..")) {
            return true;
        }
    }
    return false;
}

// protected - called from the OS thread
void FolderMonitor::MonitorPoint::OnRawEvent(const std::filesystem::path &path) {
    if (!isRunning) {
        return;
    }
    numEvents++;
    // A removed entry can't be canonicalized, its folder usually can (CanonicalPath keeps the missing tail)
    auto canonical = pathutil::CanonicalPath(path);
    if (IsPathExcluded(canonical)) {
        numLeftOut++;
        // An ignored entry of a folder the tree lists ('bld/' made by cmake, .gitignore naming it before it existed):
        // that folder lists it, dimmed - the entry itself stays unheard until it is listed in turn
        if (IsIgnoredEntryOfListedFolder(canonical)) {
            std::lock_guard<std::mutex> guard(dataGuard);
            lastEvent = Clock::now();
            dirtyFolders.insert(canonical.parent_path());
            PostFlush();
        }
        return;
    }

    std::lock_guard<std::mutex> guard(dataGuard);
    lastEvent = Clock::now();
    if (canonical == pathToMonitor) {
        dirtyFolders.insert(canonical);
    } else {
        // The entry's folder lists it (added / gone / renamed); a folder event may also mean its contents changed
        dirtyFolders.insert(canonical.parent_path());
        std::error_code ec;
        if (std::filesystem::is_directory(canonical, ec)) {
            dirtyFolders.insert(canonical);
        }
    }
    PostFlush();
}

void FolderMonitor::MonitorPoint::OnLostEvents() {
    if (!isRunning) {
        return;
    }
    std::lock_guard<std::mutex> guard(dataGuard);
    isLostEvents = true;
    numLost++;
    lastEvent = Clock::now();
    PostFlush();
}

// One flush in flight at a time - everything arriving before it runs is folded into it
void FolderMonitor::MonitorPoint::PostFlush() {
    if (isFlushPending || (postToMain == nullptr)) {
        return;
    }
    isFlushPending = true;
    // The point may be gone (its ProjectRoot closed) before the main thread gets to this
    std::weak_ptr<MonitorPoint> weakThis = weak_from_this();
    postToMain([weakThis]() {
        if (auto self = weakThis.lock()) {
            self->Flush();
        }
    });
}

void FolderMonitor::MonitorPoint::Flush() {
    std::set<std::filesystem::path> folders;
    bool isLost = false;
    DirtyDelegate handler;
    {
        std::lock_guard<std::mutex> guard(dataGuard);
        folders.swap(dirtyFolders);
        isLost = isLostEvents;
        isLostEvents = false;
        isFlushPending = false;
        handler = dirtyHandler;
        numFlushes++;
        numFoldersFlushed += folders.size();
        lastFlush = Clock::now();
    }
    if (handler != nullptr) {
        handler(folders, isLost);
    }
}

// Support functions
bool FolderMonitor::IsEnabled() {
    if (!Config::Instance()[cfgSectionName].GetBool("enabled", true)) {
        return false;
    }
    return true;
}
