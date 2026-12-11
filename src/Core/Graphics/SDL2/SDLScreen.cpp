//
// Created by gnilk on 29.03.23.
//
// We keep everything in editor coordinates (character row/col) until we must communicate with SDL
// Only the native window dimensions are stored in pixel coordinates (might change) - but for now that's how it is...
//
// Note: There are two code-paths available - one using textures and one using primary render target directly..
//
// Note2: I need a color repository (local for SDL) as NCurses is using a color macro and the DrawContext don't have
//        access to the Screen class...
//        This can be a singleton with a simple RegisterColor/GetColor
//

#include "SDLScreen.h"

#include <cmath>
#include "SDLWindow.h"
#include "SDLTranslate.h"
#include "SDLFontManager.h"
#include "SDLDrawContext.h"
#include "SDLCursor.h"
#include "SDLKeyboardDriver.h"

#include "Core/RuntimeConfig.h"
#include "Core/Config/Config.h"
#include "Core/Graphics/SystemFonts.h"
#include "Core/Graphics/WindowingVideoDriver.h"
#include "Core/Runloop.h"
#include "Core/MouseEvent.h"

#include <SDL2/SDL.h>
#include <SDL2/SDL_video.h>
#include "Core/Editor.h"


// Implementation lives in src/ext/stb/stb_impl.cpp — header only here.
#include "stb_image.h"


using namespace gedit;
using namespace gedit::SDL2;

#define WIDTH 1920
#define HEIGHT 1080


//static const std::string fontName = "Andale Mono.ttf";

// A density is a ratio of pixel sizes; a window a pixel off shouldn't rasterise the font again
static bool IsSameDensity(float a, float b) {
    return std::fabs(a - b) < 0.01f;
}

ScreenBase::Ref SDLScreen::Create() {
    auto instance = std::make_shared<SDLScreen>();
    return instance;
}


bool SDLScreen::Open() {

    logger = gnilk::Logger::GetLogger("SDL2Screen");

    logger->Debug("Opening window");
    SDL_version sdlVersion = {};
    SDL_GetVersion(&sdlVersion);
    logger->Debug("SDL Version: %d.%d.%d", sdlVersion.major, sdlVersion.minor, sdlVersion.patch);

    int nDrivers = SDL_GetNumVideoDrivers();
    logger->Debug("Available Video Drivers (%d):",nDrivers);
    for(int i=0;i<nDrivers;i++) {
        auto driverName = SDL_GetVideoDriver(i);
        logger->Debug("  %d:%s",i,driverName);
    }

    int err = SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS | SDL_INIT_HAPTIC);
    if (err) {
        logger->Error("SDL_Init, %s", SDL_GetError());
        fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
        return false;
    }

    logger->Debug("SDL initialized ok, video driver = %s", SDL_GetCurrentVideoDriver());
    if (!IsWindowingVideoDriver(SDL_GetCurrentVideoDriver())) {
        logger->Error("No desktop to open a window on (SDL video driver '%s')", SDL_GetCurrentVideoDriver());
        fprintf(stderr, "No desktop to open a window on (SDL video driver '%s' - no X11/Wayland display?)\n",
                SDL_GetCurrentVideoDriver());
        SDL_Quit();
        return false;
    }
    wakeEventType = SDL_RegisterEvents(1);
    if (wakeEventType == (Uint32)-1) {
        wakeEventType = SDL_USEREVENT;
    }

    int windowFlags = SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI;

    // Check SDL 'backend' to see if OPENGL/METAL/Other should be used...
    auto sdlBackend = Config::Instance()["sdl"].GetStr("backend", "opengl");
    if (sdlBackend == "opengl") {
        logger->Debug("Using backend: '%s'", sdlBackend.c_str());
        windowFlags |= SDL_WindowFlags::SDL_WINDOW_OPENGL;
    } else if (sdlBackend == "metal") {
        logger->Debug("Using backend: '%s'", sdlBackend.c_str());
        windowFlags |= SDL_WindowFlags::SDL_WINDOW_METAL;
    } else if (sdlBackend == "vulkan") {
        logger->Debug("Using backend: '%s'", sdlBackend.c_str());
        windowFlags |= SDL_WindowFlags::SDL_WINDOW_VULKAN;
    } else {
        logger->Error("Unknown backend ('%s'), using default", sdlBackend.c_str());
    }

    // Resolve startup geometry: the glue layer fed the requested (session) geometry in before Open();
    // the base class turns it into a sane on-screen rect (default + clamp using the display).
    int geoX = 0, geoY = 0;
    ResolveStartupGeometry(geoX, geoY, widthPixels, heightPixels);

    // FIXME: Need to determine how HighDPI stuff works...
    sdlWindow = SDL_CreateWindow("gedit", geoX, geoY, widthPixels, heightPixels,  windowFlags);
    if (sdlWindow == nullptr) {
        logger->Error("SDL_CreateWindow failed: %s", SDL_GetError());
        fprintf(stderr, "SDL_CreateWindow: %s\n", SDL_GetError());
        return false;
    }
    SetWindowIcon();
    sdlRenderer = SDL_CreateRenderer(sdlWindow, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (sdlRenderer == nullptr) {
        logger->Error("SDL_CreateRenderer failed: %s", SDL_GetError());
        fprintf(stderr, "SDL_CreateRenderer: %s\n", SDL_GetError());
        return false;
    }
    SDL_SetRenderDrawBlendMode(sdlRenderer, SDL_BLENDMODE_BLEND);

    // Report the geometry actually realised, so a window that is never moved/resized still persists its
    // position/size.
    ReportWindowGeometry();

    logger->Debug("Resolution: %d x %d", widthPixels, heightPixels);

    // Loads the font too - it is rasterised at the display's density
    ComputeScalingFactors();
    CreateTextures();
    return true;
}

