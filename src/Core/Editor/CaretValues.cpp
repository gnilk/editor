//
// See CaretValues.h
//

#include "CaretValues.h"
#include "Core/UnicodeHelper.h"

using namespace gedit;

static bool IsWordChar(char32_t ch) {
    return ((ch >= U'a') && (ch <= U'z')) || ((ch >= U'A') && (ch <= U'Z')) || ((ch >= U'0') && (ch <= U'9')) || (ch == U'_');
}

void CaretValues::Add(const Document::Ref &document, const std::filesystem::path &root, ToolCommand::Values &inOutValues) {
    inOutValues["file"] = "";
    inOutValues["line"] = "";
    inOutValues["symbol"] = "";
    if ((document == nullptr) || document->GetPath().empty()) {
        return;
    }
    auto path = document->GetPath();
    auto relative = path.lexically_relative(root);
    bool isInRoot = !relative.empty() && (relative.begin()->string() != "..");
    inOutValues["file"] = isInRoot ? relative.string() : path.string();
    auto &lineCursor = document->GetLineCursor();
    inOutValues["line"] = std::to_string(lineCursor.idxActiveLine + 1);
    auto line = document->ActiveLine();
    inOutValues["symbol"] = (line != nullptr) ? WordAt(line->Buffer(), lineCursor.cursor.position.x) : "";
}

std::string CaretValues::WordAt(const std::u32string &text, size_t idxChar) {
    if (idxChar > text.size()) {
        idxChar = text.size();
    }
    if (((idxChar == text.size()) || !IsWordChar(text[idxChar])) && (idxChar > 0) && IsWordChar(text[idxChar - 1])) {
        idxChar--;
    }
    if ((idxChar >= text.size()) || !IsWordChar(text[idxChar])) {
        return {};
    }
    size_t start = idxChar;
    while ((start > 0) && IsWordChar(text[start - 1])) {
        start--;
    }
    size_t end = idxChar;
    while ((end < text.size()) && IsWordChar(text[end])) {
        end++;
    }
    return UnicodeHelper::utf32to8(text.substr(start, end - start));
}
