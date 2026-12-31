//
// Created by gnilk on 19.03.23.
//

#ifndef EDITOR_ACTION_H
#define EDITOR_ACTION_H

#include <memory>
#include <unordered_map>
#include <functional>
#include <string>

#include "KeyPress.h"
#include "Keyboard.h"
#include "Core/UI/Input/UIAction.h"

namespace gedit {
    //
    // This defines the keymapping modifiers...
    // A modifier is an action overlaid on the keypress as defined through the configuration file
    //
    // RENAME THIS - Modifiers = CTRL/ALT/SHIFT/CMD/etc..  this is just causing confusion!!!
    //
    enum class kActionModifier {
        kActionModifierSelection,
        kActionModifierCopyPaste,
        kActionModifierUINavigation,
    };

    enum class kAction {
        kActionNone,
        kActionGotoFirstLine,           // default: CMD+Home
        kActionGotoLastLine,           // default: CMD+Home
        kActionGotoLine,          // Quick cntrl command
        kActionCycleActiveEditor,       // TEST-TEST Default: F3
        kActionCycleActiveBufferNext,
        kActionCycleActiveBufferPrev,
        kActionSwitchToBuffer,          // default: Alt+1..9 (macOS also Cmd+1..9) - the digit picks the tab, 9 = last
        kActionFind,                    // default: Cmd+F (macOS) / Ctrl+F (Linux) - Find in the active document
        kActionToggleIgnored,           // default: Alt+H in the workspace view - hide/show what .gitignore leaves out
        kActionGotoSymbol,              // default: Cmd+T (macOS) / Ctrl+T (Linux) - search the code index
        kActionQuickOpen,               // default: Cmd+P (macOS) / Ctrl+P (Linux) - open a file by part of its name
        kActionGotoDefinition,          // no default key: GotoToggle gets there from any use of a name
        kActionGotoDeclaration,         // no default key: GotoToggle gets there from the definition
        kActionGotoToggle,              // default: Cmd+B (macOS) / Ctrl+B (Linux) - definition <-> declaration
        kActionGotoImplementation,      // default: Cmd+Shift+B (macOS) / Ctrl+Shift+B (Linux) - derived types, overrides
        kActionGotoBase,                // default: Cmd+Shift+U (macOS) / Ctrl+Shift+U (Linux) - the base class, the method overridden
        kActionGotoType,                // default: Cmd+Shift+I (macOS) / Ctrl+Shift+I (Linux) - the type of a member, variable or function
        kActionShowRelationships,       // default: Cmd+Shift+T (macOS) / Ctrl+Shift+T (Linux) - how a type fits in
        kActionShowOpenFiles,           // default: Cmd+E (macOS) / Ctrl+E (Linux) - the open files, to switch to one
        kActionShowAllActions,          // default: Cmd+Shift+A (macOS) / Ctrl+Shift+A (Linux) - every action, run one from the list (#111)
        kActionJumpBack,                // default: Cmd+[ (macOS) / Ctrl+[ (Linux) - the navigation stack
        kActionJumpForward,             // default: Cmd+] (macOS) / Ctrl+] (Linux)
        kActionNextBuildMessage,        // default: F8 - the last build's next error / warning (hitlist #52)
        kActionPreviousBuildMessage,    // default: Shift+F8
        kActionShowBuildMessages,       // default: Cmd/Ctrl+F8 - the last build's messages as a list
        kActionOpenPlaceAtClick,        // terminal mouse: Cmd/Ctrl+click - the 'file:line' under the pointer
        kActionEnterCommandMode,
        kActionLeaveCommandMode,
        kActionStartSearch,
        kActionLastSearch,
        kActionNextSearchResult,
        kActionPrevSearchResult,
        // Edit actions
        kActionEditBackspace,
        // Other
        kActionCopyToClipboard,
        kActionCutToClipboard,
        kActionPasteFromClipboard,
        kActionInsertLineComment,
        kActionUndo,
        kActionRedo,

        kActionIndent,
        kActionUnindent,
        kActionReformatLine,            // default: Cmd/Ctrl+L - re-derive indentation of the current line
        kActionReformatBlock,           // default: Cmd/Ctrl+I - re-derive indentation of the selection/block
        kActionSelectAll,               // default: Cmd/Ctrl+A - select the whole buffer
        kActionPromoteToTerminal,       // default: Cmd/Ctrl+Enter - the selection (or line) to the terminal, not via the clipboard
        kActionSave,                    // default: Cmd/Ctrl+S - save the active buffer, as '.s' (asks when changed on disk)
        kActionNewTerminal,             // terminal: Cmd+T (Mac) / Ctrl+Shift+T (Linux) - a new terminal tab in the lower panel
        kActionCloseTerminal,           // terminal: Cmd+W (Mac) / Ctrl+Shift+W (Linux) - close the shown terminal tab
        kActionCloseFile,               // Cmd+W (Mac) / Ctrl+W (Linux) - the active file (asks when unsaved, as '.cb'); the open-files list: the selected one
        kActionUnbound,                 // 'Unbound: <key>' in a child keymap gives a key its parent binds back: the view gets the key press (the Linux terminal: Ctrl+W to the shell)

