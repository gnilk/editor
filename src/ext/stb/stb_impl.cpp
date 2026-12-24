// Single compilation unit for stb single-header library implementations.
// Including the implementation defines here ensures each symbol is defined
// exactly once, regardless of how many backends include these headers.

#define STB_RECT_PACK_IMPLEMENTATION
#include "stb_rect_pack.h"

#define STB_TRUETYPE_IMPLEMENTATION
#include "stb_truetype.h"

// The window/taskbar icon (SDLScreen::SetWindowIcon) and the image view (ImageBuffer, docs/image-view.md)
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_ONLY_BMP
#define STBI_ONLY_GIF
#define STBI_ONLY_TGA
#include "stb_image.h"
