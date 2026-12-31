//
// Created by gnilk on 29.03.23.
//
// We keep everything in editor coordinates (character row/col) until we must communicate with SDL
// Only the native window dimensions are stored in pixel coordinates (might change) - but for now that's how it is...
//
// Note: There are two code-paths available - one using textures and one using primary render target directly..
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
#include "Core/Editor.h"
#include "Core/MouseEvent.h"

#include <SDL3/SDL.h>

#ifdef GEDIT_MACOS
#include "Core/macOS/MacOSAppMenu.h"
#endif


// Implementation lives in src/ext/stb/stb_impl.cpp — header only here.
#include "stb_image.h"


using namespace gedit;
using namespace gedit::SDL3;

#define WIDTH 1920
#define HEIGHT 1080


// A density is a ratio of pixel sizes; a window a pixel off shouldn't rasterise the font again
static bool IsSameDensity(float a, float b) {
    return std::fabs(a - b) < 0.01f;
}

ScreenBase::Ref SDLScreen::Create() {
    auto instance = std::make_shared<SDLScreen>();
    return instance;
}


bool SDLScreen::Open() {

    logger = gnilk::Logger::GetLogger("SDL3Screen");
    logger->Debug("Opening window");
    logger->Debug("SDL version: %s", SDL_GetRevision());

    int nDrivers = SDL_GetNumVideoDrivers();
    logger->Debug("Available Video Drivers (%d):", nDrivers);
    for (int i = 0; i < nDrivers; i++) {
        logger->Debug("  %d:%s", i, SDL_GetVideoDriver(i));
    }

#if defined(GEDIT_MACOS)
    // Map the LEFT Option key to Alt so UI-navigation shortcuts (UINavigationModifier
    // is Alt = Option) deliver a real SDL_EVENT_KEY_DOWN. Without this, Cocoa dead-key
    // composition eats the keydown for composing Option+<letter> combos (e.g. Option+E
    // '´', Option+G '©' on some layouts) and only emits SDL_EVENT_TEXT_INPUT, so those
    // shortcuts silently never fire. RIGHT Option is left untouched so AltGr-style
    // composition ([ ] { } and accents) still works. Must be set before SDL_Init().
    SDL_SetHint(SDL_HINT_MAC_OPTION_AS_ALT, "only_left");
#endif

    // The identifier is the window's Wayland app_id and X11 WM_CLASS: the desktop matches it to the installed
    // com.gnilk.goatedit.desktop for the task bar's icon and name. Unset, SDL used the binary's name ('goatedit'), which
    // matches no .desktop file - the task bar guessed (an old icon, 2026-12-21). Must be set before SDL_Init().
    SDL_SetAppMetadata("GoatEdit", nullptr, "com.gnilk.goatedit");

    // Which desktop to open the window on (X11 or Wayland). Override priority: SDL_VIDEODRIVER, which the desktop may
    // export for every app, would otherwise beat it - VideoDriverHint leaves a deliberate one (offscreen) alone.
    auto videoDriverSetting = Config::Instance()["sdl"].GetStr("video_driver", "");
    auto videoDriverHint = VideoDriverHint(videoDriverSetting, Platform::Name(), Platform::GetEnvOr("SDL_VIDEODRIVER", ""));
    if (!videoDriverHint.empty()) {
        logger->Debug("Video drivers to try (sdl.video_driver '%s'): %s", videoDriverSetting.c_str(), videoDriverHint.c_str());
        SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, videoDriverHint.c_str(), SDL_HINT_OVERRIDE);
    }

    // SDL3: SDL_INIT_HAPTIC was removed; SDL_INIT_EVENTS is implied by SDL_INIT_VIDEO
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS)) {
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
    if (wakeEventType == 0) {
        wakeEventType = SDL_EVENT_USER;
    }

    // SDL3: SDL_WINDOW_ALLOW_HIGHDPI → SDL_WINDOW_HIGH_PIXEL_DENSITY
    SDL_WindowFlags windowFlags = SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY;

    auto sdlBackend = Config::Instance()["sdl"].GetStr("backend", "opengl");
    if (sdlBackend == "opengl") {
        logger->Debug("Using backend: '%s'", sdlBackend.c_str());
        windowFlags |= SDL_WINDOW_OPENGL;
    } else if (sdlBackend == "metal") {
        logger->Debug("Using backend: '%s'", sdlBackend.c_str());
        windowFlags |= SDL_WINDOW_METAL;
    } else if (sdlBackend == "vulkan") {
        logger->Debug("Using backend: '%s'", sdlBackend.c_str());
        windowFlags |= SDL_WINDOW_VULKAN;
    } else {
        logger->Error("Unknown backend ('%s'), using default", sdlBackend.c_str());
    }

    // Resolve startup geometry: the glue layer fed the requested (session) geometry in before Open();
    // the base class turns it into a sane on-screen rect (default + clamp using the display).
    int geoX = 0, geoY = 0;
    ResolveStartupGeometry(geoX, geoY, widthPixels, heightPixels);

    // SDL3: SDL_CreateWindow no longer takes x/y position
    window = SDL_CreateWindow("goatedit", widthPixels, heightPixels, windowFlags);
    if (!window) {
        logger->Error("SDL_CreateWindow failed: %s", SDL_GetError());
        fprintf(stderr, "SDL_CreateWindow: %s\n", SDL_GetError());
        return false;
    }
    SDL_SetWindowPosition(window, geoX, geoY);
    SetWindowIcon();
#ifdef GEDIT_MACOS
    // SDL's Window > Close is Cmd+W, which closes a terminal tab here - and the menu closed the window too (a quit)
    MacOSAppMenu::DropCloseKey();
#endif

    // Enable the screensaver - SDL blocks it by default - but in this case it makes sense..
    if (!SDL_ScreenSaverEnabled()) {
        logger->Warning("Screenserver disable, enabling again");
        SDL_EnableScreenSaver();
    }

    // SDL3: SDL_RENDERER_ACCELERATED removed (default); SDL_RENDERER_PRESENTVSYNC kept
    renderer = SDL_CreateRenderer(window, nullptr);
    if (!renderer) {
        logger->Error("SDL_CreateRenderer failed: %s", SDL_GetError());
        fprintf(stderr, "SDL_CreateRenderer: %s\n", SDL_GetError());
        return false;
    }
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
    SDL_SetRenderVSync(renderer, 1);
    textureCache = CreateTextureCache(renderer);

    // Report the geometry actually realised, so a window that is never moved/resized still persists its
    // position/size.
    ReportWindowGeometry();

    logger->Debug("Resolution: %d x %d", widthPixels, heightPixels);

    // SDL3: text input now requires the window pointer
    SDL_StartTextInput(window);

    // Loads the font too - it is rasterised at the display's density
    ComputeScalingFactors();
    CreateTextures();

    // Sanity check..
    if (!SDL_ScreenSaverEnabled()) {
        logger->Error("Sanity check, end of SDL3 Initialization - screenserver still disabled, enabling again");
        SDL_EnableScreenSaver();
    }

    return true;
}

