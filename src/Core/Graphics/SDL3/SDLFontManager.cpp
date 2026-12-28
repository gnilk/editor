//
// Created by gnilk on 29.03.23.
//

#include <algorithm>
#include <cmath>

#include "SDLFontManager.h"

using namespace gedit;
using namespace gedit::SDL3;

SDLFontManager &SDLFontManager::Instance() {
    static SDLFontManager glbInstance;
    return glbInstance;
}

void SDLFontManager::SetActiveFont(SDLFont::Ptr newFont) {
    font = std::move(newFont);
    if (font == nullptr) {
        sizedFonts.clear();
        sourceBytes.clear();
        renderer = nullptr;
    }
}

void SDLFontManager::SetFontSource(SDL_Renderer *newRenderer, std::vector<uint8_t> bytes, float newDensity, SetUp newSetUp) {
    sizedFonts.clear();
    renderer = newRenderer;
    sourceBytes = std::move(bytes);
    density = newDensity;
    setUp = std::move(newSetUp);
}

SDLFont *SDLFontManager::FontAtSize(float pixelHeight) {
    if ((renderer == nullptr) || sourceBytes.empty()) {
        return nullptr;
    }
    auto step = SizeStep(pixelHeight);
    auto it = sizedFonts.find(step);
    if (it != sizedFonts.end()) {
        return it->second.get();
    }
    auto sized = SDLFont::Create(renderer, sourceBytes.data(), sourceBytes.size(), (float)step, density);
    if (sized == nullptr) {
        return nullptr;
    }
    if (setUp) {
        setUp(*sized);
    }
    auto raw = sized.get();
    sizedFonts[step] = std::move(sized);
    return raw;
}

int SDLFontManager::SizeStep(float pixelHeight) {
    auto size = std::clamp(pixelHeight, kMinSize, kMaxSize);
    if (size <= 16.0f) {
        return (int)std::lround(size);
    }
    // Above 16 about an eighth apart: 16, 18, 20, 23, 26, 29, 33 ...
    auto step = std::round(std::log(size / 16.0f) / std::log(1.125f));
    return (int)std::lround(16.0f * std::pow(1.125f, step));
}
