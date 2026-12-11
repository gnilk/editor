//
// A selection in the terminal made with the mouse (docs/usability-round.md §23 part 2, hitlist #90): from the press to
// the pointer, by characters (a drag), words (a double click) or lines (a triple click). Held in absolute rows (the
// abs-row spine of TerminalScreen), so it stays on its text while output scrolls the view.
//
// Pure: the rows' text and whether a row wrapped into the next come in as functions, so it is tested without a screen.
// A row's text is one character per cell; a wide character's right half is '\0' and is left out of the copied text.
//

#ifndef GEDIT_TERMINALSELECTION_H
#define GEDIT_TERMINALSELECTION_H

#include <cstdint>
#include <functional>
#include <string>
#include <utility>

namespace gedit {
    class TerminalSelection {
    public:
        enum class kUnit {
            kChar,      // a drag
            kWord,      // a double click: a run of characters a path or a URL is made of
            kLine,      // a triple click: the line - every row the terminal wrapped it over
        };
        // A cell: its absolute row and column
        struct Pos {
            uint64_t abs = 0;
            int col = 0;

            bool operator<(const Pos &other) const {
                return (abs < other.abs) || ((abs == other.abs) && (col < other.col));
            }
            bool operator==(const Pos &other) const {
                return (abs == other.abs) && (col == other.col);
            }
        };
        using RowText = std::function<std::u32string(uint64_t abs)>;
        using IsRowWrapped = std::function<bool(uint64_t abs)>;
    public:
        TerminalSelection() = default;
        virtual ~TerminalSelection() = default;

        // A press at 'at'. A word or a line is selected at once; characters only once the pointer moves to another cell
        void Start(const Pos &at, kUnit newUnit, const RowText &rowText, const IsRowWrapped &isWrapped);
        // The pointer at 'to' while the button is held: from the press to here, in the press's unit
        void Extend(const Pos &to, const RowText &rowText, const IsRowWrapped &isWrapped);
        void Clear();

        // Something is selected (a press that never moved selects nothing)
        bool IsActive() const {
            return isActive;
        }
        // The selected cells: [first, second) - the first cell, and the cell after the last
        std::pair<Pos, Pos> Range() const {
            return {start, end};
        }
        // What a copy puts on the clipboard: each row's part, its trailing blanks dropped - unless the terminal wrapped
        // it, then the next row's part follows it directly; a line end is '\n'
        std::u32string Text(const RowText &rowText, const IsRowWrapped &isWrapped) const;

        // The word under a cell: [first, last) columns; a cell that is no word character is a word of its own
        static std::pair<int, int> WordAt(const std::u32string &text, int col);
    private:
        void Update(const Pos &to, const RowText &rowText, const IsRowWrapped &isWrapped);
        // The first and last absolute rows of the line 'abs' is part of (rows wrapped into one another)
        static std::pair<uint64_t, uint64_t> LineRows(uint64_t abs, const IsRowWrapped &isWrapped);
    private:
        kUnit unit = kUnit::kChar;
        Pos anchor = {};
        Pos start = {};
        Pos end = {};
        bool isActive = false;
    };
}

#endif //GEDIT_TERMINALSELECTION_H
