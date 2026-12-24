//
// TextureCache - a backend's textures of the PixelImages it draws (hitlist #66, image-view §3): one per image, kept
// between frames, uploaded again only when the image's revision changes. One cache per renderer, so the minimap and an
// image view don't evict each other, and a draw context made again on a relayout doesn't upload again.
//
// Keyed by PixelImage::Id - never the image's address, which a new image can get after the old one is freed (it then
// showed the old pixels). Nothing tells the cache an image is gone: an entry goes when the textures are over the byte
// budget (least recently drawn first) or when it hasn't been drawn for 'maxIdleMs' (Trim, once a frame).
//
// The backend is the three callbacks; 'Handle' is its texture (SDL_Texture *), the default-constructed one a failure.
// Time is passed in, so the rules are tested without a clock or a screen.
//
#ifndef GEDIT_TEXTURECACHE_H
#define GEDIT_TEXTURECACHE_H

#include <cstddef>
#include <cstdint>
#include <functional>
#include <unordered_map>

#include "Core/UI/Graphics/PixelImage.h"

namespace gedit {

    template<typename Handle>
    class TextureCache {
    public:
        struct Backend {
            // A texture of width x height; Handle{} when it can't be made
            std::function<Handle(int width, int height)> create;
            // The image's pixels into the texture (same size)
            std::function<void(Handle texture, const PixelImage &image)> upload;
            std::function<void(Handle texture)> destroy;
        };

    public:
        TextureCache(Backend useBackend, size_t useByteBudget, uint64_t useMaxIdleMs) :
            backend(std::move(useBackend)),
            byteBudget(useByteBudget),
            maxIdleMs(useMaxIdleMs) {
        }
        ~TextureCache() {
            Clear();
        }
        TextureCache(const TextureCache &) = delete;
        TextureCache &operator=(const TextureCache &) = delete;

        // The image's texture, made or uploaded when it is new to the cache or changed; Handle{} for an empty image or
        // when the backend can't make one. Over the budget, the least recently drawn others go
        Handle Get(const PixelImage &image, uint64_t nowMs) {
            if (image.IsEmpty()) {
                return Handle{};
            }
            auto it = entries.find(image.Id());
            if ((it != entries.end()) && ((it->second.width != image.Width()) || (it->second.height != image.Height()))) {
                Remove(it);
                it = entries.end();
            }
            if (it == entries.end()) {
                auto texture = backend.create(image.Width(), image.Height());
                if (texture == Handle{}) {
                    return Handle{};
                }
                Entry entry;
                entry.texture = texture;
                entry.width = image.Width();
                entry.height = image.Height();
                entry.revision = image.Revision();
                entry.bytes = (size_t)image.Width() * (size_t)image.Height() * PixelImage::kBytesPerPixel;
                backend.upload(texture, image);
                bytes += entry.bytes;
                it = entries.emplace(image.Id(), entry).first;
            } else if (it->second.revision != image.Revision()) {
                backend.upload(it->second.texture, image);
                it->second.revision = image.Revision();
            }
            it->second.lastUsedMs = nowMs;
            EvictOverBudget(image.Id());
            return it->second.texture;
        }

        // The entries not drawn for 'maxIdleMs'
        void Trim(uint64_t nowMs) {
            for (auto it = entries.begin(); it != entries.end();) {
                if ((nowMs - it->second.lastUsedMs) > maxIdleMs) {
                    it = Remove(it);
                } else {
                    ++it;
                }
            }
        }

        // Every texture - before the renderer goes
        void Clear() {
            for (auto &[id, entry] : entries) {
                backend.destroy(entry.texture);
            }
            entries.clear();
            bytes = 0;
        }

        size_t Count() const {
            return entries.size();
        }
        size_t Bytes() const {
            return bytes;
        }
        bool Contains(const PixelImage &image) const {
            return entries.contains(image.Id());
        }

    private:
        struct Entry {
            Handle texture = {};
            int width = 0;
            int height = 0;
            uint64_t revision = 0;
            size_t bytes = 0;
            uint64_t lastUsedMs = 0;
        };
        using Entries = std::unordered_map<uint64_t, Entry>;

        // The least recently drawn first, never 'keepId' (the one just asked for - alone over the budget, it stays)
        void EvictOverBudget(uint64_t keepId) {
            while (bytes > byteBudget) {
                auto oldest = entries.end();
                for (auto it = entries.begin(); it != entries.end(); ++it) {
                    if (it->first == keepId) {
                        continue;
                    }
                    if ((oldest == entries.end()) || (it->second.lastUsedMs < oldest->second.lastUsedMs)) {
                        oldest = it;
                    }
                }
                if (oldest == entries.end()) {
                    return;
                }
                Remove(oldest);
            }
        }

        typename Entries::iterator Remove(typename Entries::iterator it) {
            backend.destroy(it->second.texture);
            bytes -= it->second.bytes;
            return entries.erase(it);
        }

    private:
        Backend backend;
        size_t byteBudget = 0;
        uint64_t maxIdleMs = 0;
        Entries entries;
        size_t bytes = 0;
    };

}

#endif //GEDIT_TEXTURECACHE_H
