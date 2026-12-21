# SDL2 backend - deprecated

SDL3 is the backend on every platform (hitlist #87, 2026-12-21). This folder stays for a few builds while SDL3 is
verified on Linux, then it is removed together with the `GEDIT_USE_SDL2` branches.

- Don't add features here; a fix goes into `../SDL3` only.
- To build it anyway: `-DGEDIT_BUILD_SDL3=OFF -DGEDIT_BUILD_SDL2=ON` (CMake prints a deprecation warning, the log a
  warning at start-up).
