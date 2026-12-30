//
// Created by gnilk on 08.04.23.
//

#ifndef EDITOR_EDITORAPI_H
#define EDITOR_EDITORAPI_H

#include <functional>
#include <vector>
#include <string>
#include "Core/Editor.h"
#include "Core/Runloop.h"
#include "Core/Plugins/PluginCommand.h"
#include "ThemeAPI.h"
#include "ViewAPI.h"
#include "DocumentAPI.h"

namespace gedit {
    class EditorAPI {
    public:
        using APIFunc = std::function<void(void)>;
    public:
        EditorAPI() = default;
        virtual ~EditorAPI() = default;
        void ExitEditor() {
            Runloop::StopRunLoop();
        }
        ThemeAPI::Ref GetCurrentTheme();
        std::vector<std::string> GetRegisteredLanguages();
        std::vector<std::string> GetLanguageDescriptions();
        // '.agent' (hitlist #78): the agent main.ai_integration picks, whether it is found, what the editor would start
        std::vector<std::string> GetAgentInfo();
        // '.agent start' - the Editor Agent's tab (Editor::StartEditorAgent); a line for the user
        std::string StartEditorAgent();
        // '.agent model [name]' - the Editor Agent's model for this session (Editor::SetEditorAgentModel); lines for the user
        std::vector<std::string> SetEditorAgentModel(const std::string &name);
        // '.ask <question>' / '.ask <template> [args]' / '.ask list' - the Editor Agent, after the user's OK
        // (Editor::AskEditorAgent); lines for the user
        std::vector<std::string> AskEditorAgent(const std::string &text);
        // '.run <recipe> [args]' / '.run list' / '.run stop' (Editor::RunTool); lines for the user
        std::vector<std::string> RunTool(const std::string &text);
        // '.ps' (Editor::ProcessStatus); lines for the user
        std::vector<std::string> ProcessStatus();
        // '.diff [base]' (hitlist #68): the active file in the diff view, against 'base' (none: the one it has)
        std::vector<std::string> ShowDiff(const std::string &base);
        // '.ea [action]' (hitlist #111): no name - the All Actions list for the editor area; a name - that action
        // there. Lines for the user.
        std::vector<std::string> RunAction(const std::string &name);
        std::vector<PluginCommand::Ref> GetRegisteredCommands();

        DocumentAPI::Ref GetActiveDocument();
        DocumentAPI::Ref NewDocument(const char *name);
        // Like NewDocument, but pre-fills the new buffer from 'text' (split on '\n'). The seam that
        // lets a plugin drop the terminal's last output - Terminal.GetLastOutput() - into a fresh,
        // editable document (terminal-scrollback §5.5.3 / §9).
        DocumentAPI::Ref NewDocumentFromText(const char *name, const char *text);
        DocumentAPI::Ref LoadDocument(const char *filename);
        std::vector<DocumentAPI::Ref> GetDocuments();
        void CloseActiveDocument();
        // Every open document, unsaved edits or not - the caller asks first (docs/usability-round.md §5)
        void CloseAllDocuments();

        // Put literal text onto the system clipboard / paste buffer (forwarded to the OS pasteboard so
        // it pastes in other apps too). The string->clipboard seam, parallel to NewDocumentFromText -
        // lets a plugin drop e.g. the terminal's last output (Terminal.GetLastOutput()) onto the
        // paste buffer.
        void CopyToClipboard(const char *text);

        // Show a confirm dialog and return at once (docs/modal_fixes.md §3.4). 'onResult' gets the picked
        // choice's index, or -1 when cancelled (Esc) - later, on the main thread, once the dialog closes.
        // Without a UI (no root view) it is cancelled right away.
        void Confirm(const char *message, const std::vector<std::string> &choices, std::function<void(int idxChoice)> onResult);


        const std::vector<std::string> GetTopViews();
        ViewAPI::Ref GetViewByName(const char *name);


    protected:
        APIFunc cbExitEditor = nullptr;

    };
}


#endif //EDITOR_EDITORAPI_H
