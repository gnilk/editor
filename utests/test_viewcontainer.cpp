//
// EditorViewContainer (hitlist #65, docs/image-view.md §2.5): a view per view mode, the swap on a mode action or a
// document switch, a mode with no view falling back to Text. Plain ViewBase items stand in for EditorView / HexView -
// the container only shows, hides, re-inits and focuses them.
//
#include <testinterface.h>
#include <filesystem>
#include <fstream>

#include "Core/Editor.h"
#include "Core/DocumentViewMode.h"
#include "Core/Editor/Views/EditorViewContainer.h"
#include "Core/UI/UIHost.h"
#include "Core/UI/Views/HStackView.h"

using namespace gedit;
namespace fs = std::filesystem;

extern "C" {
    DLL_EXPORT int test_viewcontainer(ITesting *t);
    DLL_EXPORT int test_viewcontainer_first_active(ITesting *t);
    DLL_EXPORT int test_viewcontainer_switch(ITesting *t);
    DLL_EXPORT int test_viewcontainer_fallback(ITesting *t);
    DLL_EXPORT int test_viewcontainer_sync(ITesting *t);
    DLL_EXPORT int test_viewcontainer_focus(ITesting *t);
    DLL_EXPORT int test_viewcontainer_names(ITesting *t);
    DLL_EXPORT int test_viewcontainer_refused(ITesting *t);
    DLL_EXPORT int test_viewcontainer_hiddengutter(ITesting *t);
    DLL_EXPORT int test_viewcontainer_lastclosed(ITesting *t);
    DLL_EXPORT int test_viewcontainer_nodocument(ITesting *t);
}

namespace {
    // A document of its own, active while the fixture lives
    struct ActiveDocument {
        Document::Ref document;
        Document::Ref prevActive;

        explicit ActiveDocument(const std::string &name) {
            auto workspace = Editor::Instance().GetWorkspace();
            prevActive = Editor::Instance().GetActiveDocument();
            auto root = fs::canonical(fs::temp_directory_path()) / "goatedit_viewcontainer";
            fs::create_directories(root);
            std::ofstream(root / name) << "text\n";
            auto node = workspace->NewDocumentWithFileRef(root / name);
            if (node == nullptr) {
                return;     // the case asserts on 'document'
            }
            document = node->GetDocument();
            workspace->AddOpenDocument(document);
            Editor::Instance().SetActiveDocument(document);
        }
        ~ActiveDocument() {
            if (document != nullptr) {
                Editor::Instance().GetWorkspace()->RemoveOpenDocument(document);
            }
            Editor::Instance().SetActiveDocument(prevActive);
        }
    };

    struct Container {
        EditorViewContainer container{Rect(Point(0, 0), 40, 10)};
        ViewBase textView;
        ViewBase hexView;
        ViewBase imageView;

        explicit Container(bool withHex = true, bool withImage = false) {
            container.SetView(DocumentViewMode::kText, &textView);
            if (withHex) {
                container.SetView(DocumentViewMode::kHex, &hexView);
            }
            if (withImage) {
                container.SetView(DocumentViewMode::kImage, &imageView);
            }
            container.Initialize();
        }
    };

    EditorAction ModeAction(kAction action) {
        EditorAction editorAction;
        editorAction.action = action;
        return editorAction;
    }
}

DLL_EXPORT int test_viewcontainer(ITesting *t) {
    // Headless screen (test_main) - the container and its items make windows
    if (UIHost::Instance().GetScreen() == nullptr) {
        Editor::Instance().OpenScreen();
    }
    return kTR_Pass;
}

// The first view set is the one shown; the others wait hidden. A mode set twice keeps its first view
DLL_EXPORT int test_viewcontainer_first_active(ITesting *t) {
    ActiveDocument active("first.txt");
    TR_ASSERT(t, active.document != nullptr);
    Container views;
    TR_ASSERT(t, views.container.ActiveItem() == &views.textView);
    TR_ASSERT(t, views.textView.IsVisible() && !views.hexView.IsVisible());
    ViewBase other;
    views.container.SetView(DocumentViewMode::kHex, &other);
    TR_ASSERT(t, views.container.ViewFor(DocumentViewMode::kHex) == &views.hexView);
    return kTR_Pass;
}

