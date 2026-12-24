//
// The renderer's textures of the PixelImages it draws (TextureCache, hitlist #66) - owned by SDLScreen, one per
// renderer, shared by every window's draw context. Cleared before the renderer goes.
//
#ifndef GEDIT_SDL3_SDLTEXTURECACHE_H
#define GEDIT_SDL3_SDLTEXTURECACHE_H

#include <cstdint>
#include <memory>

#include <SDL3/SDL.h>

#include "Core/UI/Graphics/TextureCache.h"

namespace gedit::SDL3 {

    using SDLTextureCache = TextureCache<SDL_Texture *>;

    // The cache over 'renderer', its budget and idle time from the config (sdl.image_cache_mb, sdl.image_cache_idle_s)
    std::unique_ptr<SDLTextureCache> CreateTextureCache(SDL_Renderer *renderer);

    // Milliseconds on a steady clock - the cache's time
    uint64_t TextureCacheNow();

}

#endif //GEDIT_SDL3_SDLTEXTURECACHE_H
