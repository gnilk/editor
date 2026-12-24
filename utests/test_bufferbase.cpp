//
// BufferBase (image-view §2.4 C, hitlist #7): a Document over a buffer that isn't text. The generic parts (state,
// save, close, reload, read-only, status markers) reach the buffer; every text service says "nothing" instead of
// dereferencing a text buffer that isn't there.
//
#include <testinterface.h>

#include <filesystem>
#include <string>

#include "Core/ActionHelper.h"
#include "Core/BufferBase.h"
#include "Core/Document.h"
#include "Core/Editor.h"
#include "Core/TextBuffer.h"
#include "Core/Workspace.h"

using namespace gedit;

extern "C" {
    DLL_EXPORT int test_bufferbase(ITesting *t);
    DLL_EXPORT int test_bufferbase_textkind(ITesting *t);
    DLL_EXPORT int test_bufferbase_nolines(ITesting *t);
    DLL_EXPORT int test_bufferbase_generic(ITesting *t);
    DLL_EXPORT int test_bufferbase_reload(ITesting *t);
    DLL_EXPORT int test_bufferbase_actions(ITesting *t);
    DLL_EXPORT int test_bufferbase_edits(ITesting *t);
    DLL_EXPORT int test_bufferbase_markers(ITesting *t);
}

namespace {
    // A buffer of another kind: counts what reaches it
    class FakeBuffer : public BufferBase {
    public:
        using Ref = std::shared_ptr<FakeBuffer>;

        kBufferKind Kind() const override {
            return kBufferKind::kImage;
        }
        bool Load(const std::filesystem::path &) override {
            loads++;
            ChangeBufferState(kBuffer_Loaded);
            return true;
        }
        bool Save(const std::filesystem::path &) override {
            saves++;
            return false;
        }
        bool SaveForce(const std::filesystem::path &) override {
            saves++;
            return false;
        }
        void Close() override {
            closes++;
            ChangeBufferState(kBuffer_FileRef);
        }
        bool CanEdit() override {
            return false;
        }
        void MarkChanged() {
            ChangeBufferState(kBuffer_Changed);
        }

        int loads = 0;
        int saves = 0;
        int closes = 0;
    };

    struct Fixture {
        FakeBuffer::Ref buffer = std::make_shared<FakeBuffer>();
        Document::Ref document = Document::Create(buffer);
    };
}

DLL_EXPORT int test_bufferbase(ITesting *t) {
    return kTR_Pass;
}

// A TextBuffer is a buffer of the text kind; a document over one is text, as before
DLL_EXPORT int test_bufferbase_textkind(ITesting *t) {
    auto textBuffer = TextBuffer::CreateEmptyBuffer();
    TR_ASSERT(t, textBuffer->Kind() == BufferBase::kBufferKind::kText);
    auto document = Document::Create(textBuffer);
    TR_ASSERT(t, document->IsText());
    TR_ASSERT(t, document->GetTextBuffer() == textBuffer);
    TR_ASSERT(t, document->GetBuffer() == textBuffer);
    TR_ASSERT(t, document->Lines().size() == 1);

    Fixture other;
    TR_ASSERT(t, !other.document->IsText());
    TR_ASSERT(t, other.document->GetTextBuffer() == nullptr);
    TR_ASSERT(t, other.document->GetBuffer() == other.buffer);
    return kTR_Pass;
}

// No lines, no line, no hits - not a crash
DLL_EXPORT int test_bufferbase_nolines(ITesting *t) {
    Fixture fixture;
    auto &document = fixture.document;
    TR_ASSERT(t, document->Lines().empty());
    TR_ASSERT(t, document->LineAt(0) == nullptr);
    TR_ASSERT(t, document->ActiveLine() == nullptr);
    TR_ASSERT(t, document->SearchFor(U"x", true) == 0);
    TR_ASSERT(t, document->SelectionOrLineText().empty());
    TR_ASSERT(t, document->GetTabSize() == 4);
    TR_ASSERT(t, document->IndentText(4) == U"    ");
    TR_ASSERT(t, !ActionHelper::GotoLine(document, 1));
    document->SetCursorPosition(3, 2);
    return kTR_Pass;
}