        // Terminal actions
        kActionShellCompletion,

        kActionSwitchToTerminal,
        kActionSwitchToEditor,
        kActionSwitchToProject,
        kActionViewModeText,            // default: Alt+R  - present the active document as text
        kActionViewModeHex,             // default: Alt+H  - present the active document as a hex projection
        kActionViewModeImage,           // default: Alt+I  - present the active document as the picture it is: an image's Image, an SVG's Graph (image-view §4, graph-view.md)
        // The image view (imageview_keymap, image-view §4) - panning is the Navigate* actions
        kActionImageZoomIn,             // E / = / Alt+=  - twice the size, around the view's centre
        kActionImageZoomOut,            // Q / - / Alt+-  - half the size
        kActionImageZoomFit,            // F / 0 / Alt+0  - fit the view (a small image enlarged too)
        kActionImageZoomActual,         // R / 1          - 1:1, one image pixel a screen pixel
        kActionGraphFocus,              // Enter (graph)  - the box under the pointer and what is around it, by running the tool again (#72)
        kActionGraphBack,               // Backspace      - the graph before the last focus
        kActionGraphMoreContext,        // ]              - a step more around the focus
        kActionGraphLessContext,        // [              - a step less around the focus
        kActionViewModeDiff,            // Opt+G / Alt+G   - the diff view: the text against a base revision (#68)
        kActionDiffNextHunk,            // N, F7 (diff)    - the next change
        kActionDiffPreviousHunk,        // P, Shift+F7     - the one before
        kActionDiffToggleContext,       // C (diff)        - the whole file / the changes with a few lines around
        kActionGraphLive,               // L (graph)      - keep the graph up to date: its run again when the code changes (#72 step 5)
        kActionGraphCommits,            // C (graph)      - the commits since the graph's base, one drawn alone (#117)
        kActionGraphNextCommit,         // N (graph)      - the commit after the one drawn (from the whole range: the first)
        kActionGraphPreviousCommit,     // P (graph)      - the one before it (from the whole range: the last)
        kActionGraphCommitAlone,        // B (graph)      - the commit alone / the range up to it (the build-up, the default)
    };

    class ActionItem {
    public:
        using Ref = std::shared_ptr<ActionItem>;
    public:
        ActionItem()  = default;
        ActionItem(kAction mAction, int mModiferMask, Keyboard::kKeyCode mKeycode, const std::string &actionName)
                : action(mAction), modiferMask(mModiferMask), keyCode(mKeycode), name(actionName) {
        }
        ActionItem(kAction mAction, int mModiferMask, int asciiValue, const std::string &actionName)
                : action(mAction), modiferMask(mModiferMask), asciiKeyCode(asciiValue), name(actionName) {
        }
        ActionItem(kUIAction mUIAction, int mModiferMask, Keyboard::kKeyCode mKeycode, const std::string &actionName)
                : uiAction(mUIAction), modiferMask(mModiferMask), keyCode(mKeycode), name(actionName) {
        }
        ActionItem(kUIAction mUIAction, int mModiferMask, int asciiValue, const std::string &actionName)
                : uiAction(mUIAction), modiferMask(mModiferMask), asciiKeyCode(asciiValue), name(actionName) {
        }

        static ActionItem::Ref Create(kAction mAction, int mModiferMask, Keyboard::kKeyCode mKeycode, const std::string &actionName) {
            return std::make_shared<ActionItem>(mAction, mModiferMask, mKeycode, actionName);
        }

        static ActionItem::Ref Create(kAction mAction, int mModiferMask, int asciiValue, const std::string &actionName) {
            return std::make_shared<ActionItem>(mAction, mModiferMask, asciiValue, actionName);
        }
        static ActionItem::Ref Create(kUIAction mUIAction, int mModiferMask, Keyboard::kKeyCode mKeycode, const std::string &actionName) {
            return std::make_shared<ActionItem>(mUIAction, mModiferMask, mKeycode, actionName);
        }
        static ActionItem::Ref Create(kUIAction mUIAction, int mModiferMask, int asciiValue, const std::string &actionName) {
            return std::make_shared<ActionItem>(mUIAction, mModiferMask, asciiValue, actionName);
        }
        virtual ~ActionItem() = default;

