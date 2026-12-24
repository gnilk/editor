//
// Pixel drawing's plain parts (hitlist #66): PixelImage's id, the texture cache's rules (over a fake backend), the
// geometry the backend shares (fan, line quad, rect intersect)
//
#include <testinterface.h>

#include <cmath>
#include <map>
#include <new>
#include <vector>

#include "Core/UI/Graphics/PixelImage.h"
#include "Core/UI/Graphics/Pixels.h"
#include "Core/UI/Graphics/TextureCache.h"

using namespace gedit;

extern "C" {
    DLL_EXPORT int test_pixels(ITesting *t);
    DLL_EXPORT int test_pixels_imageid(ITesting *t);
    DLL_EXPORT int test_pixels_cacheupload(ITesting *t);
    DLL_EXPORT int test_pixels_cachenewaddress(ITesting *t);
    DLL_EXPORT int test_pixels_cacheresize(ITesting *t);
    DLL_EXPORT int test_pixels_cachebudget(ITesting *t);
    DLL_EXPORT int test_pixels_cacheidle(ITesting *t);
    DLL_EXPORT int test_pixels_cacheclear(ITesting *t);
    DLL_EXPORT int test_pixels_cachefail(ITesting *t);
    DLL_EXPORT int test_pixels_fan(ITesting *t);
    DLL_EXPORT int test_pixels_linequad(ITesting *t);
    DLL_EXPORT int test_pixels_intersect(ITesting *t);
}

namespace {
    // A backend of numbered textures: what was made, uploaded and destroyed
    struct FakeBackend {
        int nextHandle = 1;
        int creates = 0;
        int uploads = 0;
        std::map<int, bool> isLive;     // handle -> not destroyed yet
        bool isFailing = false;

        TextureCache<int>::Backend Make() {
            TextureCache<int>::Backend backend;
            backend.create = [this](int, int) -> int {
                if (isFailing) {
                    return 0;
                }
                creates++;
                auto handle = nextHandle++;
                isLive[handle] = true;
                return handle;
            };
            backend.upload = [this](int, const PixelImage &) {
                uploads++;
            };
            backend.destroy = [this](int handle) {
                isLive[handle] = false;
            };
            return backend;
        }
        int Live() const {
            int count = 0;
            for (auto &[handle, live] : isLive) {
                count += live ? 1 : 0;
            }
            return count;
        }
    };

    PixelImage::Ref ImageOf(int width, int height) {
        auto image = PixelImage::Create();
        image->Reset(width, height, ColorRGBA());
        return image;
    }

    constexpr size_t kLargeBudget = 1024 * 1024;
    constexpr uint64_t kIdleMs = 1000;

    bool IsNear(float a, float b) {
        return std::fabs(a - b) < 0.001f;
    }
}

DLL_EXPORT int test_pixels(ITesting *t) {
    return kTR_Pass;
}

// Every image its own id; a copy is another image
DLL_EXPORT int test_pixels_imageid(ITesting *t) {
    PixelImage a;
    PixelImage b;
    TR_ASSERT(t, a.Id() != b.Id());
    a.Reset(2, 2, ColorRGBA());
    PixelImage c(a);
    TR_ASSERT(t, c.Id() != a.Id());
    TR_ASSERT(t, (c.Width() == 2) && (c.Revision() == a.Revision()));
    auto bId = b.Id();
    b = a;
    TR_ASSERT(t, (b.Id() != bId) && (b.Id() != a.Id()));
    return kTR_Pass;
}

// Made once, uploaded once a revision - drawing the same unchanged image again costs nothing
DLL_EXPORT int test_pixels_cacheupload(ITesting *t) {
    FakeBackend fake;
    TextureCache<int> cache(fake.Make(), kLargeBudget, kIdleMs);
    auto image = ImageOf(4, 4);
    auto first = cache.Get(*image, 0);
    TR_ASSERT(t, first != 0);
    TR_ASSERT(t, cache.Get(*image, 1) == first);
    TR_ASSERT(t, (fake.creates == 1) && (fake.uploads == 1));
    image->Touch();
    TR_ASSERT(t, cache.Get(*image, 2) == first);
    TR_ASSERT(t, (fake.creates == 1) && (fake.uploads == 2));
    return kTR_Pass;
}

