//
// Created by gnilk on 29.03.23.
//

#include <cmath>

#include "SDLDrawContext.h"
#include "Core/ColorRGBA.h"
#include "Core/Config/Config.h"
#include "SDLColor.h"
#include "SDLTranslate.h"
#include "SDLFontManager.h"

#include "logger.h"

using namespace gedit;
using namespace gedit::SDL3;

//
// Consider having a special function to clear the area
//
void SDLDrawContext::Clear() const {
    // TEST
    auto &contextRect = GetRect();
    SDL_SetRenderTarget(renderer, renderTarget);
    //SDLColorRepository::Instance().UseBackgroundColor(renderer, 196);
    SDLColor bgCol(bgColor);
    bgCol.Use(renderer, 196);
    FillRect(0,0, contextRect.Width(), contextRect.Height(), true);
    // END TEST
}

void SDLDrawContext::ClearLine(int y) const {
    // Not needed
}

void SDLDrawContext::FillLine(int y, kTextAttributes attrib, char c)  const {

    if (attrib & kTextAttributes::kInverted) {
        SDLColor(fgColor).Use(renderer);
    } else {
        SDLColor(bgColor).Use(renderer);
    }

    FillRect(0,y,rect.Width(),1, true);
}

void SDLDrawContext::Scroll(int nRows) const {
    // Not needed
}

std::pair<float, float> SDLDrawContext::CoordsToScreen(float x, float y) const {
    auto pixWinOfs = SDLTranslate::RowColToPixel(rect.TopLeft());

    float screenXPos = SDLTranslate::ColToXPos(x) + pixWinOfs.x;
    float screenYPos = SDLTranslate::RowToYPos(y) + pixWinOfs.y;

    return {screenXPos, screenYPos};
}

// X is 'absolute' in that sense we don't move it...
bool SDLDrawContext::ClipX(int &x, int &width) const {
    if (x < 0) {
        width -= (0 - x);
        x = 0;
    }

    if ((x + width) > rect.Width()) {
        width -= ((x + width) - rect.Width());
    }

    if (width < 0) {
        return false;
    }
    return true;
}

void SDLDrawContext::FillRect(float x, float y, float w, float h, bool isColorSet) const {
    auto [pixXStart, pixYStart] = CoordsToScreen(x, y);

    auto pixWidth = SDLTranslate::ColToXPos(w);
    auto pixHeight = SDLTranslate::RowToYPos(h);

    if (!isColorSet) {
        SetRenderColor();
    }

    SDL_FRect fillRect = {pixXStart, pixYStart, pixWidth, pixHeight};
    SDL_RenderFillRect(renderer, &fillRect);
}

void SDLDrawContext::DrawLine(float x1, float y1, float x2, float y2) const {
    auto [px1, py1] = CoordsToScreen(x1, y1);
    auto [px2, py2] = CoordsToScreen(x2, y2);

    SetRenderColor();
    SDL_RenderLine(renderer, px1, py1, px2, py2);
}

void SDLDrawContext::DrawLineWithPixelOffset(float x1, float y1, float x2, float y2, float ofsX, float ofsY) const {
    auto [px1, py1] = CoordsToScreen(x1, y1);
    auto [px2, py2] = CoordsToScreen(x2, y2);

    SetRenderColor();
    SDL_RenderLine(renderer, px1 + ofsX, py1 + ofsY, px2 + ofsX, py2 + ofsY);
}

void SDLDrawContext::DrawLineOverlays(int y) const {

    for (auto &overlay : overlays) {
        DrawLineOverlay(y, overlay);
    }
}

// Sub-cell horizontal rule along the bottom edge of row y (= top edge of row y+1), spanning the
// full content width, in the current foreground color. Same machinery the underline attribute uses
// (a line over cell coords), just at the row boundary instead of the text baseline.
void SDLDrawContext::DrawHRule(int y) const {
    DrawLineWithPixelOffset(0, y + 1, (float)GetRect().Width(), y + 1);
}