        void SetActionModifier(kActionModifier newActionModifier) {
            actionModifier = newActionModifier;
        }
        std::optional<kActionModifier> GetActionModifier() {
            return actionModifier;
        }

        bool IsShift() {
            return (modiferMask & (Keyboard::kMod_LeftShift | Keyboard::kMod_RightShift));
        }
        bool IsCtrl() {
            return (modiferMask & (Keyboard::kMod_LeftCtrl | Keyboard::kMod_RightCtrl));
        }
        bool IsCommand() {
            return (modiferMask & (Keyboard::kMod_LeftCommand | Keyboard::kMod_RightCommand));
        }
        bool IsAlt() {
            return (modiferMask & (Keyboard::kMod_LeftAlt | Keyboard::kMod_RightAlt));
        }

        // A match that ignored an Alt the press has: a character binding without Alt, the press with it - an AltGr
        // character on Linux arrives so. ActionFromKeyPress takes it only when no binding matches the Alt too.
        bool IsAltLenientMatch(const KeyPress &keyPress) {
            return (asciiKeyCode != 0) && !IsAlt() && keyPress.IsAltPressed();
        }

        // Not sure about this one..
        bool MatchKeyPress(const KeyPress &keyPress) {
            if ((modiferMask != 0) && (keyPress.modifiers == 0)) {
                return false;
            }

            // 2023-05-25, gnilk, moved this to be _BEFORE_ the modifier check
            //                    this allows ASCII commands like '?' to be detected even if SHIFT needs to be pressed

            // If not special key is pressed, we check if the 'key' is valid and match against asciiKeyCode..
            if (!keyPress.isSpecialKey && keyPress.isKeyValid && (keyPress.modifiers == 0)) {
                return (keyPress.key == asciiKeyCode);
            }

            // Note: Both test cases must be present..  otherwise we will have false positives!
            if (IsShift() && !keyPress.IsShiftPressed()) {
                return false;
            }
            if (IsCtrl() && !keyPress.IsCtrlPressed()) {
                return false;
            }
            if (IsCommand() && !keyPress.IsCommandPressed()) {
                return false;
            }

            if (!IsCommand() && keyPress.IsCommandPressed()) {
                return false;
            }
            if (!IsShift() && keyPress.IsShiftPressed()) {
                return false;
            }
            if (!IsCtrl() && keyPress.IsCtrlPressed()) {
                return false;
            }

            if (!keyPress.isSpecialKey && keyPress.isKeyValid) {
                return (keyPress.key == asciiKeyCode);
            }


            // This doesn't work - will send false positives
            // if keypress holds SHIFT and the modifier is CTRL + SHIFT this will return true (obviously)
            // the modifier-mask of the action also could be ANY shift key
//            if ((keyPress.modifiers & modiferMask) != keyPress.modifiers) {
//                return false;
//            }

            // Alt on a special key (arrows, Home/End, PgUp/PgDn, Tab, ...) is always meant: it must match both ways, or
            // a plain binding earlier in the keymap takes Alt+Left (hitlist #41, word left on macOS). Not for text -
            // AltGr arrives as Alt on Linux and types '\', '[', ... that plain bindings (quick mode) are made of.
            if (IsAlt() != keyPress.IsAltPressed()) {
                return false;
            }
            if (keyCode != keyPress.specialKey) return false;

            return true;
        }


        kAction GetAction() {
            return action;
        }
        kUIAction GetUIAction() {
            return uiAction;
        }

        const std::string &Name() {
            return name;
        }
        // The binding itself - for showing the key ('Cmd+W'), see KeyMapping::KeyText
        int ModifierMask() const {
            return modiferMask;
        }
        unsigned int AsciiKey() const {
            return asciiKeyCode;
        }
        Keyboard::kKeyCode SpecialKey() const {
            return keyCode;
        }
        const std::string &ToString() {
            return name;
        }
    private:
        kAction action = kAction::kActionNone;
        kUIAction uiAction = kUIAction::kUIActionNone;
        int modiferMask = 0;
        unsigned int asciiKeyCode = 0;
        std::optional<kActionModifier> actionModifier = {};
        Keyboard::kKeyCode keyCode = Keyboard::kKeyCode_None;
        std::string name;

        //KeyPress keyPress = {};      // Keypress that caused this action
    };

    class ActionDispatch {
    public:
        using ActionDelegate = std::function<void(kAction action)>;
    public:
        ActionDispatch() = default;
        explicit ActionDispatch(ActionDelegate callbackAction) : cbAction(callbackAction) {

        }
        virtual ~ActionDispatch() = default;
    private:
        ActionDelegate cbAction = nullptr;
    };
}
#endif //EDITOR_ACTION_H
