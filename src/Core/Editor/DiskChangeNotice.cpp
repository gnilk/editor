//
// DiskChangeNotice - see DiskChangeNotice.h
//
#include "DiskChangeNotice.h"

#include "Core/UnicodeHelper.h"

using namespace gedit;

static std::u32string LinesText(const DiskChangeNotice::Lines &lines) {
    auto first = std::to_string(lines.idxFirst + 1);
    if (lines.idxLast <= lines.idxFirst) {
        return UnicodeHelper::utf8to32("line " + first);
    }
    return UnicodeHelper::utf8to32("lines " + first + "-" + std::to_string(lines.idxLast + 1));
}

DiskChangeNotice::Message DiskChangeNotice::For(const std::u32string &name, bool isConflict, const Lines *reloaded) {
    if (isConflict) {
        return {kKind::kConflict,
                U"⚠ '" + name + U"' changed on disk - you have unsaved edits here",
                U"  .rl!  take the file (drops your edits)    .s!  keep yours (overwrites the file)"};
    }
    if (reloaded != nullptr) {
        return {kKind::kReloaded,
                U"Reloaded '" + name + U"' - changed by another program",
                U"  " + LinesText(*reloaded) + U" changed"};
    }
    return {};
}

void DiskChangeNotice::NoteReloaded(const Document::Ref &document, Lines lines, const Timer::TimerDelegate &onExpired) {
    reloaded = document;
    reloadedLines = lines;
    timeNoticeEnds = std::chrono::steady_clock::now() + NOTICE_DURATION;
    // One timer: a second reload restarts it
    if (timer != nullptr) {
        timer->Stop();
    }
    timer = Timer::Create(std::chrono::duration_cast<Timer::DurationMS>(NOTICE_DURATION), onExpired);
}

DiskChangeNotice::Message DiskChangeNotice::Current(const Document::Ref &active) const {
    if (active == nullptr) {
        return {};
    }
    auto name = UnicodeHelper::utf8to32(active->GetPath().filename().string());
    bool isReloadShown = (reloaded.lock() == active) && (std::chrono::steady_clock::now() < timeNoticeEnds);
    return For(name, active->HasConflictOnDisk(), isReloadShown ? &reloadedLines : nullptr);
}