void SDLScreen::SetWindowIcon() {
    if (sdlWindow == nullptr) {
        return;
    }
    // The icon ships as a regular asset (appicon.png) so it is found through the normal search
    // paths (dev resources/, installed share/goatedit, or the AppImage bundle).
    auto &assetLoader = RuntimeConfig::Instance().GetAssetLoader();
    auto iconAsset = assetLoader.LoadAsset("appicon.png");
    if (iconAsset == nullptr) {
        logger->Warning("App icon 'appicon.png' not found - window will have no icon");
        return;
    }

    int width = 0, height = 0, channels = 0;
    unsigned char *pixels = stbi_load_from_memory(
        iconAsset->GetPtrAs<const stbi_uc *>(), static_cast<int>(iconAsset->GetSize()),
        &width, &height, &channels, 4);   // force RGBA
    if (pixels == nullptr) {
        logger->Error("Failed to decode app icon: %s", stbi_failure_reason());
        return;
    }

    // stb returns tightly-packed R,G,B,A bytes; SDL_PIXELFORMAT_RGBA32 matches that byte order
    // on both endiannesses. SDL copies the pixels into the WM, so we free them right after.
    SDL_Surface *iconSurface = SDL_CreateRGBSurfaceWithFormatFrom(
        pixels, width, height, 32, 4 * width, SDL_PIXELFORMAT_RGBA32);
    if (iconSurface != nullptr) {
        SDL_SetWindowIcon(sdlWindow, iconSurface);
        SDL_FreeSurface(iconSurface);
    } else {
        logger->Error("SDL_CreateRGBSurfaceWithFormatFrom failed: %s", SDL_GetError());
    }
    stbi_image_free(pixels);
}