// A mode action shows that mode's view, hides the one before, and records the mode on the document - so it comes
// back with the document
DLL_EXPORT int test_viewcontainer_switch(ITesting *t) {
    ActiveDocument active("switch.txt");
    TR_ASSERT(t, active.document != nullptr);
    Container views;
    TR_ASSERT(t, views.container.OnAction(ModeAction(kAction::kActionViewModeHex)));
    TR_ASSERT(t, views.container.ActiveItem() == &views.hexView);
    TR_ASSERT(t, views.hexView.IsVisible() && !views.textView.IsVisible());
    TR_ASSERT(t, active.document->GetViewMode() == DocumentViewMode::kHex);

    TR_ASSERT(t, views.container.OnAction(ModeAction(kAction::kActionViewModeText)));
    TR_ASSERT(t, views.container.ActiveItem() == &views.textView);
    TR_ASSERT(t, views.textView.IsVisible() && !views.hexView.IsVisible());
    TR_ASSERT(t, active.document->GetViewMode() == DocumentViewMode::kText);
    return kTR_Pass;
}

// A mode the container has no view for shows in the Text view - never nothing, never a crash
DLL_EXPORT int test_viewcontainer_fallback(ITesting *t) {
    ActiveDocument active("fallback.txt");
    TR_ASSERT(t, active.document != nullptr);
    Container views(false);
    TR_ASSERT(t, views.container.ViewFor(DocumentViewMode::kHex) == &views.textView);
    TR_ASSERT(t, views.container.OnAction(ModeAction(kAction::kActionViewModeHex)));
    TR_ASSERT(t, views.container.ActiveItem() == &views.textView);
    TR_ASSERT(t, views.textView.IsVisible());
    return kTR_Pass;
}

// A document switch re-initializes the tree: the container shows the now-active document's mode, and only reads it
DLL_EXPORT int test_viewcontainer_sync(ITesting *t) {
    ActiveDocument active("sync.txt");
    TR_ASSERT(t, active.document != nullptr);
    Container views;
    active.document->SetViewMode(DocumentViewMode::kHex);
    views.container.Initialize();
    TR_ASSERT(t, views.container.ActiveItem() == &views.hexView);
    TR_ASSERT(t, active.document->GetViewMode() == DocumentViewMode::kHex);

    active.document->SetViewMode(DocumentViewMode::kText);
    views.container.Initialize();
    TR_ASSERT(t, views.container.ActiveItem() == &views.textView);
    return kTR_Pass;
}

// Focus goes with the switch only when the view before held it - a sync during a re-init doesn't take it
DLL_EXPORT int test_viewcontainer_focus(ITesting *t) {
    ActiveDocument active("focus.txt");
    TR_ASSERT(t, active.document != nullptr);
    {
        Container views;
        views.textView.SetActive(true);
        views.container.OnAction(ModeAction(kAction::kActionViewModeHex));
        TR_ASSERT(t, views.hexView.IsActive() && !views.textView.IsActive());
    }
    {
        Container views;
        views.textView.SetActive(false);
        views.container.OnAction(ModeAction(kAction::kActionViewModeHex));
        TR_ASSERT(t, !views.hexView.IsActive());
    }
    return kTR_Pass;
}

// The session's names: each mode round-trips, an unknown name reads as Text
DLL_EXPORT int test_viewcontainer_names(ITesting *t) {
    for (auto &entry : DOCUMENT_VIEW_MODE_NAMES) {
        TR_ASSERT(t, DocumentViewModeFromName(DocumentViewModeToName(entry.mode)) == entry.mode);
    }
    TR_ASSERT(t, DocumentViewModeToName(DocumentViewMode::kHex) == "hex");
    TR_ASSERT(t, DocumentViewModeFromName("image-from-a-later-build") == DocumentViewMode::kText);
    TR_ASSERT(t, DocumentViewModeFromName("") == DocumentViewMode::kText);
    return kTR_Pass;
}

