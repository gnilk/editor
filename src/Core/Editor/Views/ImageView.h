//
// ImageView - an image document shown as the image (docs/image-view.md §4, hitlist #13): the view of the Image view mode,
// a sibling of HexView. Reads the document's ImageBuffer, places it with ImageViewport (fit, for now - zoom and pan are
// phase 2) over a checkerboard so transparency shows, and draws it with DrawContext::DrawImagePixels. Where the draw
// context draws no pixels (the ANSI backend) it says what the image is instead.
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

    public:
        ImageView() = default;
        explicit ImageView(const Rect &viewArea) : ViewBase(viewArea) {
        }
        virtual ~ImageView() = default;

        void InitView() override;
        void ReInitView() override;

        void SetDocument(Document::Ref newDocument);

        const std::u32string &GetStatusBarAbbreviation() override {
            static std::u32string abbr = U"IMG";
            return abbr;
        }
        std::pair<std::u32string, std::u32string> GetStatusBarInfo() override;

        // "PNG 512x384 · 34 KB" - what the status line and the cell fallback say about the image
        static std::u32string Describe(const ImageBuffer &imageBuffer);
        // A checkerboard of 'width' x 'height' squares, the first light - one pixel a square, drawn stretched
        static void BuildChecker(PixelImage &checker, int width, int height, const ColorRGBA &light, const ColorRGBA &dark);

    protected:
        void OnActivate(bool isActivated) override;
        void DrawViewContents() override;

    private:
        ImageBuffer::Ref ImageBufferOf() const;
        void DrawPixels(const DrawContext &dc, const ImageBuffer &imageBuffer);
        void DrawCells(const DrawContext &dc, const std::vector<std::u32string> &lines);

    private:
        Document::Ref document;
        float zoom = ImageViewport::kZoomFit;
        PixelPoint centre = {};
        float lastScale = 0.0f;         // what the last draw came to - for the status line
        PixelImage checker;
    };
}

#endif //GEDIT_IMAGEVIEW_H
