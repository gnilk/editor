//
// Created by gnilk on 24.03.23.
//

//
// Contains translation tables between keycodes, actions and strings...
// A view can react on the actions through 'OnAction'
//

#include "KeyMapping.h"
#include "Action.h"
#include "Core/Config/Config.h"
#include "Core/RuntimeConfig.h"
#include "Keyboard.h"
#include "logger.h"
#include "Core/Platform.h"
#include <algorithm>
#include <cctype>
#include <unordered_map>
#include <unordered_set>
#include <string>

using namespace gedit;

// mapping tables...
static std::unordered_map<std::string, kActionModifier> strToModifierMap = {
        {"SelectionModifier",    kActionModifier::kActionModifierSelection},
        {"Selection",            kActionModifier::kActionModifierSelection},

        {"CopyPasteModifier",    kActionModifier::kActionModifierCopyPaste},
        {"CopyPaste",            kActionModifier::kActionModifierCopyPaste},

        {"UINavigationModifier", kActionModifier::kActionModifierUINavigation},
        {"UINavigation",         kActionModifier::kActionModifierUINavigation},
};
//
// TO-DO consider renaming the actions
//
static std::unordered_map<std::string, kAction> strToActionMap = {
        {"GotoFirstLine",         kAction::kActionGotoFirstLine},
        {"GotoLastLine",          kAction::kActionGotoLastLine},
        {"GotoLine",              kAction::kActionGotoLine},
        {"CycleActiveEditor",     kAction::kActionCycleActiveEditor},
        {"CycleBufferNext",      kAction::kActionCycleActiveBufferNext},
        {"CycleBufferPrev",      kAction::kActionCycleActiveBufferPrev},
        {"SwitchToBuffer",       kAction::kActionSwitchToBuffer},
        {"Find",                 kAction::kActionFind},
        {"GotoSymbol",           kAction::kActionGotoSymbol},
        {"QuickOpen",            kAction::kActionQuickOpen},
        {"ShowRelationships",    kAction::kActionShowRelationships},
        {"ShowOpenFiles",        kAction::kActionShowOpenFiles},
        {"ShowAllActions",       kAction::kActionShowAllActions},
        {"GotoImplementation",   kAction::kActionGotoImplementation},
        {"GotoBase",             kAction::kActionGotoBase},
        {"GotoType",             kAction::kActionGotoType},
        {"GotoDefinition",       kAction::kActionGotoDefinition},
        {"GotoDeclaration",      kAction::kActionGotoDeclaration},
        {"GotoToggle",           kAction::kActionGotoToggle},
        {"JumpBack",             kAction::kActionJumpBack},
        {"JumpForward",          kAction::kActionJumpForward},
        {"NextBuildMessage",     kAction::kActionNextBuildMessage},
        {"PreviousBuildMessage", kAction::kActionPreviousBuildMessage},
        {"ShowBuildMessages",    kAction::kActionShowBuildMessages},
        {"OpenPlaceAtClick",     kAction::kActionOpenPlaceAtClick},
        {"ToggleIgnored",        kAction::kActionToggleIgnored},
        {"EditBackspace",         kAction::kActionEditBackspace},
        {"CopyToClipboard",       kAction::kActionCopyToClipboard},
        {"CutToClipboard",        kAction::kActionCutToClipboard},
        {"PasteFromClipboard",    kAction::kActionPasteFromClipboard},
        {"CommentLine",           kAction::kActionInsertLineComment},
        {"EnterCommandMode",      kAction::kActionEnterCommandMode},
        {"LeaveCommandMode",      kAction::kActionLeaveCommandMode},
        {"NextSearchResult",      kAction::kActionNextSearchResult},
        {"PrevSearchResult",      kAction::kActionPrevSearchResult},
        {"StartSearch",           kAction::kActionStartSearch},
        {"LastSearch",              kAction::kActionLastSearch},
        {"Undo",                    kAction::kActionUndo},
        {"Indent",                  kAction::kActionIndent},
        {"Unindent",                kAction::kActionUnindent},
        {"ReformatLine",            kAction::kActionReformatLine},
        {"ReformatBlock",           kAction::kActionReformatBlock},
        {"SelectAll",               kAction::kActionSelectAll},
        {"PromoteToTerminal",       kAction::kActionPromoteToTerminal},
        {"Save",                    kAction::kActionSave},
        {"NewTerminal",             kAction::kActionNewTerminal},
        {"CloseTerminal",           kAction::kActionCloseTerminal},
        {"CloseFile",               kAction::kActionCloseFile},
        {"Unbound",                 kAction::kActionUnbound},
        {"ShellCompletion",         kAction::kActionShellCompletion},
        {"UISwitchToTerminal",      kAction::kActionSwitchToTerminal},
        {"UISwitchToEditor",        kAction::kActionSwitchToEditor},
        {"UISwitchToProject",       kAction::kActionSwitchToProject},
        {"UIViewModeText",          kAction::kActionViewModeText},
        {"UIViewModeHex",           kAction::kActionViewModeHex},
        {"UIViewModeImage",         kAction::kActionViewModeImage},
        {"ImageZoomIn",             kAction::kActionImageZoomIn},
        {"ImageZoomOut",            kAction::kActionImageZoomOut},
        {"ImageZoomFit",            kAction::kActionImageZoomFit},
        {"ImageZoomActual",         kAction::kActionImageZoomActual},
        {"GraphFocus",              kAction::kActionGraphFocus},
        {"GraphBack",               kAction::kActionGraphBack},
        {"GraphMoreContext",        kAction::kActionGraphMoreContext},
        {"GraphLessContext",        kAction::kActionGraphLessContext},
        {"GraphLive",               kAction::kActionGraphLive},
        {"GraphCommits",            kAction::kActionGraphCommits},
        {"GraphNextCommit",         kAction::kActionGraphNextCommit},
        {"GraphPreviousCommit",     kAction::kActionGraphPreviousCommit},
        {"GraphCommitAlone",        kAction::kActionGraphCommitAlone},
        {"UIViewModeDiff",          kAction::kActionViewModeDiff},
        {"DiffNextHunk",            kAction::kActionDiffNextHunk},
        {"DiffPreviousHunk",        kAction::kActionDiffPreviousHunk},
        {"DiffToggleContext",       kAction::kActionDiffToggleContext}
};

