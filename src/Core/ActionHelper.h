//
// Created by gnilk on 16.05.23.
//

#ifndef EDITOR_ACTIONHELPER_H
#define EDITOR_ACTIONHELPER_H

#include "Core/Document.h"
#include "Core/Line.h"
#include "Core/Index/WorkspaceNames.h"
#include <cstdint>
#include <string>

#include "Core/Index/GoToResolver.h"
#include "Core/Build/BuildMessages.h"
#include "Core/Editor/ActionCatalog.h"

namespace gedit {
    class ActionHelper {
    public:
        static void SwitchToNextBuffer();
        static void SwitchToPreviousBuffer();
        // Tab 'tabNumber' (1..9, 9 = last) becomes the active buffer and the editor gets focus
        static void SwitchToBufferNumber(int tabNumber);
        static void SwitchToNamedView(const std::string &viewName);
        static void ShowOpenFiles();
        static void ShowFind();
        static void ShowGotoSymbol();
        // Open a file by part of its name (docs/usability-round.md §3 b) - walks the roots again meanwhile
        static void ShowQuickOpen();
        // Opens the file as it was left (an open one keeps its cursor) and puts the jump on the navigation stack
        static bool OpenFile(const std::string &path);
        // The active document's file, canonical; empty when there is none
        static std::string ActivePath();
        static void ShowRelationships();
        // Smart go-to on the name under the cursor: one place jumps, several open a list (docs/code-index.md §5.6)
        static void GoToNameAtCursor(GoToResolver::kMode mode);
        static void GoToRelatedAtCursor(GoToResolver::kRelated related);
        static void GoToTypeAtCursor();
        // The parameters and locals in sight of the cursor, from the lines of the function it is in (docs/code-index.md §11.11 C)
        static GoToResolver::Locals LocalsAtCursor(const Document::Ref &document, const std::string &path);
        static void GoToHits(std::vector<CodeIndex::Hit> hits, Document::Ref document, const std::string &path);
        // Opens the place and puts the jump on the navigation stack
        static bool JumpTo(const std::string &path, uint32_t line, uint32_t column);
        // '.goto <line>' / quick mode 'g': 'lineNumber' counts from 1 as compilers, grep and git do; past the end is the last line;
        // the caret lands on the first non-blank (vim's ':N'). A jump - Cmd+[ comes back. False for line 0 / no document.
        static bool GotoLine(const Document::Ref &document, size_t lineNumber);
        // A line as the editor has it, in its colours: a copy from the open document, with its unsaved edits, else from the
        // file. nullptr if there is none.
        static Line::Ref SourceLine(const std::string &path, uint32_t line);
        // One line coloured on its own: by the language of 'extension', then by what the workspace names mean. It has no
        // lines around it, so the middle of a block comment reads as code.
        static Line::Ref ColouredLine(const std::u32string &text, const std::string &extension, const WorkspaceNames::Ref &workspaceNames);
        // The last build's next (1) / previous (-1) message: a jump to its place, "error 2/7: ..." on the status line (#52)
        static void StepBuildMessage(int direction);
        // Go to a build message (from the list or a step) - says so when its file isn't found
        static void GoToBuildMessage(const BuildMessages::Position &position);
        // The code at 'lineNumber' (from 1, as tools count) in its colours, leading blanks gone, on 'background' (the
        // list's) - the line under a build message in the list. nullptr for no path, line 0 or a line that isn't there.
        static Line::Ref ListedSourceLine(const std::string &path, uint32_t lineNumber, const ColorRGBA &background);
        static void ShowBuildMessages();
        static void JumpBack();
        static void JumpForward();
        // '.diff [base]' (hitlist #68): the active file against 'base' (HEAD, BP, a revision; none: the one it has) in
        // the diff view. The lines to show.
        static std::vector<std::string> ShowDiff(const std::string &base);
        // '.diff LIST': the last commits that changed the file, to pick the base from
        static void ShowCommitList(const Document::Ref &document);

        // --- All Actions (hitlist #111). A target is a top view by name (glbEditorView: the editor area, whatever
        //     shows the document); empty: the one in focus. ---
        // The list of every action, with the keys of the target's keymap
        static void ShowAllActions(const std::string &targetTopView);
        // Runs an action on the target as its keys would: the view first, then the editor's global actions.
        // Empty when something took it, else why not.
        static std::u32string RunAction(const ActionCatalog::Entry &entry, const std::string &targetTopView);
        // '.ea <name>': the action by name on the editor area - the lines to show (an unknown name: the nearest)
        static std::vector<std::string> RunActionByName(const std::string &name);
        // The keymap the target's keys are looked up in, and what to call the target ('text view', 'terminal')
        static KeyMapping::Ref KeymapOfTopView(const std::string &targetTopView);
        static std::u32string TopViewLabel(const std::string &targetTopView);
        // The active document when it is shown as text - the caret actions need its caret. Else null, and the status
        // line says that 'what' needs the text view (a picture or the hex view has none - a graph's buffer has one,
        // hidden, that must not be read).
        static Document::Ref TextCaretDocument(const std::u32string &what);
    };
}


#endif //EDITOR_ACTIONHELPER_H
