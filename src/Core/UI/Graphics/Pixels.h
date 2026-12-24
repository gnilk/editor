//
// Pixels - the units of DrawContext's pixel drawing (hitlist #66): the SCREEN's pixels (2 per logical pixel on a Retina
// display), floats, relative to the draw context's top left. A cell backend draws none of it (DrawContext::PixelExtent
// is empty there). Plain data and the bits of geometry the backends share - tested without a screen.
//
#ifndef GEDIT_PIXELS_H
#define GEDIT_PIXELS_H

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <vector>

namespace gedit {

    struct PixelPoint {
        float x = 0.0f;
        float y = 0.0f;
    };

    struct PixelSize {
        float width = 0.0f;
        float height = 0.0f;

        bool IsEmpty() const {
            return (width <= 0.0f) || (height <= 0.0f);
        }
    };

    struct PixelRect {
        float x = 0.0f;
        float y = 0.0f;
        float width = 0.0f;
        float height = 0.0f;

        bool IsEmpty() const {
            return (width <= 0.0f) || (height <= 0.0f);
        }
        float Right() const {
            return x + width;
        }
        float Bottom() const {
            return y + height;
        }
        // What both cover; empty (at this one's top left) when they don't meet
        PixelRect Intersect(const PixelRect &other) const {
            auto left = std::max(x, other.x);
            auto top = std::max(y, other.y);
            auto right = std::min(Right(), other.Right());
            auto bottom = std::min(Bottom(), other.Bottom());
            if ((right <= left) || (bottom <= top)) {
                return {x, y, 0.0f, 0.0f};
            }
            return {left, top, right - left, bottom - top};
        }
    };

    // How an image is resampled when it isn't drawn 1:1. The view picks: nearest zoomed in (pixel art stays crisp),
    // linear zoomed out
    enum class kPixelScale {
        kNearest,
        kLinear,
    };

    // The triangles of a convex polygon of 'count' corners, as a fan from the first: (0,1,2) (0,2,3) ... - empty under 3
    inline std::vector<int> ConvexFanIndices(size_t count) {
        std::vector<int> indices;
        if (count < 3) {
            return indices;
        }
        indices.reserve((count - 2) * 3);
        for (size_t i = 1; (i + 1) < count; i++) {
            indices.push_back(0);
            indices.push_back((int)i);
            indices.push_back((int)(i + 1));
        }
        return indices;
    }

    // A line 'width' wide from a to b as a quad - a's two corners, then b's (a fan of it is the line). All four at a
    // when a and b are the same point: nothing to draw
    inline std::array<PixelPoint, 4> LineQuad(const PixelPoint &a, const PixelPoint &b, float width) {
        auto dx = b.x - a.x;
        auto dy = b.y - a.y;
        auto length = std::sqrt(dx * dx + dy * dy);
        if (length <= 0.0f) {
            return {a, a, a, a};
        }
        // Half the width along the normal
        auto nx = -dy / length * width * 0.5f;
        auto ny = dx / length * width * 0.5f;
        return {PixelPoint{a.x + nx, a.y + ny}, PixelPoint{a.x - nx, a.y - ny},
                PixelPoint{b.x - nx, b.y - ny}, PixelPoint{b.x + nx, b.y + ny}};
    }

}

#endif //GEDIT_PIXELS_H
