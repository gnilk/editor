//
// FolderMonitor on Windows (docs/windows-port.md §4.7): ReadDirectoryChangesW on the root, recursive - one handle per root
// where inotify needs a watch per folder. A thread of the point's own keeps one overlapped read pending and waits for it
// or for Stop. Every reported name goes to OnRawEvent; the base filters (excluded folders included - Windows can't leave
// a subtree out), coalesces and posts to the main thread.
//
// A buffer that overflowed comes back empty: OnLostEvents, and the consumer re-reads what it has loaded. The buffer is
// large to make that rare during a build in the tree (a 'cmake-build-*' folder is reported too, then dropped by the
// filter); a share over the network takes at most 64 KB, so that is the fallback.
//

#include <atomic>
#include <condition_variable>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "logger.h"

#include "WinString.h"
#include "Core/FolderMonitor.h"
#include "Core/Platform.h"

namespace gedit {
    class WindowsFolderMonitorPoint : public FolderMonitor::MonitorPoint {
    public:
        explicit WindowsFolderMonitorPoint(const std::filesystem::path &newPathToMonitor) :
            FolderMonitor::MonitorPoint(newPathToMonitor) {
        }
        virtual ~WindowsFolderMonitorPoint();

        bool Start() override;
        bool Stop() override;
    private:
        enum class kArmed : uint8_t {
            kWaiting,
            kArmed,
            kFailed,
        };
    private:
        void EventThread();
        // Issues the next read; false when the folder can't be read any more (gone, or the handle closed)
        bool IssueRead();
        void SetArmed(kArmed newArmed);
    private:
        HANDLE folderHandle = INVALID_HANDLE_VALUE;
        HANDLE stopEvent = nullptr;
        HANDLE readEvent = nullptr;
        OVERLAPPED overlapped = {};
        std::vector<uint8_t> buffer;
        std::thread eventThread;

        // Start waits until the first read is pending: Windows collects changes only from the first call on
        std::mutex armedLock;
        std::condition_variable armedChanged;
        kArmed armed = kArmed::kWaiting;
    };

    class WindowsFolderMonitor : public FolderMonitor {
    public:
        MonitorPoint::Ref CreateMonitorPoint(const std::filesystem::path &pathToMonitor) override {
            return std::make_shared<WindowsFolderMonitorPoint>(pathToMonitor);
        }
    };
}

using namespace gedit;
using namespace gedit::winstring;

namespace {
    constexpr DWORD LOCAL_BUFFER_SIZE = 1024 * 1024;
    constexpr DWORD NETWORK_BUFFER_SIZE = 64 * 1024;
    // Names, folders, writes - not attributes or access times (an indexer, a virus scanner reading the files)
    constexpr DWORD NOTIFY_FILTER = FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME |
                                    FILE_NOTIFY_CHANGE_LAST_WRITE | FILE_NOTIFY_CHANGE_SIZE;
}

FolderMonitor::Ref FolderMonitor::Create() {
    return std::make_shared<WindowsFolderMonitor>();
}

WindowsFolderMonitorPoint::~WindowsFolderMonitorPoint() {
    Stop();
}

bool WindowsFolderMonitorPoint::Start() {
    if (IsRunning()) {
        return true;
    }
    auto logger = gnilk::Logger::GetLogger("FolderMonitor");

    // Shared for delete too, or the folder (and what is in it) couldn't be renamed or removed while it is watched
    folderHandle = CreateFileW(pathToMonitor.wstring().c_str(), FILE_LIST_DIRECTORY,
                               FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                               FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED, nullptr);
    if (folderHandle == INVALID_HANDLE_VALUE) {
        logger->Error("Unable to open for monitoring (%lu): %s", GetLastError(), pathToMonitor.string().c_str());
        return false;
    }
    stopEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    readEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if ((stopEvent == nullptr) || (readEvent == nullptr)) {
        logger->Error("Unable to create the monitor's events (%lu)", GetLastError());
        Stop();
        return false;
    }
    buffer.assign(LOCAL_BUFFER_SIZE, 0);

    // Running before the first read - a change may be reported before Start returns
    isRunning = true;
    armed = kArmed::kWaiting;
    eventThread = std::thread([this]() {
        Platform::SetThreadName("WinFldMon");
        EventThread();
    });
    std::unique_lock<std::mutex> guard(armedLock);
    armedChanged.wait(guard, [this]() { return armed != kArmed::kWaiting; });
    if (armed == kArmed::kFailed) {
        guard.unlock();
        logger->Error("Unable to watch: %s", pathToMonitor.string().c_str());
        Stop();
        return false;
    }
    logger->Debug("Monitoring: %s", pathToMonitor.string().c_str());
    return true;
}

