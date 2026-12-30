#
# GoatEdit - CMakeLists.txt for Linux, macOS and Windows (docs/windows-port.md)
# Note: I throughly dislike CMake but I find it better than plain makefiles so that's it..
#
cmake_minimum_required(VERSION 3.28)
project(goatedit VERSION 0.2.0)
set(CMAKE_CXX_STANDARD 20)

# ---------------------------------------------------------------------------
# Version — single source of truth is project(VERSION) above.
# GEDIT_VERSION_SUFFIX: empty on tag builds, "-dev[+sha]" otherwise.
# Bundle/package use clean ${PROJECT_VERSION}; GEDIT_VERSION_STR is display-only.
# ---------------------------------------------------------------------------
if (DEFINED ENV{GITHUB_REF} AND "$ENV{GITHUB_REF}" MATCHES "refs/tags/")
    set(GEDIT_VERSION_SUFFIX "")
else()
    set(GEDIT_VERSION_SUFFIX "-dev")
    execute_process(
        COMMAND git rev-parse --short HEAD
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
        OUTPUT_VARIABLE GEDIT_GIT_SHA
        OUTPUT_STRIP_TRAILING_WHITESPACE
        ERROR_QUIET
    )
    if (GEDIT_GIT_SHA)
        string(APPEND GEDIT_VERSION_SUFFIX "+${GEDIT_GIT_SHA}")
    endif()
endif()
configure_file(
    ${CMAKE_SOURCE_DIR}/cmake/Version.h.in
    ${CMAKE_BINARY_DIR}/generated/Version.h
    @ONLY
)

# When changing the Assets/CMake/Info.plist.in - which will rebuild the bundle Info.plist we must
# reset the cache in macos for this to take effect...
# /System/Library/Frameworks/CoreServices.framework/Frameworks/LaunchServices.framework/Support/lsregister -kill -seed

set(EDITOR_ASSET_DIR ${CMAKE_CURRENT_BINARY_DIR}/resources)

message(STATUS "Assets directory: ${EDITOR_ASSET_DIR}")
if (NOT EXISTS ${EDITOR_ASSET_DIR})
    file(MAKE_DIRECTORY ${EDITOR_ASSET_DIR})
endif ()

# SDL3 on every platform (hitlist #87). SDL2 is DEPRECATED: still builds on Linux for a few builds while SDL3 is
# verified there, then src/Core/Graphics/SDL2 goes. To force it: -DGEDIT_BUILD_SDL3=OFF -DGEDIT_BUILD_SDL2=ON.
option(GEDIT_BUILD_SDL3 "Build SDL3" ON)
option(GEDIT_BUILD_SDL2 "Build SDL2 (deprecated)" OFF)
    #set(SDL_HOME /usr/local)
#set(SDL_HOME /opt/homebrew)


list(APPEND appsrc main.cpp)

# Vendored: duktape (pre-processed from upstream v2.7.0; stays vendored — see docs/cmake-cleanup.md §2)
set(DUKTAPE_HOME src/ext/duktape-2.7.0/src)
set(DUKTAPE_EXTRAS src/ext/duktape-2.7.0/extras)
list(APPEND duktape ${DUKTAPE_HOME}/duktape.c ${DUKTAPE_HOME}/duk_config.h ${DUKTAPE_HOME}/duktape.h)
list(APPEND duktape ${DUKTAPE_EXTRAS}/module-node/duk_module_node.c)

if (WIN32)
    # More than the first 20 errors of a file while the port compiles
    add_compile_options("$<$<COMPILE_LANGUAGE:CXX>:-ferror-limit=0>")
endif()

# Fetch / configure source dependencies and locate trun testrunner headers
include(cmake/CMakeDeps.cmake)

# ---------------------------------------------------------------------------
# gansi — modern-terminal (ANSI/VT) backend library. Standalone unit with its
# own CMake + tests; pulled in via add_subdirectory (never by listing sources).
# Coexists with SDL (NOT the SDL2-XOR-SDL3 split) — default ON.
# ---------------------------------------------------------------------------
# The library (cell grid, encoder, input parser) is built everywhere - the headless screen draws into its grid
# (GEDIT_HAVE_GANSI); the backend that runs the editor in a terminal (GEDIT_USE_ANSI) needs a POSIX terminal.
if (WIN32)
    # gansi's terminal I/O is termios; a Windows console backend is later (docs/windows-port.md)
    set(GEDIT_BUILD_ANSI OFF CACHE BOOL "Build the ANSI/TTY (gansi) backend" FORCE)
    set(GANSI_BUILD_TESTS OFF CACHE BOOL "" FORCE)
else()
    option(GEDIT_BUILD_ANSI "Build the ANSI/TTY (gansi) backend" ON)
endif()
# The editor build does not need the gansi test shared lib as part of `all`;
# it builds on demand (target gansitests). Keep it configured though, so trun
# can find libgansitests next to libutests in the build tree.
add_subdirectory(src/ext/gansi)
list(APPEND extlibs gansi)
add_definitions(-DGEDIT_HAVE_GANSI)
if (GEDIT_BUILD_ANSI)
    add_definitions(-DGEDIT_USE_ANSI)
endif()

# ---------------------------------------------------------------------------
# gvt — terminal emulation library (streaming VT parser + screen model) behind the
# embedded terminal (TerminalScreen). Standalone like gansi; tests are `gvttests`
# (built on demand, libvterm oracle when installed). docs/terminal-vt.md.
# ---------------------------------------------------------------------------
add_subdirectory(src/ext/gvt)
list(APPEND extlibs gvt)

set(CUR_TARGET goatedit)