// Toolkit-owned actions (kUIAction, AI-4) - the shared navigation set + view management,
// matched directly by src/Core/UI/* widgets without any app-level translation.
static std::unordered_map<std::string, kUIAction> strToUIActionMap = {
        {"NavigateLineDown",      kUIAction::kUIActionLineDown},
        {"NavigateLineUp",        kUIAction::kUIActionLineUp},
        {"NavigatePageDown",      kUIAction::kUIActionPageDown},
        {"NavigatePageUp",        kUIAction::kUIActionPageUp},
        {"NavigateLineEnd",       kUIAction::kUIActionLineEnd},
        {"NavigateLineHome",      kUIAction::kUIActionLineHome},
        {"NavigateHome",          kUIAction::kUIActionBufferStart},
        {"NavigateEnd",           kUIAction::kUIActionBufferEnd},
        {"NavigateLeft",          kUIAction::kUIActionLineLeft},
        {"NavigateRight",         kUIAction::kUIActionLineRight},
        {"NavigateWordLeft",      kUIAction::kUIActionLineWordLeft},
        {"NavigateWordRight",     kUIAction::kUIActionLineWordRight},
        {"CommitLine",            kUIAction::kUIActionCommitLine},
        {"GotoBottomLine",        kUIAction::kUIActionGotoBottomLine},
        {"GotoTopLine",           kUIAction::kUIActionGotoTopLine},
        {"CycleActiveView",       kUIAction::kUIActionCycleActiveView},
        {"CycleActiveViewNext",       kUIAction::kUIActionCycleActiveViewNext},
        {"CycleActiveViewPrev",       kUIAction::kUIActionCycleActiveViewPrev},
        {"CloseModal",            kUIAction::kUIActionCloseModal},
        {"UIIncreaseViewWidth",     kUIAction::kUIActionIncreaseViewWidth},
        {"UIDecreaseViewWidth",     kUIAction::kUIActionDecreaseViewWidth},
        {"UIIncreaseViewHeight",    kUIAction::kUIActionIncreaseViewHeight},
        {"UIDecreaseViewHeight",    kUIAction::kUIActionDecreaseViewHeight},
        {"UIMaximizeViewHeight",    kUIAction::kUIActionMaximizeViewHeight},
};






//KeyMapping &KeyMapping::Instance() {
//    static KeyMapping glbKeyMapping;
//    glbKeyMapping.Initialize();
//    return glbKeyMapping;
//}

KeyMapping::Ref KeyMapping::Create(const std::string &cfgNodeName) {
    auto instance = std::make_shared<KeyMapping>();
    if (!instance->Initialize(cfgNodeName)) {
        return nullptr;
    }
    return instance;
}

KeyMapping::Ref KeyMapping::Create(const ConfigNode &cfgNode) {
    return Create(cfgNode, nullptr);
}

KeyMapping::Ref KeyMapping::Create(const ConfigNode &cfgNode, const ParentResolver &resolveParent) {
    auto instance = std::make_shared<KeyMapping>();
    if (!instance->Initialize(cfgNode, resolveParent)) {
        return nullptr;
    }
    return instance;
}

static std::string &ConfigSectionStorage() {
    static std::string section(Platform::Name());
    return section;
}

void KeyMapping::SetConfigSection(const std::string &section) {
    ConfigSectionStorage() = section;
}

const std::string &KeyMapping::ConfigSection() {
    return ConfigSectionStorage();
}

