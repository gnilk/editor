//
// ImageViewport - where an image goes in a view (docs/image-view.md §4, §8): image size, view size, zoom and the image
// pixel at the view's centre in; the part of the image shown (src, image pixels) and where it lands (dst, the view's
// screen pixels) out. Pure - the image view's zoom and pan are tested on it without a screen.
//
// Zoom is screen pixels per image pixel: 1 is 1:1 (100 %), 0 is "fit". Fit keeps the aspect ratio and never enlarges
// (a small image is centred at 1:1, not stretched). Along an axis the image is narrower than the view it is centred;
// wider, the centre is clamped so no edge comes inside the view.
//
#ifndef GEDIT_IMAGEVIEWPORT_H
#define GEDIT_IMAGEVIEWPORT_H

#include "Core/UI/Graphics/Pixels.h"

namespace gedit {

    class ImageViewport {
    public:
        static constexpr float kZoomFit = 0.0f;
        static constexpr float kMinZoom = 1.0f / 8.0f;
        static constexpr float kMaxZoom = 32.0f;

        struct Placement {
            PixelRect src;          // image pixels
            PixelRect dst;          // the view's screen pixels
            float scale = 0.0f;     // screen pixels per image pixel - what 'fit' came to
            kPixelScale scaleMode = kPixelScale::kNearest;
        };

    public:
        // Empty src/dst for an empty image or view
        static Placement Place(const PixelSize &image, const PixelSize &view, float zoom, const PixelPoint &centre);
        // The scale 'fit' comes to - at most 1
        static float FitScale(const PixelSize &image, const PixelSize &view);
        // 'steps' powers of two up (positive) or down from 'scale' (a scale between two goes to the next one), inside
        // [kMinZoom, kMaxZoom]
        static float StepZoom(float scale, int steps);
        // 'centre' as Place would clamp it at 'scale' - what panning keeps
        static PixelPoint ClampCentre(const PixelSize &image, const PixelSize &view, float scale, const PixelPoint &centre);
    };

}

#endif //GEDIT_IMAGEVIEWPORT_H
