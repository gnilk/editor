//
// BufferBase - what every kind of buffer behind a Document is (image-view §2.4 C, hitlist #7): a file's contents in
// memory, in one of four states, loaded and saved as its kind does it, read-only or not. TextBuffer (lines, language,
// the parse thread) and ImageBuffer (the decoded pixels) specialise it; a Document holds one.
//
// The generic callers (save, save all, reload, status markers, read-only on open) go through this; "is it text?" is
// asked only where a service really is for text (Document::GetTextBuffer is null otherwise).
//
#ifndef GEDIT_BUFFERBASE_H
#define GEDIT_BUFFERBASE_H

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <memory>

#include "Core/BinBuffer.h"

namespace gedit {

    class BufferBase {
    public:
        using Ref = std::shared_ptr<BufferBase>;

        typedef enum {
            kBuffer_Empty,      // Buffer has been created, but nothing commited
            kBuffer_FileRef,    // Buffer references a file - but data is not loaded
            kBuffer_Loaded,     // Data from file has been loaded
            kBuffer_Changed,    // Data has been changed
        } BufferState;

        enum class kBufferKind {
            kText,
            kImage,
        };

    public:
        BufferBase() = default;
        virtual ~BufferBase() = default;
        BufferBase(const BufferBase &) = delete;
        BufferBase &operator=(const BufferBase &) = delete;

        virtual kBufferKind Kind() const = 0;

        virtual bool Load(const std::filesystem::path &pathName) = 0;
        // Writes only a changed buffer; false when nothing was written (or the kind can't be saved)
        virtual bool Save(const std::filesystem::path &pathName) = 0;
        // Writes whatever the state
        virtual bool SaveForce(const std::filesystem::path &pathName) = 0;
        // The document is closed but kept: back to 'references a file', a reopen loads it again
        virtual void Close() = 0;
        virtual bool CanEdit() = 0;
        // The file's bytes as read, for a kind that keeps them (what Hex shows for a file that isn't text); null for
        // text - its bytes are its lines (ByteStreamReader) - and before a load
        virtual BinBuffer::Ref FileBytes() const {
            return nullptr;
        }

        // Nothing read in yet (or never anything to read)
        bool IsEmpty() const {
            return (bufferState == kBuffer_Empty) || (bufferState == kBuffer_FileRef);
        }
        BufferState GetBufferState() const {
            return bufferState;
        }

        void SetReadOnly(bool newIsReadOnly) {
            isReadOnly = newIsReadOnly;
        }
        bool IsReadOnly() const {
            return isReadOnly;
        }

        // Changes each time the contents (or, for text, their colours) change - for what is built from the whole buffer
        // on the UI thread to know it is stale
        uint64_t Revision() const {
            return revision.load();
        }

    protected:
        virtual void ChangeBufferState(BufferState newState) {
            bufferState = newState;
            revision++;
        }

    protected:
        BufferState bufferState = kBuffer_Empty;
        std::atomic<uint64_t> revision = 0;
        bool isReadOnly = false;
    };

}

#endif //GEDIT_BUFFERBASE_H