// Where the underline attribute draws it (keep in step with SDL2/SDLDrawContext.cpp)
void SDLDrawContext::DrawUnderline(int x, int y, int width) const {
    if (!ClipX(x, width)) {
        return;
    }
    auto font = SDLFontManager::Instance().GetActiveFont();
    SDL_SetRenderTarget(renderer, renderTarget);
    auto margin = Config::Instance()["sdl"].GetInt("text_underline_margin",2);
    if (margin > Config::Instance()["sdl"].GetInt("line_margin",4)) {
        margin = Config::Instance()["sdl"].GetInt("line_margin",4) - 1;
    }
    DrawLineWithPixelOffset((float)x, (float)y, (float)(x + width), (float)y, 0, font->Baseline() + margin);
}
void SDLDrawContext::DrawLineOverlay(int y, const Overlay &overlay) const {
    if (!overlay.isActive) {
        return;
    }
    if (!overlay.IsLinePartiallyCovered(y)) {
        return;
    }

    // Assume fully covered line...
    int start = 0;
    int end = GetRect().Width();
    // If only partially covered, take start/end column values depending on which line we are rendering
    if(overlay.IsLinePartiallyCovered(y)) {
        if (y == overlay.start.y) start = overlay.start.x;
        if (y == overlay.end.y) end = overlay.end.x;
    }

    // Paint with the overlay's OWN color (carries its own alpha as the blend opacity), not the
    // app-set fgColor — so selection and search overlays in the same frame keep their distinct tints.
    SDLColor(overlay.color).Use(renderer);
    FillRect(start, y, end - start, 1, true);
}

void SDLDrawContext::SetRenderColor() const {
    SDLColor fgCol(fgColor);
    fgCol.Use(renderer);
}

void SDLDrawContext::SetRenderColor(kTextAttributes attrib) const {
    SDLColor col(fgColor);
    if (attrib & kTextAttributes::kInverted) {
        col = SDLColor(bgColor);
    }
    col.Use(renderer);

}



//
// ALL CHARS ARE DRAWN BOTTOM UP
// YPOS means the LOWER scanline of the text-texture
//
void SDLDrawContext::DrawStringAt(int x, int y, const char *str) const {
    auto font = SDLFontManager::Instance().GetActiveFont();

    SDL_SetRenderTarget(renderer, renderTarget);
    SetRenderColor();
    auto [px, py] = CoordsToScreen(x, y);
    font->RenderText(px, py + font->Baseline(), str);
}

void SDLDrawContext::DrawStringWithAttributesAndColAt(int x, int y, kTextAttributes attrib, int idxColor, const char *str) const {
    // This should not be used...
    exit(1);
}

void SDLDrawContext::DrawStringWithAttributesAt(int x, int y, kTextAttributes attrib, const char *str) const {
    auto font = SDLFontManager::Instance().GetActiveFont();
    SDL_SetRenderTarget(renderer, renderTarget);


    // If we are inverted, flip the useage of color (Note: I know this can be a oneliner - perhaps in this case it would ease readability)
    if (attrib & kTextAttributes::kInverted) {
        SDLColor(fgColor).Use(renderer);
    } else {
        SDLColor(bgColor).Use(renderer);
    }

    int w = strlen(str);
    if (!ClipX(x, w)) {
        return;
    }

    // Fill the background, tell the fill-rect colors are already set...
    FillRect(x, y, w, 1, true);

    // Now set the render colors
    SetRenderColor(attrib);

    // Translate coordinates and draw text...
    auto [px, py] = CoordsToScreen(x, y);
    // Italic: the glyphs leaned (there is no italic face)
    float slant = (attrib & kTextAttributes::kItalic) ? SDLFont::SLANT_ITALIC : 0.0f;
    font->RenderText(px, py + font->Baseline(), str, w, slant);
    // Bold: the glyphs again, one screen pixel to the right (there is no bold face)
    if (attrib & kTextAttributes::kBold) {
        font->RenderText(px + 1.0f / font->Density(), py + font->Baseline(), str, w, slant);
    }

    // underlined???  draw a line under the text
    if (attrib & kTextAttributes::kUnderline) {
        auto margin = Config::Instance()["sdl"].GetInt("text_underline_margin",2);
        if (margin > Config::Instance()["sdl"].GetInt("line_margin",4)) {
            margin = Config::Instance()["sdl"].GetInt("line_margin",4) - 1;
        }
        DrawLineWithPixelOffset(x, y , x + strlen(str), y,0,font->Baseline()+margin);
    }
    // struck through - a line through the middle of the lower-case letters (~1/4 of the ascent above the baseline)
    if (attrib & kTextAttributes::kStrikethrough) {
        DrawLineWithPixelOffset(x, y , x + strlen(str), y,0,(font->Baseline() * 3) / 4);
    }
}


