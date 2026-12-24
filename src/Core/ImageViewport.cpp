//
// ImageViewport - the image view's zoom / pan maths
//
#include <algorithm>
#include <cmath>

#include "ImageViewport.h"

using namespace gedit;

namespace {
    struct Axis {
        float srcStart = 0.0f;
        float srcLength = 0.0f;
        float dstStart = 0.0f;
        float dstLength = 0.0f;
    };

    // The centre along one axis: in [visible / 2, image - visible / 2]; the middle when the image is all visible
    float ClampAxis(float image, float visible, float centre) {
        if (visible >= image) {
            return image / 2.0f;
        }
        return std::clamp(centre, visible / 2.0f, image - visible / 2.0f);
    }

    Axis PlaceAxis(float image, float view, float scale, float centre) {
        Axis axis;
        auto visible = view / scale;
        if (visible >= image) {
            // All of it, centred - on a whole pixel, so a 1:1 image isn't resampled
            axis.srcLength = image;
            axis.dstLength = image * scale;
            axis.dstStart = std::floor((view - axis.dstLength) / 2.0f);
            return axis;
        }
        auto clamped = ClampAxis(image, visible, centre);
        axis.srcStart = clamped - visible / 2.0f;
        axis.srcLength = visible;
        axis.dstLength = view;
        return axis;
    }
}

ImageViewport::Placement ImageViewport::Place(const PixelSize &image, const PixelSize &view, float zoom, const PixelPoint &centre) {
    Placement placement;
    if (image.IsEmpty() || view.IsEmpty()) {
        return placement;
    }
    placement.scale = (zoom <= kZoomFit) ? FitScale(image, view) : std::clamp(zoom, kMinZoom, kMaxZoom);
    auto x = PlaceAxis(image.width, view.width, placement.scale, centre.x);
    auto y = PlaceAxis(image.height, view.height, placement.scale, centre.y);
    placement.src = {x.srcStart, y.srcStart, x.srcLength, y.srcLength};
    placement.dst = {x.dstStart, y.dstStart, x.dstLength, y.dstLength};
    placement.scaleMode = (placement.scale >= 1.0f) ? kPixelScale::kNearest : kPixelScale::kLinear;
    return placement;
}

float ImageViewport::FitScale(const PixelSize &image, const PixelSize &view) {
    if (image.IsEmpty() || view.IsEmpty()) {
        return 1.0f;
    }
    return std::min({1.0f, view.width / image.width, view.height / image.height});
}

float ImageViewport::StepZoom(float scale, int steps) {
    if (steps == 0) {
        return std::clamp(scale, kMinZoom, kMaxZoom);
    }
    auto exponent = std::log2(std::max(scale, kMinZoom));
    // From between two powers, the first step lands on the next one in that direction
    auto next = (steps > 0) ? std::floor(exponent + 1e-4f) + (float)steps : std::ceil(exponent - 1e-4f) + (float)steps;
    return std::clamp(std::exp2(next), kMinZoom, kMaxZoom);
}

PixelPoint ImageViewport::ClampCentre(const PixelSize &image, const PixelSize &view, float scale, const PixelPoint &centre) {
    if (image.IsEmpty() || view.IsEmpty() || (scale <= 0.0f)) {
        return centre;
    }
    return {ClampAxis(image.width, view.width / scale, centre.x), ClampAxis(image.height, view.height / scale, centre.y)};
}
