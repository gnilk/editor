//
// ImageView - an image document shown as the image (docs/image-view.md §4, hitlist #13): the view of the Image view mode,
// a sibling of HexView. Reads the document's ImageBuffer, places it with ImageViewport over a checkerboard so
// transparency shows, and draws it with DrawContext::DrawImagePixels. Where the draw context draws no pixels (the ANSI
// backend) it says what the image is instead.
//
// Zoom and pan (phase 2): the keys (imageview_keymap - the Navigate* actions pan, ImageZoom* zoom around the view's
// centre), the wheel / two fingers pan, Alt+wheel and a pinch zoom around the pointer, a left drag pans. The keys step
// in powers of two; the wheel and a pinch are smooth.
//
#ifndef GEDIT_IMAGEVIEW_H
#define GEDIT_IMAGEVIEW_H

#include <string>
#include <vector>

#include "Core/Document.h"
#include "Core/ImageBuffer.h"
#include "Core/ImageViewport.h"
#include "Core/UI/Graphics/PixelImage.h"
#include "Core/UI/Views/ViewBase.h"

namespace gedit {

    class ImageView : public ViewBase {
    public:
        // A checkerboard square, in screen pixels
        static constexpr int kCheckerSize = 16;
        // A key's pan step, of the view's extent along that axis; a big one (Shift, PgUp / PgDn)
        static constexpr float kPanStep = 0.1f;
        static constexpr float kBigPanStep = 0.8f;
        // A wheel notch pans this many cells (as the text scrolls lines) and zooms by this factor (with Alt)
        static constexpr float kWheelPanCells = 3.0f;
        static constexpr float kWheelZoomFactor = 1.41421356f;

    public:
        ImageView() = default;
        explicit ImageView(const Rect &viewArea) : ViewBase(viewArea) {
        }
        virtual ~ImageView() = default;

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
            static std::u32string abbr = U"IMG";
            return abbr;
        }
        std::pair<std::u32string, std::u32string> GetStatusBarInfo() override;

        // "PNG 512x384 · 34 KB" - what the status line and the cell fallback say about the image
        static std::u32string Describe(const ImageBuffer &imageBuffer);
        // A checkerboard of 'width' x 'height' squares, the first light - one pixel a square, drawn stretched
        static void BuildChecker(PixelImage &checker, int width, int height, const ColorRGBA &light, const ColorRGBA &dark);

        bool OnAction(const EditorAction &kpAction) override;
        bool OnMouseEvent(const MouseEvent &mouseEvent) override;
        void OnMouseDrag(const MouseEvent &mouseEvent) override;
        bool KeepsDragAfterPress(const MouseEvent &press) override {
            return press.button == MouseEvent::kButtonLeft;
        }
        // A drag moves the image with the pointer - every pixel of it, not one per cell
        bool IsSubCellDrag() const override {
            return true;
        }

    protected:
        void OnActivate(bool isActivated) override;
        std::string KeymapName() const override;
        void DrawViewContents() override;

    private:
        // The image's size and the view's, in screen pixels - empty when there is nothing to zoom (no decoded image, or
        // a screen that draws no pixels)
        struct Extents {
            PixelSize image;
            PixelSize view;
            bool IsEmpty() const {
                return image.IsEmpty() || view.IsEmpty();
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
        PixelPoint PointerInView(const MouseEvent &mouseEvent);
        PixelPoint ViewCentre(const Extents &extents) const;
        ImageBuffer::Ref ImageBufferOf() const;
        void DrawPixels(const DrawContext &dc, const ImageBuffer &imageBuffer);
        void DrawCells(const DrawContext &dc, const std::vector<std::u32string> &lines);

    private:
        Document::Ref document;
        float zoom = ImageViewport::kZoomFit;
        PixelPoint centre = {};
        PixelPoint dragFrom = {};       // the pointer at the last drag step, view pixels
        PixelImage checker;
    };
}

#endif //GEDIT_IMAGEVIEW_H