void SDLDrawContext::DrawStringAt(int x, int y, const std::u32string &str) const {
    auto font = SDLFontManager::Instance().GetActiveFont();

    SDL_SetRenderTarget(renderer, renderTarget);
    SetRenderColor();

    auto [px, py] = CoordsToScreen(x, y);

    font->RenderText(px, py + font->Baseline(), str);
}

void SDLDrawContext::DrawStringWithAttributesAt(int x, int y, kTextAttributes attrib, const std::u32string &str) const {
    auto font = SDLFontManager::Instance().GetActiveFont();
    SDL_SetRenderTarget(renderer, renderTarget);


    // If we are inverted, flip the useage of color (Note: I know this can be a oneliner - perhaps in this case it would ease readability)
    if (attrib & kTextAttributes::kInverted) {
        SDLColor(fgColor).Use(renderer);
    } else {
        SDLColor(bgColor).Use(renderer);
    }

    int w = str.length();
    if ((x + w) > rect.Width()) {
        w -= ((x + w) - rect.Width());
        if (w < 0) {
            return;
        }
    }

    // Fill the background, tell the fill-rect colors are already set...
    FillRect(x, y, w, 1, true);

    // Now set the render colors
    SetRenderColor(attrib);

    // Translate coordinates and draw text...
    auto [px, py] = CoordsToScreen(x, y);
    // Italic: the glyphs leaned (there is no italic face)
    float slant = (attrib & kTextAttributes::kItalic) ? SDLFont::SLANT_ITALIC : 0.0f;
    font->RenderText(px, py + font->Baseline(), str, slant);
    // Bold: the glyphs again, one screen pixel to the right (there is no bold face)
    if (attrib & kTextAttributes::kBold) {
        font->RenderText(px + 1.0f / font->Density(), py + font->Baseline(), str, slant);
    }

    // underlined???  draw a line under the text
    if (attrib & kTextAttributes::kUnderline) {
        auto margin = Config::Instance()["sdl"].GetInt("text_underline_margin",2);
        if (margin > Config::Instance()["sdl"].GetInt("line_margin",4)) {
            margin = Config::Instance()["sdl"].GetInt("line_margin",4) - 1;
        }
        DrawLineWithPixelOffset(x, y , x + str.length(), y,0,font->Baseline()+margin);
    }
    // struck through - a line through the middle of the lower-case letters (~1/4 of the ascent above the baseline)
    if (attrib & kTextAttributes::kStrikethrough) {
        DrawLineWithPixelOffset(x, y , x + str.length(), y,0,(font->Baseline() * 3) / 4);
    }
}

// The whole image over the cells - the cell form of DrawImagePixels (the minimap; keep in step with
// SDL2/SDLDrawContext.cpp)
void SDLDrawContext::DrawImage(const Rect &cellRect, const PixelImage &image) const {
    if (image.IsEmpty() || (cellRect.Width() <= 0) || (cellRect.Height() <= 0)) {
        return;
    }
    auto density = SDLTranslate::PixelDensity();
    PixelRect src = {0.0f, 0.0f, (float)image.Width(), (float)image.Height()};
    PixelRect dst = {SDLTranslate::ColToXPos(cellRect.TopLeft().x) * density, SDLTranslate::RowToYPos(cellRect.TopLeft().y) * density,
                     SDLTranslate::ColToXPos(cellRect.Width()) * density, SDLTranslate::RowToYPos(cellRect.Height()) * density};
    DrawImagePixels(image, src, dst, kPixelScale::kNearest);
}

