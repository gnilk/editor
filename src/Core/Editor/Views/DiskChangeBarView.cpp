//
// DiskChangeBarView - see DiskChangeBarView.h
//
#include "DiskChangeBarView.h"

#include "Core/Editor.h"

using namespace gedit;

void DiskChangeBarView::InitView() {
    viewRect.SetHeight(NUM_ROWS);
    VisibleView::InitView();
}

void DiskChangeBarView::ReInitView() {
    viewRect.SetHeight(NUM_ROWS);
    VisibleView::ReInitView();
}

bool DiskChangeBarView::IsVisible() {
    auto &editor = Editor::Instance();
    return editor.GetDiskChangeNotice().Current(editor.GetActiveDocument()).kind != DiskChangeNotice::kKind::kNone;
}

void DiskChangeBarView::DrawViewContents() {
    auto &editor = Editor::Instance();
    auto message = editor.GetDiskChangeNotice().Current(editor.GetActiveDocument());
    if (message.kind == DiskChangeNotice::kKind::kNone) {
        return;
    }
    // The theme's colours when it has them: amber for a conflict - a warning, not text - a calm slate for a reload
    bool isConflict = (message.kind == DiskChangeNotice::kKind::kConflict);
    auto uiColors = editor.GetTheme()->GetUIColors();
    auto colour = [&uiColors](const std::string &key, const ColorRGBA &fallback) {
        return uiColors.HasColor(key) ? uiColors[key] : fallback;
    };
    auto foreground = isConflict ? colour("disk_conflict_foreground", ColorRGBA::FromRGB(0x1e, 0x1e, 0x1e))
                                 : colour("disk_reloaded_foreground", ColorRGBA::FromRGB(0xd4, 0xd4, 0xd4));
    auto background = isConflict ? colour("disk_conflict_background", ColorRGBA::FromRGB(0xd7, 0x9a, 0x21))
                                 : colour("disk_reloaded_background", ColorRGBA::FromRGB(0x2c, 0x45, 0x5a));

    auto &dc = window->GetContentDC();
    dc.ResetDrawColors();
    dc.SetColor(foreground, background);
    for (int y = 0; y < NUM_ROWS; y++) {
        dc.FillLine(y, kTextAttributes::kNormal, ' ');
    }
    dc.DrawStringWithAttributesAt(1, 0, isConflict ? kTextAttributes::kBold : kTextAttributes::kNormal, message.what);
    dc.DrawStringWithAttributesAt(1, 1, kTextAttributes::kNormal, message.todo);
}
