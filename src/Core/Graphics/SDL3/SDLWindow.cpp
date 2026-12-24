//
// Created by gnilk on 29.03.23.
//
// Note about coordinate translation...
// We keep EVERYTHING in editor coordinate (character row/col) until we must communicate with SDL
//
//
#include "Core/Config/Config.h"
#include "Core/Editor.h"

#include "SDLWindow.h"
#include "SDLCursor.h"
#include "SDLDrawContext.h"
#include "SDLTranslate.h"
#include "SDLScreen.h"
#include "SDLFontManager.h"
#include "SDLCursor.h"


#include <SDL3/SDL.h>


using namespace gedit;
using namespace gedit::SDL3;

static bool glbDebugSDLWindows = false;

SDLWindow::SDLWindow(const Rect &rect, SDLWindow *other) : WindowBase(rect) {
    caption = other->caption;
    flags = other->flags;
    decorationFlags = other->decorationFlags;
}

SDLWindow::~SDLWindow() noexcept {
    if (windowBackBuffer != nullptr) {
        SDL_DestroyTexture(windowBackBuffer);
    }
    if (clientBackBuffer != nullptr) {
        SDL_DestroyTexture(clientBackBuffer);
    }
    if (drawContext != nullptr) {
        delete drawContext;
    }
}

void SDLWindow::Initialize(WindowBase::kWinFlags newFlags, WindowBase::kWinDecoration newDecoFlags) {
    WindowBase::Initialize(newFlags, newDecoFlags);

    if (newFlags & WindowBase::kWin_Visible) {
        CreateSDLBackBuffer();
    }
}

void SDLWindow::Update(const gedit::Rect &newRect, WindowBase::kWinFlags newFlags, WindowBase::kWinDecoration newDecoFlags) {
    flags = newFlags;
    decorationFlags = newDecoFlags;
    windowRect = newRect;

    // The client context is created on GetContentDC event for Invisible windows - we can ALWAYS delete it here
    if (clientContext != nullptr) {
        delete clientContext;
        clientContext = nullptr;
    }

    if (flags & WindowBase::kWin_Visible) {
        CreateSDLBackBuffer();
    }
}

void SDLWindow::CreateSDLBackBuffer() {
    if (windowBackBuffer != nullptr) {
        SDL_DestroyTexture(windowBackBuffer);
    }

    // auto winPixRect = SDLTranslate::RowColToPixel(windowRect);

//    windowBackBuffer = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_TARGET, winPixRect.Width(), winPixRect.Height());
//    SDL_SetTextureScaleMode(windowBackBuffer, SDL_ScaleMode::SDL_SCALEMODE_BEST);

    windowBackBuffer = nullptr;
    winptr = windowBackBuffer;
    if (drawContext) {
        delete drawContext;
    }
    drawContext = new SDLDrawContext(renderer, windowBackBuffer, windowRect, textureCache);

    // Now the client window
    if (clientBackBuffer != nullptr) {
        SDL_DestroyTexture(clientBackBuffer);
    }
    auto clientRect = windowRect;
    if (decorationFlags & kWinDeco_DrawCaption) {
        clientRect.SetHeight(clientRect.Height()-1);
        clientRect.Move(0,1);
    }
    // auto clientPixRect = SDLTranslate::RowColToPixel(clientRect);

    //clientBackBuffer = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_TARGET, clientPixRect.Width(), clientPixRect.Height());
    //SDL_SetTextureScaleMode(clientBackBuffer, SDL_ScaleMode::SDL_SCALEMODE_BEST);

    clientBackBuffer = nullptr;
    if (clientContext != nullptr) {
        delete clientContext;
    }
    clientContext = new SDLDrawContext(renderer, clientBackBuffer, clientRect, textureCache);
}

DrawContext &SDLWindow::GetContentDC() {
    if (clientContext == nullptr) {
        clientContext = new SDLDrawContext(nullptr, nullptr, windowRect);
    }
    return *clientContext;
}

void SDLWindow::Clear() {

    SDL_SetRenderTarget(renderer, windowBackBuffer);

    auto theme = Editor::Instance().GetTheme();
    SDLColor bgColor(theme->GetGlobalColors().GetColor("background"));
    bgColor.Use(renderer);

    if (windowBackBuffer != nullptr) {
        // Dedicated, window-sized render target: the whole target IS this window, so a full clear is fine.
        SDL_RenderClear(renderer);
    } else {
        // windowBackBuffer is null -> SetRenderTarget selected the shared ROOT target (the whole
        // framebuffer). SDL_RenderClear would wipe every OTHER window too, so fill ONLY this window's
        // pixel rect (same offset model the DrawContext / Refresh use). Not called in the current draw
        // pipeline, but kept correct for anyone who wires per-window clears back in.
        auto pixRect = SDLTranslate::RowColToPixel(windowRect);
        SDL_FRect r = {(float)pixRect.TopLeft().x, (float)pixRect.TopLeft().y,
                       (float)pixRect.Width(), (float)pixRect.Height()};
        SDL_RenderFillRect(renderer, &r);
    }
    SDL_SetRenderTarget(renderer, nullptr);
}

