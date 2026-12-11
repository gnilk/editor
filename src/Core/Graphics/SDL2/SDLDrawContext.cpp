//
// Created by gnilk on 29.03.23.
//

#include "SDLDrawContext.h"
#include "Core/ColorRGBA.h"
#include "Core/Config/Config.h"
#include "SDLColor.h"
#include "SDLTranslate.h"
#include "SDLFontManager.h"

#include "logger.h"

using namespace gedit;
using namespace gedit::SDL2;

SDLDrawContext::~SDLDrawContext() {
    if (imageTexture != nullptr) {
        SDL_DestroyTexture(imageTexture);
    }
}

void SDLDrawContext::Clear() const {
    auto &contextRect = GetRect();
    SDL_SetRenderTarget(renderer, renderTarget);
    SDLColor bgCol(bgColor);
    bgCol.Use(renderer);
    FillRect(0,0, contextRect.Width(), contextRect.Height(), true);
}

void SDLDrawContext::ClearLine(int y) const {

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
        width -= (0-x);
        x = 0;
    }

    if ((x + width) > rect.Width()) {
        width -= ((x+width) - rect.Width());
    }

    if (width < 0) return false;
    return true;
}

// Coordinates should be clipped...
void SDLDrawContext::FillRect(float x, float y, float w, float h, bool isColorSet) const {

    // Clip X
    if (x < 0) {
        w -= (0 - x);
        x = 0;
    }
    if ((x + w) > rect.Width()) {
        w -= ((x+w) - rect.Width());
    }
    if (w < 0) return;

    auto [pixXStart, pixYStart] = CoordsToScreen(x, y);

    auto pixWidth = SDLTranslate::ColToXPos(w);
    auto pixHeight = SDLTranslate::RowToYPos(h);

    if (!isColorSet) {
        SetRenderColor();
    }

    SDL_FRect fillRect = {pixXStart, pixYStart, pixWidth, pixHeight};
    SDL_RenderFillRectF(renderer, &fillRect);
}

void SDLDrawContext::DrawLine(float x1, float y1, float x2, float y2) const {
    auto [px1, py1] = CoordsToScreen(x1, y1);
    auto [px2, py2] = CoordsToScreen(x2, y2);

    SetRenderColor();
    SDL_RenderDrawLineF(renderer, px1, py1, px2, py2 - 2);  //???
}

void SDLDrawContext::DrawLineWithPixelOffset(float x1, float y1, float x2, float y2, float ofsX, float ofsY) const {
    auto [px1, py1] = CoordsToScreen(x1, y1);
    auto [px2, py2] = CoordsToScreen(x2, y2);

    SetRenderColor();
    SDL_RenderDrawLineF(renderer, px1 + ofsX, py1 + ofsY, px2 + ofsX, py2 + ofsY);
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

// Where the underline attribute draws it (keep in step with SDL3/SDLDrawContext.cpp)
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

    if (!overlay.isActive) return;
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
    // Not implemented - only (currently) used in some legacy places (ListSelectionModal - which is not used)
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
    if (!ClipX(x,w)) return;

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
    //FillRect(x, y, str.length(), 1, true);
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

// The image's own texture, kept between frames: a minimap changes far less often than it is drawn (keep in step with
// SDL3/SDLDrawContext.cpp)
void SDLDrawContext::DrawImage(const Rect &cellRect, const PixelImage &image) const {
    if (image.IsEmpty() || (cellRect.Width() <= 0) || (cellRect.Height() <= 0)) {
        return;
    }
    if ((imageTexture == nullptr) || (imageTextureWidth != image.Width()) || (imageTextureHeight != image.Height())) {
        if (imageTexture != nullptr) {
            SDL_DestroyTexture(imageTexture);
        }
        imageTexture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STREAMING, image.Width(), image.Height());
        if (imageTexture == nullptr) {
            return;
        }
        SDL_SetTextureBlendMode(imageTexture, SDL_BLENDMODE_BLEND);
        SDL_SetTextureScaleMode(imageTexture, SDL_ScaleModeNearest);
        imageTextureWidth = image.Width();
        imageTextureHeight = image.Height();
        imageSource = nullptr;
    }
    if ((imageSource != &image) || (imageRevision != image.Revision())) {
        SDL_UpdateTexture(imageTexture, nullptr, image.Data(), image.Pitch());
        imageSource = &image;
        imageRevision = image.Revision();
    }
    SDL_SetRenderTarget(renderer, renderTarget);
    auto [px, py] = CoordsToScreen((float)cellRect.TopLeft().x, (float)cellRect.TopLeft().y);
    SDL_FRect dst = {px, py, SDLTranslate::ColToXPos(cellRect.Width()), SDLTranslate::RowToYPos(cellRect.Height())};
    SDL_RenderCopyF(renderer, imageTexture, nullptr, &dst);
}