//
// Load the 'keymap' config node for a named keymap from the assets.
// The actual file is resolved through the config section (linux/macos - ConfigSection, the OS's by default), falling
// back to the default keymap. This is the single place keymap assets are loaded from - used
// both for top-level keymaps and for resolving 'inherit' parents.
//
std::optional<ConfigNode> KeyMapping::LoadKeymapConfig(const std::string &name) {
    auto logger = gnilk::Logger::GetLogger("KeyMapping");
    if (ConfigSection().empty() || !Config::Instance().HasKey(ConfigSection())) {
        logger->Error("No keymap config section '%s' - can't resolve keymap '%s'", ConfigSection().c_str(), name.c_str());
        return {};
    }
    auto osCfgRootNode = Config::Instance().GetNode(ConfigSection());
    auto strKeymapFile = osCfgRootNode.GetStr(name, "Default/default_keymap.yml");
    auto assetLoader = RuntimeConfig::Instance().GetAssetLoader();
    auto keymapAsset = assetLoader.LoadTextAsset(strKeymapFile);
    if (keymapAsset == nullptr) {
        logger->Error("Keymap '%s' not found via '%s'", name.c_str(), strKeymapFile.c_str());
        return {};
    }
    auto keymapConfig = ConfigNode::FromString(keymapAsset->GetPtrAs<const char *>());
    if (!keymapConfig.has_value()) {
        logger->Error("Keymap could not be constructed from asset '%s'", strKeymapFile.c_str());
        return {};
    }
    return keymapConfig->GetNode("keymap");
}


//
// This will build the action maps..
//
bool KeyMapping::Initialize(const std::string &cfgNodeName) {
    if (isInitialized) {
        return true;
    }

    if (!Config::Instance().HasKey(cfgNodeName)) {
        return false;
    }
    return Initialize(Config::Instance()[cfgNodeName]);
}

bool KeyMapping::Initialize(const ConfigNode &cfgNode) {
    return Initialize(cfgNode, nullptr);
}

bool KeyMapping::Initialize(const ConfigNode &cfgNode, const ParentResolver &resolveParent) {
    if (isInitialized) {
        return true;
    }

    // Parse our own bindings first so they win on first-match lookup, then append any inherited ones.
    if (!RebuildActionMapping(cfgNode)) {
        return false;
    }
    // Clicks are this keymap's own - never inherited (ActionFromMouse)
    if (!ParseMouseBindings(cfgNode, cfgNode.GetMap("modifiers"))) {
        return false;
    }
    if (!ResolveInheritance(cfgNode, resolveParent)) {
        return false;
    }

    isInitialized = true;
    return true;
}


const std::string &KeyMapping::ModifierName(kActionModifier modifier) {
    static std::string noname = "<none>";   // this is just for debugging purposes anyway...
    for(auto &[nameModifier, modf] : strToModifierMap) {
        if (modf == modifier) {
            return nameModifier;
        }
    }
    return noname;
}

// Note: This is a slow operation, it is used for debugging purposes...
const std::string &KeyMapping::ActionName(const kAction action) {
    static std::string empty = {};
    for (auto &it: strToActionMap) {
        if (it.second == action) {
            return it.first;
        }
    }
    return empty;
}


// A binding as the docs write it ('Cmd+W', 'Ctrl+Shift+T', 'Opt+Up' on a Mac) - same order as scripts/gen-keys.py
static std::string BindingText(ActionItem &actionItem) {
    std::string text;
    auto mask = actionItem.ModifierMask();
    if ((mask & (Keyboard::kMod_LeftCtrl | Keyboard::kMod_RightCtrl)) != 0) {
        text += "Ctrl+";
    }
    if ((mask & (Keyboard::kMod_LeftCommand | Keyboard::kMod_RightCommand)) != 0) {
        text += "Cmd+";
    }
    if ((mask & (Keyboard::kMod_LeftAlt | Keyboard::kMod_RightAlt)) != 0) {
#ifdef GEDIT_MACOS
        text += "Opt+";
#else
        text += "Alt+";
#endif
    }
    if ((mask & (Keyboard::kMod_LeftShift | Keyboard::kMod_RightShift)) != 0) {
        text += "Shift+";
    }
    if (actionItem.AsciiKey() != 0) {
        text += (char)std::toupper((int)actionItem.AsciiKey());
    } else {
        auto name = Keyboard::KeyCodeName(actionItem.SpecialKey());
        static const std::string prefix = "kKeyCode_";
        text += (name.rfind(prefix, 0) == 0) ? name.substr(prefix.length()) : name;
    }
    return text;
}

// The first key bound to the action - for a hint that names a key where it is used (the open-files list's status row)
std::optional<std::string> KeyMapping::KeyText(kAction action) const {
    for (auto &actionItem : actionItems) {
        if (actionItem->GetAction() == action) {
            return BindingText(*actionItem);
        }
    }
    return {};
}

// Every key bound to the named action, in the keymap's order (its own first, then what it inherits), each once
std::vector<std::string> KeyMapping::KeyTexts(const std::string &actionName) const {
    std::vector<std::string> texts;
    for (auto &actionItem : actionItems) {
        if (actionItem->Name() != actionName) {
            continue;
        }
        auto text = BindingText(*actionItem);
        if (std::find(texts.begin(), texts.end(), text) == texts.end()) {
            texts.push_back(text);
        }
    }
    return texts;
}

