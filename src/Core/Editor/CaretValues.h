//
// What a tool or a question may be told about the caret: {file} (relative to the root when it is in it), {line} (1
// based), {symbol} (the identifier under or just before the caret), and from the code index {class} (the type the
// name is, else the type the caret is in - 'gedit::ImageView' on 'InitView' in 'ImageView::InitView') and {function}
// (the function the name leads to, else the one the caret is in, qualified). "In" is by the braces the highlighter left
// on the lines (GoToResolver::EnclosingAt): on a blank line between two functions the caret is in neither. Shared by '.ask' templates (AgentAsk) and
// '.run' recipes (ToolRun). All empty without a document that has a file.
//
// Without an index for the file (not C/C++, not indexed yet) {class} falls back to {symbol}, as it was before the
// index was asked (hitlist #107); {function} too.
//

#ifndef GEDIT_CARETVALUES_H
#define GEDIT_CARETVALUES_H

#include <filesystem>
#include <string>

#include "Core/Document.h"
#include "Core/Index/CodeIndex.h"
#include "Core/Index/GoToResolver.h"
#include "Core/Tools/ToolCommand.h"

namespace gedit {
    class CaretValues {
    public:
        // Adds file / line / symbol to 'inOutValues' - empty ones when 'document' is null or has no file
        static void Add(const Document::Ref &document, const std::filesystem::path &root, ToolCommand::Values &inOutValues);
        // {class} and {function} for a place: 'text' is line 'idxLine' of 'path' (canonical, as the index has it). Without
        // an index, or a file it doesn't know, {symbol} stands in for both. 'inOutValues' must have {symbol}.
        static void AddFromIndex(const CodeIndex *index, const std::u32string &text, size_t idxChar, uint32_t idxLine,
                                 const std::string &path, const GoToResolver::Enclosing &enclosing, const GoToResolver::Locals &locals,
                                 ToolCommand::Values &inOutValues);
        // The braces and symbols of the lines up to the caret, from what the highlighter and the structure pass left on
        // them - no lexing - and what the caret is inside of
        static GoToResolver::Enclosing EnclosingAt(const Document::Ref &document, uint32_t idxLine, size_t idxChar);
        // The identifier under (or just before) the caret - empty when there is none
        static std::string WordAt(const std::u32string &text, size_t idxChar);
    };
}

#endif //GEDIT_CARETVALUES_H