//
// Pixel drawing (hitlist #66). The caller's units are screen pixels from this context's top left; the renderer works
// in logical pixels (its scale is the density), so each call divides - one screen pixel stays one.
//
PixelSize SDLDrawContext::PixelExtent() const {
    if (renderer == nullptr) {
        return {};
    }
    auto density = SDLTranslate::PixelDensity();
    return {SDLTranslate::ColToXPos(rect.Width()) * density, SDLTranslate::RowToYPos(rect.Height()) * density};
}

void SDLDrawContext::FillRectPixels(const PixelRect &pixelRect, const ColorRGBA &colour) const {
    if ((renderer == nullptr) || pixelRect.IsEmpty()) {
        return;
    }
    SDL_SetRenderTarget(renderer, renderTarget);
    ClipToContext clip(*this);
    SDLColor(colour).Use(renderer);
    auto fillRect = PixelsToLogical(pixelRect);
    SDL_RenderFillRect(renderer, &fillRect);
}

// A quad, not SDL_RenderLine: that one is a logical pixel wide - two screen pixels on a Retina display
void SDLDrawContext::DrawLinePixels(const PixelPoint &a, const PixelPoint &b, const ColorRGBA &colour, float width) const {
    if ((renderer == nullptr) || (width <= 0.0f)) {
        return;
    }
    auto quad = LineQuad(a, b, width);
    static const std::vector<int> quadIndices = ConvexFanIndices(4);
    FillTriangles(quad.data(), quad.size(), quadIndices, colour);
}

void SDLDrawContext::FillConvexPolygonPixels(const std::vector<PixelPoint> &corners, const ColorRGBA &colour) const {
    if ((renderer == nullptr) || (corners.size() < 3)) {
        return;
    }
    FillTriangles(corners.data(), corners.size(), ConvexFanIndices(corners.size()), colour);
}

void SDLDrawContext::FillTriangles(const PixelPoint *corners, size_t count, const std::vector<int> &indices, const ColorRGBA &colour) const {
    if (indices.empty()) {
        return;
    }
    SDL_FColor vertexColour = {colour.R(), colour.G(), colour.B(), colour.A()};
    std::vector<SDL_Vertex> vertices(count);
    for (size_t i = 0; i < count; i++) {
        vertices[i].position = PixelsToLogical(corners[i]);
        vertices[i].color = vertexColour;
        vertices[i].tex_coord = {0.0f, 0.0f};
    }
    SDL_SetRenderTarget(renderer, renderTarget);
    ClipToContext clip(*this);
    SDL_RenderGeometry(renderer, nullptr, vertices.data(), (int)vertices.size(), indices.data(), (int)indices.size());
}

// The glyphs land on whole screen pixels (SDLFont::GlyphDestination), wherever the pen is
void SDLDrawContext::DrawTextPixels(const PixelPoint &topLeft, const std::u32string &str, const ColorRGBA &colour) const {
    auto font = SDLFontManager::Instance().GetActiveFont();
    if ((renderer == nullptr) || (font == nullptr) || str.empty()) {
        return;
    }
    SDL_SetRenderTarget(renderer, renderTarget);
    ClipToContext clip(*this);
    SDLColor(colour).Use(renderer);
    auto pen = PixelsToLogical(topLeft);
    font->RenderText(pen.x, pen.y + font->Baseline(), str);
}

// A cell per character, as the text steps (SDLFont::SetCellWidth)
PixelSize SDLDrawContext::MeasureTextPixels(const std::u32string &str) const {
    if (renderer == nullptr) {
        return {};
    }
    auto density = SDLTranslate::PixelDensity();
    return {SDLTranslate::ColToXPos((int)str.length()) * density, SDLTranslate::RowToYPos(1) * density};
}