// State, save and close go to the buffer, whatever its kind
DLL_EXPORT int test_bufferbase_generic(ITesting *t) {
    Fixture fixture;
    auto &document = fixture.document;
    auto &buffer = fixture.buffer;
    TR_ASSERT(t, buffer->IsEmpty());
    TR_ASSERT(t, document->LoadData("whatever.png"));
    TR_ASSERT(t, (buffer->loads == 1) && !buffer->IsEmpty());
    TR_ASSERT(t, !document->IsModified());
    buffer->MarkChanged();
    TR_ASSERT(t, document->IsModified());
    TR_ASSERT(t, !document->SaveData("whatever.png"));
    TR_ASSERT(t, !document->SaveDataNoChangeCheck("whatever.png"));
    TR_ASSERT(t, buffer->saves == 2);
    document->Close();
    TR_ASSERT(t, (buffer->closes == 1) && buffer->IsEmpty());
    return kTR_Pass;
}

// A reload of another kind reads it again (there are no lines to merge)
DLL_EXPORT int test_bufferbase_reload(ITesting *t) {
    Fixture fixture;
    fixture.document->SetPath("goatedit_bufferbase_reload.png");
    TR_ASSERT(t, fixture.document->ReloadFromDisk());
    TR_ASSERT(t, fixture.buffer->loads == 1);
    return kTR_Pass;
}

// Every editing action is refused at the entry
DLL_EXPORT int test_bufferbase_actions(ITesting *t) {
    Fixture fixture;
    auto &document = fixture.document;
    for (auto action : {kAction::kActionSelectAll, kAction::kActionUndo, kAction::kActionInsertLineComment,
                        kAction::kActionCopyToClipboard, kAction::kActionPasteFromClipboard}) {
        EditorAction editorAction;
        editorAction.action = action;
        TR_ASSERT(t, !document->OnAction(editorAction));
    }
    for (auto uiAction : {kUIAction::kUIActionLineDown, kUIAction::kUIActionPageDown, kUIAction::kUIActionLineEnd}) {
        EditorAction editorAction;
        editorAction.uiAction = uiAction;
        TR_ASSERT(t, !document->OnAction(editorAction));
    }
    return kTR_Pass;
}

// The edits the script API reaches directly: nothing happens, nothing breaks
DLL_EXPORT int test_bufferbase_edits(ITesting *t) {
    Fixture fixture;
    auto &document = fixture.document;
    TR_ASSERT(t, !document->IsReindentable());
    TR_ASSERT(t, !document->ReformatFile());
    TR_ASSERT(t, !document->ReformatSelectionOrBlock());
    document->ReindentLineRange(0, 3);
    document->ReplaceLineRange(0, 0, {U"x"});
    document->SurroundLineRangeWithBlock(0, 0, U'{', U'}');
    document->AddLineComment(0, 1, U"//");
    document->IndentLines(0, 1);
    document->UnindentLines(0, 1);
    document->DeleteRange(Point(0, 0), Point(1, 0));
    document->AddTab();
    document->DelTab();
    document->SelectAll();
    document->PasteFromClipboard();
    size_t idxActiveLine = 0;
    document->Undo(document->GetCursor(), idxActiveLine);
    document->SetChangeBaseAllAdded();
    document->ClearChangeBase();
    TR_ASSERT(t, document->GetLineChanges() == nullptr);
    TR_ASSERT(t, fixture.buffer->GetBufferState() == BufferBase::kBuffer_Empty);
    return kTR_Pass;
}

// The status markers read the buffer, not the text
DLL_EXPORT int test_bufferbase_markers(ITesting *t) {
    Fixture fixture;
    auto workspace = Editor::Instance().GetWorkspace();
    TR_ASSERT(t, workspace != nullptr);
    fixture.buffer->MarkChanged();
    fixture.buffer->SetReadOnly(true);
    auto markers = workspace->StatusMarkers(fixture.document);
    TR_ASSERT(t, markers.find("* ") != std::string::npos);
    TR_ASSERT(t, markers.find("R ") != std::string::npos);
    return kTR_Pass;
}