if (APPLE)
    set(CMAKE_OSX_ARCHITECTURES "x86_64;arm64" CACHE STRING "")

    add_definitions(-DGEDIT_MACOS)

    # Detect Homebrew prefix — works for both Apple Silicon (/opt/homebrew) and Intel (/usr/local).
    # Setting CMAKE_PREFIX_PATH here means find_package(yaml-cpp), find_package(SDL3/SDL2), etc.
    # all resolve without per-package path hints, regardless of where brew is installed.
    find_program(BREW brew)
    if (BREW)
        execute_process(COMMAND ${BREW} --prefix
            OUTPUT_VARIABLE HOMEBREW_PREFIX
            OUTPUT_STRIP_TRAILING_WHITESPACE)
        list(PREPEND CMAKE_PREFIX_PATH "${HOMEBREW_PREFIX}")
        message(STATUS "Homebrew prefix: ${HOMEBREW_PREFIX}")
    else()
        message(WARNING "brew not found — set CMAKE_PREFIX_PATH to your package manager prefix if deps are missing")
    endif()

    list(APPEND platformsrc src/Core/macOS/MacOSFolderMonitor.cpp src/Core/macOS/MacOSFolderMonitor.h)
    list(APPEND platformsrc src/Core/macOS/MacOSSystemFonts.cpp)
    # Objective-C++ - the app menu SDL makes (MacOSAppMenu)
    enable_language(OBJCXX)
    list(APPEND platformsrc src/Core/macOS/MacOSAppMenu.mm src/Core/macOS/MacOSAppMenu.h)
    # list(APPEND platformsrc src/Core/macOS/MacOSKeyboardMonitor.cpp src/Core/macOS/MacOSKeyboardMonitor.h)
    list(APPEND platformsrc src/Core/unix/UnixPty.cpp src/Core/unix/UnixPty.h)
    list(APPEND platformsrc src/Core/unix/ProcessUnix.cpp src/Core/unix/ProcessUnix.h)
    list(APPEND platformsrc src/Core/unix/PlatformUnix.cpp)

    # CoreServices — MacOSFolderMonitor calls FSEventStream* directly
    # CoreFoundation — Editor.cpp calls CF* directly
    # IOKit / Cocoa / Carbon — not directly called by our code; SDL3 brings them in transitively
    find_library(CORE_SERVICES CoreServices REQUIRED)
    find_library(CORE_FOUNDATION CoreFoundation REQUIRED)
    # CoreText — MacOSSystemFonts asks the font cascade for a glyph the configured fonts lack
    find_library(CORE_TEXT CoreText REQUIRED)
    # AppKit - MacOSAppMenu takes Cmd+W off the menu SDL makes
    find_library(APP_KIT AppKit REQUIRED)

    list(APPEND extlibs yaml-cpp::yaml-cpp ${CORE_SERVICES} ${CORE_FOUNDATION} ${CORE_TEXT} ${APP_KIT})


    set(ICON_FILE ${CMAKE_SOURCE_DIR}/Assets/CMake/GoatEdit.icns)
    set(PLIST_FILE_IN ${CMAKE_SOURCE_DIR}/Assets/CMake/Info.plist.in)

    # for MacOS add - mark as 'MACOSX_BUNDLE' and add the ICON as well
    add_executable(${CUR_TARGET} MACOSX_BUNDLE ${appsrc} ${ICON_FILE})
    # Now, set some properties to tell CMake where it should go..
    set_source_files_properties(${ICON_FILE} PROPERTIES MACOSX_PACKAGE_LOCATION "Resources")

    # When changing the Assets/CMake/Info.plist.in - which will rebuild the bundle Info.plist we must
    # reset the cache in macos for this to take effect...
    # /System/Library/Frameworks/CoreServices.framework/Frameworks/LaunchServices.framework/Support/lsregister -kill -seed

    set_target_properties(${CUR_TARGET} PROPERTIES
            MACOSX_BUNDLE_GUI_IDENTIFIER gnilk.com.${CUR_TARGET}
            MACOSX_BUNDLE_BUNDLE_NAME ${CUR_TARGET}
            MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}"
            MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}"
            MACOSX_BUNDLE_ICON_FILE GoatEdit
            MACOSX_BUNDLE_INFO_PLIST ${PLIST_FILE_IN}
            )

    # The assets in the application bundle (Contents/SharedSupport), mirrored on EVERY build of the target - a POST_BUILD
    # copy only ran when the binary relinked, so a change to assets alone (a plugin's .js, a keymap, config.yml) never
    # reached the bundle. The mirror copies what changed and deletes what the sources no longer have (open-bugs #22).
    # TARGET_FILE_DIR adds no dependency on the target (CMP0112), so there is no cycle.
    add_custom_target(${CUR_TARGET}_bundle_assets ${CMAKE_COMMAND}
            -DRESOURCES_DIR=${CMAKE_CURRENT_SOURCE_DIR}/Assets/Resources
            -DPLUGINS_DIR=${CMAKE_CURRENT_SOURCE_DIR}/src/Plugins
            -DDEST_DIR=$<TARGET_FILE_DIR:${CUR_TARGET}>/../SharedSupport
            -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/MirrorAssets.cmake)
    add_dependencies(${CUR_TARGET} ${CUR_TARGET}_bundle_assets)


    #
    # A Mac app belongs in /Applications, not CMake's default /usr/local prefix - `cmake --install`
    # with the stock default would leave the bundle somewhere no Mac user looks for it (and where
    # the install-cli wrapper doesn't point). Only override the DEFAULT: the guard variable is set
    # by CMake solely when the prefix was NOT given on the command line, so an explicit
    # -DCMAKE_INSTALL_PREFIX=... (and CPack, which stages into its own temp prefix) still wins.
    #
    if (CMAKE_INSTALL_PREFIX_INITIALIZED_TO_DEFAULT)
        set(CMAKE_INSTALL_PREFIX "/Applications" CACHE PATH "Install prefix - the bundle lands directly here" FORCE)
    endif()

    install(TARGETS ${CUR_TARGET} BUNDLE DESTINATION .)
    # The installed bundle's assets are replaced whole, not added to - an asset deleted from the repo must go from
    # /Applications too (open-bugs #22). Runs after the bundle install above, before the asset install below.
    install(CODE "
        set(sharedSupport \"\$ENV{DESTDIR}\${CMAKE_INSTALL_PREFIX}/${CUR_TARGET}.app/Contents/SharedSupport\")
        message(STATUS \"Clearing: \${sharedSupport}\")
        file(REMOVE_RECURSE \"\${sharedSupport}\")
    ")
    install(DIRECTORY ${EDITOR_ASSET_DIR}/
            DESTINATION ${CUR_TARGET}.app/Contents/SharedSupport)

    #
    # Command-line wrapper - a `.app` bundle isn't launchable from a shell as-is, so put a small
    # script that exec's the bundle binary somewhere on PATH. Opt-in and explicit:
    #
    #   cmake --build <builddir> --target install-cli
    #
    # NOT part of `cmake --install`/CPack on purpose - those stage into a temp prefix while this
    # writes an absolute system path. The generated script lands in the build dir first, so it can
    # be inspected (`cat <builddir>/goat`) before it is installed. See docs/cli-install-design.md.
    #
    set(GEDIT_CLI_NAME "goat" CACHE STRING "Name of the command-line wrapper installed by install-cli")
    # Default to ~/.local/bin: writable without sudo, unlike a stock root-owned /usr/local/bin on a
    # box where Homebrew lives in /opt/homebrew. It is NOT on PATH by default on macOS - add it, or
    # point this at /usr/local/bin (and take the sudo step install-cli prints).
    set(GEDIT_CLI_BIN_DIR "$ENV{HOME}/.local/bin" CACHE PATH "Directory install-cli writes the wrapper to")
    set(GEDIT_CLI_APP_PATH "/Applications/${CUR_TARGET}.app" CACHE PATH "Bundle the wrapper exec's")

    set(GEDIT_CLI_APP_BINARY "${GEDIT_CLI_APP_PATH}/Contents/MacOS/${CUR_TARGET}")
    set(GEDIT_CLI_WRAPPER "${CMAKE_BINARY_DIR}/${GEDIT_CLI_NAME}")
    configure_file(${CMAKE_SOURCE_DIR}/Assets/CMake/goat.sh.in ${GEDIT_CLI_WRAPPER} @ONLY)

    add_custom_target(install-cli
            COMMAND ${CMAKE_COMMAND}
            -D "WRAPPER=${GEDIT_CLI_WRAPPER}"
            -D "BIN_DIR=${GEDIT_CLI_BIN_DIR}"
            -D "CLI_NAME=${GEDIT_CLI_NAME}"
            -D "APP_BINARY=${GEDIT_CLI_APP_BINARY}"
            -P ${CMAKE_SOURCE_DIR}/cmake/InstallCli.cmake
            COMMENT "Installing CLI wrapper -> ${GEDIT_CLI_BIN_DIR}/${GEDIT_CLI_NAME}"
            VERBATIM
            USES_TERMINAL)

    set(CPACK_GENERATOR "DragNDrop")
    set(CPACK_PACKAGE_NAME "GoatEdit")
    set(CPACK_PACKAGE_VENDOR "gnilk")
    set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
    set(CPACK_PACKAGE_FILE_NAME "GoatEdit-${PROJECT_VERSION}-macOS")
    set(CPACK_DMG_VOLUME_NAME "GoatEdit ${PROJECT_VERSION}")
    set(CPACK_PACKAGE_EXECUTABLES "${CUR_TARGET};GoatEdit")
    # Codesigning/notarisation: optional follow-up for distribution outside personal use.
    # Requires an Apple Developer ID certificate; see CPACK_BUNDLE_APPLE_CERT_APP + notarytool.
    include(CPack)
elseif(WIN32)
    # docs/windows-port.md - clang-cl (or cl) from Visual Studio. The terminal, the folder monitor and the system font
    # fallback are stubs still (src/Core/windows/)
    message(STATUS "Windows build (${CMAKE_CXX_COMPILER_ID} ${CMAKE_CXX_COMPILER_VERSION})")

    add_definitions(-DGEDIT_WINDOWS -DNOMINMAX -DWIN32_LEAN_AND_MEAN -D_CRT_SECURE_NO_WARNINGS)

    list(APPEND platformsrc src/Core/windows/WinString.h)
    list(APPEND platformsrc src/Core/windows/PlatformWindows.cpp)
    list(APPEND platformsrc src/Core/windows/PtySessionWindows.cpp)
    list(APPEND platformsrc src/Core/windows/ProcessWindows.cpp)
    list(APPEND platformsrc src/Core/windows/FolderMonitorWindows.cpp)
    list(APPEND platformsrc src/Core/windows/SystemFontsWindows.cpp)

    list(APPEND extlibs yaml-cpp::yaml-cpp)
    # A console program - its stderr is where the early messages go, and cmd waits for it; a console Windows made for
    # it alone (an Explorer start) is given back once the window opens (Platform::ReleaseOwnConsole). The manifest: UTF-8 as the process's code
    # page (narrow strings and paths are UTF-8, as on unix), per-monitor DPI, long paths (docs/windows-port.md §4.3)
    add_executable(${CUR_TARGET} ${appsrc} ${CMAKE_SOURCE_DIR}/Assets/CMake/goatedit.manifest)
elseif(UNIX)
    message(STATUS "Linux build")

    list(APPEND platformsrc src/Core/unix/UnixPty.cpp src/Core/unix/UnixPty.h)
    list(APPEND platformsrc src/Core/unix/ProcessUnix.cpp src/Core/unix/ProcessUnix.h)
    list(APPEND platformsrc src/Core/unix/PlatformUnix.cpp)
    list(APPEND platformsrc src/Core/Linux/LinuxFolderMonitor.cpp src/Core/Linux/LinuxFolderMonitor.h)
    list(APPEND platformsrc src/Core/Linux/LinuxSystemFonts.cpp)

    add_definitions(-DGEDIT_LINUX)

    # fontconfig — LinuxSystemFonts asks it for a glyph the configured fonts lack (docs/system-font-fallback.md).
    # Optional: without it the system fallback finds nothing.
    find_package(Fontconfig)
    if (Fontconfig_FOUND)
        add_definitions(-DGEDIT_HAVE_FONTCONFIG)
        list(APPEND extlibs Fontconfig::Fontconfig)
    else()
        message(STATUS "fontconfig not found (libfontconfig-dev) - no system font fallback")
    endif()

    list(APPEND extlibs util)   ## see: man forkpty
    list(APPEND extlibs yaml-cpp::yaml-cpp)
    add_executable(${CUR_TARGET} ${appsrc})

    #
    # Linux packaging — .deb via CPack (AppImage is built separately, see scripts/build-appimage.sh).
    #
    #
    # `make install` installs for the current user (~/.local) - no root, and the binary is on PATH on
    # Ubuntu. The editor finds its assets relative to the binary (docs/install-layout.md), so any prefix
    # works. Only the DEFAULT is overridden (same guard as the macOS /Applications default above):
    # -DCMAKE_INSTALL_PREFIX=/usr/local for all users, and CPack (.deb, prefix /usr) and the AppImage
    # script set their own. The guard is only true on a FIRST configure - an existing build dir keeps
    # its cached prefix until given -DCMAKE_INSTALL_PREFIX.
    #
    if (CMAKE_INSTALL_PREFIX_INITIALIZED_TO_DEFAULT)
        set(CMAKE_INSTALL_PREFIX "$ENV{HOME}/.local" CACHE PATH "Install prefix - per user by default" FORCE)
    endif()
    include(GNUInstallDirs)
    install(TARGETS ${CUR_TARGET} RUNTIME DESTINATION bin)

    #
    # Short command name, the Linux side of the macOS `install-cli` wrapper: a symlink next to the binary.
    # No wrapper needed - the binary is runnable as-is and finds its assets through /proc/self/exe, which
    # resolves the link. Recorded in the install manifest so an uninstall removes it too.
    #
    set(GEDIT_CLI_NAME "goat" CACHE STRING "Name of the short command installed next to goatedit")
    install(CODE "
        set(cliLink \"\$ENV{DESTDIR}\${CMAKE_INSTALL_PREFIX}/bin/${GEDIT_CLI_NAME}\")
        message(STATUS \"Installing: \${cliLink} -> ${CUR_TARGET}\")
        file(CREATE_LINK ${CUR_TARGET} \"\${cliLink}\" SYMBOLIC)
        list(APPEND CMAKE_INSTALL_MANIFEST_FILES \"\${cliLink}\")
    ")
    install(DIRECTORY ${EDITOR_ASSET_DIR}/. DESTINATION ${CMAKE_INSTALL_DATADIR}/goatedit)
    install(FILES ${CMAKE_SOURCE_DIR}/Assets/CMake/com.gnilk.goatedit.desktop
            DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
    # Scalable SVG is the primary icon; the 512x512 PNG is the raster fallback (scalable/ is
    # for SVG only, so the PNG goes in the matching size dir).
    install(FILES ${CMAKE_SOURCE_DIR}/Assets/Graphics/com.gnilk.goatedit.svg
            DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
    install(FILES ${CMAKE_SOURCE_DIR}/Assets/Graphics/com.gnilk.goatedit.png
            DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/512x512/apps)

    SET(CPACK_GENERATOR "DEB")
    SET(CPACK_PACKAGE_NAME "goatedit")
    SET(CPACK_PACKAGE_VENDOR "gnilk")
    SET(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
    SET(CPACK_PACKAGE_FILE_NAME "goatedit-${PROJECT_VERSION}-linux-${CMAKE_SYSTEM_PROCESSOR}")
    SET(CPACK_PACKAGE_EXECUTABLES goatedit;GoatEdit)
    SET(CPACK_PACKAGE_DESCRIPTION "A text editor for my own personal use..")
    SET(CPACK_PACKAGE_DESCRIPTION_SUMMARY "not a very fancy text/code editor..")
    SET(CPACK_PACKAGE_HOMEPAGE_URL "https://github.com/gnilk/editor")
    SET(CPACK_DEBIAN_PACKAGE_MAINTAINER "gnilk") #required
    SET(CPACK_DEBIAN_PACKAGE_SECTION "editors")
    # SHLIBDEPS auto-resolves runtime deps from the linked .so set (libsdl3, libyaml-cpp,
    # libstdc++, libc6, ...) via dpkg-shlibdeps — more robust than a hand-maintained list.
    SET(CPACK_DEBIAN_PACKAGE_SHLIBDEPS YES)
    INCLUDE(CPack)

endif ()

# yaml-cpp — found via CMAKE_PREFIX_PATH (set from brew --prefix on macOS; standard paths on Linux); Windows fetches it
# (cmake/CMakeDeps.cmake)
if (NOT TARGET yaml-cpp::yaml-cpp)
    find_package(yaml-cpp REQUIRED)
endif()

# Per-compiler warning flags, build-type optimisation, and sanitiser option
include(cmake/CMakeBuildFlags.cmake)

target_compile_definitions(${CUR_TARGET} PUBLIC GEDIT_APP_NAME=GoatEdit)
target_include_directories(${CUR_TARGET} PUBLIC ${CMAKE_BINARY_DIR}/generated)


#
# Source lists
#

# ---------------------------------------------------------------------------
# coresrc — Core foundation: data model, config/theme/session, language/syntax,
#            util/primitives, app glue, input handling
# ---------------------------------------------------------------------------

# stb single-header implementations (one TU per binary)
list(APPEND coresrc src/ext/stb/stb_impl.cpp)
list(APPEND coresrc src/Core/Graphics/GlyphFont.cpp src/Core/Graphics/GlyphFont.h src/Core/Graphics/SystemFonts.h)
list(APPEND coresrc src/Core/LineDiff.cpp src/Core/LineDiff.h)
list(APPEND coresrc src/Core/OverviewMap.cpp src/Core/OverviewMap.h)
list(APPEND coresrc src/Core/Minimap.cpp src/Core/Minimap.h src/Core/UI/Graphics/PixelImage.h)

# App glue + data model
list(APPEND coresrc src/Core/AssetLoaderBase.cpp src/Core/AssetLoaderBase.h)
list(APPEND coresrc src/Core/ClipBoard.cpp src/Core/ClipBoard.h)
list(APPEND coresrc src/Core/Editor.cpp src/Core/Editor.h)
list(APPEND coresrc src/Core/StartupNotices.cpp src/Core/StartupNotices.h)
list(APPEND coresrc src/Core/Document.cpp src/Core/Document.h)
list(APPEND coresrc src/Core/DocumentViewMode.h)
list(APPEND coresrc src/Core/DocumentViewState.cpp src/Core/DocumentViewState.h)
list(APPEND coresrc src/Core/BinBuffer.h)
list(APPEND coresrc src/Core/ByteStreamReader.cpp src/Core/ByteStreamReader.h)
list(APPEND coresrc src/Core/ImageBuffer.cpp src/Core/ImageBuffer.h src/Core/FileKinds.cpp src/Core/FileKinds.h)
list(APPEND coresrc src/Core/ImageViewport.cpp src/Core/ImageViewport.h)
list(APPEND coresrc src/Core/HexProjection.cpp src/Core/HexProjection.h)
list(APPEND coresrc src/Core/WrapProjection.cpp src/Core/WrapProjection.h)
list(APPEND coresrc src/Core/FolderMonitor.cpp src/Core/FolderMonitor.h)
list(APPEND coresrc src/Core/Process.cpp src/Core/Process.h)
list(APPEND coresrc src/Core/Platform.h src/Core/PtySession.h src/Core/Base64.h)
list(APPEND coresrc src/Core/Git/GitStatus.cpp src/Core/Git/GitStatus.h)
list(APPEND coresrc src/Core/Git/GitBase.cpp src/Core/Git/GitBase.h)
list(APPEND coresrc src/Core/Git/GitCommand.cpp src/Core/Git/GitCommand.h)
list(APPEND coresrc src/Core/Git/GitRevision.cpp src/Core/Git/GitRevision.h)
list(APPEND coresrc src/Core/Diff/DiffProjection.cpp src/Core/Diff/DiffProjection.h)
list(APPEND coresrc src/Core/Diff/DocumentDiff.cpp src/Core/Diff/DocumentDiff.h)
list(APPEND coresrc src/Core/Diff/LineMerge.cpp src/Core/Diff/LineMerge.h)
list(APPEND coresrc src/Core/Git/ChangeSet.cpp src/Core/Git/ChangeSet.h)
list(APPEND coresrc src/Core/Git/RepoMonitor.cpp src/Core/Git/RepoMonitor.h)
list(APPEND coresrc src/Core/FileSystem/FolderScanner.cpp src/Core/FileSystem/FolderScanner.h)
list(APPEND coresrc src/Core/FileSystem/FileFinder.cpp src/Core/FileSystem/FileFinder.h)
list(APPEND coresrc src/Core/FileSystem/FsFilter.cpp src/Core/FileSystem/FsFilter.h)
list(APPEND coresrc src/Core/FileSystem/ExclusionRules.cpp src/Core/FileSystem/ExclusionRules.h)
list(APPEND coresrc src/Core/Build/BuildOutputParser.cpp src/Core/Build/BuildOutputParser.h src/Core/Build/BuildMessage.h)
list(APPEND coresrc src/Core/Build/BuildMessages.cpp src/Core/Build/BuildMessages.h)
list(APPEND coresrc src/Core/Build/TextPlace.cpp src/Core/Build/TextPlace.h)
list(APPEND coresrc src/Core/TextUrl.cpp src/Core/TextUrl.h)
list(APPEND coresrc src/Core/TerminalSelection.cpp src/Core/TerminalSelection.h)
list(APPEND coresrc src/Core/Runloop.cpp src/Core/Runloop.h)
list(APPEND coresrc src/Core/MouseClickTracker.cpp src/Core/MouseClickTracker.h)
list(APPEND coresrc src/Core/VerticalNavigationViewModel.cpp src/Core/VerticalNavigationViewModel.h)
list(APPEND coresrc src/Core/Workspace.cpp src/Core/Workspace.h)

# Actions, key mapping, plugin entry points
list(APPEND coresrc src/Core/Action.cpp src/Core/Action.h)
list(APPEND coresrc src/Core/ActionHelper.cpp src/Core/ActionHelper.h)
list(APPEND coresrc src/Core/KeyMapping.cpp src/Core/KeyMapping.h)
list(APPEND coresrc src/Core/KeyMappingCache.cpp src/Core/KeyMappingCache.h)
list(APPEND coresrc src/Core/API/DocumentAPI.cpp src/Core/API/DocumentAPI.h)
list(APPEND coresrc src/Core/API/EditorAPI.cpp src/Core/API/EditorAPI.h)
list(APPEND coresrc src/Core/API/TerminalAPI.cpp src/Core/API/TerminalAPI.h)
list(APPEND coresrc src/Core/API/NamedColorsAPI.cpp src/Core/API/NamedColorsAPI.h)
list(APPEND coresrc src/Core/API/ThemeAPI.cpp src/Core/API/ThemeAPI.h)
list(APPEND coresrc src/Core/API/ConfigAPI.cpp src/Core/API/ConfigAPI.h)
list(APPEND coresrc src/Core/API/ThemesAPI.cpp src/Core/API/ThemesAPI.h)
# list(APPEND coresrc src/Core/API/TextBufferAPI.cpp src/Core/API/TextBufferAPI.h)
list(APPEND coresrc src/Core/API/ViewAPI.cpp src/Core/API/ViewAPI.h)
list(APPEND coresrc src/Core/Plugins/PluginCommand.cpp src/Core/Plugins/PluginCommand.h)
list(APPEND coresrc src/Core/Plugins/PluginExecutor.cpp src/Core/Plugins/PluginExecutor.h)
list(APPEND coresrc src/Core/KeypressAndActionHandler.h)

# Utility + primitives
list(APPEND coresrc src/Core/backward.cpp src/Core/backward.hpp)
list(APPEND coresrc src/Core/ConvertUTF.cpp src/Core/ConvertUTF.h)
list(APPEND coresrc src/Core/ColorRGBA.cpp src/Core/ColorRGBA.h)
list(APPEND coresrc src/Core/DurationTimer.cpp src/Core/DurationTimer.h)
list(APPEND coresrc src/Core/HexDump.cpp src/Core/HexDump.h)
list(APPEND coresrc src/Core/Glob.cpp src/Core/Glob.h)
list(APPEND coresrc src/Core/Job.h)
list(APPEND coresrc src/Core/NamedColors.cpp src/Core/NamedColors.h)
list(APPEND coresrc src/Core/PathUtil.cpp src/Core/PathUtil.h)
list(APPEND coresrc src/Core/StrUtil.cpp src/Core/StrUtil.h)
list(APPEND coresrc src/Core/Timer.cpp src/Core/Timer.h)
list(APPEND coresrc src/Core/TypeUtil.h)
list(APPEND coresrc src/Core/Point.h)
list(APPEND coresrc src/Core/Rect.h)
list(APPEND coresrc src/Core/UndoHistory.cpp src/Core/UndoHistory.h)

# Terminal emulation
list(APPEND coresrc src/Core/TerminalScreen.cpp src/Core/TerminalScreen.h)
list(APPEND coresrc src/Core/TerminalCmdHistory.cpp src/Core/TerminalCmdHistory.h)
list(APPEND coresrc src/Core/UnicodeHelper.cpp src/Core/UnicodeHelper.h)

# Input handling
list(APPEND coresrc src/Core/KeyPress.cpp src/Core/KeyPress.h)
list(APPEND coresrc src/Core/Keyboard.cpp src/Core/Keyboard.h)

# Config, theme, session
list(APPEND coresrc src/Core/Config/Config.cpp src/Core/Config/Config.h)
list(APPEND coresrc src/Core/Config/ConfigNode.cpp src/Core/Config/ConfigNode.h)
list(APPEND coresrc src/Core/Config/YAMLMerge.cpp src/Core/Config/YAMLMerge.h)
list(APPEND coresrc src/Core/Config/ProjectConfigPolicy.cpp src/Core/Config/ProjectConfigPolicy.h)
list(APPEND coresrc src/Core/Config/ConfigFilePatcher.cpp src/Core/Config/ConfigFilePatcher.h)
list(APPEND coresrc src/Core/Theme/Theme.cpp src/Core/Theme/Theme.h)
list(APPEND coresrc src/Core/Theme/ThemeImporter.cpp src/Core/Theme/ThemeImporter.h)
list(APPEND coresrc src/Core/RuntimeConfig.cpp src/Core/RuntimeConfig.h)
list(APPEND coresrc src/Core/XDGEnvironment.cpp src/Core/XDGEnvironment.h)
list(APPEND coresrc src/Core/UserDirs.cpp src/Core/UserDirs.h)
list(APPEND coresrc src/Core/ProjectFolders.cpp src/Core/ProjectFolders.h)
list(APPEND coresrc src/Core/LineEnding.cpp src/Core/LineEnding.h)
list(APPEND coresrc src/Core/InstallPaths.cpp src/Core/InstallPaths.h)
list(APPEND coresrc src/Core/Session/SessionManager.cpp src/Core/Session/SessionManager.h)
list(APPEND coresrc src/Core/Session/SessionState.h)
list(APPEND coresrc src/Core/Session/SessionSerializer.cpp src/Core/Session/SessionSerializer.h)

# Text buffer + language / syntax highlighting
list(APPEND coresrc src/Core/Line.cpp src/Core/Line.h)
list(APPEND coresrc src/Core/TextBuffer.cpp src/Core/TextBuffer.h)
list(APPEND coresrc src/Core/TextEncoding.cpp src/Core/TextEncoding.h)
list(APPEND coresrc src/Core/Tokenizer.cpp src/Core/Tokenizer.h)
list(APPEND coresrc src/Core/Language/LangLineTokenizer.cpp src/Core/Language/LangLineTokenizer.h)
# Code index (docs/code-index.md)
list(APPEND coresrc src/Core/Index/FileStructure.h src/Core/Index/StructureScanner.h src/Core/Index/StructureScanner.cpp src/Core/Index/LineStructure.h src/Core/Index/SemanticNames.h src/Core/Index/SemanticNames.cpp src/Core/Index/WorkspaceNames.h src/Core/Index/WorkspaceNames.cpp src/Core/Index/LibraryNames.h src/Core/Index/LibraryNames.cpp src/Core/Index/GoToResolver.h src/Core/Index/GoToResolver.cpp src/Core/Index/NavigationStack.h src/Core/Index/NavigationStack.cpp src/Core/Index/RelationshipTree.h src/Core/Index/RelationshipTree.cpp src/Core/Index/TypeRef.h src/Core/Index/TypeRef.cpp src/Core/Index/LocalScanner.h src/Core/Index/LocalScanner.cpp src/Core/Index/CPPStructureScanner.cpp src/Core/Index/CPPStructureScanner.h src/Core/Index/CodeIndex.cpp src/Core/Index/CodeIndex.h src/Core/Index/Indexer.cpp src/Core/Index/Indexer.h src/Core/Index/StructureDump.cpp src/Core/Index/StructureDump.h)
list(APPEND coresrc src/Core/Language/LanguageBase.cpp src/Core/Language/LanguageBase.h)
list(APPEND coresrc src/Core/Language/LangToken.cpp src/Core/Language/LangToken.h)
list(APPEND coresrc src/Core/Language/AutoPairEngine.cpp src/Core/Language/AutoPairEngine.h)
list(APPEND coresrc src/Core/Language/AutoPairTable.h)
list(APPEND coresrc src/Core/Language/AutoPairCache.cpp src/Core/Language/AutoPairCache.h)
list(APPEND coresrc src/Core/Language/IndentEngine.cpp src/Core/Language/IndentEngine.h)
list(APPEND coresrc src/Core/Language/IndentTable.h)
list(APPEND coresrc src/Core/Language/IndentCache.cpp src/Core/Language/IndentCache.h)
list(APPEND coresrc src/Core/Language/Data/LanguageFileSet.cpp src/Core/Language/Data/LanguageFileSet.h)
list(APPEND coresrc src/Core/Language/Data/LanguageDefinition.cpp src/Core/Language/Data/LanguageDefinition.h)
list(APPEND coresrc src/Core/Language/Data/DataLanguage.cpp src/Core/Language/Data/DataLanguage.h)
list(APPEND coresrc src/Core/Language/Data/GenericNumberMatcher.cpp src/Core/Language/Data/GenericNumberMatcher.h)
list(APPEND coresrc src/Core/Language/LanguageSupport/DefaultLanguage.cpp src/Core/Language/LanguageSupport/DefaultLanguage.h)
list(APPEND coresrc src/Core/Language/LanguageSupport/CPPLanguage.cpp src/Core/Language/LanguageSupport/CPPLanguage.h)
list(APPEND coresrc src/Core/Language/LanguageSupport/CPPNumberMatcher.cpp src/Core/Language/LanguageSupport/CPPNumberMatcher.h)
list(APPEND coresrc src/Core/Language/NumberMatcherBase.h)
list(APPEND coresrc src/Core/Language/LanguageSupport/MakeBuildLang.cpp src/Core/Language/LanguageSupport/MakeBuildLang.h)
list(APPEND coresrc src/Core/Language/LanguageSupport/MarkdownLanguage.cpp src/Core/Language/LanguageSupport/MarkdownLanguage.h)
list(APPEND coresrc src/Core/Language/LanguageSupport/YAMLLanguage.cpp src/Core/Language/LanguageSupport/YAMLLanguage.h)
list(APPEND coresrc src/Core/Language/LineAttribEdit.cpp src/Core/Language/LineAttribEdit.h)
list(APPEND coresrc src/Core/Sublime/SublimeConfigScriptEngine.cpp src/Core/Sublime/SublimeConfigScriptEngine.h)
list(APPEND coresrc src/Core/Sublime/SublimeConfigColorScript.cpp src/Core/Sublime/SublimeConfigColorScript.h)

# ---------------------------------------------------------------------------
# uisrc — Generic UI toolkit (src/Core/UI/)
# ---------------------------------------------------------------------------

# Graphics rendering contract (backend interface — see docs/ui-refactor.md)
list(APPEND uisrc src/Core/UI/Graphics/NativeWindow.h)
list(APPEND uisrc src/Core/UI/Graphics/ScreenBase.cpp src/Core/UI/Graphics/ScreenBase.h)
list(APPEND uisrc src/Core/UI/Graphics/WindowBase.h)
list(APPEND uisrc src/Core/UI/Graphics/KeyboardDriverBase.cpp src/Core/UI/Graphics/KeyboardDriverBase.h)
list(APPEND uisrc src/Core/UI/Graphics/DrawContext.cpp src/Core/UI/Graphics/DrawContext.h)
list(APPEND uisrc src/Core/UI/Graphics/Svg/SvgDocument.cpp src/Core/UI/Graphics/Svg/SvgDocument.h)
list(APPEND uisrc src/Core/Graphics/Cursor.h)
list(APPEND uisrc src/Core/UI/UIHost.cpp src/Core/UI/UIHost.h)
list(APPEND uisrc src/Core/UI/TypeToFind.cpp src/Core/UI/TypeToFind.h)
list(APPEND uisrc src/Core/UI/ILayoutSink.h)

# Base views
list(APPEND uisrc src/Core/UI/Views/HSplitView.h)
list(APPEND uisrc src/Core/UI/Views/HStackView.h)
list(APPEND uisrc src/Core/UI/Views/RootView.h)
list(APPEND uisrc src/Core/UI/Views/ViewBase.cpp src/Core/UI/Views/ViewBase.h)
list(APPEND uisrc src/Core/UI/Views/VSplitView.h)
list(APPEND uisrc src/Core/UI/Views/VStackView.h)
list(APPEND uisrc src/Core/UI/Views/VisibleView.cpp src/Core/UI/Views/VisibleView.h)
list(APPEND uisrc src/Core/UI/Views/TabbedView.cpp src/Core/UI/Views/TabbedView.h)
list(APPEND uisrc src/Core/UI/Views/StackableView.h)
list(APPEND uisrc src/Core/UI/Views/SingleLineView.h)
list(APPEND uisrc src/Core/UI/Views/TestView.cpp src/Core/UI/Views/TestView.h)

# Modals / dialogs
list(APPEND uisrc src/Core/UI/Modals/ModalView.cpp src/Core/UI/Modals/ModalView.h)
list(APPEND uisrc src/Core/UI/Modals/ConfirmModal.cpp src/Core/UI/Modals/ConfirmModal.h)
list(APPEND uisrc src/Core/UI/Modals/QueryListModal.cpp src/Core/UI/Modals/QueryListModal.h)
list(APPEND uisrc src/Core/UI/Modals/ListSelectionModal.cpp src/Core/UI/Modals/ListSelectionModal.h)
list(APPEND uisrc src/Core/UI/Views/TreeView.h)
list(APPEND uisrc src/Core/UI/Modals/TreeSelectionModal.cpp src/Core/UI/Modals/TreeSelectionModal.h)

# Base controller
list(APPEND uisrc src/Core/UI/Controllers/BaseController.cpp src/Core/UI/Controllers/BaseController.h)

# ---------------------------------------------------------------------------
# editorsrc — Editor-specific UI (src/Core/Editor/)
# ---------------------------------------------------------------------------

# Views
list(APPEND editorsrc src/Core/Editor/Views/EditorView.cpp src/Core/Editor/Views/EditorView.h)
list(APPEND editorsrc src/Core/Editor/Views/HexView.cpp src/Core/Editor/Views/HexView.h)
list(APPEND editorsrc src/Core/Editor/Views/ImageView.cpp src/Core/Editor/Views/ImageView.h)
list(APPEND editorsrc src/Core/Editor/Views/GraphView.cpp src/Core/Editor/Views/GraphView.h)
list(APPEND editorsrc src/Core/Editor/Views/DiffView.cpp src/Core/Editor/Views/DiffView.h)
list(APPEND editorsrc src/Core/Editor/Modals/FindModal.cpp src/Core/Editor/Modals/FindModal.h src/Core/Editor/Modals/SymbolSearchModal.cpp src/Core/Editor/Modals/SymbolSearchModal.h src/Core/Editor/Modals/RelationshipModal.cpp src/Core/Editor/Modals/RelationshipModal.h src/Core/Editor/Modals/OpenFilesModal.cpp src/Core/Editor/Modals/OpenFilesModal.h src/Core/Editor/Modals/QuickOpenModal.cpp src/Core/Editor/Modals/QuickOpenModal.h)
list(APPEND editorsrc src/Core/Editor/Modals/BuildMessagesModal.cpp src/Core/Editor/Modals/BuildMessagesModal.h)
list(APPEND editorsrc src/Core/Editor/Views/GutterView.cpp src/Core/Editor/Views/GutterView.h)
list(APPEND editorsrc src/Core/Editor/Views/OverviewView.cpp src/Core/Editor/Views/OverviewView.h)
list(APPEND editorsrc src/Core/Editor/Views/EditorHeaderView.h)
list(APPEND editorsrc src/Core/Editor/Views/DiskChangeBarView.cpp src/Core/Editor/Views/DiskChangeBarView.h)
list(APPEND editorsrc src/Core/Editor/Views/HSplitViewStatus.cpp src/Core/Editor/Views/HSplitViewStatus.h)
list(APPEND editorsrc src/Core/Editor/Views/TerminalView.cpp src/Core/Editor/Views/TerminalView.h)
list(APPEND editorsrc src/Core/Editor/Views/PanelView.cpp src/Core/Editor/Views/PanelView.h)
list(APPEND editorsrc src/Core/Editor/Views/PanelLayout.cpp src/Core/Editor/Views/PanelLayout.h)
list(APPEND editorsrc src/Core/Editor/Views/PanelHost.cpp src/Core/Editor/Views/PanelHost.h)
list(APPEND editorsrc src/Core/Agent/AgentIntegration.h src/Core/Agent/NoAgent.h)
list(APPEND editorsrc src/Core/Agent/ClaudeAgent.cpp src/Core/Agent/ClaudeAgent.h)
list(APPEND editorsrc src/Core/Agent/AgentIntegrations.cpp src/Core/Agent/AgentIntegrations.h)
list(APPEND editorsrc src/Core/Agent/AgentQuestion.cpp src/Core/Agent/AgentQuestion.h)
list(APPEND editorsrc src/Core/Agent/AgentQuestionTemplate.cpp src/Core/Agent/AgentQuestionTemplate.h)
list(APPEND editorsrc src/Core/Tools/ToolCommand.cpp src/Core/Tools/ToolCommand.h)
list(APPEND editorsrc src/Core/Tools/RunRecipe.cpp src/Core/Tools/RunRecipe.h)
list(APPEND editorsrc src/Core/Editor/Views/MessagesView.cpp src/Core/Editor/Views/MessagesView.h)
list(APPEND editorsrc src/Core/Editor/Views/WorkspaceView.cpp src/Core/Editor/Views/WorkspaceView.h)
list(APPEND editorsrc src/Core/Editor/Views/EditorViewContainer.h)

# Rendering + controllers
list(APPEND editorsrc src/Core/Editor/LineRender.cpp src/Core/Editor/LineRender.h)
list(APPEND editorsrc src/Core/Editor/AgentAsk.cpp src/Core/Editor/AgentAsk.h)
list(APPEND editorsrc src/Core/Editor/CaretValues.cpp src/Core/Editor/CaretValues.h)
list(APPEND editorsrc src/Core/Editor/ToolRun.cpp src/Core/Editor/ToolRun.h)
list(APPEND editorsrc src/Core/Editor/HealthReport.cpp src/Core/Editor/HealthReport.h)
list(APPEND editorsrc src/Core/Editor/ActionCatalog.cpp src/Core/Editor/ActionCatalog.h)
list(APPEND editorsrc src/Core/Editor/Modals/AllActionsModal.cpp src/Core/Editor/Modals/AllActionsModal.h)
list(APPEND editorsrc src/Core/Editor/Modals/CommitListModal.cpp src/Core/Editor/Modals/CommitListModal.h)
list(APPEND editorsrc src/Core/Editor/DiskChangeNotice.cpp src/Core/Editor/DiskChangeNotice.h)
list(APPEND editorsrc src/Core/Editor/Controllers/EditController.cpp src/Core/Editor/Controllers/EditController.h)
list(APPEND editorsrc src/Core/Editor/Controllers/TerminalController.cpp src/Core/Editor/Controllers/TerminalController.h)
list(APPEND editorsrc src/Core/Editor/Controllers/QuickCommandController.cpp src/Core/Editor/Controllers/QuickCommandController.h)

# ---------------------------------------------------------------------------
# jsapi — JS engine wrapper layer (src/Core/JSEngine/)
# ---------------------------------------------------------------------------
list(APPEND jsapi src/Core/JSEngine/JSPluginEngine.cpp src/Core/JSEngine/JSPluginEngine.h)
list(APPEND jsapi src/Core/JSEngine/JSPluginCommand.cpp src/Core/JSEngine/JSPluginCommand.h)
list(APPEND jsapi src/Core/JSEngine/Modules/ConsoleAPIWrapper.cpp src/Core/JSEngine/Modules/ConsoleAPIWrapper.h)
list(APPEND jsapi src/Core/JSEngine/Modules/DocumentAPIWrapper.cpp src/Core/JSEngine/Modules/DocumentAPIWrapper.h)
list(APPEND jsapi src/Core/JSEngine/Modules/EditorAPIWrapper.cpp src/Core/JSEngine/Modules/EditorAPIWrapper.h)
list(APPEND jsapi src/Core/JSEngine/Modules/TerminalAPIWrapper.cpp src/Core/JSEngine/Modules/TerminalAPIWrapper.h)
list(APPEND jsapi src/Core/JSEngine/Modules/NamedColorsAPIWrapper.cpp src/Core/JSEngine/Modules/NamedColorsAPIWrapper.h)
# list(APPEND jsapi src/Core/JSEngine/Modules/TextBufferAPIWrapper.cpp src/Core/JSEngine/Modules/TextBufferAPIWrapper.h)
list(APPEND jsapi src/Core/JSEngine/Modules/ThemeAPIWrapper.cpp src/Core/JSEngine/Modules/ThemeAPIWrapper.h)
list(APPEND jsapi src/Core/JSEngine/Modules/ConfigAPIWrapper.cpp src/Core/JSEngine/Modules/ConfigAPIWrapper.h)
list(APPEND jsapi src/Core/JSEngine/Modules/ThemesAPIWrapper.cpp src/Core/JSEngine/Modules/ThemesAPIWrapper.h)
list(APPEND jsapi src/Core/JSEngine/Modules/ViewAPIWrapper.cpp src/Core/JSEngine/Modules/ViewAPIWrapper.h)

# ---------------------------------------------------------------------------
# graphics_sdlsrc — SDL rendering backend (SDL2 XOR SDL3; mutually exclusive)
# ---------------------------------------------------------------------------
if (GEDIT_BUILD_SDL3 AND GEDIT_BUILD_SDL2)
    message(WARNING "Both GEDIT_BUILD_SDL3 and GEDIT_BUILD_SDL2 are ON — SDL3 takes priority, SDL2 will be ignored.")
endif()

if (GEDIT_BUILD_SDL3)
    list(APPEND graphics_sdlsrc src/Core/Graphics/SDL3/SDLScreen.cpp src/Core/Graphics/SDL3/SDLScreen.h)
    list(APPEND graphics_sdlsrc src/Core/Graphics/SDL3/SDLDrawContext.cpp src/Core/Graphics/SDL3/SDLDrawContext.h)
    list(APPEND graphics_sdlsrc src/Core/Graphics/SDL3/SDLWindow.cpp src/Core/Graphics/SDL3/SDLWindow.h)
    list(APPEND graphics_sdlsrc src/Core/Graphics/SDL3/SDLTranslate.cpp src/Core/Graphics/SDL3/SDLTranslate.h)
    list(APPEND graphics_sdlsrc src/Core/Graphics/SDL3/SDLTextureCache.cpp src/Core/Graphics/SDL3/SDLTextureCache.h)
    list(APPEND graphics_sdlsrc src/Core/Graphics/SDL3/SDLFontManager.cpp src/Core/Graphics/SDL3/SDLFontManager.h)
    list(APPEND graphics_sdlsrc src/Core/Graphics/SDL3/SDLFont.cpp src/Core/Graphics/SDL3/SDLFont.h)
    list(APPEND graphics_sdlsrc src/Core/Graphics/SDL3/SDLKeyboardDriver.cpp src/Core/Graphics/SDL3/SDLKeyboardDriver.h)
    list(APPEND graphics_sdlsrc src/Core/Graphics/SDL3/SDLColor.h)
    list(APPEND graphics_sdlsrc src/Core/Graphics/SDL3/SDLCursor.h)

    # Use the keg-specific prefix so find_package resolves SDL3's own include dir
    # (not the global /opt/homebrew/include symlink tree, which loses to any stale
    # SDL3 install under /usr/local/include in the compiler's default search order).
    if (APPLE AND BREW)
        execute_process(COMMAND ${BREW} --prefix sdl3
            OUTPUT_VARIABLE _sdl3_prefix OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
        if (_sdl3_prefix)
            list(PREPEND CMAKE_PREFIX_PATH "${_sdl3_prefix}")
        endif()
    endif()
    # Windows, and Linux without libsdl3-dev, fetch it (cmake/CMakeDeps.cmake)
    if (NOT TARGET SDL3::SDL3)
        find_package(SDL3 REQUIRED CONFIG)
        message(STATUS "SDL3 found: ${SDL3_VERSION} (${SDL3_DIR})")
    endif()
    list(APPEND extlibs SDL3::SDL3)
    add_definitions(-DGEDIT_USE_SDL3)

elseif (GEDIT_BUILD_SDL2)
    message(DEPRECATION "The SDL2 backend is deprecated and will be removed (hitlist #87) - SDL3 is the default on every "
        "platform. Reconfigure with -DGEDIT_BUILD_SDL2=OFF -DGEDIT_BUILD_SDL3=ON.")
    list(APPEND graphics_sdlsrc src/Core/Graphics/SDL2/SDLScreen.cpp src/Core/Graphics/SDL2/SDLScreen.h)
    list(APPEND graphics_sdlsrc src/Core/Graphics/SDL2/SDLDrawContext.cpp src/Core/Graphics/SDL2/SDLDrawContext.h)
    list(APPEND graphics_sdlsrc src/Core/Graphics/SDL2/SDLWindow.cpp src/Core/Graphics/SDL2/SDLWindow.h)
    list(APPEND graphics_sdlsrc src/Core/Graphics/SDL2/SDLTranslate.cpp src/Core/Graphics/SDL2/SDLTranslate.h)
    list(APPEND graphics_sdlsrc src/Core/Graphics/SDL2/SDLFontManager.cpp src/Core/Graphics/SDL2/SDLFontManager.h)
    list(APPEND graphics_sdlsrc src/Core/Graphics/SDL2/SDLFont.cpp src/Core/Graphics/SDL2/SDLFont.h)
    list(APPEND graphics_sdlsrc src/Core/Graphics/SDL2/SDLKeyboardDriver.cpp src/Core/Graphics/SDL2/SDLKeyboardDriver.h)
    list(APPEND graphics_sdlsrc src/Core/Graphics/SDL2/SDLColor.h)
    list(APPEND graphics_sdlsrc src/Core/Graphics/SDL2/SDLCursor.h)

    if (APPLE AND BREW)
        execute_process(COMMAND ${BREW} --prefix sdl2
            OUTPUT_VARIABLE _sdl2_prefix OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
        if (_sdl2_prefix)
            list(PREPEND CMAKE_PREFIX_PATH "${_sdl2_prefix}")
        endif()
    endif()
    find_package(SDL2 REQUIRED CONFIG)
    message(STATUS "SDL2 found: ${SDL2_VERSION} (${SDL2_DIR})")
    list(APPEND extlibs SDL2::SDL2)
    add_definitions(-DGEDIT_USE_SDL2)
endif()

# ---------------------------------------------------------------------------
# graphics_gansisrc — the Gansi screen. Coexists with SDL (not XOR). Built everywhere - the headless screen draws
# into one (GEDIT_HAVE_GANSI); the screen on the terminal the editor runs in (GansiScreenPosix.cpp, the ANSI backend)
# only where GEDIT_BUILD_ANSI is ON. Links the `gansi` library (added above).
# ---------------------------------------------------------------------------
list(APPEND graphics_gansisrc src/Core/Graphics/Gansi/GansiScreen.cpp src/Core/Graphics/Gansi/GansiScreen.h)
list(APPEND graphics_gansisrc src/Core/Graphics/Gansi/GansiWindow.cpp src/Core/Graphics/Gansi/GansiWindow.h)
list(APPEND graphics_gansisrc src/Core/Graphics/Gansi/GansiDrawContext.cpp src/Core/Graphics/Gansi/GansiDrawContext.h)
list(APPEND graphics_gansisrc src/Core/Graphics/Gansi/GansiKeyboardDriver.cpp src/Core/Graphics/Gansi/GansiKeyboardDriver.h)
list(APPEND graphics_gansisrc src/Core/Graphics/Gansi/GansiTranslate.h)
if (GEDIT_BUILD_ANSI)
    list(APPEND graphics_gansisrc src/Core/Graphics/Gansi/GansiScreenPosix.cpp)
endif()


# append configuration stuff - these are copied with custom command


# include and link directories for project and dependencies
# all deps are imported targets (yaml-cpp::yaml-cpp, SDL3::SDL3, fmt, nlohmann_json, gnklog);
# include dirs are carried transitively — only our own src paths need explicit listing here.
list(APPEND includedirs src/ src/ext/stb)
list(APPEND includedirs ${gnklog_SOURCE_DIR}/src)
list(APPEND includedirs ${DUKTAPE_HOME})
list(APPEND includedirs ${DUKTAPE_EXTRAS}/module-node)


target_sources(${CUR_TARGET} PUBLIC ${coresrc} ${uisrc} ${editorsrc} ${platformsrc} ${graphics_sdlsrc} ${graphics_gansisrc} ${jsapi} ${duktape})
target_include_directories(${CUR_TARGET} PUBLIC ${includedirs})
target_link_libraries(${CUR_TARGET} ${extlibs})

#
# unit testing
#
list(APPEND utestsrc utests/test_main.cpp)
list(APPEND utestsrc utests/test_launch.cpp)

list(APPEND utestsrc utests/test_assetloader.cpp)
list(APPEND utestsrc utests/test_clipboard.cpp)
list(APPEND utestsrc utests/test_runloop.cpp)
list(APPEND utestsrc utests/test_cpplang.cpp)
list(APPEND utestsrc utests/test_codeindex.cpp)
list(APPEND utestsrc utests/test_structuredump.cpp)
list(APPEND utestsrc utests/test_viewcontainer.cpp)
list(APPEND utestsrc utests/test_exclusion.cpp)
# Real children; the terminal's shell next to them is unix only until Windows' pty (phase 4, docs/windows-port.md §7)
list(APPEND utestsrc utests/test_process.cpp)
if (WIN32)
    list(APPEND utestsrc utests/test_process_windows.cpp)
else()
    list(APPEND utestsrc utests/test_process_pty.cpp)
endif()
list(APPEND utestsrc utests/test_platform.cpp)
list(APPEND utestsrc utests/test_lineendings.cpp)
list(APPEND utestsrc utests/test_gitstatus.cpp)
list(APPEND utestsrc utests/test_gitrevision.cpp)
list(APPEND utestsrc utests/test_diffprojection.cpp)
list(APPEND utestsrc utests/test_documentdiff.cpp)
list(APPEND utestsrc utests/test_diffview.cpp)
list(APPEND utestsrc utests/test_reload.cpp)
list(APPEND utestsrc utests/test_encoding.cpp)
list(APPEND utestsrc utests/test_openfiles.cpp)
list(APPEND utestsrc utests/test_allactions.cpp)
list(APPEND utestsrc utests/test_glyphfont.cpp)
list(APPEND utestsrc utests/test_linediff.cpp)
list(APPEND utestsrc utests/test_linemerge.cpp)
list(APPEND utestsrc utests/test_overviewmap.cpp)
list(APPEND utestsrc utests/test_minimap.cpp)
list(APPEND utestsrc utests/test_pixels.cpp)
list(APPEND utestsrc utests/test_bufferbase.cpp)
list(APPEND utestsrc utests/test_imageview.cpp)
list(APPEND utestsrc utests/test_svgdocument.cpp)
list(APPEND utestsrc utests/test_graphview.cpp)
list(APPEND utestsrc utests/test_typetofind.cpp)
list(APPEND utestsrc utests/test_filefinder.cpp)
list(APPEND utestsrc utests/test_quickopen.cpp)
list(APPEND utestsrc utests/test_changemarks.cpp)
list(APPEND utestsrc utests/test_cppnumbers.cpp)
list(APPEND utestsrc utests/test_jsonlang.cpp)
list(APPEND utestsrc utests/test_datalanguage.cpp)
list(APPEND utestsrc utests/test_markdown.cpp)
list(APPEND utestsrc utests/test_yamllang.cpp)
list(APPEND utestsrc utests/test_config.cpp)
list(APPEND utestsrc utests/test_themeimport.cpp)
list(APPEND utestsrc utests/test_dcoverlay.cpp)
list(APPEND utestsrc utests/test_editorapi.cpp)
list(APPEND utestsrc utests/test_document.cpp)
list(APPEND utestsrc utests/test_hexprojection.cpp)
list(APPEND utestsrc utests/test_wrapprojection.cpp)
list(APPEND utestsrc utests/test_bytestream.cpp)
list(APPEND utestsrc utests/test_hexview.cpp)
list(APPEND utestsrc utests/test_autopair.cpp)
list(APPEND utestsrc utests/test_indent.cpp)
list(APPEND utestsrc utests/test_jsengine.cpp)
list(APPEND utestsrc utests/test_keymapping.cpp)
list(APPEND utestsrc utests/test_layout.cpp)
list(APPEND utestsrc utests/test_panellayout.cpp)
list(APPEND utestsrc utests/test_agent.cpp)
list(APPEND utestsrc utests/test_runrecipe.cpp)
list(APPEND utestsrc utests/test_healthreport.cpp)
list(APPEND utestsrc utests/test_modal.cpp)
list(APPEND utestsrc utests/test_find.cpp)
list(APPEND utestsrc utests/test_buildmessages.cpp)
list(APPEND utestsrc utests/test_texturl.cpp)
list(APPEND utestsrc utests/test_terminalselection.cpp)
list(APPEND utestsrc utests/test_linelayout.cpp)
list(APPEND utestsrc utests/test_strutil.cpp)
list(APPEND utestsrc utests/test_theme.cpp)
list(APPEND utestsrc utests/test_timer.cpp)
list(APPEND utestsrc utests/test_textbuffer.cpp)
list(APPEND utestsrc utests/test_unicode.cpp)
list(APPEND utestsrc utests/test_vnav.cpp)
list(APPEND utestsrc utests/test_terminalscreen.cpp)
list(APPEND utestsrc utests/test_terminalcontroller.cpp)
list(APPEND utestsrc utests/test_workspace.cpp)
list(APPEND utestsrc utests/test_folderscanner.cpp)
list(APPEND utestsrc utests/test_foldermonitor.cpp)
list(APPEND utestsrc utests/test_treeview.cpp)
list(APPEND utestsrc utests/test_mouseclicktracker.cpp)
list(APPEND utestsrc utests/test_session.cpp)
list(APPEND utestsrc utests/test_userdirs.cpp)
list(APPEND utestsrc utests/test_installpaths.cpp)
if (GEDIT_BUILD_ANSI)
    list(APPEND utestsrc utests/test_gansibackend.cpp)
endif()



add_library(utests SHARED ${coresrc} ${uisrc} ${editorsrc} ${platformsrc} ${graphics_sdlsrc} ${graphics_gansisrc} ${jsapi} ${duktape} ${utestsrc})
if (MSVC)
    target_compile_options(utests PUBLIC -DTRUN_USE_V1 "$<$<COMPILE_LANGUAGE:CXX>:/FI${CMAKE_CURRENT_SOURCE_DIR}/utests/WinTestPrelude.h>")
else()
    target_compile_options(utests PUBLIC -fPIC -D TRUN_USE_V1)
endif()
target_include_directories(utests PUBLIC ${includedirs} ${CMAKE_BINARY_DIR}/generated)
target_include_directories(utests SYSTEM PUBLIC ${DUKGLUE_HOME}/include)
# CMake strips /usr/local/include from target_include_directories on macOS (treats it as an
# implicit system path). The raw -I flag bypasses that deduplication and is the only reliable
# way to force it through after the macOS SDK upgrade that dropped it from the default path.
if (TRUN_INCLUDE_DIR)
    target_compile_options(utests PUBLIC -I${TRUN_INCLUDE_DIR})
endif()
target_link_libraries(utests ${extlibs})
gedit_warning_flags(utests)

# test_process_stopall_atexit runs it: a program of its own that exits with a process running (open-bugs #32); also
# what a child sees (its working directory, its arguments)
if (WIN32)
    add_executable(process-exit-helper utests/helpers/process_exit_helper.cpp src/Core/Process.cpp
                   src/Core/windows/ProcessWindows.cpp src/Core/windows/PlatformWindows.cpp)
else()
    add_executable(process-exit-helper utests/helpers/process_exit_helper.cpp src/Core/Process.cpp src/Core/unix/ProcessUnix.cpp)
endif()
target_include_directories(process-exit-helper PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
gedit_warning_flags(process-exit-helper)
add_dependencies(utests process-exit-helper)

# Code index lexer benchmark (docs/code-index.md step 0) - a plain executable, not a trun case (trun links
# the ASan runtime, which skews allocation-heavy numbers). Build in release: cmake --build --preset release
# --target gedit-bench; run from the build dir.
add_executable(gedit-bench utests/bench/codeindex_bench.cpp ${coresrc} ${uisrc} ${editorsrc} ${platformsrc} ${graphics_sdlsrc} ${graphics_gansisrc} ${jsapi} ${duktape})
target_include_directories(gedit-bench PUBLIC ${includedirs} ${CMAKE_BINARY_DIR}/generated)
target_include_directories(gedit-bench SYSTEM PUBLIC ${DUKGLUE_HOME}/include)
target_link_libraries(gedit-bench ${extlibs})
gedit_warning_flags(gedit-bench)
add_dependencies(gedit-bench plugins resources)
set_target_properties(gedit-bench PROPERTIES EXCLUDE_FROM_ALL true)


# One mirror for both asset sources: copies what changed and deletes what the sources no longer have (open-bugs #22).
# 'plugins' stays as a name for the targets that depend on it.
add_custom_target(resources ${CMAKE_COMMAND}
        -DRESOURCES_DIR=${CMAKE_CURRENT_SOURCE_DIR}/Assets/Resources
        -DPLUGINS_DIR=${CMAKE_CURRENT_SOURCE_DIR}/src/Plugins
        -DDEST_DIR=${EDITOR_ASSET_DIR}
        -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/MirrorAssets.cmake)

add_custom_target(plugins DEPENDS resources)

add_custom_target(testfiles ${CMAKE_COMMAND} -E copy_directory_if_different
        ${CMAKE_CURRENT_SOURCE_DIR}/Assets/testfiles ${CMAKE_CURRENT_BINARY_DIR}/testfiles)

#add_dependencies(${CUR_TARGET} config colors font plugins default_theme resources)
add_dependencies(${CUR_TARGET} plugins resources)
add_dependencies(utests plugins resources testfiles)


#set_target_properties(logtest PROPERTIES EXCLUDE_FROM_ALL true)
set_target_properties(gnklog_utest PROPERTIES EXCLUDE_FROM_ALL true)
set_target_properties(utests PROPERTIES EXCLUDE_FROM_ALL true)
