//
// Created by gnilk on 11.06.26.
//
// The LOGIC half of auto-indentation: pure decisions, sibling to AutoPairEngine. Two entry points -
// OnNewLine (the indent of the line created on Enter) and OnInsertChar (electric dedent: typing a closer
// snaps the current line back a level). Everything it needs is in Context (a u32string_view + cursor +
// tabSize + the token class at the cursor), so it is unit-tested directly with a hand-built IndentTable -
// no UI / Line / tokenizer dependency. The model is RELATIVE: indent derives from the reference line's
// leading whitespace plus the trigger deltas, not an absolute brace-depth.
//

#ifndef EDITOR_INDENTENGINE_H
#define EDITOR_INDENTENGINE_H

#include <cstddef>
#include <string_view>
#include <vector>

#include "Core/Line.h"
#include "Core/Language/IndentTable.h"
#include "Core/Language/LanguageTokenClass.h"

namespace gedit {

    class IndentEngine {
    public:
        enum class kIndentAction {
            kNone,        // leave indentation to the default path
            kSetIndent,   // set the target line's leading whitespace to indentLevel * tabSize spaces
        };
        struct Action {
            kIndentAction type = kIndentAction::kNone;
            int indentLevel = 0;            // target indent in TAB UNITS (multiply by tabSize for spaces)
            // Newline-only: the '{|}' expansion. An extra empty line at blankLineLevel sits between, and the
            // closer line lands at indentLevel.
            bool insertBlankLine = false;
            int blankLineLevel = 0;
        };
        // For OnNewLine, lineText[0..cursorX) is the part staying (the reference line) and lineText[cursorX..)
        // is the content moving down - one field captures both halves. For OnInsertChar, lineText is the
        // current line and cursorX is where the char would land.
        struct Context {
            const IndentTable *table = nullptr;
            std::u32string_view lineText;
            int cursorX = 0;
            int tabSize = 4;
            kLanguageTokenClass tokenClassAtCursor = kLanguageTokenClass::kRegular;
            // OnNewLine: the column the reference line is measured from, when the language knows better than
            // its leading whitespace (YAML '- key: v' -> the key's column). -1 = the leading whitespace.
            int referenceColumn = -1;
            // OnNewLine: the language says the reference line opens a block, whatever its last char is
            // (LanguageBase::OpensBlockAtEnd - YAML 'run: |-').
            bool isOpenedByLanguage = false;
        };

        // Token-resolved triggers for ONE line, supplied by the caller (which has the parsed tokens). Optional:
        // when the syntax vector is empty the walk falls back to the raw first/last non-space char of the text.
        // With it, braces inside a string/comment are skipped, so they do not move the running depth.
        struct RangeLineSyntax {
            char32_t firstStructural = 0;   // first non-space char NOT in a string/comment (0 = none on the line)
            char32_t lastStructural = 0;    // last non-space char NOT in a string/comment  (0 = none)
            bool isFrozen = false;          // line starts inside a multi-line construct: leave its bytes alone
        };

        // Reformat (reindent-a-range): the range-shaped sibling of Context. The decision is inherently
        // cross-line, so it carries N lines and an anchor (the trusted indent level of the line ABOVE the
        // range, 0 at file top) rather than one line + cursor. Pure: views + table, no Line dependency.
        struct RangeContext {
            const IndentTable *table = nullptr;
            std::vector<std::u32string_view> lines;     // the lines to reformat, in order
            int anchorLevel = 0;                        // indent level (tab units) of the line above the range
            int tabSize = 4;
            std::vector<RangeLineSyntax> syntax;        // OPTIONAL, parallel to lines; empty => text fallback
        };

        static Action OnNewLine(const Context &ctx);
        static Action OnInsertChar(const Context &ctx, char32_t typed);
        // Returns one absolute indent level (tab units) per input line - a stepped walk seeded by anchorLevel.
        // Empty table => each line's existing leading-indent level, unchanged (plaintext no-op). A line marked
        // frozen (multi-line construct interior) yields -1: "leave this line's bytes untouched".
        static std::vector<int> ReindentRange(const RangeContext &ctx);

        // Region search for reformat (uses the shared SyntaxRegion clean-line seek over live lines - the only
        // part of the engine that is not pure; the live lines carry the stamped lexer state-stack depth).
        // FindAnchorLevel: the trusted seed level for reformatting [startY..] - the clean line above the range,
        // its leading indent +1 if it opens a block. 0 at file top. Read-only: never rewrites the anchor.
        // FindRangeEnd: forward-extend endY through any multi-line construct it ends inside (so a selection
        // ending mid-comment/string is completed, not half-reformatted). Returns >= endY, < lines.size().
        static int FindAnchorLevel(const std::vector<Line::Ref> &lines, size_t startY,
                                   const IndentTable *table, int tabSize);
        static size_t FindRangeEnd(const std::vector<Line::Ref> &lines, size_t endY);

        // The brace pair enclosing the cursor (for ReformatBlock with no selection). found=false if the
        // cursor is not inside a '{ }' block. Braces inside a string/comment (token class in suppressIn) do
        // not nest, so a parsed buffer is matched correctly.
        struct BlockRange {
            bool found = false;
            size_t openY = 0;
            size_t closeY = 0;
        };
        static BlockRange FindEnclosingBlock(const std::vector<Line::Ref> &lines, size_t cursorY, int cursorX,
                                             const IndentTable *table);

        // The whitespace that indents 'columns' columns: spaces, or (a language that says 'insert_spaces: no' - Go)
        // tabs, then spaces for what is left of a tab
        static std::u32string IndentText(int columns, int tabSize, bool isUsingTabs);
        // The columns a line's leading whitespace takes - a tab to the next tab stop
        static int LeadingColumns(std::u32string_view text, int tabSize);

    private:
        static int LeadingIndentLevel(std::u32string_view text, int tabSize);
        static char32_t LastNonSpace(std::u32string_view text);
        static char32_t FirstNonSpace(std::u32string_view text);
        static bool IsAllWhitespace(std::u32string_view text);
    };
}

#endif //EDITOR_INDENTENGINE_H
