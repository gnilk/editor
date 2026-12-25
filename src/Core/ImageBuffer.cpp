//
// ImageBuffer - decoding with stb_image (src/ext/stb: PNG, JPEG, BMP, GIF's first frame, TGA)
//
#include <cstring>
#include <fstream>
#include <vector>

#include "ImageBuffer.h"
#include "stb_image.h"

using namespace gedit;

ImageBuffer::Ref ImageBuffer::Create() {
    auto buffer = std::make_shared<ImageBuffer>();
    buffer->bufferState = kBuffer_FileRef;
    buffer->isReadOnly = true;
    return buffer;
}

bool ImageBuffer::Load(const std::filesystem::path &pathName) {
    std::ifstream file(pathName, std::ios::binary);
    if (!file) {
        return false;
    }
    std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    if (file.bad()) {
        return false;
    }
    fileSize = bytes.size();
    fileBytes = BinBuffer::CreateFrom(bytes.data(), bytes.size());
    Decode(bytes.data(), bytes.size());
    ChangeBufferState(kBuffer_Loaded);
    return true;
}

bool ImageBuffer::Decode(const uint8_t *data, size_t size) {
    formatName = FormatOf(data, size);
    failureReason.clear();
    int width = 0;
    int height = 0;
    int channels = 0;
    auto pixels = stbi_load_from_memory(data, (int)size, &width, &height, &channels, PixelImage::kBytesPerPixel);
    if (pixels == nullptr) {
        auto reason = stbi_failure_reason();
        failureReason = (reason != nullptr) ? reason : "unknown";
        image.Assign(0, 0, nullptr);
        return false;
    }
    image.Assign(width, height, pixels);
    stbi_image_free(pixels);
    return true;
}

void ImageBuffer::Close() {
    image.Assign(0, 0, nullptr);
    fileBytes = nullptr;
    failureReason.clear();
    if ((bufferState == kBuffer_Changed) || (bufferState == kBuffer_Loaded)) {
        ChangeBufferState(kBuffer_FileRef);
    }
}

std::string ImageBuffer::FormatOf(const uint8_t *data, size_t size) {
    auto startsWith = [data, size](const char *magic, size_t length) {
        return (size >= length) && (std::memcmp(data, magic, length) == 0);
    };
    if (startsWith("\x89PNG\r\n\x1a\n", 8)) {
        return "PNG";
    }
    if (startsWith("\xff\xd8\xff", 3)) {
        return "JPEG";
    }
    if (startsWith("GIF8", 4)) {
        return "GIF";
    }
    if (startsWith("BM", 2)) {
        return "BMP";
    }
    // TGA has no magic of its own - the decoder tells
    return {};
}
