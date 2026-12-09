//
// The bar between the editor's header and its text while the shown file and the disk disagree (hitlist #85, way A):
// a conflict (warning colours, until a save or a reload ends it) or a silent reload (calm colours, a few seconds).
// Visible only while DiskChangeNotice has something to say - the stack leaves no row for it otherwise; whoever changes
// what it says relayouts (Editor::OnDiskStateChanged).
//

#ifndef GOATEDIT_DISKCHANGEBARVIEW_H
#define GOATEDIT_DISKCHANGEBARVIEW_H

#include "Core/UI/Views/VisibleView.h"
#include "Core/Editor/DiskChangeNotice.h"

namespace gedit {
    class DiskChangeBarView : public VisibleView {
    public:
        DiskChangeBarView() = default;
        virtual ~DiskChangeBarView() = default;

        void InitView() override;
        void ReInitView() override;
        bool IsVisible() override;

    public:
        static constexpr int NUM_ROWS = 2;

    protected:
        void DrawViewContents() override;
    };
}

#endif //GOATEDIT_DISKCHANGEBARVIEW_H