void SDLScreen::LoadFontFromTheme(float density) {
    // Resolve font name from theme
    auto currentTheme = Editor::Instance().GetTheme();
    if (currentTheme == nullptr) {
        logger->Error("Theme not loaded!!!!");
        return;
    }
    auto fontName = currentTheme->GetStr("font","Andale Mono.ttf");
    logger->Debug("Loading font: '%s'", fontName.c_str());

    // Load the font through the asset loader
    auto &assetLoader = RuntimeConfig::Instance().GetAssetLoader();
    auto fontAsset = assetLoader.LoadAsset(fontName);
    if (fontAsset == nullptr) {
        logger->Error("Unable to open font: '%s'\n", fontName.c_str());
        return;
    }
    auto font = SDLFont::Create(sdlRenderer, fontAsset->GetPtrAs<const uint8_t *>(), fontAsset->GetSize(), 18, density);

    if (font == nullptr) {
        logger->Error("Unable to load font: '%s'\n", fontName.c_str());
        return;
    }

    // Glyphs the font lacks (CJK, box drawing, symbols) from the fallback fonts, read when first needed
    auto fallbackNames = Config::Instance()["sdl"].GetSequenceOfStr("font_fallback");
    font->SetFallbackFiles(std::vector<std::filesystem::path>(fallbackNames.begin(), fallbackNames.end()));
    // ...and after them, whatever font the system would draw it with (docs/system-font-fallback.md)
    if (Config::Instance()["sdl"].GetBool("system_font_fallback", true)) {
        font->SetSystemFallback(SystemFonts::FindFaceFor);
    }
    // How heavy the text is drawn (hitlist #54) - 1 is the coverage as rasterised
    font->SetTextGamma((float)Config::Instance()["sdl"].GetValue<double>("text_gamma", 1.2));

    // Set the font active..
    SDLFontManager::Instance().SetActiveFont(std::move(font));

}

// This is called also from resize...
// Should perhaps take a look at this: https://discourse.libsdl.org/t/high-dpi-mode/34411
void SDLScreen::ComputeScalingFactors() {

    auto displayId = SDL_GetWindowDisplayIndex(sdlWindow);
    SDL_DisplayMode displayMode;
    SDL_GetDesktopDisplayMode(displayId, &displayMode);
    SDL_GetWindowSize(sdlWindow, &widthPixels, &heightPixels);
    float ddpi, vdpi, hdpi;
    SDL_GetDisplayDPI(displayId, &ddpi, &hdpi, &vdpi);

    //
    // The following is a bit convoluted but...
    // primary reason is to calculate rows/cols as the rest of the UI is driven by it..
    //
    logger->Debug("Resolution: %d x %d", widthPixels, heightPixels);
    logger->Debug("Display, pixels: %d x %d", displayMode.w, displayMode.h);

    // The glyphs are rasterised at the display's density, the layout below stays in logical pixels. The first call,
    // or a window moved to a display of another density, builds the font (again).
    float density = WindowPixelDensity();
    auto font = SDLFontManager::Instance().GetActiveFont();
    if ((font == nullptr) || !IsSameDensity(font->Density(), density)) {
        logger->Debug("Pixel density %f - rasterising the font for it", density);
        LoadFontFromTheme(density);
        font = SDLFontManager::Instance().GetActiveFont();
    }
    if (font == nullptr) {
        logger->Error("No font - can't lay out the screen");
        return;
    }

    pixelDensity = density;

    float line_margin = Config::Instance()["sdl"].GetInt("line_margin", 4);
    rows = heightPixels / (font->Baseline() + line_margin); // baseline = font->ascent * font->scale

    // subjective representation of average type of chars you might find in a something
    // small,wide,average type of chars
    std::string textToMeasure = "AaWwiI109 []{}/*.,\"";
    auto textWidth =  font->MeasureText(textToMeasure.c_str());
    auto fontWidthAverage = textWidth / (float)textToMeasure.length();
    cols = widthPixels / fontWidthAverage;

    logger->Debug("Font scaling factors:");
    logger->Debug("  Height: %d px (font: %d, line margin: %f)", (int)(font->Baseline() + line_margin), (int)font->Baseline(), line_margin);
    logger->Debug("  Width : %d px (based on average widht for '%s')", (int)fontWidthAverage, textToMeasure.c_str());

    logger->Debug("Text to Graphics defined as");
    logger->Debug("Rows=%d, Cols=%d", rows, cols);

    // Setup translation
    SDLTranslate::fac_x_to_rc = (float)cols / (float)(widthPixels);
    // The columns are whole, so a cell is a little wider than the font's advance - the text steps by the cell, not the
    // advance, or it falls behind the caret by up to a cell at the right edge (open-bugs #39)
    if (cols > 0) {
        font->SetCellWidth((float)widthPixels / (float)cols);
    }
    SDLTranslate::fac_y_to_rc = (float)rows / (float)(heightPixels);

    logger->Debug("Scaling factors = (%f,%f)", SDLTranslate::fac_x_to_rc, SDLTranslate::fac_y_to_rc);

    // Everything is drawn in logical pixels; the render scale maps them onto the screen's. The font's glyphs are
    // drawn at 1/density of their rasterised size, so they come out 1:1.
    logger->Debug("Render scale: %f", density);
    SDL_RenderSetScale(sdlRenderer, density, density);
}

