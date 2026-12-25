//
// ImageBuffer - an image file behind a Document (docs/image-view.md §2.4 C, hitlist #13): the decoded pixels and what
// the status line says about the file. Read-only: Save writes nothing. A file that can't be decoded still loads - the
// view shows why (FailureReason) - only a file that can't be read fails the load.
//
// The size cap (image-view §5, phase 3): an image over Limits is decoded and then halved until it fits - the view's
// zoom and pan stay in the file's pixels (OriginalWidth / OriginalHeight), the copy is 1 / Reduction() of it. One too
// large to decode at all (maxLoadBytes, from the header, before decoding) is a failure with the reason.
//
#ifndef GEDIT_IMAGEBUFFER_H
#define GEDIT_IMAGEBUFFER_H

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "Core/BufferBase.h"
#include "Core/UI/Graphics/PixelImage.h"

namespace gedit {

    class ImageBuffer : public BufferBase {
    public:
        using Ref = std::shared_ptr<ImageBuffer>;

        // The config's 'image:' section (Workspace reads it)
        struct Limits {
            int maxSide = 8192;                                 // under every renderer's texture limit (16384 most)
            uint64_t maxDecodedBytes = 256ull * 1024 * 1024;    // the copy kept, RGBA
            uint64_t maxLoadBytes = 1024ull * 1024 * 1024;      // the full decode, before halving - over it: not shown
        };

    public:
        ImageBuffer() = default;
        virtual ~ImageBuffer() = default;

        // References a file, nothing read yet - read-only; the default Limits, or these
        static Ref Create();
        static Ref Create(const Limits &useLimits);

        kBufferKind Kind() const override {
            return kBufferKind::kImage;
        }
        bool Load(const std::filesystem::path &pathName) override;
        bool Save(const std::filesystem::path &pathName) override {
            return false;
        }
        bool SaveForce(const std::filesystem::path &pathName) override {
            return false;
        }
        void Close() override;
        bool CanEdit() override {
            return false;
        }
        BinBuffer::Ref FileBytes() const override {
            return fileBytes;
        }

        // Decoded from bytes in memory - what Load does after reading the file
        bool Decode(const uint8_t *data, size_t size);

        // The pixels kept - 1 / Reduction() of the file's in each direction
        const PixelImage &Image() const {
            return image;
        }
        // The file's own size in pixels (0 when not decoded)
        int OriginalWidth() const {
            return originalWidth;
        }
        int OriginalHeight() const {
            return originalHeight;
        }
        // 1, or the power of two the image was halved down by to fit the limits
        int Reduction() const {
            return reduction;
        }
        // The power of two a width x height image is halved down by to fit 'limits'
        static int ReductionFor(int width, int height, const Limits &limits);
        // Half of 'src' (width x height RGBA) in each direction, rounded up - a 2x2 box, alpha-weighted so transparent
        // pixels don't darken the edges; the last row / column of an odd size is its own
        static std::vector<uint8_t> Halve(const uint8_t *src, int width, int height, int &newWidth, int &newHeight);
        bool IsDecoded() const {
            return !image.IsEmpty();
        }
        // Why the last decode failed; empty when it didn't
        const std::string &FailureReason() const {
            return failureReason;
        }
        // The file's size in bytes, as read
        uint64_t FileSize() const {
            return fileSize;
        }
        // "PNG", "JPEG", "GIF", "BMP", "TGA" - from the bytes, not the name; empty when none of them
        const std::string &FormatName() const {
            return formatName;
        }
        // The format of 'data' by its first bytes
        static std::string FormatOf(const uint8_t *data, size_t size);

    private:
        Limits limits;
        PixelImage image;
        int originalWidth = 0;
        int originalHeight = 0;
        int reduction = 1;
        BinBuffer::Ref fileBytes = nullptr;     // a new one per load - the hex view notices the change
        std::string failureReason;
        std::string formatName;
        uint64_t fileSize = 0;
    };

}

#endif //GEDIT_IMAGEBUFFER_H
