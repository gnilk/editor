//
// Smart go-to (docs/code-index.md §5.6): where the name under the cursor can lead. A name is a name (§5.2), so this
// narrows by what the code says and never guesses: what's left is either one place or a list to choose from, best first.
//
// 'a.b' and 'a->b' follow the types on symbols (§11.11): from 'this', a parameter or local the caller hands in, a member
// or a global, link by link. A link that can't be typed ends the chain, and the name is narrowed as it was without one.
//
// Each narrowing step keeps what it had if it would leave nothing: 'Alias::run' finding no 'Alias' in any scope is still
// better answered with every 'run'.
//

#ifndef GOATEDIT_GOTORESOLVER_H
#define GOATEDIT_GOTORESOLVER_H

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "CodeIndex.h"
#include "LocalScanner.h"

namespace gedit {
    class GoToResolver {
    public:
        enum class kMode {
            kDefinition,
            kDeclaration,
            kToggle,        // on one of the two, the other one - anywhere else, the definition
        };

        struct Result {
            std::u32string name;                // what's under the cursor, empty if nothing is
            size_t idxName = 0;
            std::vector<CodeIndex::Hit> hits;   // best first
            bool isAlreadyThere = false;        // the only place it can lead is under the cursor
            // 'lines.size()': the receiver is a library type ('std::vector'), so the project's 'size' isn't meant - no hits
            std::u32string libraryType;
        };

        // The parameters and locals in sight of the cursor (LocalScanner) - the index has none
        using Locals = std::vector<LocalVariable>;

        enum class kRelated {
            kImplementation,    // a class: the types derived from it. A method: its overrides, at any depth.
            kBase,              // a class: its bases. A method: the nearest one it overrides.
        };
    public:
        // 'text' is the line 'idxLine' of 'path'
        static Result Resolve(const CodeIndex &index, const std::u32string &text, size_t idxChar, uint32_t idxLine, const std::string &path, kMode mode, const Locals &locals = {});
        // From the type or method under the cursor, else the one the cursor is in. A name is a name (§5.2): a method overrides
        // any method of that name in a base, so overloads aren't told apart.
        static Result ResolveRelated(const CodeIndex &index, const std::u32string &text, size_t idxChar, uint32_t idxLine, const std::string &path, kRelated related, const Locals &locals = {});
        // The type of the member, variable or function under the cursor (§11.11): what '.' reaches, a container's element.
        // On a type, the type itself.
        static Result ResolveTypeOf(const CodeIndex &index, const std::u32string &text, size_t idxChar, uint32_t idxLine, const std::string &path, const Locals &locals = {});
        // A '{' or '}' the highlighter found, in order - comments and strings hold none
        struct Brace {
            uint32_t line = 0;
            bool isOpen = true;
        };
        // What a place in the code is inside: the innermost function and type whose body is still open there
        struct Enclosing {
            std::optional<CodeSymbol> function;
            std::optional<CodeSymbol> type;
        };

        // From the braces before the place and the symbols of the lines (their 'line' right): each '{' still open belongs
        // to the function / type / namespace on its line, else to the last one after the brace before it (a signature over
        // several lines, a '{' on its own line); a block with none ('if', a lambda) belongs to nothing. Past a body's '}'
        // the place is in it no more - the index's NearestSymbol can't tell, an open file's symbols have no extent.
        static Enclosing EnclosingAt(const std::vector<Brace> &braces, const std::vector<CodeSymbol> &symbols);
        // The function a place in the code is about, qualified as the index has it ('app::Leaf::Draw'): the name under the
        // cursor when it leads to one function (Resolve: a bare call in a method is its class's), else the function the place is
        // inside. Empty when it is in none.
        static std::u32string FunctionAt(const CodeIndex &index, const std::u32string &text, size_t idxChar, uint32_t idxLine, const std::string &path,
                                         const Enclosing &enclosing, const Locals &locals = {});
        // A function's whole name: 'Leaf::Draw' as written out of line -> 'app::Leaf::Draw', the declaration's
        static std::u32string WholeFunctionName(const CodeIndex &index, const std::u32string &qualifiedName);
    };
}

#endif //GOATEDIT_GOTORESOLVER_H