bool KeyMapping::IsOwnBinding(const std::string &actionName) const {
    if (!hasParent) {
        return false;
    }
    return std::any_of(actionItems.begin(), actionItems.end(), [this, &actionName](const ActionItem::Ref &actionItem) {
        return (actionItem->Name() == actionName) && (baseItems.count(actionItem.get()) == 0);
    });
}

// Every action a keymap can name - the editor's and the toolkit's - sorted
std::vector<std::string> KeyMapping::ActionNames() {
    std::vector<std::string> names;
    for (auto &[name, action] : strToActionMap) {
        names.push_back(name);
    }
    for (auto &[name, action] : strToUIActionMap) {
        names.push_back(name);
    }
    std::sort(names.begin(), names.end());
    return names;
}

// The action a name stands for, as a keymap binding would give it - no key press behind it
std::optional<EditorAction> KeyMapping::ActionByName(const std::string &actionName) {
    EditorAction action;
    auto it = strToActionMap.find(actionName);
    if (it != strToActionMap.end()) {
        action.action = it->second;
        return action;
    }
    auto itUI = strToUIActionMap.find(actionName);
    if (itUI != strToUIActionMap.end()) {
        action.uiAction = itUI->second;
        return action;
    }
    return {};
}

kAction KeyMapping::ActionFromName(const std::string &strAction) {
    return strToActionMap[strAction];
}


// Translate from KeyPress to Action..
// Two passes: a binding that matches the press's Alt first, then one that ignores it (IsAltLenientMatch) - a bare 'w'
// (the image view's pan) must not take Alt+W from the view-height binding after it, while AltGr's '[' still reaches '['
std::optional<EditorAction> KeyMapping::ActionFromKeyPress(const KeyPress &keyPress) {
    for (bool isLenientPass : {false, true}) {
        for (auto &actionItem: actionItems) {
            if ((actionItem->IsAltLenientMatch(keyPress) == isLenientPass) && actionItem->MatchKeyPress(keyPress)) {
                // A child's 'Unbound' is found before the parent's binding: no action - the key press goes to the view
                if (actionItem->GetAction() == kAction::kActionUnbound) {
                    return {};
                }
                return ActionFrom(*actionItem, keyPress);
            }
        }
    }
    return {};
}

EditorAction KeyMapping::ActionFrom(ActionItem &actionItem, const KeyPress &keyPress) {
    auto logger = gnilk::Logger::GetLogger("KeyMapping");
    logger->Debug("ActionItem found - %s", actionItem.Name().c_str());
    EditorAction kpAction;
    kpAction.action = actionItem.GetAction();
    kpAction.uiAction = actionItem.GetUIAction();
    kpAction.modifierMask = keyPress.modifiers; // redundant..
    kpAction.actionModifier = actionItem.GetActionModifier();
    kpAction.keyPress = keyPress;
    return kpAction;
}

namespace {
    // Ctrl, Shift, Alt, Cmd - whichever side
    int ModifierKinds(int modifierMask) {
        int kinds = 0;
        if ((modifierMask & Keyboard::ShiftMask()) != 0) {
            kinds |= Keyboard::ShiftMask();
        }
        if ((modifierMask & Keyboard::CtrlMask()) != 0) {
            kinds |= Keyboard::CtrlMask();
        }
        if ((modifierMask & Keyboard::AltMask()) != 0) {
            kinds |= Keyboard::AltMask();
        }
        if ((modifierMask & Keyboard::CmdMask()) != 0) {
            kinds |= Keyboard::CmdMask();
        }
        return kinds;
    }

    struct ClickName {
        const char *name;
        int button;
        int clicks;
    };
    const ClickName clickNames[] = {
        {"Click", MouseEvent::kButtonLeft, 1},
        {"DoubleClick", MouseEvent::kButtonLeft, 2},
        {"TripleClick", MouseEvent::kButtonLeft, 3},
        {"MiddleClick", MouseEvent::kButtonMiddle, 1},
    };
}

std::optional<EditorAction> KeyMapping::ActionFromMouse(const MouseEvent &mouseEvent) const {
    if (mouseEvent.kind != MouseEvent::kMouseEventKind_Press) {
        return {};
    }
    for (auto &binding : mouseBindings) {
        if ((binding.button != mouseEvent.button) || (binding.clicks != mouseEvent.clicks)) {
            continue;
        }
        if (ModifierKinds(binding.modifierMask) != ModifierKinds(mouseEvent.modifiers)) {
            continue;
        }
        EditorAction action;
        action.action = binding.action;
        action.uiAction = binding.uiAction;
        action.modifierMask = mouseEvent.modifiers;
        return action;
    }
    return {};
}