void SDLScreen::SetWindowIcon() {
    if (window == nullptr) {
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
    // SDL3: SDL_CreateSurfaceFrom(w, h, format, pixels, pitch); free with SDL_DestroySurface.
    SDL_Surface *iconSurface = SDL_CreateSurfaceFrom(
        width, height, SDL_PIXELFORMAT_RGBA32, pixels, 4 * width);
    if (iconSurface != nullptr) {
        SDL_SetWindowIcon(window, iconSurface);
        SDL_DestroySurface(iconSurface);
    } else {
        logger->Error("SDL_CreateSurfaceFrom failed: %s", SDL_GetError());
    }
    stbi_image_free(pixels);
}

void SDLScreen::LoadFontFromTheme(float density) {
    auto currentTheme = Editor::Instance().GetTheme();
    if (currentTheme == nullptr) {
        logger->Error("Theme not loaded!!!!");
        return;
    }
    auto fontName = currentTheme->GetStr("font", "Andale Mono.ttf");
    logger->Debug("Loading font: '%s'", fontName.c_str());

    auto &assetLoader = RuntimeConfig::Instance().GetAssetLoader();
    auto fontAsset = assetLoader.LoadAsset(fontName);
    if (fontAsset == nullptr) {
        logger->Error("Unable to open font: '%s'\n", fontName.c_str());
        return;
    }
    auto font = SDLFont::Create(renderer, fontAsset->GetPtrAs<const uint8_t *>(), fontAsset->GetSize(), 18, density);

    if (font == nullptr) {
        logger->Error("Unable to load font: '%s'\n", fontName.c_str());
        return;
    }

    // Glyphs the font lacks (CJK, box drawing, symbols) from the fallback fonts, read when first needed; after them,
    // whatever font the system would draw it with (docs/system-font-fallback.md); how heavy the text is drawn (hitlist
    // #54) - 1 is the coverage as rasterised. The same for the face at other sizes (the graph view's zoomed text).
    auto fallbackNames = Config::Instance()["sdl"].GetSequenceOfStr("font_fallback");
    std::vector<std::filesystem::path> fallbackFiles(fallbackNames.begin(), fallbackNames.end());
    bool isSystemFallback = Config::Instance()["sdl"].GetBool("system_font_fallback", true);
    auto textGamma = (float)Config::Instance()["sdl"].GetValue<double>("text_gamma", 1.2);
    auto setUp = [fallbackFiles, isSystemFallback, textGamma](SDLFont &newFont) {
        newFont.SetFallbackFiles(fallbackFiles);
        if (isSystemFallback) {
            newFont.SetSystemFallback(SystemFonts::FindFaceFor);
        }
        newFont.SetTextGamma(textGamma);
    };
    setUp(*font);

    auto bytes = fontAsset->GetPtrAs<const uint8_t *>();
    SDLFontManager::Instance().SetActiveFont(std::move(font));
    SDLFontManager::Instance().SetFontSource(renderer, std::vector<uint8_t>(bytes, bytes + fontAsset->GetSize()), density, setUp);
}

// Called also from resize.
void SDLScreen::ComputeScalingFactors() {

    LogicalWindowSize(widthPixels, heightPixels);
    windowToLogical = WindowToLogical();

    auto displayId = SDL_GetDisplayForWindow(window);
    auto displayMode = SDL_GetDesktopDisplayMode(displayId);

    logger->Debug("Resolution: %d x %d", widthPixels, heightPixels);
    if (displayMode) {
        // SDL3: pixel_density replaces the old pixel_w/pixel_h and display_scale fields
        logger->Debug("Display: %d x %d, pixel_density: %f", displayMode->w, displayMode->h, displayMode->pixel_density);
    }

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
    rows = heightPixels / (font->Baseline() + line_margin);

    std::string textToMeasure = "AaWwiI109 []{}/*.,\"";
    auto textWidth = font->MeasureText(textToMeasure.c_str());
    auto fontWidthAverage = textWidth / (float)textToMeasure.length();
    cols = widthPixels / fontWidthAverage;

    logger->Debug("Font scaling factors:");
    logger->Debug("  Height: %d px (font: %d, line margin: %f)", (int)(font->Baseline() + line_margin), (int)font->Baseline(), line_margin);
    logger->Debug("  Width : %d px (based on average width for '%s')", (int)fontWidthAverage, textToMeasure.c_str());
    logger->Debug("Rows=%d, Cols=%d", rows, cols);

    SDLTranslate::fac_x_to_rc = (float)cols / (float)widthPixels;
    // The columns are whole, so a cell is a little wider than the font's advance - the text steps by the cell, not the
    // advance, or it falls behind the caret by up to a cell at the right edge (open-bugs #39)
    if (cols > 0) {
        font->SetCellWidth((float)widthPixels / (float)cols);
    }
    SDLTranslate::fac_y_to_rc = (float)rows / (float)heightPixels;
    SDLTranslate::density = density;

    logger->Debug("Scaling factors = (%f,%f)", SDLTranslate::fac_x_to_rc, SDLTranslate::fac_y_to_rc);

    // Everything is drawn in logical pixels; the render scale maps them onto the screen's. The font's glyphs are
    // drawn at 1/density of their rasterised size, so they come out 1:1.
    logger->Debug("Render scale: %f", density);
    SDL_SetRenderScale(renderer, density, density);
}

float SDLScreen::WindowPixelDensity() {
    float scale = SDL_GetWindowDisplayScale(window);
    if (scale > 0.0f) {
        return scale;
    }
    float density = SDL_GetWindowPixelDensity(window);
    return (density > 0.0f) ? density : 1.0f;
}

float SDLScreen::WindowToLogical() {
    float density = SDL_GetWindowPixelDensity(window);
    if (density <= 0.0f) {
        density = 1.0f;
    }
    return density / WindowPixelDensity();
}

void SDLScreen::LogicalWindowSize(int &outWidth, int &outHeight) {
    int width = 0;
    int height = 0;
    SDL_GetWindowSize(window, &width, &height);
    float factor = WindowToLogical();
    outWidth = (int)std::lround((float)width * factor);
    outHeight = (int)std::lround((float)height * factor);
}

void SDLScreen::CreateTextures() {

    LogicalWindowSize(widthPixels, heightPixels);

    if (screenAsSurface != nullptr) {
        SDL_DestroySurface(screenAsSurface);
    }
    if (screenAsTexture != nullptr) {
        SDL_DestroyTexture(screenAsTexture);
    }
    screenAsSurface = SDL_CreateSurface(widthPixels, heightPixels, SDL_PIXELFORMAT_RGBA32);
    screenAsTexture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STREAMING, widthPixels, heightPixels);
}