float SDLScreen::WindowPixelDensity() {
    int windowWidth = 0, windowHeight = 0;
    int outputWidth = 0, outputHeight = 0;
    SDL_GetWindowSize(sdlWindow, &windowWidth, &windowHeight);
    if ((windowWidth <= 0) || (SDL_GetRendererOutputSize(sdlRenderer, &outputWidth, &outputHeight) != 0) || (outputWidth <= 0)) {
        return 1.0f;
    }
    return (float)outputWidth / (float)windowWidth;
}

void SDLScreen::CreateTextures() {

    SDL_GetWindowSize(sdlWindow, &widthPixels, &heightPixels);

    if (sdlScreenAsSurface != nullptr) {
        SDL_FreeSurface(sdlScreenAsSurface);
    }
    if (sdlScreenAsTexture != nullptr) {
        SDL_DestroyTexture(sdlScreenAsTexture);
    }
    // Note: Might not need this can perhaps use: SDL_LockTextureToSurface
    sdlScreenAsSurface = SDL_CreateRGBSurfaceWithFormat(0, widthPixels, heightPixels, 0, SDL_PIXELFORMAT_RGBA32);
    sdlScreenAsTexture = SDL_CreateTexture(sdlRenderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STREAMING, widthPixels, heightPixels);


}


void SDLScreen::OnSizeChanged() {
    logger->Debug("Size changed!!!");
    logger->Debug("Recomputing scaling factors and recreating tetxures");
    ComputeScalingFactors();
    CreateTextures();
    ReportWindowGeometry();
    logger->Debug("ReInitialize UI!");
    RuntimeConfig::Instance().GetRootView().Resize();
    RuntimeConfig::Instance().GetRootView().InvalidateAll();

    // This a mechanism we can use to trigger a redraw in the main run-loop..
    // Just post a message, but we don't care about the callback - so an empty lambda..
    RuntimeConfig::Instance().GetRootView().PostMessage([](){});
}

// A resize changes the pixel size too, and has its own event - only a change of density is handled here
void SDLScreen::OnPixelSizeChanged() {
    auto font = SDLFontManager::Instance().GetActiveFont();
    if ((font != nullptr) && IsSameDensity(font->Density(), WindowPixelDensity())) {
        return;
    }
    logger->Debug("Pixel density changed");
    OnSizeChanged();
}

void SDLScreen::OnMoved() {
    logger->Debug("Window moved, reporting geometry to session");
    ReportWindowGeometry();
}

void SDLScreen::ReportWindowGeometry() {
    SDL_GetWindowSize(sdlWindow, &widthPixels, &heightPixels);
    int winXpos, winYpos;
    SDL_GetWindowPosition(sdlWindow, &winXpos, &winYpos);
    NotifyWindowGeometryChanged(winXpos, winYpos, widthPixels, heightPixels);
}

bool SDLScreen::GetPrimaryDisplayBounds(int &x, int &y, int &width, int &height) {
    SDL_Rect rect;
    if (SDL_GetDisplayUsableBounds(0, &rect) != 0) {
        return false;
    }
    x = rect.x;
    y = rect.y;
    width = rect.w;
    height = rect.h;
    return true;
}

void SDLScreen::Close() {
    FreePointerShapes();
    SDLFontManager::Instance().SetActiveFont(nullptr);
    SDL_Quit();
}

void SDLScreen::Clear() {
    SDL_SetRenderTarget(sdlRenderer, nullptr);
    auto theme = Editor::Instance().GetTheme();
    SDLColor bgColor(theme->GetGlobalColors().GetColor("background"));
    bgColor.Use(sdlRenderer);
    SDL_RenderClear(sdlRenderer);
}