// The bug the id cures: a new image where a freed one was, with the same revision, still gets its own pixels uploaded
DLL_EXPORT int test_pixels_cachenewaddress(ITesting *t) {
    FakeBackend fake;
    TextureCache<int> cache(fake.Make(), kLargeBudget, kIdleMs);
    alignas(PixelImage) unsigned char storage[sizeof(PixelImage)];
    auto first = new (storage) PixelImage();
    first->Reset(4, 4, ColorRGBA());
    cache.Get(*first, 0);
    first->~PixelImage();
    auto second = new (storage) PixelImage();       // the same address, the same revision (1)
    second->Reset(4, 4, ColorRGBA());
    TR_ASSERT(t, !cache.Contains(*second));
    cache.Get(*second, 1);
    TR_ASSERT(t, fake.uploads == 2);
    second->~PixelImage();
    return kTR_Pass;
}

// A new size is a new texture; the old one is destroyed
DLL_EXPORT int test_pixels_cacheresize(ITesting *t) {
    FakeBackend fake;
    TextureCache<int> cache(fake.Make(), kLargeBudget, kIdleMs);
    auto image = ImageOf(4, 4);
    auto first = cache.Get(*image, 0);
    image->Reset(8, 4, ColorRGBA());
    auto second = cache.Get(*image, 1);
    TR_ASSERT(t, second != first);
    TR_ASSERT(t, !fake.isLive[first]);
    TR_ASSERT(t, (cache.Count() == 1) && (cache.Bytes() == 8 * 4 * PixelImage::kBytesPerPixel));
    return kTR_Pass;
}

// Over the budget the least recently drawn go - never the one just asked for, even when it alone is over
DLL_EXPORT int test_pixels_cachebudget(ITesting *t) {
    FakeBackend fake;
    size_t oneImage = 4 * 4 * PixelImage::kBytesPerPixel;
    TextureCache<int> cache(fake.Make(), oneImage * 2, kIdleMs);
    auto a = ImageOf(4, 4);
    auto b = ImageOf(4, 4);
    auto c = ImageOf(4, 4);
    cache.Get(*a, 0);
    cache.Get(*b, 1);
    cache.Get(*a, 2);           // a drawn after b
    cache.Get(*c, 3);
    TR_ASSERT(t, cache.Count() == 2);
    TR_ASSERT(t, cache.Contains(*a) && cache.Contains(*c) && !cache.Contains(*b));
    TR_ASSERT(t, cache.Bytes() <= oneImage * 2);

    auto huge = ImageOf(16, 16);
    TR_ASSERT(t, cache.Get(*huge, 4) != 0);
    TR_ASSERT(t, (cache.Count() == 1) && cache.Contains(*huge));
    TR_ASSERT(t, fake.Live() == 1);
    return kTR_Pass;
}

// Trim drops what wasn't drawn for the idle time, keeps what was
DLL_EXPORT int test_pixels_cacheidle(ITesting *t) {
    FakeBackend fake;
    TextureCache<int> cache(fake.Make(), kLargeBudget, kIdleMs);
    auto a = ImageOf(2, 2);
    auto b = ImageOf(2, 2);
    cache.Get(*a, 0);
    cache.Get(*b, 900);
    cache.Trim(kIdleMs);
    TR_ASSERT(t, cache.Count() == 2);
    cache.Trim(kIdleMs + 1);
    TR_ASSERT(t, !cache.Contains(*a) && cache.Contains(*b));
    TR_ASSERT(t, fake.Live() == 1);
    return kTR_Pass;
}

