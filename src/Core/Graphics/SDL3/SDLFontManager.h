//
// Created by gnilk on 29.03.23.
//
// The active font, and the same face at other sizes (DrawContext::DrawSizedTextPixels - the graph view's text, which
// zooms): made the first time a size is asked for, from the font's bytes and set up as the active one was, kept on a
// ladder of sizes so a smooth zoom doesn't make a font per frame.
//

#ifndef STBMEETSDL_SDL3_SDLFONTMANAGER_H
#define STBMEETSDL_SDL3_SDLFONTMANAGER_H

#include <cstdint>
#include <functional>
#include <map>
#include <vector>

#include "SDLFont.h"


namespace gedit::SDL3 {
    class SDLFontManager {
    public:
        // What the active font got after it was made (fallbacks, text weight) - a sized one gets it too
        using SetUp = std::function<void(SDLFont &font)>;

        // The sizes kept, in logical pixels; a size asked for is drawn at the nearest
        static constexpr float kMinSize = 4.0f;
        static constexpr float kMaxSize = 96.0f;

    public:
        virtual ~SDLFontManager() = default;
        static SDLFontManager &Instance();

        SDLFont *GetActiveFont() {
            return font.get();
        }
        // Null closes the font and the sized ones - before the renderer goes, their textures are the renderer's
        void SetActiveFont(SDLFont::Ptr newFont);

        // The active font's file, the renderer and density it is drawn with and how it was set up - what FontAtSize
        // makes the other sizes from. Forgets the sizes made before.
        void SetFontSource(SDL_Renderer *newRenderer, std::vector<uint8_t> bytes, float newDensity, SetUp newSetUp);
        // The active face at the kept size nearest 'pixelHeight' (logical pixels); null without a source
        SDLFont *FontAtSize(float pixelHeight);
        // The kept size 'pixelHeight' is drawn at - whole pixels up to 16, then steps of about an eighth
        static int SizeStep(float pixelHeight);

    private:
        SDLFontManager() = default;

    private:
        SDLFont::Ptr font;
        SDL_Renderer *renderer = nullptr;
        std::vector<uint8_t> sourceBytes;
        float density = 1.0f;
        SetUp setUp;
        std::map<int, SDLFont::Ptr> sizedFonts;     // by SizeStep
    };
}


#endif //STBMEETSDL_SDL3_SDLFONTMANAGER_H