void SDLScreen::OnSizeChanged() {
    logger->Debug("Size changed — recomputing scaling factors and recreating textures");
    ComputeScalingFactors();
    CreateTextures();
    ReportWindowGeometry();
    logger->Debug("ReInitialize UI!");
    RuntimeConfig::Instance().GetRootView().Resize();
    RuntimeConfig::Instance().GetRootView().InvalidateAll();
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

// In window coordinates - what SDL takes back when the session restores the window
void SDLScreen::ReportWindowGeometry() {
    int winWidth = 0;
    int winHeight = 0;
    SDL_GetWindowSize(window, &winWidth, &winHeight);
    int winXpos, winYpos;
    SDL_GetWindowPosition(window, &winXpos, &winYpos);
    NotifyWindowGeometryChanged(winXpos, winYpos, winWidth, winHeight);
}

bool SDLScreen::GetPrimaryDisplayBounds(int &x, int &y, int &width, int &height) {
    SDL_DisplayID display = SDL_GetPrimaryDisplay();
    if (display == 0) {
        return false;
    }
    SDL_Rect rect;
    if (!SDL_GetDisplayUsableBounds(display, &rect)) {
        return false;
    }
    x = rect.x;
    y = rect.y;
    width = rect.w;
    height = rect.h;
    return true;
}

void SDLScreen::Close() {
    // SDL3: SDL_StopTextInput requires the window pointer
    SDL_StopTextInput(window);
    FreePointerShapes();
    SDLFontManager::Instance().SetActiveFont(nullptr);
    textureCache.reset();
    SDL_Quit();
}

void SDLScreen::Clear() {
    SDL_SetRenderTarget(renderer, nullptr);
    auto theme = Editor::Instance().GetTheme();
    SDLColor bgColor(theme->GetGlobalColors().GetColor("background"));
    bgColor.Use(renderer);
    SDL_RenderClear(renderer);
}

void SDLScreen::Update() {
    SDL_SetRenderTarget(renderer, nullptr);
    SDLCursor::Instance().Draw();
    SDL_RenderPresent(renderer);
    if (textureCache != nullptr) {
        textureCache->Trim(TextureCacheNow());
    }
    // SDL3: SDL_RenderReadPixels signature changed (returns SDL_Surface*, no pixel buffer args).
    // The Linux-only readback used in SDL2 is omitted here; add back if needed with the new API.
}

bool SDLScreen::UpdateClipboardData() {
    auto utfClipboardText = SDL_GetClipboardText();
    if (utfClipboardText == nullptr) {
        return false;
    }
    auto &myClipboard = Editor::Instance().GetClipBoard();
    auto result = myClipboard.CopyFromExternal(utfClipboardText);
    // We must free - was leaking memory here...
    SDL_free(utfClipboardText);
    return result;;
}

void SDLScreen::CopyToTexture() {
    SDL_UpdateTexture(screenAsTexture, nullptr, screenAsSurface->pixels, screenAsSurface->pitch);
}

void SDLScreen::ClearWithTexture() {
    Clear();
    SDL_SetRenderTarget(renderer, nullptr);
    SDL_RenderTexture(renderer, screenAsTexture, nullptr, nullptr);
}

void SDLScreen::BeginRefreshCycle() {
    SDL_SetRenderTarget(renderer, nullptr);
}

void SDLScreen::EndRefreshCycle() {

}

WindowBase *SDLScreen::CreateWindow(const gedit::Rect &rect, WindowBase::kWinFlags flags, WindowBase::kWinDecoration decoFlags) {
    auto win = new SDLWindow(rect);
    win->renderer = renderer;
    win->textureCache = textureCache.get();
    win->Initialize(flags, decoFlags);
    return win;
}

WindowBase *SDLScreen::UpdateWindow(WindowBase *targetWindow, const gedit::Rect &rect, WindowBase::kWinFlags flags, WindowBase::kWinDecoration decoFlags) {
    auto sdlWin = static_cast<SDLWindow *>(targetWindow);
    sdlWin->Update(rect, flags, decoFlags);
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
// Must be called from the main thread (Cocoa/SDL requirement on macOS).
// Blocks up to ~250 ms waiting for events, then drains the queue.
// SDL3 uses flat per-window event types instead of SDL_WINDOWEVENT + sub-event.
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
            case SDL_EVENT_QUIT:
                // The editor's own quit: main leaves the loop and closes the screen (fonts, then SDL). An exit() here
                // ran the statics after SDL_Quit - ~SDLFontManager freed its textures on a dead renderer (#49).
                Runloop::StopRunLoop();
                break;

            case SDL_EVENT_KEY_DOWN:
            case SDL_EVENT_TEXT_INPUT: {
                auto kp = keyDriver->ProcessEvent(event);
                if (kp.has_value() && kp->IsAnyValid()) {
                    KeyPress captured = *kp;
                    Runloop::PostMessage(0, [captured](uint32_t) {
                        Runloop::ProcessKeyPress(captured);
                    });
                }
                break;
            }

            case SDL_EVENT_MOUSE_BUTTON_DOWN:
            case SDL_EVENT_MOUSE_BUTTON_UP: {
                MouseEvent me;
                me.kind = (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN) ? MouseEvent::kMouseEventKind_Press : MouseEvent::kMouseEventKind_Release;
                SetMousePosition(me, event.button.x, event.button.y);
                me.button = event.button.button;
                me.modifiers = keyDriver->TranslateModifiers(SDL_GetModState());
                Runloop::PostMessage(0, [me](uint32_t) {
                    Runloop::ProcessMouseEvent(me);
                });
                break;
            }

            // A drag (a splitter, docs/usability-round.md §2; the minimap, §7): while a button is held. Every pixel
            // goes on - RootView passes a move within the same cell only to a drag that draws finer than cells. No
            // button: PostPointerMove. Keep in step with SDL2/SDLScreen.cpp.
            case SDL_EVENT_MOUSE_MOTION: {
                if (event.motion.state == 0) {
                    MouseEvent pointer;
                    SetMousePosition(pointer, event.motion.x, event.motion.y);
                    pointer.modifiers = keyDriver->TranslateModifiers(SDL_GetModState());
                    PostPointerMove(pointer);
                    break;
                }
                MouseEvent me;
                me.kind = MouseEvent::kMouseEventKind_Move;
                SetMousePosition(me, event.motion.x, event.motion.y);
                me.button = (event.motion.state & SDL_BUTTON_LMASK) ? SDL_BUTTON_LEFT
                          : (event.motion.state & SDL_BUTTON_MMASK) ? SDL_BUTTON_MIDDLE : SDL_BUTTON_RIGHT;
                me.modifiers = keyDriver->TranslateModifiers(SDL_GetModState());
                Runloop::PostMessage(0, [me](uint32_t) {
                    Runloop::ProcessMouseEvent(me);
                });
                break;
            }

            case SDL_EVENT_MOUSE_WHEEL: {
                MouseEvent me;
                me.kind = MouseEvent::kMouseEventKind_Wheel;
                SetMousePosition(me, event.wheel.mouse_x, event.wheel.mouse_y);
                // A trackpad / Magic Mouse reports fractions of a notch: add them up for wheelDelta, whole notches, or a
                // slow scroll does nothing and a fast one jumps. The fractions go too (wheelX / wheelY), for a view that
                // moves smoothly (the image view) - a view that scrolls by notches takes nothing from a wheelDelta of 0.
                wheelRemainder += event.wheel.y;
                me.wheelDelta = (int)wheelRemainder;
                wheelRemainder -= (float)me.wheelDelta;
                me.wheelX = event.wheel.x;
                me.wheelY = event.wheel.y;
                if ((me.wheelX == 0.0f) && (me.wheelY == 0.0f)) {
                    break;
                }
                me.modifiers = keyDriver->TranslateModifiers(SDL_GetModState());
                Runloop::PostMessage(0, [me](uint32_t) {
                    Runloop::ProcessMouseEvent(me);
                });
                break;
            }

#if SDL_VERSION_ATLEAST(3, 4, 0)
            // A trackpad pinch (SDL 3.4) - the image view zooms with it. The event says no position: the pointer's.
            case SDL_EVENT_PINCH_UPDATE: {
                MouseEvent me;
                me.kind = MouseEvent::kMouseEventKind_Pinch;
                float pointerX = 0.0f;
                float pointerY = 0.0f;
                SDL_GetMouseState(&pointerX, &pointerY);
                SetMousePosition(me, pointerX, pointerY);
                me.pinchScale = event.pinch.scale;
                if ((me.pinchScale <= 0.0f) || (me.pinchScale == 1.0f)) {
                    break;
                }
                me.modifiers = keyDriver->TranslateModifiers(SDL_GetModState());
                Runloop::PostMessage(0, [me](uint32_t) {
                    Runloop::ProcessMouseEvent(me);
                });
                break;
            }
#endif

            // SDL3: window sub-events are now first-class event types
            case SDL_EVENT_WINDOW_RESIZED:
                logger->Debug("SDL_EVENT_WINDOW_RESIZED");
                OnSizeChanged();
                break;

            // The window went to a display of another density (keep in step with SDL2/SDLScreen.cpp)
            case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
            case SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED:
                OnPixelSizeChanged();
                break;

            case SDL_EVENT_WINDOW_MOVED:
                logger->Debug("SDL_EVENT_WINDOW_MOVED");
                OnMoved();
                break;

            case SDL_EVENT_CLIPBOARD_UPDATE:
                logger->Debug("SDL_EVENT_CLIPBOARD_UPDATE");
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

// No button held. A modifier held: a move a cell at a time. None: a hover at every position, within a cell too - the
// graph view hit-tests rows about a cell high, and the position a cell was entered at picked the row above / below
// (2026-12-31, the user on the raytracer's Options box). A hover not yet handled takes the newer position: at most one
// waits, so moving the mouse never floods the queue.
void SDLScreen::PostPointerMove(MouseEvent &pointer) {
    bool isSameCell = (pointer.x == hoverCellX) && (pointer.y == hoverCellY) && (pointer.modifiers == hoverModifiers);
    if (isSameCell && (pointer.modifiers != 0)) {
        return;
    }
    hoverCellX = pointer.x;
    hoverCellY = pointer.y;
    hoverModifiers = pointer.modifiers;
    pointer.button = MouseEvent::kButtonNone;
    if (pointer.modifiers != 0) {
        pointer.kind = MouseEvent::kMouseEventKind_Move;
        Runloop::PostMessage(0, [pointer](uint32_t) {
            Runloop::ProcessMouseEvent(pointer);
        });
        return;
    }
    pointer.kind = MouseEvent::kMouseEventKind_Hover;
    latestHover = pointer;
    if (isHoverPending) {
        return;
    }
    isHoverPending = true;
    Runloop::PostMessage(0, [this](uint32_t) {
        isHoverPending = false;
        auto hover = latestHover;
        Runloop::ProcessMouseEvent(hover);
    });
}

// Keep in step with SDL2/SDLScreen.cpp
void SDLScreen::SetPointerShape(kPointerShape shape) {
    static const SDL_SystemCursor systemCursors[] = {
        SDL_SYSTEM_CURSOR_DEFAULT, SDL_SYSTEM_CURSOR_TEXT, SDL_SYSTEM_CURSOR_EW_RESIZE, SDL_SYSTEM_CURSOR_NS_RESIZE,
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
            SDL_DestroyCursor(pointerShape);
            pointerShape = nullptr;
        }
    }
}

// The cell under a window position (logical pixels), and where in that cell it is
// SDL's mouse position is in window coordinates - logical first (Windows' are screen pixels)
void SDLScreen::SetMousePosition(MouseEvent &mouseEvent, float pixelX, float pixelY) {
    float col = pixelX * windowToLogical;
    float row = pixelY * windowToLogical;
    SDLTranslate::PixelToRowCol(col, row);
    mouseEvent.x = (int)std::floor(col);
    mouseEvent.y = (int)std::floor(row);
    mouseEvent.subCellX = col - std::floor(col);
    mouseEvent.subCellY = row - std::floor(row);
}