void SDLWindow::DrawWindowDecoration() {
    if ((flags & WindowBase::kWin_Invisible) && (!glbDebugSDLWindows)) {
        return;
    }

    SDL_SetRenderTarget(renderer, windowBackBuffer);

    Point pxTopLeft = SDLTranslate::RowColToPixel(windowRect.TopLeft());
    Point pxBottomRight = SDLTranslate::RowColToPixel(windowRect.BottomRight()); //{windowRect.Width(), windowRect.Height()};
    //pxBottomRight = SDLTranslate::RowColToPixel(pxBottomRight);

    SDL_SetRenderDrawColor(renderer, 255,255,255,255);

    // NOTE: We can have a much more filled border - as the border is always one char...
    if (glbDebugSDLWindows || decorationFlags & kWinDeco_TopBorder) {
        SDL_RenderLine(renderer, pxTopLeft.x-1, pxTopLeft.y-1, pxBottomRight.x, pxTopLeft.y-1);
    }
    if (glbDebugSDLWindows ||decorationFlags & kWinDeco_BottomBorder) {
        SDL_RenderLine(renderer, pxTopLeft.x-1, pxBottomRight.y+1, pxBottomRight.x, pxBottomRight.y+1);
    }
    if (glbDebugSDLWindows ||decorationFlags & kWinDeco_LeftBorder) {
        SDL_RenderLine(renderer, pxTopLeft.x-1, pxTopLeft.y, pxTopLeft.x-1, pxBottomRight.y+1);
    }
    if (glbDebugSDLWindows ||decorationFlags & kWinDeco_RightBorder) {
        // Just outside the window, as the left border is: the first column in would be drawn over by the contents
        SDL_RenderLine(renderer, pxBottomRight.x, pxTopLeft.y, pxBottomRight.x, pxBottomRight.y+1);
    }

    if (glbDebugSDLWindows || decorationFlags & kWinDeco_DrawCaption) {
        // Need a font-class to store this - should be initalized by screen...
        auto &dcWin = GetWindowDC();
        dcWin.ResetDrawColors();    // nothing else sets this context's colours, and alike they'd draw a blank bar
        dcWin.FillLine(0, kTextAttributes::kInverted, ' ');
        dcWin.DrawStringWithAttributesAt(0, 0, kTextAttributes::kInverted, caption.c_str());
    }

    //SDL_RenderLine(renderer, pxTopLeft.x, pxTopLeft.y, pxBottomRight.x, pxBottomRight.y);
    SDL_SetRenderTarget(renderer, nullptr);

}

void SDLWindow::Refresh() {

    auto pixRect = SDLTranslate::RowColToPixel(windowRect);
    SDL_FRect dstRect = {(float)pixRect.TopLeft().x, (float)pixRect.TopLeft().y, (float)pixRect.Width(), (float)pixRect.Height()};

    SDL_SetRenderTarget(renderer, nullptr);
    if (windowBackBuffer != nullptr) {
        SDL_RenderTexture(renderer, windowBackBuffer, nullptr, &dstRect);
    }

    if (clientContext != nullptr) {
        auto pixRectClient = SDLTranslate::RowColToPixel(clientContext->GetRect());
        dstRect = {(float) pixRectClient.TopLeft().x, (float) pixRectClient.TopLeft().y, (float) pixRectClient.Width(),
                   (float) pixRectClient.Height()};

        if (clientBackBuffer != nullptr) {
            SDL_RenderTexture(renderer, clientBackBuffer, nullptr, &dstRect);
        }
    }
}

// The 'View' handles what is active and not and will set the cursor to the underlying window
// we can simply update the global cursor from here...
void SDLWindow::SetCursor(const Cursor &newCursor) {
    // Just set the global SDL cursor
    SDLCursor::Instance().SetCursor(newCursor,[this](const Cursor &c)->void {
        OnDrawCursor(c);
    });
    // Cache it locally so - not sure why right now..
    cursor = newCursor;
}

void SDLWindow::OnDrawCursor(const Cursor &caret) {
    //clientContext.
    if (clientContext == nullptr) {
        return;
    }
    if (!caret.isVisible) {
        return;
    }
    auto dc = static_cast<SDLDrawContext *>(clientContext);
    auto theme = Editor::Instance().GetTheme();

    // FillRect assumes the render target has been set..
    SDL_SetRenderTarget(renderer, dc->renderTarget);
    auto caretColor = theme->GetGlobalColors().GetColor("caret");
    dc->SetFGColor(caretColor);
    int x = caret.position.x;
    int y = caret.position.y;
    switch (caret.shape) {
        case Cursor::Shape::kBlock: {
            // Over the character, translucent so it stays readable
            auto blockColor = caretColor;
            blockColor.SetAlpha(0.5f);
            SDLColor(blockColor).Use(renderer);
            dc->FillRect((float)x, (float)y, 1, 1, true);
            break;
        }
        case Cursor::Shape::kUnderline:
            dc->DrawLineWithPixelOffset((float)x, (float)(y + 1), (float)(x + 1), (float)(y + 1), 0, -1);
            break;
        case Cursor::Shape::kBar:
            dc->DrawLine(x, y, x, y + 1);
            break;
    }
}

