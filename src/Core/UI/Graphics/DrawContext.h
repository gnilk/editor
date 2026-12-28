//
// Created by gnilk on 22.02.23.
//

#ifndef NCWIN_DRAWCONTEXT_H
#define NCWIN_DRAWCONTEXT_H

#include <vector>

#include "Core/UI/Graphics/NativeWindow.h"
#include "Core/Rect.h"
#include "Core/Point.h"
#include "Core/TextAttributes.h"
#include "Core/ColorRGBA.h"
#include "Core/UI/Graphics/PixelImage.h"
#include "Core/UI/Graphics/Pixels.h"

namespace gedit {

    // TO DO
    // - Support multiple overlays with and 'id' (application defined)
    // - ability to loop over overlays through a lambda filtering on id's (or all)
    // - this allows us to have transform loops for overlays depending on various functions (search results, refactoring, etc..)
    class DrawContext {
    public:
        struct Overlay {
            bool isActive = false;

            // Editor set's these based on text-buffer coordinates
            // where y = row, and x = column...
            // We need to transform these to screen..
            Point start;
            Point end;

            void Set(const Point &newStart, const Point &newEnd) {
                start = newStart;
                end = newEnd;
                // Swap...
                if (start.y > end.y) {
                    start = newEnd;
                    end = newStart;
                }
            }

            bool IsInside(int x, int y) const {
                if (!isActive) return false;
                if (y < start.y) return false;
                if (y > end.y) return false;

                if ((y == start.y) && (x < start.x)) return false;
                if ((y == end.y) && (x >= end.x)) return false;

                return true;
            }

            bool IsLineFullyCovered(int y) const {
                if (!isActive) return false;
                if (y < start.y) return false;
                if (y > end.y) return false;       // Verify
                if (start.x > 0) return false;

                // Not sure how to deal with end.x right now
                return true;
            }

            bool IsLinePartiallyCovered(int y) const {
                if (!isActive) return false;
                if (y < start.y) return false;
                if (y > end.y) return false;
                return true;
            }

            // The color this overlay is painted with — and its alpha IS the blend opacity. Set by the
            // view from the theme when the overlay is created: selection overlays carry the theme
            // 'selection' color, search matches carry 'search'. The backends read THIS, not the single
            // app-set fgColor, so different overlays in the same frame render with different
            // colors/roles. Defaults to opaque white so an unset overlay is conspicuous, not silent.
            ColorRGBA color;

            int attributes; // let's see...
        };
    public:
        DrawContext() = default;
        explicit DrawContext(Rect clientRect) : rect(clientRect) {
        }
        explicit DrawContext(NativeWindow window, Rect clientRect) : rect(clientRect), win(window) {
        }
        virtual ~DrawContext() = default;

        virtual void Clear() const {}
        virtual void Scroll(int nRows) const {}

        virtual void ClearLine(int y) const {}
        virtual void FillLine(int y, kTextAttributes attrib, char c) const {}
        virtual void DrawLineOverlays(int y) const {}

        // Draw a thin horizontal separator rule at the bottom edge of character row y (the boundary
        // between row y and row y+1), in the current foreground color. Intention-named on purpose
        // (§5.5 of docs/terminal-scrollback.md): a pixel backend draws a sub-cell line
        // (no row cost); a future cell/terminal backend may fall back to a glyph row or gutter mark.
        // The caller (TerminalView block markers) never depends on a perfect pixel line.
        virtual void DrawHRule(int y) const {}
        // A line under 'width' cells from (x, y), where text's underline goes, in the foreground colour - the text and its
        // background left as they are (what a Cmd/Ctrl+click would open, hitlist #92). A cell backend has none.
        virtual void DrawUnderline(int x, int y, int width) const {}

        virtual void DrawStringAt(int x, int y, const char *str) const {}
        virtual void DrawStringWithAttributesAt(int x, int y, kTextAttributes attrib, const char *str) const {}
        virtual void DrawStringWithAttributesAndColAt(int x, int y, kTextAttributes attrib, int idxColor, const char *str) const {}

        virtual void DrawStringAt(int x, int y, const std::u32string &str) const {}
        virtual void DrawStringWithAttributesAt(int x, int y, kTextAttributes attrib, const std::u32string &str) const {}

