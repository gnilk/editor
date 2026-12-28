//
// GraphView - an SVG document drawn (docs/graph-view.md, hitlist #72): the view of the Graph view mode, a sibling of
// ImageView. The document's buffer is text (the SVG's XML - Text mode edits it); this view parses it into an
// SvgDocument when the buffer's revision changes and draws the shapes with DrawContext's pixel calls - lines, convex
// polygons and text at a size of its own - so text stays sharp at any zoom. Zoom and pan are ImageView's
// (ImageViewport, the image view's keymap, the wheel, a pinch, a drag); 100 % is a point of the drawing per logical
// pixel. Where the draw context draws no pixels (the ANSI backend) it says what the drawing is instead.
//
// A graph the tools write (the root group's class 'goatedit-graph') says so on the status line; any other SVG draws as
// far as the part of SVG SvgDocument reads goes, and the status line counts what it left out.
//
#ifndef GEDIT_GRAPHVIEW_H
#define GEDIT_GRAPHVIEW_H

#include <string>
#include <vector>

#include "Core/Document.h"
#include "Core/ImageViewport.h"
#include "Core/UI/Graphics/Svg/SvgDocument.h"
#include "Core/UI/Views/ViewBase.h"

namespace gedit {

    class GraphView : public ViewBase {
    public:
        // Text smaller than this many screen pixels isn't drawn - it would be a smudge
        static constexpr float kMinTextPixels = 5.0f;
        // A key's pan step, of the view's extent along that axis; a big one (Shift, PgUp / PgDn)
        static constexpr float kPanStep = 0.1f;
        static constexpr float kBigPanStep = 0.8f;
        // A wheel notch pans this many cells and zooms by this factor (with Alt) - as the image view
        static constexpr float kWheelPanCells = 3.0f;
        static constexpr float kWheelZoomFactor = 1.41421356f;

        // Where the drawing is on the screen: a point of the drawing (document units) to the view's screen pixels
        struct Mapping {
            ImageViewport::Placement placement;
            float density = 1.0f;       // screen pixels per document unit at 100 %

            PixelPoint ToScreen(const PixelPoint &point) const {
                return {placement.dst.x + (point.x * density - placement.src.x) * placement.scale,
                        placement.dst.y + (point.y * density - placement.src.y) * placement.scale};
            }
            float ToScreenLength(float length) const {
                return length * density * placement.scale;
            }
            PixelRect ToScreen(const PixelRect &rect) const {
                auto topLeft = ToScreen(PixelPoint{rect.x, rect.y});
                return {topLeft.x, topLeft.y, ToScreenLength(rect.width), ToScreenLength(rect.height)};
            }
        };

    public:
        GraphView() = default;
        explicit GraphView(const Rect &viewArea) : ViewBase(viewArea) {
        }
        virtual ~GraphView() = default;

        void InitView() override;
        void ReInitView() override;

        void SetDocument(Document::Ref newDocument);
        // The zoom (ImageViewport's: 0 is fit) and the point at the view's centre - the document's, as last left
        float Zoom() const {
            return zoom;
        }
        const PixelPoint &Centre() const {
            return centre;
        }

        const std::u32string &GetStatusBarAbbreviation() override {
            static std::u32string abbr = U"GRF";
            return abbr;
        }
        std::pair<std::u32string, std::u32string> GetStatusBarInfo() override;

        bool OnAction(const EditorAction &kpAction) override;
        bool OnMouseEvent(const MouseEvent &mouseEvent) override;
        void OnMouseDrag(const MouseEvent &mouseEvent) override;
        bool KeepsDragAfterPress(const MouseEvent &press) override {
            return press.button == MouseEvent::kButtonLeft;
        }
        bool IsSubCellDrag() const override {
            return true;
        }

        // The drawing of the document's text: parsed again only when the buffer changed; null (and Problem() says why)
        // when there is no text buffer or it isn't SVG
        SvgDocument::Ref Drawing();
        // Why there is no drawing; empty when there is one
        const std::string &Problem() const {
            return problem;
        }
        // "graph · 19 types", "SVG · 3 elements not drawn" - what the status line and the cell fallback say
        static std::u32string Describe(const SvgDocument &drawing);
        // The height to draw a text at so it fits 'available' pixels: 'height', or less when the text measured at it
        // ('measured' pixels wide) is wider - a cell's text drawn in another face than the one the layout measured
        static float FitTextHeight(float height, float measured, float available);
        // The dashes of 'pattern' (on, off, ... in screen pixels) along a - b, starting 'phase' into the pattern; the
        // phase at b is returned, so a run's dashes carry on round a corner
        static float DashSegment(const PixelPoint &a, const PixelPoint &b, const std::vector<float> &pattern, float phase,
                                 std::vector<std::pair<PixelPoint, PixelPoint>> &out);

    protected:
        void OnActivate(bool isActivated) override;
        void DrawViewContents() override;

    private:
        struct Extents {
            PixelSize drawing;          // the drawing's size at 100 %, screen pixels
            PixelSize view;
            bool IsEmpty() const {
                return drawing.IsEmpty() || view.IsEmpty();
            }
        };

    private:
        bool OnZoomAction(kAction action);
        bool OnPanAction(const EditorAction &kpAction);
        void OnWheel(const MouseEvent &mouseEvent);
        void ZoomTo(float newZoom, const PixelPoint &anchor);
        void PanBy(const PixelPoint &screenDelta);
        void StorePlace();
        Extents CurrentExtents();
        float Density() const;
        PixelPoint PointerInView(const MouseEvent &mouseEvent);
        static std::string BufferText(TextBuffer &textBuffer);
        void DrawShapes(const DrawContext &dc, const SvgDocument &drawing, const Mapping &mapping);
        void DrawArea(const DrawContext &dc, const SvgDocument::Shape &shape, const Mapping &mapping);
        void DrawRuns(const DrawContext &dc, const SvgDocument::Shape &shape, const Mapping &mapping, bool isClosed);
        void DrawTextShape(const DrawContext &dc, const SvgDocument::Shape &shape, const Mapping &mapping);
        void DrawCells(const DrawContext &dc, const std::vector<std::u32string> &lines);

    private:
        Document::Ref document;
        SvgDocument::Ref drawing;
        TextBuffer *parsedBuffer = nullptr;     // what 'drawing' was parsed from, at 'parsedRevision'
        uint64_t parsedRevision = 0;
        std::string problem;
        float zoom = ImageViewport::kZoomFit;
        PixelPoint centre = {};
        PixelPoint dragFrom = {};
    };
}

#endif //GEDIT_GRAPHVIEW_H