void SDLScreen::Update() {
    // Enable this IF the keyboard emulator is enabled on macos!!!
    // SDL_Event event;
    // SDL_PollEvent(&event);
    // TMP TMP TMP..



    SDL_SetRenderTarget(sdlRenderer, nullptr);

    // MEGA TEST
//    SDLDrawContext dc = SDLDrawContext(renderer, nullptr, Rect(widthPixels, heightPixels));
//    SDL_SetRenderDrawColor(renderer, 0,0,0,0);
//    SDLColorRepository::Instance().UseBackgroundColor(renderer);
//    //SDL_SetRenderDrawColor(renderer, 46, 54, 62, 255);
//    SDL_RenderClear(renderer);
//    SDL_SetRenderDrawColor(renderer, 255,255,255, 255);
//    dc.DrawStringAt(0,0,"01 23 45 67 89 01 23 45 67 8901234567890123456789012345678901234567890123456789");
//    dc.DrawStringAt(1,1,"01 23 45 67 89 01 23 45 67 8901234567890123456789012345678901234567890123456789");
//    dc.DrawStringAt(2,2,"01 23 45 67 89 01 23 45 67 8901234567890123456789012345678901234567890123456789");
//    dc.DrawStringAt(3,3,"01 23 45 67 89 01 23 45 67 8901234567890123456789012345678901234567890123456789");
//    dc.DrawStringAt(4,4,"01 23 45 67 89 01 23 45 67 8901234567890123456789012345678901234567890123456789");


    SDLCursor::Instance().Draw();
    SDL_RenderPresent(sdlRenderer);


#ifdef GEDIT_LINUX
    // This is horribly slow on macos - now quite sure why I do it..
    SDL_RenderReadPixels(sdlRenderer, nullptr, sdlScreenAsSurface->format->format, sdlScreenAsSurface->pixels, sdlScreenAsSurface->pitch);
#endif
    // Not quite sure what this is supposed to do...
    // Most SDL example has a small delay - assume they just want 'yield' in order to avoid 100% CPU usage...
    // Verify if this delay should be preset on Linux...
    //SDL_Delay(1000/60);
}

bool SDLScreen::UpdateClipboardData() {
    auto utfClipboardText = SDL_GetClipboardText();
    if (utfClipboardText == nullptr) {
        return false;
    }

    auto &myClipboard = Editor::Instance().GetClipBoard();
    auto result = myClipboard.CopyFromExternal(utfClipboardText);

    // We need to free the clip board data
    SDL_free(utfClipboardText);
    return result;

}

void SDLScreen::CopyToTexture() {
    SDL_UpdateTexture(sdlScreenAsTexture, nullptr, sdlScreenAsSurface->pixels, sdlScreenAsSurface->pitch);
}
void SDLScreen::ClearWithTexture() {
    Clear();
    SDL_SetRenderTarget(sdlRenderer, nullptr);
    SDL_RenderCopy(sdlRenderer, sdlScreenAsTexture, nullptr, nullptr);
}

void SDLScreen::BeginRefreshCycle() {
    SDL_SetRenderTarget(sdlRenderer, nullptr);
}

void SDLScreen::EndRefreshCycle() {

}

WindowBase *SDLScreen::CreateWindow(const gedit::Rect &rect, WindowBase::kWinFlags flags, WindowBase::kWinDecoration decoFlags) {
    auto window = new SDLWindow(rect);
    window->renderer = sdlRenderer;
    window->Initialize(flags, decoFlags);
    return window;
}

WindowBase *SDLScreen::UpdateWindow(WindowBase *targetWindow, const gedit::Rect &rect, WindowBase::kWinFlags flags, WindowBase::kWinDecoration decoFlags) {
    auto sdlWindowPtr = static_cast<SDLWindow *>(targetWindow);
    sdlWindowPtr->Update(rect, flags, decoFlags);
    return targetWindow;
}

gedit::Rect SDLScreen::Dimensions() {
    Rect rect(cols, rows);
    return rect;
}