static bool IsAsciiKeyCode(const std::string &strKeyCode) {
    if (strKeyCode.size() != 3) return false;
    if (strKeyCode[0] != '\'') return false;
    if (strKeyCode[2] != '\'') return false;
    // FIXME: Better check??
    if (std::isspace(strKeyCode[1])) return false;
    return true;
}


// Temporary during building of the keymap actions..
struct TempKeyMap {
    bool isOptional = false;
    bool isModifier = false;
    std::string keyCodeName;
    uint8_t permutationMask = 0;
    uint32_t modifiermask = 0;
    std::optional<kActionModifier> actionModifier = {};
};

bool KeyMapping::RebuildActionMapping(const std::string &cfgNodeName) {
    if (!Config::Instance().HasKey(cfgNodeName)) {
        exit(1);
    }
    auto keymap = Config::Instance()[cfgNodeName];
    return RebuildActionMapping(keymap);
}

//
// New parser, let this sit next to the old one
//
bool KeyMapping::RebuildActionMapping(const ConfigNode &keymap) {

    auto logger = gnilk::Logger::GetLogger("KeyMapping");

    // A keymap must contribute *something*: either its own 'actions', or an 'inherit'
    // that pulls a parent's bindings in. An absent/empty 'actions' is valid for a
    // pure-inheritance child (e.g. a view keymap that only re-uses default_keymap).
    bool hasActions = keymap.HasKey("actions");
    if (!hasActions && !keymap.HasKey("inherit") && !keymap.HasKey("mouse")) {
        logger->Error("Keymap must have an 'actions' or 'mouse' section, or 'inherit' a parent!");
        return false;
    }

    // Validate the modifier table
    if (keymap.HasKey("modifiers")) {
        auto keymapModifiers = keymap.GetMap("modifiers");
        if (!ValidateModifiers(keymapModifiers)) {
            return false;
        }
        AddModifierMasks(keymapModifiers);
    }

    /*
     * Rework the parser
     * We have two sections in the keymap; aliases and actions
     * Modifers are defined first like:
     *  mymodifiers = keycode_name
     *
     *  Aliases allow for changing the whole keymap for certain keys, like the CopyPaste modifier is 'CMD' on macOS and 'CTRL' on Windows
     *
     * The action part looks like:
     *  action = list of modifier + key
     *
     * By adding a '@' infront of a key or modifier you make that an optional modifier:
     *
     * Like:
     * NavigateDown = KeyCode_DownArrow + @SelectionModifier
     *
     * This will (in essence) create two entries in the final action mapping
     * 1) NavigateDown = KeyCode_DownArrow
     * 2) NavigateDown = KeyCode_DownArrow + KeyCode_Shift
     *
     * (Assuming shift = 'SelectionModifier')
     *
     * The editor will then see 'SelectionModifier = KeyCode_Shift' and enable text-selection when that modifier is pressed..
     * Ergo, it is not needed to define multiple actions for each navigational action to support text-selection navigation...
     *
     */


    auto keymapModifiers = keymap.GetMap("modifiers");

    // We parse the RAW YAML Nodes here as we want to support mixed type of values..
    // An action can be an array of values and a single value.
    // IF we allow our configuration to support this - we can update this..
    // NOTE: I am using 'auto' deliberately in order to explicitly depend on YAML-CPP
    // A pure-inheritance keymap has no 'actions' of its own; skip the parse loop for it.
    if (hasActions) {
    auto mixedNode = keymap.GetNode("actions");
    auto rawNode = mixedNode.GetDataNode();     // Fetch the raw YAML node
    for(auto it = rawNode.begin(); it != rawNode.end(); ++it) {
        auto key = it->first;       // RAW YAML nodes
        auto value = it->second;    // RAW YAML nodes
        if (!key.IsScalar()) {
            logger->Error("action must be string/scalar!");
            return false;
        }
        auto actionName = key.Scalar();
        if ((strToActionMap.find(actionName) == strToActionMap.end()) &&
            (strToUIActionMap.find(actionName) == strToUIActionMap.end())) {
            logger->Error("Invalid Action '%s'; not found");
            return false;
        }

        if (value.IsScalar()) {
            // Action is mapped to a single key-combo
            auto keyPressCombo = value.Scalar();
            logger->Debug("Parsing: '%s' = '%s'", actionName.c_str(), keyPressCombo.c_str());

            if (!ParseKeyPressCombinationString(actionName, keyPressCombo, keymapModifiers)) {
                logger->Error("KeyMap parse error for '%s : %s'", actionName.c_str(), keyPressCombo.c_str());
                return false;
            }

        } else if (value.IsSequence()) {
            // Action is a sequence of different possible key-mappings...
            auto sequence = value.as<std::vector<std::string>>();
            for(auto &keyPressCombo : sequence) {
                logger->Debug("Parsing: '%s' = '%s'", actionName.c_str(), keyPressCombo.c_str());

                if (!ParseKeyPressCombinationString(actionName, keyPressCombo, keymapModifiers)) {
                    logger->Error("KeyMap parse error for '%s : %s'", actionName.c_str(), keyPressCombo.c_str());
                    return false;
                }
            }
        }
    }
    } // hasActions

    logger->Debug("**** PARSE OK ****");
    return true;
}

