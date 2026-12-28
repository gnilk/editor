//
// The SDL3 part of a font (docs/usability-round.md §6): GlyphFont's pages as textures, each uploaded the first time a
// glyph of it is drawn. The page table, the build on a miss and the missing glyphs are GlyphFont's.
//
// High density (docs/open-bugs.md #18): the glyphs are rasterised at the screen's pixel density - 18 px on a 2x display
// is 36 px of glyph - while everything this class takes and returns (pen positions, the baseline, widths) stays in
// logical units, the units the renderer's scale maps onto the screen. A glyph pixel then lands on one screen pixel
// instead of being magnified.
//
#ifndef GEDIT_SDL3_SDLFONT_H
#define GEDIT_SDL3_SDLFONT_H

#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include <SDL3/SDL.h>

#include "Core/Graphics/GlyphFont.h"

namespace gedit::SDL3 {

    class SDLFont {
    public:
        using Ptr = std::unique_ptr<SDLFont>;

        SDLFont(SDL_Renderer *renderer, GlyphFont::Ref glyphFont, float density, float pixelHeight = 0.0f);
        virtual ~SDLFont() = default;

        // A font from its file's bytes at a logical pixel height, rasterised at 'density' screen pixels per logical
        // pixel and drawn with 'renderer'; null when the bytes aren't a font
        static Ptr Create(SDL_Renderer *renderer, const uint8_t *data, size_t size, float pixelHeight, float density);

        // Draw with the renderer's draw colour, the pen's baseline at y. Every character takes one cell; one the font
        // has no glyph for leaves it empty. 'slant' leans the glyphs right by that much of their height above the
        // baseline - SLANT_ITALIC is the italic there is no italic face for.
        void RenderText(float x, float y, const std::u32string &text, float slant = 0.0f);
        // ASCII, at most 'maxChars' bytes - one cell per byte
        void RenderText(float x, float y, const char *text, size_t maxChars = SIZE_MAX, float slant = 0.0f);

        // The font's own advance - what the grid is laid out from
        float MeasureText(const char *text) const;
        // What a character steps by, in logical pixels: the grid's cell when one is set, else the face's own advance
        float Advance() const {
            return (cellWidth > 0.0f) ? cellWidth : glyphFont->CellAdvance() / density;
        }
        // The size it was made at, in logical pixels
        float PixelHeight() const {
            return pixelHeight;
        }

        // The grid's cell in logical pixels: each character steps by it, so text lands on the same columns as the caret
        // and anything else placed by column (open-bugs #39). 0 = the font's own advance.
        void SetCellWidth(float newCellWidth) {
            cellWidth = newCellWidth;
        }

        // Fonts to draw what this one has no glyph for, tried in order (GlyphFont::SetFallbackFiles)
        void SetFallbackFiles(const std::vector<std::filesystem::path> &files) {
            glyphFont->SetFallbackFiles(files);
        }
        // The system's font for what the fallbacks lack too (GlyphFont::SetSystemFallback)
        void SetSystemFallback(GlyphFont::SystemLookup lookup) {
            glyphFont->SetSystemFallback(std::move(lookup));
        }

        // Text weight (GlyphFont::CoverageCurve) - before anything is drawn: pages uploaded before keep the old curve
        void SetTextGamma(float gamma) {
            coverageCurve = GlyphFont::CoverageCurve(gamma);
        }

        // Logical pixels from the top of a line to the baseline
        float Baseline() const {
            return (float)glyphFont->Baseline() / density;
        }

        // Screen pixels per logical pixel the glyphs were rasterised for
        float Density() const {
            return density;
        }

    public:
        // About 11 degrees, as synthetic obliques usually are
        static constexpr float SLANT_ITALIC = 0.2f;

    private:
        using TexturePtr = std::unique_ptr<SDL_Texture, decltype(&SDL_DestroyTexture)>;

        void RenderGlyph(float &x, float y, char32_t codePoint, float slant);
        void RenderSlanted(SDL_Texture *texture, const GlyphFont::Page *page, float baseline, const SDL_FRect &src, const SDL_FRect &dst, float slant);
        SDL_FRect GlyphDestination(float x, float y, const GlyphFont::Glyph &glyph, float w, float h) const;
        SDL_Texture *TextureFor(const GlyphFont::Page *page);

    private:
        SDL_Renderer *renderer = nullptr;
        GlyphFont::Ref glyphFont;
        float density = 1.0f;
        float pixelHeight = 0.0f;
        float cellWidth = 0.0f;
        std::vector<TexturePtr> textures;           // by page, made the first time the page is drawn from
        std::array<uint8_t, 256> coverageCurve = GlyphFont::CoverageCurve(1.0f);
        Uint8 colorR = 0xff;
        Uint8 colorG = 0xff;
        Uint8 colorB = 0xff;
        Uint8 colorA = 0xff;
    };

}

#endif //GEDIT_SDL3_SDLFONT_H
