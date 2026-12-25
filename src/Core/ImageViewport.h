//
// ImageViewport - where an image goes in a view (docs/image-view.md §4, §8): image size, view size, zoom and the image
// pixel at the view's centre in; the part of the image shown (src, image pixels) and where it lands (dst, the view's
// screen pixels) out. Pure - the image view's zoom and pan are tested on it without a screen.
//
// Zoom is screen pixels per image pixel: 1 is 1:1 (100 %), 0 is "fit" - what a file opens at - and -1 "fit the view"
// (the F key). Both keep the aspect ratio; fit never enlarges (a small image opens centred at 1:1, not stretched), fit
// the view does - the longer side fills the view, up to kMaxZoom. Along an axis the image is narrower than the view it is centred;
// wider, the centre is clamped so no edge comes inside the view.
//
#ifndef GEDIT_IMAGEVIEWPORT_H
#define GEDIT_IMAGEVIEWPORT_H

#include "Core/UI/Graphics/Pixels.h"

namespace gedit {

    class ImageViewport {
    public:
        static constexpr float kZoomFit = 0.0f;
        static constexpr float kZoomFitView = -1.0f;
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
        // Either fit: the scale follows the view
        static bool IsFit(float zoom) {
            return zoom <= kZoomFit;
        }
        // The scale 'fit' comes to - at most 1; with 'isEnlarging' (fit the view) up to kMaxZoom
        static float FitScale(const PixelSize &image, const PixelSize &view, bool isEnlarging = false);
        // 'steps' powers of two up (positive) or down from 'scale' (a scale between two goes to the next one), inside
        // [kMinZoom, kMaxZoom]
        static float StepZoom(float scale, int steps);
        // 'centre' as Place would clamp it at 'scale' - what panning keeps
        static PixelPoint ClampCentre(const PixelSize &image, const PixelSize &view, float scale, const PixelPoint &centre);
        // The scale 'zoom' comes to in 'view' - fit resolved, an explicit one inside [kMinZoom, kMaxZoom]
        static float ScaleOf(const PixelSize &image, const PixelSize &view, float zoom);
        // The image pixel under 'viewPoint' (the view's screen pixels); past the image's edge outside it
        static PixelPoint ImagePointAt(const Placement &placement, const PixelPoint &viewPoint);
        // The centre at 'newZoom' that keeps the image pixel under 'anchor' (the view's screen pixels) where it is -
        // the wheel and a pinch zoom around the pointer, the keys around the view's centre. Clamped.
        static PixelPoint ZoomAround(const PixelSize &image, const PixelSize &view, float zoom, const PixelPoint &centre,
                                     float newZoom, const PixelPoint &anchor);
        // The centre moved by 'screenDelta' (screen pixels, positive: towards the image's right / bottom), from where
        // Place shows it - so a centre that was past an edge moves at once. Clamped.
        static PixelPoint Pan(const PixelSize &image, const PixelSize &view, float zoom, const PixelPoint &centre,
                              const PixelPoint &screenDelta);
    };

}

#endif //GEDIT_IMAGEVIEWPORT_H