// Clear (and the destructor) destroy every texture
DLL_EXPORT int test_pixels_cacheclear(ITesting *t) {
    FakeBackend fake;
    {
        TextureCache<int> cache(fake.Make(), kLargeBudget, kIdleMs);
        auto a = ImageOf(2, 2);
        auto b = ImageOf(2, 2);
        cache.Get(*a, 0);
        cache.Get(*b, 0);
        cache.Clear();
        TR_ASSERT(t, (cache.Count() == 0) && (cache.Bytes() == 0) && (fake.Live() == 0));
        cache.Get(*a, 1);
        TR_ASSERT(t, fake.Live() == 1);
    }
    TR_ASSERT(t, fake.Live() == 0);
    return kTR_Pass;
}

// An empty image or a backend that can't make a texture: nothing, and nothing kept
DLL_EXPORT int test_pixels_cachefail(ITesting *t) {
    FakeBackend fake;
    TextureCache<int> cache(fake.Make(), kLargeBudget, kIdleMs);
    PixelImage empty;
    TR_ASSERT(t, cache.Get(empty, 0) == 0);
    fake.isFailing = true;
    auto image = ImageOf(2, 2);
    TR_ASSERT(t, cache.Get(*image, 0) == 0);
    TR_ASSERT(t, (cache.Count() == 0) && (cache.Bytes() == 0));
    return kTR_Pass;
}

// A fan from the first corner: n - 2 triangles, each starting at 0, neighbours after
DLL_EXPORT int test_pixels_fan(ITesting *t) {
    TR_ASSERT(t, ConvexFanIndices(0).empty() && ConvexFanIndices(2).empty());
    TR_ASSERT(t, (ConvexFanIndices(3) == std::vector<int>{0, 1, 2}));
    auto pentagon = ConvexFanIndices(5);
    TR_ASSERT(t, (pentagon == std::vector<int>{0, 1, 2, 0, 2, 3, 0, 3, 4}));
    return kTR_Pass;
}

// The quad is 'width' across, centred on the line, its ends at a and b; a point is nothing
DLL_EXPORT int test_pixels_linequad(ITesting *t) {
    auto quad = LineQuad({0, 0}, {10, 0}, 2);
    TR_ASSERT(t, IsNear(quad[0].x, 0) && IsNear(std::fabs(quad[0].y), 1));
    TR_ASSERT(t, IsNear(quad[1].x, 0) && IsNear(quad[1].y, -quad[0].y));
    TR_ASSERT(t, IsNear(quad[2].x, 10) && IsNear(quad[3].x, 10));
    TR_ASSERT(t, IsNear(std::fabs(quad[2].y - quad[3].y), 2));

    auto diagonal = LineQuad({0, 0}, {3, 4}, 1);
    auto acrossX = diagonal[0].x - diagonal[1].x;
    auto acrossY = diagonal[0].y - diagonal[1].y;
    TR_ASSERT(t, IsNear(std::sqrt(acrossX * acrossX + acrossY * acrossY), 1));
    TR_ASSERT(t, IsNear(acrossX * 3 + acrossY * 4, 0));         // across is at right angles to the line

    auto point = LineQuad({5, 5}, {5, 5}, 3);
    for (auto &corner : point) {
        TR_ASSERT(t, IsNear(corner.x, 5) && IsNear(corner.y, 5));
    }
    return kTR_Pass;
}

DLL_EXPORT int test_pixels_intersect(ITesting *t) {
    PixelRect view = {0, 0, 100, 50};
    auto inside = view.Intersect({10, 10, 20, 20});
    TR_ASSERT(t, IsNear(inside.x, 10) && IsNear(inside.width, 20));
    auto overEdge = view.Intersect({90, 40, 20, 20});
    TR_ASSERT(t, IsNear(overEdge.x, 90) && IsNear(overEdge.width, 10) && IsNear(overEdge.height, 10));
    TR_ASSERT(t, view.Intersect({200, 0, 10, 10}).IsEmpty());
    TR_ASSERT(t, (PixelSize{0, 5}).IsEmpty() && !(PixelSize{1, 1}).IsEmpty());
    return kTR_Pass;
}
