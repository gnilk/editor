//
// ImageBuffer - decoding with stb_image (src/ext/stb: PNG, JPEG, BMP, GIF's first frame, TGA)
//
#include <cstdio>
#include <cstring>
#include <fstream>
#include <vector>

#include "ImageBuffer.h"
#include "stb_image.h"

using namespace gedit;

ImageBuffer::Ref ImageBuffer::Create() {
    return Create(Limits{});
}

ImageBuffer::Ref ImageBuffer::Create(const Limits &useLimits) {
    auto buffer = std::make_shared<ImageBuffer>();
    buffer->limits = useLimits;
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
    originalWidth = 0;
    originalHeight = 0;
    reduction = 1;
    int width = 0;
    int height = 0;
    int channels = 0;
    // Too large to decode at all - said before stb allocates it
    if (stbi_info_from_memory(data, (int)size, &width, &height, &channels) != 0) {
        auto decodedBytes = (uint64_t)width * (uint64_t)height * PixelImage::kBytesPerPixel;
        if (decodedBytes > limits.maxLoadBytes) {
            char reason[160];
            snprintf(reason, sizeof(reason), "too large - %dx%d is %llu MB decoded, over image.max_load_mb (%llu)", width, height,
                     (unsigned long long)(decodedBytes / (1024 * 1024)), (unsigned long long)(limits.maxLoadBytes / (1024 * 1024)));
            failureReason = reason;
            image.Assign(0, 0, nullptr);
            return false;
        }
    }
    auto pixels = stbi_load_from_memory(data, (int)size, &width, &height, &channels, PixelImage::kBytesPerPixel);
    if (pixels == nullptr) {
        auto reason = stbi_failure_reason();
        failureReason = (reason != nullptr) ? reason : "unknown";
        image.Assign(0, 0, nullptr);
        return false;
    }
    originalWidth = width;
    originalHeight = height;
    reduction = ReductionFor(width, height, limits);
    if (reduction == 1) {
        image.Assign(width, height, pixels);
        stbi_image_free(pixels);
        return true;
    }
    // Halved down to the copy kept: the first step from stb's pixels, the others from the step before
    int newWidth = 0;
    int newHeight = 0;
    auto halved = Halve(pixels, width, height, newWidth, newHeight);
    stbi_image_free(pixels);
    for (int factor = 4; factor <= reduction; factor *= 2) {
        int nextWidth = 0;
        int nextHeight = 0;
        halved = Halve(halved.data(), newWidth, newHeight, nextWidth, nextHeight);
        newWidth = nextWidth;
        newHeight = nextHeight;
    }
    image.Assign(newWidth, newHeight, halved.data());
    return true;
}

int ImageBuffer::ReductionFor(int width, int height, const Limits &limits) {
    int factor = 1;
    while (factor < (1 << 16)) {
        auto reducedWidth = (uint64_t)((width + factor - 1) / factor);
        auto reducedHeight = (uint64_t)((height + factor - 1) / factor);
        bool isSideOk = (limits.maxSide <= 0) || ((reducedWidth <= (uint64_t)limits.maxSide) && (reducedHeight <= (uint64_t)limits.maxSide));
        bool isBytesOk = (reducedWidth * reducedHeight * PixelImage::kBytesPerPixel) <= limits.maxDecodedBytes;
        if (isSideOk && isBytesOk) {
            return factor;
        }
        factor *= 2;
    }
    return factor;
}

std::vector<uint8_t> ImageBuffer::Halve(const uint8_t *src, int width, int height, int &newWidth, int &newHeight) {
    newWidth = (width + 1) / 2;
    newHeight = (height + 1) / 2;
    std::vector<uint8_t> dst((size_t)newWidth * (size_t)newHeight * PixelImage::kBytesPerPixel);
    auto bpp = PixelImage::kBytesPerPixel;
    for (int y = 0; y < newHeight; y++) {
        for (int x = 0; x < newWidth; x++) {
            uint32_t sum[3] = {0, 0, 0};
            uint32_t alphaSum = 0;
            int count = 0;
            for (int dy = 0; dy < 2; dy++) {
                for (int dx = 0; dx < 2; dx++) {
                    int sx = x * 2 + dx;
                    int sy = y * 2 + dy;
                    if ((sx >= width) || (sy >= height)) {
                        continue;
                    }
                    auto pixel = src + ((size_t)sy * (size_t)width + (size_t)sx) * bpp;
                    for (int ch = 0; ch < 3; ch++) {
                        sum[ch] += (uint32_t)pixel[ch] * pixel[3];
                    }
                    alphaSum += pixel[3];
                    count++;
                }
            }
            auto out = dst.data() + ((size_t)y * (size_t)newWidth + (size_t)x) * bpp;
            for (int ch = 0; ch < 3; ch++) {
                out[ch] = (alphaSum > 0) ? (uint8_t)((sum[ch] + alphaSum / 2) / alphaSum) : 0;
            }
            out[3] = (uint8_t)((alphaSum + (uint32_t)count / 2) / (uint32_t)count);
        }
    }
    return dst;
}

void ImageBuffer::Close() {
    image.Assign(0, 0, nullptr);
    originalWidth = 0;
    originalHeight = 0;
    reduction = 1;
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
