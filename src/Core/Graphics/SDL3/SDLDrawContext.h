//
// Created by gnilk on 29.03.23.
//

#ifndef STBMEETSDL_SDL3_SDLDRAWCONTEXT_H
#define STBMEETSDL_SDL3_SDLDRAWCONTEXT_H

#include <SDL3/SDL.h>

#include "Core/UI/Graphics/DrawContext.h"
#include "Core/ColorRGBA.h"
#include "SDLColor.h"
#include "SDLTextureCache.h"
#include "SDLWindow.h"

namespace gedit::SDL3 {
    class SDLDrawContext : public DrawContext {
        friend SDLWindow;
    public:
        SDLDrawContext() = default;
        // 'useTextureCache' is the screen's (null: no images are drawn)
        explicit SDLDrawContext(SDL_Renderer *sdlRenderer, SDL_Texture *sdlRenderTarget, Rect clientRect, SDLTextureCache *useTextureCache = nullptr) :
        DrawContext((NativeWindow)sdlRenderTarget, clientRect),        // Pass this down as the window - sometimes this pointer is checked for validity
            renderer(sdlRenderer),
            renderTarget(sdlRenderTarget),
            textureCache(useTextureCache) {
        }
        virtual ~SDLDrawContext() = default;

        void Clear() const override;
        void Scroll(int nRows) const override;

        void ClearLine(int y) const override;
        void FillLine(int y, kTextAttributes attrib, char c) const override;
        void DrawLineOverlays(int y) const override;
        void DrawHRule(int y) const override;
        void DrawUnderline(int x, int y, int width) const override;

        void DrawStringAt(int x, int y, const char *str) const override;
        void DrawStringWithAttributesAt(int x, int y, kTextAttributes attrib, const char *str) const override;
        void DrawStringWithAttributesAndColAt(int x, int y, kTextAttributes attrib, int idxColor, const char *str) const override;

        void DrawStringAt(int x, int y, const std::u32string &str) const override;
        void DrawStringWithAttributesAt(int x, int y, kTextAttributes attrib, const std::u32string &str) const override;
        void DrawImage(const Rect &cellRect, const PixelImage &image) const override;

        PixelSize PixelExtent() const override;
        void FillRectPixels(const PixelRect &pixelRect, const ColorRGBA &colour) const override;
        void DrawLinePixels(const PixelPoint &a, const PixelPoint &b, const ColorRGBA &colour, float width = 1.0f) const override;
        void FillConvexPolygonPixels(const std::vector<PixelPoint> &corners, const ColorRGBA &colour) const override;
        void DrawTextPixels(const PixelPoint &topLeft, const std::u32string &str, const ColorRGBA &colour) const override;
        PixelSize MeasureTextPixels(const std::u32string &str) const override;
        void DrawImagePixels(const PixelImage &image, const PixelRect &src, const PixelRect &dst, kPixelScale scaleMode) const override;
        void DrawSizedTextPixels(const PixelPoint &baselineStart, const std::u32string &str, const ColorRGBA &colour,
                                 float pixelHeight) const override;
        PixelSize MeasureSizedTextPixels(const std::u32string &str, float pixelHeight) const override;
    protected:
        void SetRenderColor() const;
        void SetRenderColor(kTextAttributes attrib) const;
    protected:
        void DrawLineOverlay(int y, const Overlay &overlay) const;
        // Fill Rect use current color
        void FillRect(float x, float y, float w, float h, bool isColorSet = false) const;
        // DrawLine use current color
        void DrawLine(float x1, float y1, float x2, float y2) const;

        // Draw a line with a specific pixel offset - applied after editor -> screen transformation has happened
        void DrawLineWithPixelOffset(float x1, float y1, float x2, float y2, float ofsX = 0.0f, float ofsY = 0.0f) const;

        std::pair<float, float>CoordsToScreen(float x, float y) const;

        // Clips a run of 'width' cells starting at column 'x' to the context's width; false when nothing is left
        bool ClipX(int &x, int &width) const;

        // Pixel drawing: this context's screen pixels to the renderer's logical ones (the render scale maps them back)
        SDL_FPoint PixelsToLogical(const PixelPoint &point) const;
        SDL_FRect PixelsToLogical(const PixelRect &pixelRect) const;
        // Triangles of 'corners' (screen pixels, this context's) in one colour
        void FillTriangles(const PixelPoint *corners, size_t count, const std::vector<int> &indices, const ColorRGBA &colour) const;
        // The renderer cut at this context's edges while it lives, the clip before put back after
        class ClipToContext {
        public:
            explicit ClipToContext(const SDLDrawContext &context);
            ~ClipToContext();
        private:
            SDL_Renderer *renderer = nullptr;
            bool wasClipped = false;
            SDL_Rect previous = {};
        };

    private:
        SDL_Renderer *renderer;
        SDL_Texture *renderTarget;
        SDLTextureCache *textureCache = nullptr;
    };
}


#endif //STBMEETSDL_SDL3_SDLDRAWCONTEXT_H
