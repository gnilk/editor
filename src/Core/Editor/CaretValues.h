//
// What a tool or a question may be told about the caret: {file} (relative to the root when it is in it), {line} (1
// based) and {symbol} (the identifier under or just before the caret) - shared by '.ask' templates (AgentAsk) and
// '.run' recipes (ToolRun). All empty without a document that has a file.
//

#ifndef GEDIT_CARETVALUES_H
#define GEDIT_CARETVALUES_H

#include <filesystem>
#include <string>

#include "Core/Document.h"
#include "Core/Tools/ToolCommand.h"

namespace gedit {
    class CaretValues {
    public:
        // Adds file / line / symbol to 'inOutValues' - empty ones when 'document' is null or has no file
        static void Add(const Document::Ref &document, const std::filesystem::path &root, ToolCommand::Values &inOutValues);
        // The identifier under (or just before) the caret - empty when there is none
        static std::string WordAt(const std::u32string &text, size_t idxChar);
    };
}

#endif //GEDIT_CARETVALUES_H
