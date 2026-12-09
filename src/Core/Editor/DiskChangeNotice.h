//
// What the editor says about the shown file and the disk (hitlist #85, docs/usability-round.md §21, way A): a conflict -
// unsaved edits here, the file rewritten by another program - stays said until a save or a reload ends it; a silent
// reload of the shown file is said for a few seconds, with the lines that changed. DiskChangeBarView draws it.
//

#ifndef GOATEDIT_DISKCHANGENOTICE_H
#define GOATEDIT_DISKCHANGENOTICE_H

#include <chrono>
#include <memory>
#include <string>

#include "Core/Document.h"
#include "Core/Timer.h"

namespace gedit {
    class DiskChangeNotice {
    public:
        enum class kKind {
            kNone,
            kConflict,
            kReloaded,
        };
        struct Message {
            kKind kind = kKind::kNone;
            std::u32string what;        // first row: what happened
            std::u32string todo;        // second row: what to do, or which lines
        };
        // A reload's changed lines, 0-based, inclusive - in the file as it is now
        struct Lines {
            size_t idxFirst = 0;
            size_t idxLast = 0;
        };
    public:
        DiskChangeNotice() = default;
        virtual ~DiskChangeNotice() = default;

        // The text for 'name': a conflict wins over a reload; neither is kNone
        static Message For(const std::u32string &name, bool isConflict, const Lines *reloaded);

        // The shown file was reloaded behind the user's back - said for NOTICE_DURATION, then 'onExpired' (timer thread)
        void NoteReloaded(const Document::Ref &document, Lines lines, const Timer::TimerDelegate &onExpired);
        // What to say for the document shown now
        Message Current(const Document::Ref &active) const;

    public:
        static constexpr auto NOTICE_DURATION = std::chrono::seconds(4);

    private:
        std::weak_ptr<Document> reloaded;
        Lines reloadedLines = {};
        std::chrono::steady_clock::time_point timeNoticeEnds = {};
        Timer::Ref timer = nullptr;
    };
}

#endif //GOATEDIT_DISKCHANGENOTICE_H
