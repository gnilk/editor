//
// Created by gnilk on 15.06.26.
//
// DocumentViewMode — how the active document is presented in the view. Lives in its own leaf header so
// both DocumentViewState (the live state) and the session DTOs (Core/Session/SessionState.h) can depend
// on it without the two headers having to include each other.
//

#ifndef EDITOR_DOCUMENTVIEWMODE_H
#define EDITOR_DOCUMENTVIEWMODE_H

#include <string_view>

namespace gedit {
    // The caret (lineCursor) stays in canonical text coordinates regardless; Hex mode renders the same
    // buffer as an offset|hex|ASCII projection (see HexProjection / ByteStreamReader). Per-view, so two
    // views of one document can differ. Each mode has a view in EditorViewContainer (docs/image-view.md §2.5).
    enum class DocumentViewMode {
        kText,
        kHex,
        kImage,
        kGraph,     // an SVG drawn (GraphView, docs/graph-view.md) - its buffer is text, Text edits it
        kDiff,      // the text against a base revision, side by side (DiffView, hitlist #68) - any text file
    };

    // The names the session file (and the file_kinds table) uses ("text", "hex", "image") - one table, so a new mode is one line
    struct DocumentViewModeName {
        DocumentViewMode mode;
        std::string_view name;
    };
    inline constexpr DocumentViewModeName DOCUMENT_VIEW_MODE_NAMES[] = {
        {DocumentViewMode::kText, "text"},
        {DocumentViewMode::kHex, "hex"},
        {DocumentViewMode::kImage, "image"},
        {DocumentViewMode::kGraph, "graph"},
        {DocumentViewMode::kDiff, "diff"},
    };

    inline std::string_view DocumentViewModeToName(DocumentViewMode mode) {
        for (auto &entry : DOCUMENT_VIEW_MODE_NAMES) {
            if (entry.mode == mode) {
                return entry.name;
            }
        }
        return "text";
    }

    // A name no mode has (a hand-edited session, a mode this build doesn't know) reads as Text
    inline DocumentViewMode DocumentViewModeFromName(std::string_view name) {
        for (auto &entry : DOCUMENT_VIEW_MODE_NAMES) {
            if (entry.name == name) {
                return entry.mode;
            }
        }
        return DocumentViewMode::kText;
    }
}

#endif //EDITOR_DOCUMENTVIEWMODE_H