// Main thread. Never from the monitor's thread (it would wait for itself)
bool WindowsFolderMonitorPoint::Stop() {
    // Events still in flight are dropped by the base from here on
    isRunning = false;
    if (stopEvent != nullptr) {
        SetEvent(stopEvent);
    }
    if (eventThread.joinable()) {
        eventThread.join();
    }
    if (folderHandle != INVALID_HANDLE_VALUE) {
        CloseHandle(folderHandle);
        folderHandle = INVALID_HANDLE_VALUE;
    }
    if (readEvent != nullptr) {
        CloseHandle(readEvent);
        readEvent = nullptr;
    }
    if (stopEvent != nullptr) {
        CloseHandle(stopEvent);
        stopEvent = nullptr;
    }
    return true;
}

void WindowsFolderMonitorPoint::SetArmed(kArmed newArmed) {
    {
        std::lock_guard<std::mutex> guard(armedLock);
        armed = newArmed;
    }
    armedChanged.notify_all();
}

bool WindowsFolderMonitorPoint::IssueRead() {
    overlapped = {};
    overlapped.hEvent = readEvent;
    ResetEvent(readEvent);
    if (ReadDirectoryChangesW(folderHandle, buffer.data(), (DWORD)buffer.size(), TRUE, NOTIFY_FILTER, nullptr,
                              &overlapped, nullptr)) {
        return true;
    }
    // A share over the network refuses a buffer over 64 KB
    if ((GetLastError() == ERROR_INVALID_PARAMETER) && (buffer.size() > NETWORK_BUFFER_SIZE)) {
        buffer.assign(NETWORK_BUFFER_SIZE, 0);
        return IssueRead();
    }
    return false;
}

void WindowsFolderMonitorPoint::EventThread() {
    // Issued here, not in Start: the read belongs to the thread that waits for it
    if (!IssueRead()) {
        SetArmed(kArmed::kFailed);
        return;
    }
    SetArmed(kArmed::kArmed);

    std::vector<std::filesystem::path> paths;
    HANDLE waitFor[2] = {stopEvent, readEvent};
    bool isReadPending = true;
    while (true) {
        auto waitResult = WaitForMultipleObjects(2, waitFor, FALSE, INFINITE);
        if (waitResult != WAIT_OBJECT_0 + 1) {
            break;
        }
        DWORD numBytes = 0;
        isReadPending = false;
        if (!GetOverlappedResult(folderHandle, &overlapped, &numBytes, FALSE)) {
            // ERROR_NOTIFY_ENUM_DIR: too much at once; anything else (the root deleted, access gone) - the same
            // to the consumer, re-read what is loaded
            OnLostEvents();
            if (GetLastError() != ERROR_NOTIFY_ENUM_DIR) {
                break;
            }
        } else if (numBytes == 0) {
            // The buffer overflowed: the changes are lost, not the watch
            OnLostEvents();
        } else {
            // The names out first, the next read issued before they are handled - OnRawEvent goes to the disk, and
            // changes meanwhile must not overflow the buffer
            paths.clear();
            size_t offset = 0;
            while (offset + sizeof(FILE_NOTIFY_INFORMATION) <= numBytes) {
                auto info = reinterpret_cast<const FILE_NOTIFY_INFORMATION *>(buffer.data() + offset);
                std::wstring name(info->FileName, info->FileNameLength / sizeof(wchar_t));
                paths.push_back(pathToMonitor / name);
                if (info->NextEntryOffset == 0) {
                    break;
                }
                offset += info->NextEntryOffset;
            }
        }
        if (!IssueRead()) {
            OnLostEvents();
            break;
        }
        isReadPending = true;
        for (auto &path : paths) {
            OnRawEvent(path);
        }
        paths.clear();
    }

    // The read still pending must end before the buffer and the OVERLAPPED it writes to may go
    if (isReadPending) {
        CancelIoEx(folderHandle, &overlapped);
        DWORD numBytes = 0;
        GetOverlappedResult(folderHandle, &overlapped, &numBytes, TRUE);
    }
}
