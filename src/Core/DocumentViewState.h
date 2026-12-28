//
// Created by gnilk on 09.06.26.
//
// DocumentViewState — the per-view editing state for a document: the live cursor and the active
// selection. Pulled out of Document (Phase 2, the buffer/window split) so that multiple views
// of the same buffer can each keep their own cursor/selection. Today a Document references
// exactly one DocumentViewState; when the editor gains split/side-by-side views each view-item will own
// its own, and the Document will keep only a saved snapshot. Drawing the class boundary now keeps
// that future move a re-point, not a rewrite.
//

#ifndef EDITOR_DOCUMENTVIEWSTATE_H
#define EDITOR_DOCUMENTVIEWSTATE_H

#include <memory>
#include <cstddef>
#include <string>
#include <vector>
#include "Core/Point.h"
#include "Core/Graphics/Cursor.h"
#include "Core/DocumentViewMode.h"
#include "Core/Line.h"
#include "Core/WrapProjection.h"
#include "Core/UI/Graphics/Pixels.h"
#include "Core/Session/SessionState.h"   // DocumentSession (the serialised form)

namespace gedit {

    // NOTE: Selection coordinates are in TextBuffer coordinates!!!!!
    struct Selection {
        bool IsSelected(int x, int y) {
            if (!isActive) return false;
            if (y < startPos.y) return false;
            if (y > endPos.y) return false;

            if ((y == startPos.y) && (x < startPos.x)) return false;
            if ((y == endPos.y) && (x > endPos.x)) return false;

            return true;
        }

        bool IsLineSelected(int y) {
            return IsSelected(0, y);
        }

        bool IsActive() const {
            return isActive;
        }
        size_t GetStartLine() const {
            // Did we select backwards???
            if (endPos.y > startPos.y) {
                return startPos.y;
            }
            return endPos.y;
        }
        size_t GetStartLine() {
            // Did we select backwards???
            if (endPos.y > startPos.y) {
                return startPos.y;
            }
            return endPos.y;
        }

        //
        // This returns the coords sorted!!!
        //
        const Point &GetStart() {
            if (endPos > startPos) {
                return startPos;
            }
            return endPos;
        }

        const Point &GetStart() const {
            if (endPos > startPos) {
                return startPos;
            }
            return endPos;
        }

        const Point &GetEnd() {
            if (endPos < startPos) {
                return startPos;
            }
            return endPos;
        }

        const Point &GetEnd() const {
            if (endPos < startPos) {
                return startPos;
            }
            return endPos;
        }
        // Raw (un-sorted) anchor/caret ends — unlike GetStart/GetEnd these do NOT normalise order, so a
        // backward selection round-trips faithfully (session save/restore depends on this).
        const Point &GetRawStart() const {
            return startPos;
        }
        const Point &GetRawEnd() const {
            return endPos;
        }
        // Setters
        void SetStart(const Point &pt) {
            startPos = pt;
        }
        void SetStartYPos(const size_t yp) {
            startPos.y = yp;
        }
        void SetEndYPos(const size_t yp) {
            endPos.y = yp;
        }
        void SetEnd(const Point &pt) {
            endPos = pt;
        }
        void SetStartLine(const size_t startLine) {
            idxStartLine = startLine;
        }
        void SetActive(const bool newActive) {
            isActive = newActive;
        }



    private:

        bool isActive = false;
        size_t idxStartLine;
        Point startPos = {};    // buffer coords
        Point endPos = {};      // buffer coords

    };

    // Where a drawn document (an image, an SVG) is zoomed and panned to - ImageView's / GraphView's zoom (0: fit,
    // ImageViewport's) and the point of the picture at the view's centre. Kept with the document, so switching to another
    // file and back shows it where it was.
    struct PictureView {
        float zoom = 0.0f;
        PixelPoint centre = {};
    };

    // Per-view editing state. Held by Document as a Ref (referenced, not fused) so it can later be
    // owned by a view-item instead, with the Document keeping a saved snapshot.
    class DocumentViewState {
    public:
        using Ref = std::shared_ptr<DocumentViewState>;
        static Ref Create() {
            return std::make_shared<DocumentViewState>();
        }

        // Session serialisation (owner serialises itself — docs/session-cache.md §11.3). Covers the
        // cursor, scroll window, selection, view-mode and a picture's place; the file path is owned by Document, not here.
        DocumentSession ToSession() const;
        void FromSession(const DocumentSession &session);

        // The screen rows of this view, from viewTopLine down (soft-wrap aware). This is the ONE row list
        // both the editor text and the gutter line numbers draw from, so they cannot disagree. Projected
        // on demand - only the visible lines are wrapped, so no cache (and nothing to invalidate on edit).
        std::vector<WrapRow> ProjectVisibleRows(const std::vector<Line::Ref> &lines, int tabSize) const;

        // Soft-wrap scroll correction. The scroll window is kept in LINES by the line-based navigation
        // (VerticalNavigationViewModel), which assumes one row per line - with wrap, fewer lines fit than the view
        // is high and the caret's row can fall below the view. Advance viewTopLine until it fits again, keeping
        // viewBottomLine = viewTopLine + height and position.y = idxActiveLine - viewTopLine so the line-based
        // navigation stays consistent. A caret row further down a line taller than the whole view can't be
        // brought in (that needs a view top part-way into a line). No-op without wrap.
        void ScrollActiveRowIntoView(const std::vector<Line::Ref> &lines, int tabSize);
    public:
        LineCursor lineCursor;
        Selection currentSelection = {};
        DocumentViewMode viewMode = DocumentViewMode::kText;
        // Soft-wrap, pushed in by the editor view: the mode is a view setting, and the width is the view's
        // content width (a property of the view, not the document).
        WrapMode wrapMode = WrapMode::kNone;
        int wrapWidth = 0;
        PictureView pictureView = {};
        std::string diffBase = "HEAD";      // the diff view's base (hitlist #68)
    };
}

#endif //EDITOR_DOCUMENTVIEWSTATE_H
