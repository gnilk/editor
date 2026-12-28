//
// DocumentDiff (hitlist #68) - one document against a base revision, as a side-by-side diff view shows it: the base's
// text as a read-only buffer (the file's language, so it is coloured as the file is), the rows (DiffProjection) for the
// document as it is now - its unsaved edits included - recomputed when its buffer changes.
//
// The base is named as '.diff' takes it: 'HEAD' (the default), 'bp' - the branch point, where this branch left the
// default branch (GitRevision::DefaultBranch: diff.base_branch, else origin's HEAD, else main / master) - or any
// revision git knows. Looked up in the background (GitRevision); the answer is posted to the main thread. A revision
// without the file (it is new since): every line added. No buffers of views here - DiffView draws it.
//
#ifndef GOATEDIT_DOCUMENTDIFF_H
#define GOATEDIT_DOCUMENTDIFF_H

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "Core/Document.h"
#include "Core/TextBuffer.h"
#include "DiffProjection.h"

namespace gedit {
    class DocumentDiff : public std::enable_shared_from_this<DocumentDiff> {
    public:
        using Ref = std::shared_ptr<DocumentDiff>;

        enum class kState {
            kLoading,       // the base is being looked up
            kReady,         // the base is there ('isMissing': the revision has no such file)
            kFailed,        // no base - 'Problem()' says why
        };
        struct Counts {
            size_t added = 0;
            size_t removed = 0;
            size_t changed = 0;
            size_t hunks = 0;
        };

        static constexpr size_t kDefaultContext = 3;
        static constexpr const char *kHead = "HEAD";
        static constexpr const char *kBranchPoint = "bp";        // lowercase, as every command's keywords
    public:
        DocumentDiff(Document::Ref newDocument, std::string newBase);
        static Ref Create(Document::Ref document, const std::string &base);

        // Looks the base up in the background; the answer comes on the main thread (Runloop), 'onReady' after it
        void Start(std::function<void()> onReady);
        // The same, waiting - for tests
        void LoadAndWait();

        // What the lookup ends with (also: tests give the base directly)
        void SetBaseText(const std::string &newLabel, const std::string &text);
        void SetBaseMissing(const std::string &newLabel);
        void SetFailed(const std::string &why);

        // The rows for the document as it is now
        const std::vector<DiffProjection::ViewRow> &Rows();
        size_t Context() const {
            return context;
        }
        // DiffProjection::kAllLines: the whole file
        void SetContext(size_t newContext);
        // Compute the rows again at the next ask - an edit a revision doesn't count (typed text), the view shown again
        void MarkStale() {
            isStale = true;
        }
        Counts GetCounts();

        kState State() const {
            return state;
        }
        // What '.diff' was given ('HEAD', 'bp', a revision)
        const std::string &Base() const {
            return base;
        }
        // What the base is, to show ('HEAD', 'branch point: dev 082aff4c', 'HEAD (not in it - new)')
        const std::string &Label() const {
            return label;
        }
        const std::string &Problem() const {
            return problem;
        }
        bool IsMissing() const {
            return isMissing;
        }
        Document::Ref GetDocument() const {
            return document;
        }
        TextBuffer::Ref BaseBuffer() const {
            return baseBuffer;
        }
    private:
        struct Answer {
            kState state = kState::kFailed;
            std::string label;
            std::string text;
            bool isMissing = false;
            std::string problem;
        };
        using AnswerDelegate = std::function<void(const Answer &answer)>;
        static void Lookup(const std::filesystem::path &path, const std::string &baseName, AnswerDelegate onDone);
        void Apply(const Answer &answer);
        static std::vector<uint64_t> Hashes(const std::vector<Line::Ref> &lines);
    private:
        Document::Ref document;
        std::string base;
        std::string label;
        std::string problem;
        kState state = kState::kLoading;
        bool isMissing = false;
        TextBuffer::Ref baseBuffer = nullptr;
        std::vector<uint64_t> baseHashes;

        size_t context = kDefaultContext;
        std::vector<DiffProjection::ViewRow> rows;
        std::vector<LineDiff::Row> alignedRows;
        uint64_t rowsRevision = UINT64_MAX;     // the buffer's revision the rows are of
        bool isStale = true;                    // base or context changed
    };
}

#endif //GOATEDIT_DOCUMENTDIFF_H
