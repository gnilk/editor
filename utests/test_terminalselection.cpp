//
// TerminalSelection (hitlist #90, usability §23 part 2): a mouse selection in the terminal, in absolute rows - by
// characters, words, lines - and the text a copy takes from it.
//
#include <testinterface.h>

#include <map>
#include <string>

#include "Core/TerminalSelection.h"
#include "Core/UnicodeHelper.h"

using namespace gedit;
using Pos = TerminalSelection::Pos;
using kUnit = TerminalSelection::kUnit;

extern "C" {
    DLL_EXPORT int test_terminalselection(ITesting *t);
    DLL_EXPORT int test_terminalselection_drag(ITesting *t);
    DLL_EXPORT int test_terminalselection_word(ITesting *t);
    DLL_EXPORT int test_terminalselection_line(ITesting *t);
    DLL_EXPORT int test_terminalselection_text(ITesting *t);
}

DLL_EXPORT int test_terminalselection(ITesting *t) {
    return kTR_Pass;
}

namespace {
    // Rows by absolute id (starting at 100 - nothing assumes 0), each a row of a 20-column terminal
    struct Rows {
        std::map<uint64_t, std::u32string> text;
        std::map<uint64_t, bool> wrapped;

        TerminalSelection::RowText RowText() {
            return [this](uint64_t abs) {
                auto it = text.find(abs);
                return (it != text.end()) ? it->second : std::u32string();
            };
        }
        TerminalSelection::IsRowWrapped IsWrapped() {
            return [this](uint64_t abs) {
                auto it = wrapped.find(abs);
                return (it != wrapped.end()) && it->second;
            };
        }
    };

    Rows Sample() {
        Rows rows;
        rows.text[100] = U"$ ls -l          ";
        rows.text[101] = U"see https://ci.exa";        // wrapped: the URL goes on below
        rows.text[102] = U"mple.com/b/1 done  ";
        rows.text[103] = U"(path/to/file.cpp)";
        rows.wrapped[101] = true;
        return rows;
    }

    std::string Text(TerminalSelection &selection, Rows &rows) {
        return UnicodeHelper::utf32to8(selection.Text(rows.RowText(), rows.IsWrapped()));
    }
}

// A press alone selects nothing; a drag selects from the press to the pointer, both cells, either way
DLL_EXPORT int test_terminalselection_drag(ITesting *t) {
    auto rows = Sample();
    TerminalSelection selection;
    selection.Start({100, 2}, kUnit::kChar, rows.RowText(), rows.IsWrapped());
    TR_ASSERT(t, !selection.IsActive());
    selection.Extend({100, 2}, rows.RowText(), rows.IsWrapped());
    TR_ASSERT(t, !selection.IsActive());

    selection.Extend({100, 3}, rows.RowText(), rows.IsWrapped());
    TR_ASSERT(t, selection.IsActive());
    TR_ASSERT(t, Text(selection, rows) == "ls");
    // Back over the press: the press's cell stays in
    selection.Extend({100, 0}, rows.RowText(), rows.IsWrapped());
    TR_ASSERT(t, Text(selection, rows) == "$ l");
    TR_ASSERT(t, (selection.Range().first == Pos{100, 0}) && (selection.Range().second == Pos{100, 3}));
    // Down a row: the rest of the first, the start of the next
    selection.Extend({101, 2}, rows.RowText(), rows.IsWrapped());
    TR_ASSERT(t, Text(selection, rows) == "ls -l\nsee");

    selection.Clear();
    TR_ASSERT(t, !selection.IsActive());
    TR_ASSERT(t, Text(selection, rows).empty());
    return kTR_Pass;
}

// A double click: the run a path or URL is made of - brackets, quotes, blanks end it; a drag after it goes by words
DLL_EXPORT int test_terminalselection_word(ITesting *t) {
    auto rows = Sample();
    TerminalSelection selection;
    selection.Start({103, 6}, kUnit::kWord, rows.RowText(), rows.IsWrapped());
    TR_ASSERT(t, selection.IsActive());
    TR_ASSERT(t, Text(selection, rows) == "path/to/file.cpp");
    selection.Start({101, 8}, kUnit::kWord, rows.RowText(), rows.IsWrapped());
    TR_ASSERT(t, Text(selection, rows) == "https://ci.exa");
    // Dragged to the previous row's 'ls': whole words both ends
    selection.Extend({100, 3}, rows.RowText(), rows.IsWrapped());
    TR_ASSERT(t, Text(selection, rows) == "ls -l\nsee https://ci.exa");
    // On a blank: that cell alone
    TR_ASSERT(t, (TerminalSelection::WordAt(U"a  b", 1) == std::pair<int, int>{1, 2}));
    TR_ASSERT(t, (TerminalSelection::WordAt(U"x=1,y", 0) == std::pair<int, int>{0, 3}));
    return kTR_Pass;
}

// A triple click: the line - every row it was wrapped over, from wherever on it the click was
DLL_EXPORT int test_terminalselection_line(ITesting *t) {
    auto rows = Sample();
    TerminalSelection selection;
    selection.Start({102, 3}, kUnit::kLine, rows.RowText(), rows.IsWrapped());
    TR_ASSERT(t, Text(selection, rows) == "see https://ci.example.com/b/1 done");
    TR_ASSERT(t, selection.Range().first == (Pos{101, 0}));
    selection.Start({100, 9}, kUnit::kLine, rows.RowText(), rows.IsWrapped());
    TR_ASSERT(t, Text(selection, rows) == "$ ls -l");
    selection.Extend({103, 0}, rows.RowText(), rows.IsWrapped());
    TR_ASSERT(t, Text(selection, rows) == "$ ls -l\nsee https://ci.example.com/b/1 done\n(path/to/file.cpp)");
    return kTR_Pass;
}

// The copied text: a wrapped row runs on into the next (its blanks kept), a line end is '\n' with its padding dropped;
// a wide character's right half ('\0') is no text
DLL_EXPORT int test_terminalselection_text(ITesting *t) {
    Rows rows;
    rows.text[7] = U"abc def   ";
    rows.text[8] = U"  ghi     ";
    rows.text[9] = U"x中\0y   ";
    rows.text[9] = std::u32string(U"x中") + U'\0' + U"y   ";
    rows.wrapped[7] = true;
    TerminalSelection selection;
    selection.Start({7, 4}, kUnit::kChar, rows.RowText(), rows.IsWrapped());
    selection.Extend({9, 9}, rows.RowText(), rows.IsWrapped());
    TR_ASSERT(t, Text(selection, rows) == "def     ghi\nx中y");
    return kTR_Pass;
}