//
// Validate the modifier table
//
bool KeyMapping::ValidateModifiers(const std::map<std::string, std::string> &keymapModifiers) {
    auto logger = gnilk::Logger::GetLogger("KeyMapping");
    logger->Debug("modifer section found");
    for(auto &[name, strModifierMask] : keymapModifiers) {
        if (strToModifierMap.find(name) == strToModifierMap.end()) {
            logger->Error("No modifier named '%s'", name.c_str());
            return false;
        }
        if (!Keyboard::IsNameModifierMask(strModifierMask)) {
            logger->Error("No keycode named '%s' for modifier '%s'", strModifierMask.c_str(), name.c_str());
            return false;
        }
        logger->Debug("  '%s' = '%s'", name.c_str(), strModifierMask.c_str());
    }
    return true;
}

// Remember what each named modifier stands for. emplace keeps the first one: this keymap's own table is read before
// the inherited ones (both through the resolver and the legacy walk), so a child overrides its parent.
void KeyMapping::AddModifierMasks(const std::map<std::string, std::string> &keymapModifiers) {
    for (auto &[name, strModifierMask] : keymapModifiers) {
        modifierMasks.emplace(strToModifierMap.at(name), Keyboard::ModifierMaskFromString(strModifierMask));
    }
}

std::optional<int> KeyMapping::ModifierMask(kActionModifier modifier) const {
    auto it = modifierMasks.find(modifier);
    if (it == modifierMasks.end()) {
        return {};
    }
    return it->second;
}

//
// The 'mouse:' section: 'Action: <click>' or a list of them, a click being 'Click', 'DoubleClick', 'TripleClick' or
// 'MiddleClick' with modifiers before it as a key's have ('CopyPasteModifier + Click'). No optional '@' modifiers.
//
bool KeyMapping::ParseMouseBindings(const ConfigNode &keymap, const std::map<std::string, std::string> &keymapModifiers) {
    auto logger = gnilk::Logger::GetLogger("KeyMapping");
    if (!keymap.HasKey("mouse")) {
        return true;
    }
    auto rawNode = keymap.GetNode("mouse").GetDataNode();
    for (auto it = rawNode.begin(); it != rawNode.end(); ++it) {
        if (!it->first.IsScalar()) {
            logger->Error("mouse: action must be string/scalar!");
            return false;
        }
        auto actionName = it->first.Scalar();
        std::vector<std::string> combos;
        if (it->second.IsScalar()) {
            combos.push_back(it->second.Scalar());
        } else if (it->second.IsSequence()) {
            combos = it->second.as<std::vector<std::string>>();
        }
        for (auto &combo : combos) {
            if (!ParseMouseCombinationString(actionName, combo, keymapModifiers)) {
                logger->Error("KeyMap parse error for mouse '%s : %s'", actionName.c_str(), combo.c_str());
                return false;
            }
        }
    }
    return true;
}

bool KeyMapping::ParseMouseCombinationString(const std::string &actionName, const std::string &mouseCombo, const std::map<std::string, std::string> &keymapModifiers) {
    auto logger = gnilk::Logger::GetLogger("KeyMapping");
    MouseBinding binding;
    binding.name = actionName;
    if (strToActionMap.find(actionName) != strToActionMap.end()) {
        binding.action = strToActionMap.at(actionName);
    } else if (strToUIActionMap.find(actionName) != strToUIActionMap.end()) {
        binding.uiAction = strToUIActionMap.at(actionName);
    } else {
        logger->Error("Invalid Action '%s'; not found", actionName.c_str());
        return false;
    }

    std::vector<std::string> parts;
    strutil::split(parts, mouseCombo.c_str(), '+');
    bool hasClick = false;
    for (auto &part : parts) {
        auto name = part;
        if (keymapModifiers.find(name) != keymapModifiers.end()) {
            name = keymapModifiers.at(name);
        }
        if (Keyboard::IsNameModifierMask(name)) {
            binding.modifierMask |= Keyboard::ModifierMaskFromString(name);
            continue;
        }
        auto itClick = std::find_if(std::begin(clickNames), std::end(clickNames), [&name](const ClickName &click) {
            return name == click.name;
        });
        if ((itClick == std::end(clickNames)) || hasClick) {
            logger->Error("mouse: '%s' is no modifier or click (or a second click)", part.c_str());
            return false;
        }
        hasClick = true;
        binding.button = itClick->button;
        binding.clicks = itClick->clicks;
    }
    if (!hasClick) {
        logger->Error("mouse: no click in '%s'", mouseCombo.c_str());
        return false;
    }
    mouseBindings.push_back(binding);
    return true;
}

