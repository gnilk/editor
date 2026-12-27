//
// See CaretValues.h
//

#include "CaretValues.h"
#include "Core/ActionHelper.h"
#include "Core/Editor.h"
#include "Core/PathUtil.h"
#include "Core/UnicodeHelper.h"

using namespace gedit;

static bool IsWordChar(char32_t ch) {
    return ((ch >= U'a') && (ch <= U'z')) || ((ch >= U'A') && (ch <= U'Z')) || ((ch >= U'0') && (ch <= U'9')) || (ch == U'_');
}

void CaretValues::Add(const Document::Ref &document, const std::filesystem::path &root, ToolCommand::Values &inOutValues) {
    inOutValues["file"] = "";
    inOutValues["line"] = "";
    inOutValues["symbol"] = "";
    inOutValues["class"] = "";
    inOutValues["function"] = "";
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
    std::u32string text;
    if (line != nullptr) {
        line->Lock();
        text = line->Buffer();
        line->Release();
    }
    inOutValues["symbol"] = WordAt(text, lineCursor.cursor.position.x);
    auto canonical = pathutil::CanonicalPath(path).string();
    auto index = Editor::Instance().GetCodeIndex();
    auto idxLine = (uint32_t)lineCursor.idxActiveLine;
    auto idxChar = (size_t)lineCursor.cursor.position.x;
    auto locals = (index != nullptr) ? ActionHelper::LocalsAtCursor(document, canonical) : GoToResolver::Locals{};
    AddFromIndex(index.get(), text, idxChar, idxLine, canonical, EnclosingAt(document, idxLine, idxChar), locals, inOutValues);
}

GoToResolver::Enclosing CaretValues::EnclosingAt(const Document::Ref &document, uint32_t idxLine, size_t idxChar) {
    std::vector<GoToResolver::Brace> braces;
    std::vector<CodeSymbol> symbols;
    auto textBuffer = document->GetTextBuffer();
    if (textBuffer == nullptr) {
        return {};
    }
    for (uint32_t idx = 0; idx <= idxLine; idx++) {
        auto line = textBuffer->LineAt(idx);
        if (line == nullptr) {
            break;
        }
        line->Lock();
        for (auto &attribute : line->Attributes()) {
            if ((idx == idxLine) && ((size_t)std::max(0, attribute.idxOrigString) >= idxChar)) {
                break;
            }
            if (attribute.tokenClass == kLanguageTokenClass::kCodeBlockStart) {
                braces.push_back({idx, true});
            } else if (attribute.tokenClass == kLanguageTokenClass::kCodeBlockEnd) {
                braces.push_back({idx, false});
            }
        }
        // The symbols' own line numbers go stale as lines come and go - the line's place is the truth
        if (auto structure = line->GetStructure(); structure != nullptr) {
            for (auto symbol : structure->symbols) {
                symbol.line = idx;
                symbols.push_back(std::move(symbol));
            }
        }
        line->Release();
    }
    return GoToResolver::EnclosingAt(braces, symbols);
}

// A written scope that is a namespace, not a class: 'gedit' of 'gedit::Free'
static bool IsNamespace(const CodeIndex &index, const std::u32string &scope) {
    auto idxLast = scope.rfind(U"::");
    auto last = (idxLast == std::u32string::npos) ? scope : scope.substr(idxLast + 2);
    for (auto &hit : index.FindExact(last)) {
        if ((hit.kind == kSymbolKind::kNamespace) && ((hit.qualifiedName == scope) || hit.qualifiedName.ends_with(U"::" + scope))) {
            return true;
        }
    }
    return false;
}

// The type a scope names, as the index knows it: one - its whole name; several - the scope as written, the tool takes
// each; none (its header not indexed - a file opened alone) - as written too, the tool reads the whole folder
static std::string ClassNamed(const CodeIndex &index, const std::u32string &scope) {
    auto types = index.TypesNamed(scope);
    return UnicodeHelper::utf32to8((types.size() == 1) ? types.front() : scope);
}

void CaretValues::AddFromIndex(const CodeIndex *index, const std::u32string &text, size_t idxChar, uint32_t idxLine,
                               const std::string &path, const GoToResolver::Enclosing &enclosing, const GoToResolver::Locals &locals,
                               ToolCommand::Values &inOutValues) {
    auto &symbol = inOutValues["symbol"];
    if ((index == nullptr) || !index->HasFile(path)) {
        inOutValues["class"] = symbol;
        inOutValues["function"] = symbol;
        return;
    }
    auto function = GoToResolver::FunctionAt(*index, text, idxChar, idxLine, path, enclosing, locals);
    inOutValues["function"] = UnicodeHelper::utf32to8(function);

    // The name under the caret if it is a type, else the type the caret is in, else the class of the function - the
    // one the name leads to ('InitView' on 'void ImageView::InitView() {', before its body), else the one it is in
    auto symbol32 = UnicodeHelper::utf8to32(symbol);
    auto idxScope = function.rfind(U"::");
    auto methodScope = (idxScope == std::u32string::npos) ? std::u32string{} : function.substr(0, idxScope);
    if (!symbol32.empty() && !index->TypesNamed(symbol32).empty()) {
        inOutValues["class"] = ClassNamed(*index, symbol32);
    } else if (enclosing.type.has_value()) {
        inOutValues["class"] = ClassNamed(*index, enclosing.type->qualifiedName);
    } else if (!methodScope.empty() && !IsNamespace(*index, methodScope)) {
        inOutValues["class"] = ClassNamed(*index, methodScope);
    } else {
        inOutValues["class"] = "";
    }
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