// A cell in logical pixels (the translation's factors), times the density
bool SDLScreen::CellSizeInPixels(float &width, float &height) {
    if ((cols <= 0) || (rows <= 0)) {
        return false;
    }
    width = SDLTranslate::ColToXPos(1) * pixelDensity;
    height = SDLTranslate::RowToYPos(1) * pixelDensity;
    return true;
}

// PollEvents is the single SDL event pump for all platforms.
// It must be called from the main thread (Cocoa/SDL requirement on macOS).
// Blocks up to ~250 ms waiting for events, then drains the queue.
// Keyboard events are translated by SDLKeyboardDriver and posted to the Runloop.
// Window and clipboard events are handled directly here.
void SDLScreen::PollEvents() {
    SDL_WaitEventTimeout(nullptr, 250);

    auto keyDriver = std::static_pointer_cast<SDLKeyboardDriver>(
        RuntimeConfig::Instance().GetKeyboard());

    SDL_Event event;
    while (SDL_PollEvent(&event)) {
        if (event.type == wakeEventType) {
            // Posts from here on need a new wake-up; what was posted before is processed in this pass
            isWakePending = false;
            continue;
        }
        switch (event.type) {
            case SDL_QUIT:
                // The editor's own quit: main leaves the loop and closes the screen (fonts, then SDL). An exit() here
                // ran the statics after SDL_Quit - ~SDLFontManager freed its textures on a dead renderer (#49).
                Runloop::StopRunLoop();
                break;

            case SDL_KEYDOWN:
            case SDL_TEXTINPUT: {
                auto kp = keyDriver->ProcessEvent(event);
                if (kp.has_value() && kp->IsAnyValid()) {
                    KeyPress captured = *kp;
                    Runloop::PostMessage(0, [captured](uint32_t) {
                        Runloop::ProcessKeyPress(captured);
                    });
                }
                break;
            }

            case SDL_MOUSEBUTTONDOWN:
            case SDL_MOUSEBUTTONUP: {
                MouseEvent me;
                me.kind = (event.type == SDL_MOUSEBUTTONDOWN) ? MouseEvent::kMouseEventKind_Press : MouseEvent::kMouseEventKind_Release;
                SetMousePosition(me, (float)event.button.x, (float)event.button.y);
                me.button = event.button.button;
                me.modifiers = keyDriver->TranslateModifiers(SDL_GetModState());
                Runloop::PostMessage(0, [me](uint32_t) {
                    Runloop::ProcessMouseEvent(me);
                });
                break;
            }

            // A drag (a splitter, docs/usability-round.md §2; the minimap, §7): while a button is held. Every pixel
            // goes on - RootView passes a move within the same cell only to a drag that draws finer than cells. No
            // button: PostPointerMove. Keep in step with SDL3/SDLScreen.cpp.
            case SDL_MOUSEMOTION: {
                if (event.motion.state == 0) {
                    MouseEvent pointer;
                    SetMousePosition(pointer, (float)event.motion.x, (float)event.motion.y);
                    pointer.modifiers = keyDriver->TranslateModifiers(SDL_GetModState());
                    PostPointerMove(pointer);
                    break;
                }
                MouseEvent me;
                me.kind = MouseEvent::kMouseEventKind_Move;
                SetMousePosition(me, (float)event.motion.x, (float)event.motion.y);
                me.button = (event.motion.state & SDL_BUTTON_LMASK) ? SDL_BUTTON_LEFT
                          : (event.motion.state & SDL_BUTTON_MMASK) ? SDL_BUTTON_MIDDLE : SDL_BUTTON_RIGHT;
                me.modifiers = keyDriver->TranslateModifiers(SDL_GetModState());
                Runloop::PostMessage(0, [me](uint32_t) {
                    Runloop::ProcessMouseEvent(me);
                });
                break;
            }

            case SDL_MOUSEWHEEL: {
                MouseEvent me;
                me.kind = MouseEvent::kMouseEventKind_Wheel;
                SetMousePosition(me, (float)event.wheel.mouseX, (float)event.wheel.mouseY);
                me.wheelDelta = event.wheel.y;
                me.modifiers = keyDriver->TranslateModifiers(SDL_GetModState());
                Runloop::PostMessage(0, [me](uint32_t) {
                    Runloop::ProcessMouseEvent(me);
                });
                break;
            }

            case SDL_WINDOWEVENT:
                if (event.window.event == SDL_WINDOWEVENT_RESIZED) {
                    logger->Debug("SDL_EVENT_WINDOW_RESIZED");
                    OnSizeChanged();
                } else if (event.window.event == SDL_WINDOWEVENT_MOVED) {
                    logger->Debug("SDL_EVENT_WINDOW_MOVED");
                    OnMoved();
                } else if (event.window.event == SDL_WINDOWEVENT_SIZE_CHANGED) {
                    // The window went to a display of another density (keep in step with SDL3/SDLScreen.cpp)
                    OnPixelSizeChanged();
                }
#if SDL_VERSION_ATLEAST(2, 0, 18)
                else if (event.window.event == SDL_WINDOWEVENT_DISPLAY_CHANGED) {
                    OnPixelSizeChanged();
                }
#endif
                break;

            case SDL_CLIPBOARDUPDATE:
                logger->Debug("SDL_EVENT_CLIPBOARDUPDATE!!!");
                if (SDL_HasClipboardText()) {
                    auto clipBoardText = SDL_GetClipboardText();
                    Editor::Instance().GetClipBoard().CopyFromExternal(clipBoardText);
                    SDL_free(clipBoardText);
                }
                break;

            default:
                break;
        }
    }
}