        // Pixels (the minimap, docs/usability-round.md §7): 'image' over the cells 'cellRect' (this context's coordinates),
        // stretched to fit - built at ScreenBase::CellSizeInPixels it fits one pixel to one. A backend that can't draw
        // pixels leaves it out; the view asks the screen first.
        virtual void DrawImage(const Rect &cellRect, const PixelImage &image) const {}

        // Pixel drawing (hitlist #66): in the screen's own pixels (Pixels.h), relative to this context's top left, cut at
        // its edges. A cell backend draws none of it - its PixelExtent is empty, and a view asks that first and draws
        // its character fallback instead. The colour is the call's; the fg/bg colours are left as they are.
        //
        // This context's size in the screen's pixels; empty when it draws cells only
        virtual PixelSize PixelExtent() const {
            return {};
        }
        virtual void FillRectPixels(const PixelRect &pixelRect, const ColorRGBA &colour) const {}
        // 'width' pixels wide, centred on the line from a to b
        virtual void DrawLinePixels(const PixelPoint &a, const PixelPoint &b, const ColorRGBA &colour, float width = 1.0f) const {}
        // A convex polygon (a fan from the first corner - a concave one comes out wrong); under 3 corners is nothing
        virtual void FillConvexPolygonPixels(const std::vector<PixelPoint> &corners, const ColorRGBA &colour) const {}
        // The text's cells' top left at 'topLeft', in the active font, no background
        virtual void DrawTextPixels(const PixelPoint &topLeft, const std::u32string &str, const ColorRGBA &colour) const {}
        // What DrawTextPixels covers for 'str' (a cell per character); empty when the context draws cells only
        virtual PixelSize MeasureTextPixels(const std::u32string &str) const {
            return {};
        }
        // The part 'src' of the image (its pixels) over 'dst' - zoom and pan are a src/dst pair
        virtual void DrawImagePixels(const PixelImage &image, const PixelRect &src, const PixelRect &dst, kPixelScale scaleMode) const {}
        // Text at a size of its own (the graph view, docs/graph-view.md): the active font's face, its baseline starting at
        // 'baselineStart', about 'pixelHeight' screen pixels from the line's top to its bottom - the backend draws the
        // nearest size it keeps, which MeasureSizedTextPixels reports. Steps by the face's own advance, not the grid's.
        virtual void DrawSizedTextPixels(const PixelPoint &baselineStart, const std::u32string &str, const ColorRGBA &colour,
                                         float pixelHeight) const {}
        // What DrawSizedTextPixels covers for 'str' at 'pixelHeight' - the size it really draws; empty when it draws none
        virtual PixelSize MeasureSizedTextPixels(const std::u32string &str, float pixelHeight) const {
            return {};
        }

        __inline void SetBGColor(const ColorRGBA &newBackgroundColor) {
            const_cast<DrawContext *>(this)->bgColor = newBackgroundColor;
            OnColorUpdate();
        }

        __inline void SetFGColor(const ColorRGBA &newForegroundColor) const {
            const_cast<DrawContext *>(this)->fgColor = newForegroundColor;
            OnColorUpdate();
        }

        __inline void SetColor(const ColorRGBA &newForegroundColor, const ColorRGBA &newBackgroundColor) const {
            const_cast<DrawContext *>(this)->bgColor = newBackgroundColor;
            const_cast<DrawContext *>(this)->fgColor = newForegroundColor;
            OnColorUpdate();
        }

        void ResetDrawColors() const;

        void AddOverlay(const Overlay &newOverlay) {
            overlays.push_back(newOverlay);
        }

        void ClearOverlays() {
            overlays.clear();
        }

        virtual const Rect &GetRect() const {
            return rect;
        }
    protected:
        virtual void OnColorUpdate() const {

        }
    protected:
        Rect rect = {};
        NativeWindow win = nullptr;
        // probably need a list of overlays - like highlighting search results and similar...
        std::vector<Overlay> overlays = {};
        ColorRGBA bgColor;
        ColorRGBA fgColor;
    };
}
#endif //NCWIN_DRAWCONTEXT_H