// A mode the document's kind doesn't allow is refused - the view and the stored mode stay (image-view §2.3): Text on an
// image, Image on a text file. An image opens in Image; Hex is allowed for both
DLL_EXPORT int test_viewcontainer_refused(ITesting *t) {
    {
        ActiveDocument active("picture.png");
        TR_ASSERT(t, active.document != nullptr);
        TR_ASSERT(t, active.document->GetViewMode() == DocumentViewMode::kImage);
        Container views(true, true);
        views.container.Initialize();       // the re-init a document switch does - it takes the document's mode
        TR_ASSERT(t, views.container.ActiveItem() == &views.imageView);
        TR_ASSERT(t, views.container.OnAction(ModeAction(kAction::kActionViewModeText)));
        TR_ASSERT(t, views.container.ActiveItem() == &views.imageView);
        TR_ASSERT(t, active.document->GetViewMode() == DocumentViewMode::kImage);
        TR_ASSERT(t, !active.document->IsText());
        TR_ASSERT(t, views.container.OnAction(ModeAction(kAction::kActionViewModeHex)));
        TR_ASSERT(t, views.container.ActiveItem() == &views.hexView);
        TR_ASSERT(t, views.container.OnAction(ModeAction(kAction::kActionViewModeImage)));
        TR_ASSERT(t, views.container.ActiveItem() == &views.imageView);
    }
    {
        ActiveDocument active("notapicture.txt");
        TR_ASSERT(t, active.document != nullptr);
        Container views(true, true);
        TR_ASSERT(t, views.container.ActiveItem() == &views.textView);
        TR_ASSERT(t, views.container.OnAction(ModeAction(kAction::kActionViewModeImage)));
        TR_ASSERT(t, views.container.ActiveItem() == &views.textView);
        TR_ASSERT(t, active.document->GetViewMode() == DocumentViewMode::kText);
    }
    return kTR_Pass;
}

// The editor row with the gutter hidden (the image / hex view): the view in the middle gets the gutter's width too -
// a hidden fixed view was counted as a flexible one and halved it
DLL_EXPORT int test_viewcontainer_hiddengutter(ITesting *t) {
    HStackView row(Rect(Point(0, 0), 40, 10));
    ViewBase gutter;
    ViewBase middle;
    ViewBase minimap;
    gutter.SetWidth(10);
    minimap.SetWidth(5);
    row.AddSubView(&gutter, kFixed);
    row.AddSubView(&middle, kFill);
    row.AddSubView(&minimap, kFixed);
    row.Initialize();
    TR_ASSERT(t, middle.GetViewRect().Width() == 25);
    TR_ASSERT(t, middle.GetViewRect().TopLeft().x == 10);

    gutter.SetVisible(false);
    row.Initialize();
    TR_ASSERT(t, middle.GetViewRect().Width() == 35);
    TR_ASSERT(t, middle.GetViewRect().TopLeft().x == 0);
    TR_ASSERT(t, minimap.GetViewRect().TopLeft().x == 35);
    return kTR_Pass;
}

// The last file closed while shown in another mode (the diff view, #68): the area goes back to the text view - not the
// mode of a file that isn't there, which the next file opened would show in
DLL_EXPORT int test_viewcontainer_lastclosed(ITesting *t) {
    Container views;
    ActiveDocument active("lastclosed.txt");
    TR_ASSERT(t, active.document != nullptr);
    TR_ASSERT(t, views.container.OnAction(ModeAction(kAction::kActionViewModeHex)));
    TR_ASSERT(t, views.container.ActiveItem() == &views.hexView);
    // Closed - nothing in front
    Editor::Instance().GetWorkspace()->RemoveOpenDocument(active.document);
    TR_ASSERT(t, Editor::Instance().GetActiveDocument() == nullptr);
    views.container.Initialize();
    TR_ASSERT(t, views.container.ActiveItem() == &views.textView);
    TR_ASSERT(t, views.textView.IsVisible() && !views.hexView.IsVisible());
    return kTR_Pass;
}

// No file: a mode key leaves the area as it is - never a view with nothing in it
DLL_EXPORT int test_viewcontainer_nodocument(ITesting *t) {
    ActiveDocument active("nodocument.txt");
    TR_ASSERT(t, active.document != nullptr);
    Editor::Instance().GetWorkspace()->RemoveOpenDocument(active.document);
    TR_ASSERT(t, Editor::Instance().GetActiveDocument() == nullptr);
    Container views;
    views.container.OnAction(ModeAction(kAction::kActionViewModeHex));
    TR_ASSERT(t, views.container.ActiveItem() == &views.textView);
    TR_ASSERT(t, views.textView.IsVisible());
    return kTR_Pass;
}
