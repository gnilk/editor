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

// The places a merge left in conflict: the first few, then how many more
static std::u32string PlacesText(const std::vector<DiskChangeNotice::Lines> &places) {
    static constexpr size_t MAX_NAMED = 3;
    std::string text = (places.size() == 1) && (places[0].idxLast <= places[0].idxFirst) ? "line " : "lines ";
    for (size_t i = 0; (i < places.size()) && (i < MAX_NAMED); i++) {
        if (i > 0) {
            text += ", ";
        }
        text += std::to_string(places[i].idxFirst + 1);
        if (places[i].idxLast > places[i].idxFirst) {
            text += "-" + std::to_string(places[i].idxLast + 1);
        }
    }
    if (places.size() > MAX_NAMED) {
        text += " and " + std::to_string(places.size() - MAX_NAMED) + " more";
    }
    return UnicodeHelper::utf8to32(text);
}

DiskChangeNotice::Message DiskChangeNotice::For(const std::u32string &name, bool isConflict, const Lines *reloaded,
                                                const std::vector<Lines> *mergeConflicts, bool isMerged) {
    if (isConflict && (mergeConflicts != nullptr) && !mergeConflicts->empty()) {
        return {kKind::kConflict,
                U"⚠ '" + name + U"' changed on disk - merged, but you both changed " + PlacesText(*mergeConflicts)
                    + U": yours kept there",
                U"  .take theirs  their lines there    .s!  keep yours (writes the file)    .rl!  the file as is (drops all your edits)"};
    }
    if (isConflict) {
        return {kKind::kConflict,
                U"⚠ '" + name + U"' changed on disk - you have unsaved edits here",
                U"  .rl!  take the file (drops your edits)    .s!  keep yours (overwrites the file)"};
    }
    if ((reloaded != nullptr) && isMerged) {
        return {kKind::kMerged,
                U"Merged '" + name + U"' - changed by another program, your edits kept",
                U"  " + LinesText(*reloaded) + U" theirs"};
    }
    if (reloaded != nullptr) {
        return {kKind::kReloaded,
                U"Reloaded '" + name + U"' - changed by another program",
                U"  " + LinesText(*reloaded) + U" changed"};
    }
    return {};
}

void DiskChangeNotice::NoteReloaded(const Document::Ref &document, Lines lines, const Timer::TimerDelegate &onExpired,
                                    bool isMerged) {
    reloaded = document;
    reloadedLines = lines;
    isReloadMerged = isMerged;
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
    std::vector<Lines> places;
    for (auto &place : active->LastDiskMerge().conflicts) {
        places.push_back({place.first, place.second});
    }
    return For(name, active->HasConflictOnDisk(), isReloadShown ? &reloadedLines : nullptr, &places, isReloadMerged);
}
