//
// ImageBuffer - an image file behind a Document (docs/image-view.md §2.4 C, hitlist #13): the decoded pixels and what
// the status line says about the file. Read-only: Save writes nothing. A file that can't be decoded still loads - the
// view shows why (FailureReason) - only a file that can't be read fails the load.
//
#ifndef GEDIT_IMAGEBUFFER_H
#define GEDIT_IMAGEBUFFER_H

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>

#include "Core/BufferBase.h"
#include "Core/UI/Graphics/PixelImage.h"

namespace gedit {

    class ImageBuffer : public BufferBase {
    public:
        using Ref = std::shared_ptr<ImageBuffer>;

    public:
        ImageBuffer() = default;
        virtual ~ImageBuffer() = default;

        // References a file, nothing read yet - read-only
        static Ref Create();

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

        const PixelImage &Image() const {
            return image;
        }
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
        PixelImage image;
        BinBuffer::Ref fileBytes = nullptr;     // a new one per load - the hex view notices the change
        std::string failureReason;
        std::string formatName;
        uint64_t fileSize = 0;
    };

}

#endif //GEDIT_IMAGEBUFFER_H
