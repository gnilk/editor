//
// Created by gnilk on 29.03.23.
//

#ifndef EDITOR_SDL3_SDLSCREEN_H
#define EDITOR_SDL3_SDLSCREEN_H

//#include <vector>
//#include <utility>
//#include <utility>
//#include <map>

#include <atomic>
#include <memory>
#include <SDL3/SDL.h>

#include "Core/UI/Graphics/ScreenBase.h"
#include "Core/MouseEvent.h"
#include "Core/UI/Graphics/WindowBase.h"
#include "Core/Rect.h"
#include "SDLTextureCache.h"
#include "logger.h"
namespace gedit::SDL3 {
    class SDLScreen : public ScreenBase {
    public:
        SDLScreen() = default;
        virtual ~SDLScreen() = default;

        static ScreenBase::Ref Create();


        bool Open() override;
        void Close() override;
        void Clear() override;
        void Update() override;
        bool UpdateClipboardData() override;

        void CopyToTexture() override;
        void ClearWithTexture() override;

        void BeginRefreshCycle() override;
        void EndRefreshCycle() override;
        WindowBase *CreateWindow(const gedit::Rect &rect, WindowBase::kWinFlags flags, WindowBase::kWinDecoration decoFlags) override;
        WindowBase *UpdateWindow(WindowBase *targetWindow, const gedit::Rect &rect, WindowBase::kWinFlags flags, WindowBase::kWinDecoration decoFlags) override;
        Rect Dimensions() override;
        bool CellSizeInPixels(float &width, float &height) override;
        float PixelDensity() override {
            return pixelDensity;
        }
        void OnSizeChanged() override;
        void OnMoved() override;
        void PollEvents() override;
        void WakeUp() override;
        void SetPointerShape(kPointerShape shape) override;
    protected:
        bool GetPrimaryDisplayBounds(int &x, int &y, int &width, int &height) override;
    private:
        void ComputeScalingFactors();
        void CreateTextures();
        // Screen pixels per logical pixel - the display scale: 2 on a Retina display, 1.5 for Windows at 150 % (there
        // the window is sized in screen pixels and the scale is the user's setting; on macOS it is the pixel density)
        float WindowPixelDensity();
        // Window coordinates (SDL's sizes, mouse positions) to logical pixels: 1 on macOS (window points are logical),
        // 1/scale on Windows (window coordinates are screen pixels)
        float WindowToLogical();
        // The window's size in logical pixels - what the layout works in
        void LogicalWindowSize(int &outWidth, int &outHeight);
        // The theme's font, rasterised for 'density' (docs/open-bugs.md #18)
        void LoadFontFromTheme(float density);
        // The window's pixel size changed - lay out again only when it is because the density did
        void OnPixelSizeChanged();
        void SetMousePosition(MouseEvent &mouseEvent, float pixelX, float pixelY);
        // No button held: a Hover without a modifier (the pointer's shape is all that follows it), a Move with one (what a
        // Cmd/Ctrl+click would open is underlined, hitlist #92) - only when the cell or the modifiers change
        void PostPointerMove(MouseEvent &pointer);
        void FreePointerShapes();
        // Load the app icon (appicon.png) via the asset loader and set it as the window/taskbar
        // icon. Without this the WM has no icon to show (ALT+TAB) unless a matching .desktop is
        // installed system-wide — which is not the case for an AppImage or a dev build.
        void SetWindowIcon();
        // Read the live SDL window geometry and report it into the session (in memory).
        void ReportWindowGeometry();

    private:
        gnilk::ILogger *logger = nullptr;
        SDL_Window* window = nullptr;
        // WakeUp's event (registered at init), and whether one is already queued - a burst of posts is one event
        uint32_t wakeEventType = 0;
        // The part of a notch the wheel has moved but not yet sent (SDL3 reports fractions)
        float wheelRemainder = 0;
        std::atomic<bool> isWakePending = false;
        SDL_Renderer* renderer = nullptr;
        // The images' textures, every window's draw context's (hitlist #66) - cleared before SDL goes
        std::unique_ptr<SDLTextureCache> textureCache;
        SDL_Texture* screenAsTexture = nullptr;
        SDL_Surface* screenAsSurface = nullptr;

        // Initialize screen dimensions to default values
        // This is in pixels
        int widthPixels = 1920;
        int heightPixels = 1080;
        // In characters (which is what the editor works with)
        int rows = 0;
        int cols = 0;
        float pixelDensity = 1.0f;      // screen pixels per logical pixel, as the font was built for
        float windowToLogical = 1.0f;   // WindowToLogical() as of the last layout - for the mouse

        // The system pointers, made the first time each is shown (docs/usability-round.md §2)
        SDL_Cursor *pointerShapes[4] = {};
        int hoverCellX = -1;
        int hoverCellY = -1;
        uint8_t hoverModifiers = 0;
        MouseEvent latestHover;             // the newest pointer position with no button nor modifier (main thread)
        bool isHoverPending = false;        // a hover is posted and not yet handled - a newer position replaces latestHover
    };
}


#endif //EDITOR_SDL3_SDLSCREEN_H