// SDL_PushEvent is thread-safe; the waiting SDL_WaitEventTimeout returns for it
void SDLScreen::WakeUp() {
    if (isWakePending.exchange(true)) {
        return;
    }
    SDL_Event event = {};
    event.type = wakeEventType;
    SDL_PushEvent(&event);
}

void SDLScreen::PostPointerMove(MouseEvent &pointer) {
    if ((pointer.x == hoverCellX) && (pointer.y == hoverCellY) && (pointer.modifiers == hoverModifiers)) {
        return;
    }
    hoverCellX = pointer.x;
    hoverCellY = pointer.y;
    hoverModifiers = pointer.modifiers;
    pointer.kind = (pointer.modifiers == 0) ? MouseEvent::kMouseEventKind_Hover : MouseEvent::kMouseEventKind_Move;
    pointer.button = MouseEvent::kButtonNone;
    Runloop::PostMessage(0, [pointer](uint32_t) {
        Runloop::ProcessMouseEvent(pointer);
    });
}

// Keep in step with SDL3/SDLScreen.cpp
void SDLScreen::SetPointerShape(kPointerShape shape) {
    static const SDL_SystemCursor systemCursors[] = {
        SDL_SYSTEM_CURSOR_ARROW, SDL_SYSTEM_CURSOR_IBEAM, SDL_SYSTEM_CURSOR_SIZEWE, SDL_SYSTEM_CURSOR_SIZENS,
    };
    auto idx = (size_t)shape;
    if (idx >= std::size(pointerShapes)) {
        return;
    }
    if (pointerShapes[idx] == nullptr) {
        pointerShapes[idx] = SDL_CreateSystemCursor(systemCursors[idx]);
    }
    if (pointerShapes[idx] != nullptr) {
        SDL_SetCursor(pointerShapes[idx]);
    }
}

void SDLScreen::FreePointerShapes() {
    for (auto &pointerShape : pointerShapes) {
        if (pointerShape != nullptr) {
            SDL_FreeCursor(pointerShape);
            pointerShape = nullptr;
        }
    }
}

// The cell under a window position (logical pixels), and where in that cell it is
void SDLScreen::SetMousePosition(MouseEvent &mouseEvent, float pixelX, float pixelY) {
    float col = pixelX;
    float row = pixelY;
    SDLTranslate::PixelToRowCol(col, row);
    mouseEvent.x = (int)std::floor(col);
    mouseEvent.y = (int)std::floor(row);
    mouseEvent.subCellX = col - std::floor(col);
    mouseEvent.subCellY = row - std::floor(row);
}
