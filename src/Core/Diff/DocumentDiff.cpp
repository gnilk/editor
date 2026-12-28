//
// DocumentDiff - see DocumentDiff.h
//
#include <future>

#include "Core/Config/Config.h"
#include "Core/Editor.h"
#include "Core/Git/GitRevision.h"
#include "Core/Runloop.h"
#include "DocumentDiff.h"

using namespace gedit;
namespace fs = std::filesystem;

DocumentDiff::DocumentDiff(Document::Ref newDocument, std::string newBase) :
    document(std::move(newDocument)), base(std::move(newBase)), label(base) {
}

DocumentDiff::Ref DocumentDiff::Create(Document::Ref document, const std::string &base) {
    return std::make_shared<DocumentDiff>(std::move(document), base.empty() ? std::string(kHead) : base);
}

void DocumentDiff::Start(std::function<void()> onReady) {
    std::weak_ptr<DocumentDiff> weakSelf = shared_from_this();
    state = kState::kLoading;
    Lookup(document->GetPath(), base, [weakSelf, onReady](const Answer &answer) {
        Runloop::PostMessage(0x00, [weakSelf, answer, onReady](uint32_t) {
            auto self = weakSelf.lock();
            if (self == nullptr) {
                return;
            }
            self->Apply(answer);
            if (onReady) {
                onReady();
            }
        });
    });
}

void DocumentDiff::LoadAndWait() {
    auto promise = std::make_shared<std::promise<Answer>>();
    auto future = promise->get_future();
    Lookup(document->GetPath(), base, [promise](const Answer &answer) {
        promise->set_value(answer);
    });
    Apply(future.get());
}

// The revision named, then the file at it
void DocumentDiff::Lookup(const fs::path &path, const std::string &baseName, AnswerDelegate onDone) {
    auto showAt = [path, onDone](const std::string &revision, const std::string &baseLabel) {
        GitRevision::Show(path, revision, [baseLabel, onDone](const GitRevision::FileText &fileText) {
            Answer answer;
            answer.label = baseLabel;
            switch (fileText.kind) {
                case GitRevision::kKind::kText:
                    answer.state = kState::kReady;
                    answer.text = fileText.text;
                    break;
                case GitRevision::kKind::kMissing:
                    answer.state = kState::kReady;
                    answer.isMissing = true;
                    answer.label = baseLabel + " (not in it - every line is new)";
                    break;
                case GitRevision::kKind::kBinary:
                    answer.problem = "a binary file at " + baseLabel;
                    break;
                case GitRevision::kKind::kError:
                    answer.problem = fileText.error;
                    break;
            }
            onDone(answer);
        });
    };
    if (baseName != kBranchPoint) {
        showAt(baseName, baseName);
        return;
    }
    auto dir = path.parent_path();
    auto preferred = Config::Instance()["diff"].GetStr("base_branch", "");
    GitRevision::DefaultBranch(dir, preferred, [dir, showAt, onDone](const std::string &branch, const std::string &error) {
        if (branch.empty()) {
            Answer answer;
            answer.problem = error;
            onDone(answer);
            return;
        }
        GitRevision::MergeBase(dir, branch, "HEAD", [branch, showAt, onDone](const std::string &sha, const std::string &mergeError) {
            if (sha.empty()) {
                Answer answer;
                answer.problem = mergeError;
                onDone(answer);
                return;
            }
            showAt(sha, "branch point: " + branch + " " + sha.substr(0, 8));
        });
    });
}

void DocumentDiff::Apply(const Answer &answer) {
    state = answer.state;
    label = answer.label.empty() ? base : answer.label;
    problem = answer.problem;
    isMissing = answer.isMissing;
    isStale = true;
    baseHashes.clear();
    baseBuffer = nullptr;
    if (state != kState::kReady) {
        return;
    }
    baseBuffer = TextBuffer::CreateReadOnlyFromText(isMissing ? std::string() : answer.text);
    if (!isMissing) {
        // Coloured as the file is
        auto language = Editor::Instance().GetLanguageForFile(document->GetPath());
        if (language != nullptr) {
            baseBuffer->SetLanguage(language);
        }
        baseHashes = Hashes(baseBuffer->Lines());
    }
}

void DocumentDiff::SetBaseText(const std::string &newLabel, const std::string &text) {
    Answer answer;
    answer.state = kState::kReady;
    answer.label = newLabel;
    answer.text = text;
    Apply(answer);
}

void DocumentDiff::SetBaseMissing(const std::string &newLabel) {
    Answer answer;
    answer.state = kState::kReady;
    answer.label = newLabel;
    answer.isMissing = true;
    Apply(answer);
}

void DocumentDiff::SetFailed(const std::string &why) {
    Answer answer;
    answer.problem = why;
    Apply(answer);
}

void DocumentDiff::SetContext(size_t newContext) {
    if (newContext != context) {
        context = newContext;
        isStale = true;
    }
}

const std::vector<DiffProjection::ViewRow> &DocumentDiff::Rows() {
    auto textBuffer = (document != nullptr) ? document->GetTextBuffer() : nullptr;
    if ((state != kState::kReady) || (textBuffer == nullptr)) {
        rows.clear();
        alignedRows.clear();
        return rows;
    }
    auto revision = textBuffer->Revision();
    if (!isStale && (revision == rowsRevision)) {
        return rows;
    }
    auto current = Hashes(textBuffer->Lines());
    alignedRows = LineDiff::AlignedRows(LineDiff::Hunks(baseHashes, current), baseHashes.size(), current.size());
    rows = DiffProjection::Build(alignedRows, context);
    rowsRevision = revision;
    isStale = false;
    return rows;
}

DocumentDiff::Counts DocumentDiff::GetCounts() {
    Rows();
    Counts counts;
    bool isInHunk = false;
    for (auto &row : alignedRows) {
        bool isChange = (row.kind != LineDiff::kRow::kEqual);
        counts.hunks += (isChange && !isInHunk) ? 1 : 0;
        isInHunk = isChange;
        counts.added += (row.kind == LineDiff::kRow::kAdded) ? 1 : 0;
        counts.removed += (row.kind == LineDiff::kRow::kRemoved) ? 1 : 0;
        counts.changed += (row.kind == LineDiff::kRow::kChanged) ? 1 : 0;
    }
    return counts;
}

std::vector<uint64_t> DocumentDiff::Hashes(const std::vector<Line::Ref> &lines) {
    std::vector<uint64_t> hashes;
    hashes.reserve(lines.size());
    for (auto &line : lines) {
        line->Lock();
        hashes.push_back(Line::HashOf(line->Buffer()));
        line->Release();
    }
    return hashes;
}
