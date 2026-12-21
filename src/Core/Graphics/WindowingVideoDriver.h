//
// Which SDL video drivers put a window on a desktop (#49).
//

#ifndef GEDIT_WINDOWINGVIDEODRIVER_H
#define GEDIT_WINDOWINGVIDEODRIVER_H

#include <cstring>
#include <string>
#include <string_view>
#include "Core/Platform.h"

namespace gedit {
    // The SDL video driver list for the 'sdl.video_driver' setting (x11 | wayland | auto), empty = leave it to SDL.
    // Linux defaults to x11 (XWayland on a Wayland desktop): there the window opens where it was, which native Wayland
    // can't do (the compositor places it, an app can't even read where it is), and it is the route SDL2 always took.
    // The other one stays the fallback, so a desktop with only one of them still gets a window.
    // SDL_VIDEODRIVER (envDriver) naming x11 or wayland is the desktop's default for every app - Budgie's session script
    // exports 'wayland' - so the setting decides over it; naming any other driver (offscreen, dummy) it is someone's
    // deliberate choice and stands. Only Linux has the choice: elsewhere SDL's own driver, whatever the setting (a shared
    // config naming wayland must not leave the Mac without a window).
    inline std::string VideoDriverHint(const std::string &setting, std::string_view platformName, std::string_view envDriver) {
        if (platformName != "linux") {
            return {};
        }
        if (!envDriver.empty() && (envDriver != "x11") && (envDriver != "wayland")) {
            return {};
        }
        if (setting == "wayland") {
            return "wayland,x11";
        }
        if (setting == "auto") {
            return {};
        }
        // x11, unset or unknown
        return "x11,wayland";
    }

    // With no X/Wayland (over ssh, no DISPLAY) SDL does not fail - it falls through to kmsdrm, offscreen or dummy
    // and runs with nothing anyone can see. Those are refused, so the editor fails with a message instead. A driver
    // asked for by name (SDL_VIDEODRIVER) is taken as it is.
    inline bool IsWindowingVideoDriver(const char *driverName) {
        if (!Platform::GetEnvOr("SDL_VIDEODRIVER", "").empty()) {
            return true;
        }
        if (driverName == nullptr) {
            return false;
        }
        static const char *windowing[] = {"x11", "wayland", "cocoa", "windows"};
        for (auto name : windowing) {
            if (std::strcmp(driverName, name) == 0) {
                return true;
            }
        }
        return false;
    }
}

#endif //GEDIT_WINDOWINGVIDEODRIVER_H