//
// This parse an key press combination string on the form
// KeyCode_UpArray + <modifier> + @<modifier>
// the '@' sign is an optional modifier, which means we need to spit out two action per optional
// 1) the modifier mask is present
// 2) the modifier mask isn't present
//
// Thus, if you have multiple modifiers we need to permutate all possible options (which is 2^numOptionals) for the
// whole string. Therefore we first parse the list to a temporary structure, then we permutate and create the actions..
//
bool KeyMapping::ParseKeyPressCombinationString(const std::string &actionName, const std::string &keyPressCombo, const std::map<std::string, std::string> &keymapModifiers) {
    auto logger = gnilk::Logger::GetLogger("KeyMapping");

    // A keypress resolves into exactly one of the two action spaces - never both.
    bool isUIAction = false;
    kAction action = kAction::kActionNone;
    kUIAction uiAction = kUIAction::kUIActionNone;
    if (strToActionMap.find(actionName) != strToActionMap.end()) {
        action = strToActionMap.at(actionName);
    } else if (strToUIActionMap.find(actionName) != strToUIActionMap.end()) {
        isUIAction = true;
        uiAction = strToUIActionMap.at(actionName);
    } else {
        logger->Error("Invalid Action '%s'; not found", actionName.c_str());
        return false;
    }

    bool isKeyCodeASCII = false;
    int  asciiKeyCode = 0;

    // Split the key combination string to a list of items
    std::vector<std::string> keypressList;
    strutil::split(keypressList, keyPressCombo.c_str(),'+');

    // The primary key-code, which shouldn't be a modifier!!!
    Keyboard::kKeyCode primaryKeycode = {};
    // The list of permutable modifiers..
    std::vector<TempKeyMap> keycodePermutationList = {};

    // How many optional's did we have - when permutating the optionals
    // we loop 2^numOptional
    int numOptional = 0;

    // loop over all
    for(auto &s : keypressList) {
        TempKeyMap tempKeyMap = {};
        std::string keycodeName;
        // Is this an optional???
        if (s.front() == '@') {
            tempKeyMap.isOptional = true;
            // optional creates a set of binary permutations between all optionals (shouldn't be too many)
            // in order to create all permutations we loop 2^numOptional and multiply the contributing bitmask
            // with either 1 or 0 before or:in..  Thus the first optional listens to bit 0 second to bit 1, and so forth...
            // Saving this here makes the permutation loop simpler...
            tempKeyMap.permutationMask = 1 << numOptional;
            numOptional++;
            // Strip away the '@'
            keycodeName = s.substr(1);
            tempKeyMap.keyCodeName = keycodeName;
        } else {
            // play keycode...
            keycodeName = s;
        }

        // Substitue with a modifier (if any)
        if (keymapModifiers.find(keycodeName) != keymapModifiers.end()) {
            logger->Debug("  Modifier (%s) => %s", keycodeName.c_str(), keymapModifiers.at(keycodeName).c_str());
            // Save this action modifier first before substituting
            tempKeyMap.actionModifier = strToModifierMap[keycodeName];
            keycodeName = keymapModifiers.at(keycodeName);
        }

        // check if the keycode is a modifier
        if (Keyboard::IsNameModifierMask(keycodeName)) {
            tempKeyMap.isModifier = true;
            tempKeyMap.modifiermask = Keyboard::ModifierMaskFromString(keycodeName);
        } else if (Keyboard::IsNameKeyCode(keycodeName)) {
            primaryKeycode = Keyboard::NameToKeyCode(keycodeName).value();
            // Not sure...
            if (tempKeyMap.isOptional) {
                logger->Error("KeyCode should not be optional - only modifiers - re: %s!", keycodeName.c_str());
                return false;
            }
        } else if (IsAsciiKeyCode(keycodeName)) {
            logger->Debug("Key is ASCII");
            if (tempKeyMap.isOptional) {
                logger->Error("ASCII Key should not be optional - only modifiers - re: %s!", keycodeName.c_str());
                return false;
            }
            // Note: we need to treat the 'ascii' key-codes differently
            isKeyCodeASCII = true;
            asciiKeyCode = keycodeName[1];
        } else {
            logger->Error("KeyCode '%s' not found",keycodeName.c_str());
            return false;
        }

        logger->Debug("  Store: %s [%s, %s]", keycodeName.c_str(),
                      tempKeyMap.isModifier?"modifier":"regular",
                      tempKeyMap.isOptional?"optional":"required");

        // If this is a modifier save it to the permutation list
        if (tempKeyMap.isModifier) {
            tempKeyMap.modifiermask = Keyboard::ModifierMaskFromString(keycodeName);
            keycodePermutationList.push_back(tempKeyMap);
        }
    }
    // Dump:
    logger->Debug("  KeyCode: %s", Keyboard::KeyCodeName(primaryKeycode).c_str());

    for(auto &tempKeyMap : keycodePermutationList) {
        logger->Debug("    0x%.2x : [%s, %s]", tempKeyMap.modifiermask,
                      tempKeyMap.isModifier?"modifier":"regular",
                      tempKeyMap.isOptional?"optional":"required");

    }



    // permutations are 2^numOptional - it's binary...
    for(int i=0;i<pow(2, numOptional);i++) {
        int modifierMask = 0;
        std::optional<kActionModifier> actionModifier = {};
        for(auto &tempKeyMap : keycodePermutationList) {
            if (!tempKeyMap.isOptional) {
                modifierMask |= tempKeyMap.modifiermask;
            } else {
                // Magic goes here...
                // Each optional is assigned an on/off bit (permutationMask) if set we multiply the mask with '1' (i.e. the mask is added)
                // otherwise 0, the mask is not added (something | 0 = something)
                if (i & tempKeyMap.permutationMask) {
                    modifierMask |= (tempKeyMap.modifiermask * ((i & tempKeyMap.permutationMask) ? 1 : 0));
                    if (tempKeyMap.actionModifier.has_value()) {
                        actionModifier = tempKeyMap.actionModifier;
                    }
                }
            }
        }
        logger->Debug("  %d : %s + 0x%.2x", i, Keyboard::KeyCodeName(primaryKeycode).c_str(), modifierMask);

        ActionItem::Ref actionItem = {};
        if (isKeyCodeASCII) {
            actionItem = isUIAction ? ActionItem::Create(uiAction, modifierMask, asciiKeyCode, actionName)
                                     : ActionItem::Create(action, modifierMask, asciiKeyCode, actionName);
        } else {
            actionItem = isUIAction ? ActionItem::Create(uiAction, modifierMask, primaryKeycode, actionName)
                                     : ActionItem::Create(action, modifierMask, primaryKeycode, actionName);
            if (actionModifier.has_value()) {
                actionItem->SetActionModifier(actionModifier.value());
            }
        }
        actionItems.push_back(actionItem);
    }

    return true;
}

