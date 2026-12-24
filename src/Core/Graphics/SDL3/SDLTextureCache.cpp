//
// The SDL3 side of TextureCache: an RGBA texture per image, blended; the scale mode is set per draw
//
#include <chrono>

#include "Core/Config/Config.h"
#include "SDLTextureCache.h"

using namespace gedit;
using namespace gedit::SDL3;

std::unique_ptr<SDLTextureCache> gedit::SDL3::CreateTextureCache(SDL_Renderer *renderer) {
    SDLTextureCache::Backend backend;
    backend.create = [renderer](int width, int height) -> SDL_Texture * {
        auto texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STREAMING, width, height);
        if (texture != nullptr) {
            SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_BLEND);
        }
        return texture;
    };
    backend.upload = [](SDL_Texture *texture, const PixelImage &image) {
        SDL_UpdateTexture(texture, nullptr, image.Data(), image.Pitch());
    };
    backend.destroy = [](SDL_Texture *texture) {
        SDL_DestroyTexture(texture);
    };
    auto budgetMb = std::max(16, Config::Instance()["sdl"].GetInt("image_cache_mb", 256));
    auto idleSeconds = std::max(1, Config::Instance()["sdl"].GetInt("image_cache_idle_s", 30));
    return std::make_unique<SDLTextureCache>(std::move(backend), (size_t)budgetMb * 1024 * 1024, (uint64_t)idleSeconds * 1000);
}

uint64_t gedit::SDL3::TextureCacheNow() {
    auto now = std::chrono::steady_clock::now().time_since_epoch();
    return (uint64_t)std::chrono::duration_cast<std::chrono::milliseconds>(now).count();
}