// The active font's face at the size the manager keeps nearest 'pixelHeight' (screen pixels -> logical)
void SDLDrawContext::DrawSizedTextPixels(const PixelPoint &baselineStart, const std::u32string &str, const ColorRGBA &colour,
                                         float pixelHeight) const {
    if ((renderer == nullptr) || str.empty()) {
        return;
    }
    auto density = SDLTranslate::PixelDensity();
    auto font = SDLFontManager::Instance().FontAtSize(pixelHeight / density);
    if (font == nullptr) {
        return;
    }
    SDL_SetRenderTarget(renderer, renderTarget);
    ClipToContext clip(*this);
    SDLColor(colour).Use(renderer);
    auto pen = PixelsToLogical(baselineStart);
    font->RenderText(pen.x, pen.y, str);
}

PixelSize SDLDrawContext::MeasureSizedTextPixels(const std::u32string &str, float pixelHeight) const {
    if (renderer == nullptr) {
        return {};
    }
    auto density = SDLTranslate::PixelDensity();
    auto font = SDLFontManager::Instance().FontAtSize(pixelHeight / density);
    if (font == nullptr) {
        return {};
    }
    return {font->Advance() * (float)str.length() * density, font->PixelHeight() * density};
}

// The image's texture from the screen's cache - uploaded only when it is new or changed
void SDLDrawContext::DrawImagePixels(const PixelImage &image, const PixelRect &src, const PixelRect &dst, kPixelScale scaleMode) const {
    if ((renderer == nullptr) || (textureCache == nullptr) || image.IsEmpty() || src.IsEmpty() || dst.IsEmpty()) {
        return;
    }
    auto texture = textureCache->Get(image, TextureCacheNow());
    if (texture == nullptr) {
        return;
    }
    SDL_SetTextureScaleMode(texture, (scaleMode == kPixelScale::kLinear) ? SDL_SCALEMODE_LINEAR : SDL_SCALEMODE_NEAREST);
    SDL_SetRenderTarget(renderer, renderTarget);
    ClipToContext clip(*this);
    SDL_FRect srcRect = {src.x, src.y, src.width, src.height};
    auto dstRect = PixelsToLogical(dst);
    SDL_RenderTexture(renderer, texture, &srcRect, &dstRect);
}

SDL_FPoint SDLDrawContext::PixelsToLogical(const PixelPoint &point) const {
    auto [originX, originY] = CoordsToScreen(0, 0);
    auto density = SDLTranslate::PixelDensity();
    return {originX + point.x / density, originY + point.y / density};
}

SDL_FRect SDLDrawContext::PixelsToLogical(const PixelRect &pixelRect) const {
    auto topLeft = PixelsToLogical(PixelPoint{pixelRect.x, pixelRect.y});
    auto density = SDLTranslate::PixelDensity();
    return {topLeft.x, topLeft.y, pixelRect.width / density, pixelRect.height / density};
}

// The clip is in whole logical pixels; a context's edges are rounded to the nearest, so two side by side meet on the
// same pixel - no gap, no overlap
SDLDrawContext::ClipToContext::ClipToContext(const SDLDrawContext &context) : renderer(context.renderer) {
    wasClipped = SDL_RenderClipEnabled(renderer);
    if (wasClipped) {
        SDL_GetRenderClipRect(renderer, &previous);
    }
    auto [left, top] = context.CoordsToScreen(0, 0);
    auto [right, bottom] = context.CoordsToScreen((float)context.rect.Width(), (float)context.rect.Height());
    SDL_Rect clipRect;
    clipRect.x = (int)std::lround(left);
    clipRect.y = (int)std::lround(top);
    clipRect.w = (int)std::lround(right) - clipRect.x;
    clipRect.h = (int)std::lround(bottom) - clipRect.y;
    SDL_SetRenderClipRect(renderer, &clipRect);
}

SDLDrawContext::ClipToContext::~ClipToContext() {
    SDL_SetRenderClipRect(renderer, wasClipped ? &previous : nullptr);
}