//
// Resolve the 'inherit' chain for a keymap. A keymap may declare 'inherit: <parent>'; we append the
// parent's bindings AFTER our own. Because our own bindings were parsed first - and ActionFromKeyPress
// uses first-match - the child always overrides its parents, and a nearer ancestor overrides a more
// distant one.
//
// Two paths:
//  - With a resolver (the normal path, via KeyMappingCache): the resolver returns a FULLY-RESOLVED
//    parent (its own inherit-chain already folded in and built exactly once). We just append the
//    parent's actionItems - no chain walk and no re-parse. The parent's grandparents are already in
//    the right order inside it, so precedence is preserved. Cycle detection lives in the cache.
//  - Without a resolver (no cache - e.g. a memory-built keymap): fall back to walking the chain
//    directly, re-loading and re-parsing each ancestor. Kept so standalone Initialize(cfgNode) stays
//    hermetic and does not touch global cache state.
//
bool KeyMapping::ResolveInheritance(const ConfigNode &cfgNode, const ParentResolver &resolveParent) {
    auto logger = gnilk::Logger::GetLogger("KeyMapping");

    if (!cfgNode.HasKey("inherit")) {
        return true;
    }

    if (resolveParent) {
        auto parentName = cfgNode.GetStr("inherit", "");
        if (parentName.empty()) {
            return true;
        }
        auto parent = resolveParent(parentName);
        if (parent == nullptr) {
            logger->Error("Keymap inherit failed - parent '%s' could not be resolved", parentName.c_str());
            return false;
        }
        logger->Debug("Keymap inheriting bindings from '%s' (resolved)", parentName.c_str());
        // ActionItem is immutable after build, so sharing the Ref across keymaps is safe.
        for (auto &actionItem : parent->actionItems) {
            actionItems.push_back(actionItem);
        }
        // The base's bindings: the parent's own when it is the base, else what it inherited from it
        hasParent = true;
        if (parent->hasParent) {
            baseItems = parent->baseItems;
        } else {
            for (auto &actionItem : parent->actionItems) {
                baseItems.insert(actionItem.get());
            }
        }
        // The parent's modifiers fill in what this keymap doesn't define itself
        for (auto &[modifier, mask] : parent->modifierMasks) {
            modifierMasks.emplace(modifier, mask);
        }
        return true;
    }

    // --- Legacy direct-load walk (no cache) ---
    std::unordered_set<std::string> visited;
    ConfigNode node = cfgNode;
    while (node.HasKey("inherit")) {
        auto parentName = node.GetStr("inherit", "");
        if (parentName.empty()) {
            break;
        }
        if (!visited.insert(parentName).second) {
            logger->Error("Cyclic keymap inheritance detected at '%s' - stopping", parentName.c_str());
            break;
        }

        auto parentNode = LoadKeymapConfig(parentName);
        if (!parentNode.has_value()) {
            logger->Error("Keymap inherit failed - parent '%s' could not be loaded", parentName.c_str());
            return false;
        }

        logger->Debug("Keymap inheriting bindings from '%s'", parentName.c_str());
        if (!RebuildActionMapping(parentNode.value())) {
            return false;
        }

        // Continue up the chain - the parent may itself inherit from a grandparent.
        node = parentNode.value();
    }
    return true;
}