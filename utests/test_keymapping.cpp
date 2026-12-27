//
// Created by gnilk on 08.07.23.
//
#include <testinterface.h>
#include "Core/Editor.h"
#include "Core/API/EditorAPI.h"
#include "Core/KeyMapping.h"
#include "Core/KeyMappingCache.h"
#include "Core/Platform.h"

using namespace gedit;

extern "C" {
DLL_EXPORT int test_keymapping(ITesting *t);
DLL_EXPORT int test_keymapping_parse(ITesting *t);
DLL_EXPORT int test_keymapping_altgrtext(ITesting *t);
DLL_EXPORT int test_keymapping_toggleignored(ITesting *t);
DLL_EXPORT int test_keymapping_badmodifiers(ITesting *t);
DLL_EXPORT int test_keymapping_kpaction(ITesting *t);
DLL_EXPORT int test_keymapping_load(ITesting *t);
DLL_EXPORT int test_keymapping_inherit(ITesting *t);
DLL_EXPORT int test_keymapping_inherit_empty_actions(ITesting *t);
DLL_EXPORT int test_keymapping_inherit_multilevel(ITesting *t);
DLL_EXPORT int test_keymapping_workspace_inherit(ITesting *t);
DLL_EXPORT int test_keymapping_cache(ITesting *t);
DLL_EXPORT int test_keymapping_switchbuffer(ITesting *t);
DLL_EXPORT int test_keymapping_find(ITesting *t);
DLL_EXPORT int test_keymapping_save(ITesting *t);
DLL_EXPORT int test_keymapping_modifiermask(ITesting *t);
DLL_EXPORT int test_keymapping_modifiermask_inherit(ITesting *t);
DLL_EXPORT int test_keymapping_shiftedletter_untagged(ITesting *t);
DLL_EXPORT int test_keymapping_mouse(ITesting *t);
DLL_EXPORT int test_keymapping_mouse_errors(ITesting *t);
DLL_EXPORT int test_keymapping_mouse_notinherited(ITesting *t);
DLL_EXPORT int test_keymapping_section(ITesting *t);
DLL_EXPORT int test_keymapping_usability_gaps(ITesting *t);
DLL_EXPORT int test_keymapping_altexact(ITesting *t);
DLL_EXPORT int test_keymapping_closefile(ITesting *t);
}

//
// Pre-case hook for this module: KeyMappingCache is a process-wide singleton, so wipe it before each
// case to keep cases isolated (no built keymap leaks across tests). Already-held KeyMapping::Refs stay
// valid - Clear() only drops the cache's own map. Registered via the v1 ITesting per-module callback.
//
static void ClearKeyMapCachePreCase(ITesting *) {
    KeyMappingCache::Instance().Clear();
}

DLL_EXPORT int test_keymapping(ITesting *t) {
    t->SetPreCaseCallback(ClearKeyMapCachePreCase);
    return kTR_Pass;
}

static const std::string strKeymap="{\n"
                                   "  modifiers: {\n"
                                   "    SelectionModifier: KeyCode_Shift,\n"
                                   "    CopyPasteModifier: KeyCode_Cmd,\n"
                                   "    UINavigationModifier : KeyCode_Alt,\n"
                                   "  },\n"
                                   "  actions: {\n"
                                   "    GotoFirstLine : KeyCode_Command + KeyCode_Home + @SelectionModifier,\n"
                                   "  }\n"
                                   "}";
DLL_EXPORT int test_keymapping_parse(ITesting *t) {
    KeyMapping keyMapping;
    auto cfgNode = ConfigNode::FromString(strKeymap);
    TR_ASSERT(t, cfgNode.has_value());
    TR_ASSERT(t, keyMapping.RebuildActionMapping(cfgNode.value()));

    return kTR_Pass;
}

// A malformed 'modifiers' section must be rejected by ValidateModifiers (called from
// RebuildActionMapping). Covers the two failure modes: an unknown modifier NAME, and a
// modifier mapped to something that isn't a valid keycode/modifier MASK.
static const std::string strBadModifierName="{\n"
                                   "  modifiers: {\n"
                                   "    NotAModifier: KeyCode_Shift,\n"
                                   "  },\n"
                                   "  actions: {\n"
                                   "    GotoFirstLine : KeyCode_Home,\n"
                                   "  }\n"
                                   "}";
static const std::string strBadModifierMask="{\n"
                                   "  modifiers: {\n"
                                   "    SelectionModifier: NotAKeyCode,\n"
                                   "  },\n"
                                   "  actions: {\n"
                                   "    GotoFirstLine : KeyCode_Home,\n"
                                   "  }\n"
                                   "}";
DLL_EXPORT int test_keymapping_badmodifiers(ITesting *t) {
    {
        KeyMapping keyMapping;
        auto cfgNode = ConfigNode::FromString(strBadModifierName);
        TR_ASSERT(t, cfgNode.has_value());
        TR_ASSERT(t, !keyMapping.RebuildActionMapping(cfgNode.value()));
    }
    {
        KeyMapping keyMapping;
        auto cfgNode = ConfigNode::FromString(strBadModifierMask);
        TR_ASSERT(t, cfgNode.has_value());
        TR_ASSERT(t, !keyMapping.RebuildActionMapping(cfgNode.value()));
    }
    return kTR_Pass;
}

DLL_EXPORT int test_keymapping_kpaction(ITesting *t) {
    KeyMapping keyMapping;
    auto cfgNode = ConfigNode::FromString(strKeymap);
    TR_ASSERT(t, cfgNode.has_value());
    TR_ASSERT(t, keyMapping.RebuildActionMapping(cfgNode.value()));

    KeyPress keyPress = {};
    keyPress.key = Keyboard::kKeyCode_Home;
    keyPress.specialKey = Keyboard::kKeyCode_Home;
    keyPress.modifiers = Keyboard::kMod_LeftCommand;
    keyPress.isKeyValid = true;
    keyPress.isSpecialKey = true;

    auto action = keyMapping.ActionFromKeyPress(keyPress);
    TR_ASSERT(t, action.has_value());
    TR_ASSERT(t, !action->actionModifier.has_value());

    keyPress.modifiers |= Keyboard::kMod_LeftShift;
    action = keyMapping.ActionFromKeyPress(keyPress);
    TR_ASSERT(t, action.has_value());
    TR_ASSERT(t, action.value().actionModifier.has_value());
    TR_ASSERT(t, action->actionModifier.value() == kActionModifier::kActionModifierSelection);

    return kTR_Pass;
}

DLL_EXPORT int test_keymapping_load(ITesting *t) {
    auto keymap = Editor::Instance().GetKeyMapping("default_keymap");
    TR_ASSERT(t, keymap != nullptr);
    return kTR_Pass;
}

//
// Inheritance test - relies on the distribution assets.
// 'terminal_keymap' declares 'inherit: default_keymap' and binds Tab to ShellCompletion. We assert:
//  1) the inherited bindings are present (DownArrow -> LineDown is defined ONLY in default_keymap)
//  2) the child overrides the parent on a conflict (default_keymap binds Tab to Indent, the child
//     re-binds Tab to ShellCompletion - and since the child is parsed first, first-match must win)
//
// NOTE: terminal_keymap currently only exists on Linux (config.yml maps it under the 'linux'
// section). This test is deliberately NOT guarded by GEDIT_LINUX - it should FAIL when porting to a
// new platform so the missing keymap asset is caught early rather than silently skipped.
//
DLL_EXPORT int test_keymapping_inherit(ITesting *t) {
    auto keymap = Editor::Instance().GetKeyMapping("terminal_keymap");
    TR_ASSERT(t, keymap != nullptr);

    // Inherited from default_keymap (not declared in terminal_keymap)
    KeyPress down = {};
    down.key = Keyboard::kKeyCode_DownArrow;
    down.specialKey = Keyboard::kKeyCode_DownArrow;
    down.isKeyValid = true;
    down.isSpecialKey = true;

    auto inherited = keymap->ActionFromKeyPress(down);
    TR_ASSERT(t, inherited.has_value());
    TR_ASSERT(t, inherited->uiAction == kUIAction::kUIActionLineDown);

    // Child overrides parent: Tab is Indent in default_keymap but ShellCompletion in terminal_keymap
    KeyPress tab = {};
    tab.key = Keyboard::kKeyCode_Tab;
    tab.specialKey = Keyboard::kKeyCode_Tab;
    tab.isKeyValid = true;
    tab.isSpecialKey = true;

    auto overridden = keymap->ActionFromKeyPress(tab);
    TR_ASSERT(t, overridden.has_value());
    TR_ASSERT(t, overridden->action == kAction::kActionShellCompletion);

    return kTR_Pass;
}

//
// A pure-inheritance keymap has NO 'actions' of its own - it only re-uses its parent's bindings.
// This used to be rejected outright ("Keymap must at least have an action section"); after the
// empty-actions relaxation it must initialize cleanly and resolve to exactly the parent's bindings.
// This is what lets a view keymap collapse to just `inherit: default_keymap`.
//
static const std::string strEmptyInherit = "{\n"
                                            "  inherit: default_keymap\n"
                                            "}";
DLL_EXPORT int test_keymapping_inherit_empty_actions(ITesting *t) {
    KeyMapping keyMapping;
    auto cfgNode = ConfigNode::FromString(strEmptyInherit);
    TR_ASSERT(t, cfgNode.has_value());

    // No 'actions' section, but 'inherit' is present -> must initialize without error.
    TR_ASSERT(t, keyMapping.Initialize(cfgNode.value()));

    // Every binding resolves through the inherited parent (default_keymap binds DownArrow -> LineDown)
    KeyPress down = {};
    down.key = Keyboard::kKeyCode_DownArrow;
    down.specialKey = Keyboard::kKeyCode_DownArrow;
    down.isKeyValid = true;
    down.isSpecialKey = true;

    auto inherited = keyMapping.ActionFromKeyPress(down);
    TR_ASSERT(t, inherited.has_value());
    TR_ASSERT(t, inherited->uiAction == kUIAction::kUIActionLineDown);

    return kTR_Pass;
}

//
// Multi-level inheritance: child -> terminal_keymap -> default_keymap (a 3-level chain, so the
// ResolveInheritance walk runs twice). The child is loaded from MEMORY (ConfigNode::FromString) and
// inherits the real terminal_keymap asset, which itself inherits default_keymap. We assert across
// all three levels:
//   L3 (default, deepest): DownArrow -> LineDown   (only default_keymap defines it -> walk reached bottom)
//   L2 (terminal beats default): Tab -> ShellCompletion (terminal overrides default's Indent across a hop)
//   L1 (child beats all): Escape -> CommitLine      (child overrides the ancestors' EnterCommandMode)
//
// NOTE: only the CHILD can come from memory - inherited parents are resolved by name via the asset
// loader (LoadKeymapConfig), so the ancestors must be real loadable keymaps.
//
static const std::string strMultiLevelChild = "{\n"
                                              "  inherit: terminal_keymap,\n"
                                              "  actions: {\n"
                                              "    CommitLine: KeyCode_Escape,\n"
                                              "  }\n"
                                              "}";
DLL_EXPORT int test_keymapping_inherit_multilevel(ITesting *t) {
    KeyMapping keyMapping;
    auto cfgNode = ConfigNode::FromString(strMultiLevelChild);
    TR_ASSERT(t, cfgNode.has_value());
    TR_ASSERT(t, keyMapping.Initialize(cfgNode.value()));

    // L3 - reaches the deepest ancestor (default_keymap): DownArrow -> LineDown
    KeyPress down = {};
    down.key = Keyboard::kKeyCode_DownArrow;
    down.specialKey = Keyboard::kKeyCode_DownArrow;
    down.isKeyValid = true;
    down.isSpecialKey = true;
    auto lineDown = keyMapping.ActionFromKeyPress(down);
    TR_ASSERT(t, lineDown.has_value());
    TR_ASSERT(t, lineDown->uiAction == kUIAction::kUIActionLineDown);

    // L2 - nearer ancestor wins over a more distant one: terminal_keymap's Tab -> ShellCompletion
    // overrides default_keymap's Tab -> Indent (the child does not bind Tab).
    KeyPress tab = {};
    tab.key = Keyboard::kKeyCode_Tab;
    tab.specialKey = Keyboard::kKeyCode_Tab;
    tab.isKeyValid = true;
    tab.isSpecialKey = true;
    auto tabAction = keyMapping.ActionFromKeyPress(tab);
    TR_ASSERT(t, tabAction.has_value());
    TR_ASSERT(t, tabAction->action == kAction::kActionShellCompletion);

    // L1 - the child overrides every ancestor: Escape -> CommitLine (ancestors bind EnterCommandMode)
    KeyPress esc = {};
    esc.key = Keyboard::kKeyCode_Escape;
    esc.specialKey = Keyboard::kKeyCode_Escape;
    esc.isKeyValid = true;
    esc.isSpecialKey = true;
    auto escAction = keyMapping.ActionFromKeyPress(esc);
    TR_ASSERT(t, escAction.has_value());
    TR_ASSERT(t, escAction->uiAction == kUIAction::kUIActionCommitLine);

    return kTR_Pass;
}

//
// Loads the REAL workspace_keymap asset (OS-resolved). It is a (mostly) pure-inheritance keymap:
// on Linux it declares no bindings of its own and inherits default_keymap wholesale; on macOS it
// adds a single CycleActiveViewNext override. Either way it must load and resolve inherited
// bindings. Like test_keymapping_inherit this is deliberately NOT platform-guarded - it should fail
// loudly if the workspace keymap is missing/broken on the build platform.
//
DLL_EXPORT int test_keymapping_workspace_inherit(ITesting *t) {
    auto keymap = Editor::Instance().GetKeyMapping("workspace_keymap");
    TR_ASSERT(t, keymap != nullptr);

    // Inherited from default_keymap (the workspace map declares no nav bindings of its own)
    KeyPress down = {};
    down.key = Keyboard::kKeyCode_DownArrow;
    down.specialKey = Keyboard::kKeyCode_DownArrow;
    down.isKeyValid = true;
    down.isSpecialKey = true;

    auto inherited = keymap->ActionFromKeyPress(down);
    TR_ASSERT(t, inherited.has_value());
    TR_ASSERT(t, inherited->uiAction == kUIAction::kUIActionLineDown);

    return kTR_Pass;
}

//
// KeyMappingCache: the single source of truth for keymap loading. Asserts (1) a name resolves to the
// SAME instance on repeated calls (built once, cached), (2) inheritance is resolved THROUGH the cache
// so a child shares the very same parent instance, and (3) the resolved-parent path produces the same
// bindings as before (terminal overrides default's Tab; default's DownArrow is inherited).
//
DLL_EXPORT int test_keymapping_cache(ITesting *t) {
    auto &cache = KeyMappingCache::Instance();

    // (1) built once - same instance returned
    auto a = cache.GetOrLoad("default_keymap");
    auto b = cache.GetOrLoad("default_keymap");
    TR_ASSERT(t, a != nullptr);
    TR_ASSERT(t, a.get() == b.get());
    TR_ASSERT(t, cache.Has("default_keymap"));

    // (2) the parent a child inherits is the very same cached default_keymap instance
    auto term = cache.GetOrLoad("terminal_keymap");
    TR_ASSERT(t, term != nullptr);
    TR_ASSERT(t, term.get() != a.get());
    TR_ASSERT(t, cache.GetOrLoad("default_keymap").get() == a.get());

    // (3) bindings resolve correctly through the cache: child overrides parent...
    KeyPress tab = {};
    tab.key = Keyboard::kKeyCode_Tab;
    tab.specialKey = Keyboard::kKeyCode_Tab;
    tab.isKeyValid = true;
    tab.isSpecialKey = true;
    auto tabAction = term->ActionFromKeyPress(tab);
    TR_ASSERT(t, tabAction.has_value());
    TR_ASSERT(t, tabAction->action == kAction::kActionShellCompletion);

    // ...and the inherited binding is present
    KeyPress down = {};
    down.key = Keyboard::kKeyCode_DownArrow;
    down.specialKey = Keyboard::kKeyCode_DownArrow;
    down.isKeyValid = true;
    down.isSpecialKey = true;
    auto lineDown = term->ActionFromKeyPress(down);
    TR_ASSERT(t, lineDown.has_value());
    TR_ASSERT(t, lineDown->uiAction == kUIAction::kUIActionLineDown);

    return kTR_Pass;
}

// Jump to buffer N: Alt+1..9 everywhere (UINavigationModifier - the Linux standard), and on macOS also the
// platform's Cmd+1..9. Every keymap inherits it from default_keymap.
DLL_EXPORT int test_keymapping_switchbuffer(ITesting *t) {
    std::vector<int> modifierMasks = { Keyboard::kMod_LeftAlt };
#ifdef GEDIT_MACOS
    modifierMasks.push_back(Keyboard::kMod_LeftCommand);
#endif
    for (auto &keymapName : { "default_keymap", "workspace_keymap", "terminal_keymap" }) {
        auto keymap = Editor::Instance().GetKeyMapping(keymapName);
        TR_ASSERT(t, keymap != nullptr);
        for (auto modifiers : modifierMasks) {
            for (char digit = '1'; digit <= '9'; digit++) {
                KeyPress keyPress = {};
                keyPress.key = digit;
                keyPress.modifiers = modifiers;
                keyPress.isKeyValid = true;
                auto action = keymap->ActionFromKeyPress(keyPress);
                TR_ASSERT(t, action.has_value());
                TR_ASSERT(t, action->action == kAction::kActionSwitchToBuffer);
            }
        }
    }
    return kTR_Pass;
}

// Find: Cmd+F on macOS, Ctrl+F on Linux (CopyPasteModifier) - in the editor and the workspace view; not
// in a modal (the modal keymap has no Find)
DLL_EXPORT int test_keymapping_find(ITesting *t) {
    KeyPress keyPress = {};
    keyPress.key = 'f';
    keyPress.isKeyValid = true;
#ifdef GEDIT_MACOS
    keyPress.modifiers = Keyboard::kMod_LeftCommand;
#else
    keyPress.modifiers = Keyboard::kMod_LeftCtrl;
#endif
    for (auto &keymapName : { "default_keymap", "workspace_keymap" }) {
        auto keymap = Editor::Instance().GetKeyMapping(keymapName);
        TR_ASSERT(t, keymap != nullptr);
        auto action = keymap->ActionFromKeyPress(keyPress);
        TR_ASSERT(t, action.has_value());
        TR_ASSERT(t, action->action == kAction::kActionFind);
    }
    auto modalKeymap = Editor::Instance().GetKeyMapping("modal_keymap");
    TR_ASSERT(t, modalKeymap != nullptr);
    TR_ASSERT(t, !modalKeymap->ActionFromKeyPress(keyPress).has_value());

    // Paste reaches a modal's edit line (the Find field)
    keyPress.key = 'v';
    auto pasteAction = modalKeymap->ActionFromKeyPress(keyPress);
    TR_ASSERT(t, pasteAction.has_value());
    TR_ASSERT(t, pasteAction->action == kAction::kActionPasteFromClipboard);
    return kTR_Pass;
}

// Cmd+S (Mac) / Ctrl+S (Linux) saves from every view - the editor, the tree, the terminal (hitlist #58)
DLL_EXPORT int test_keymapping_save(ITesting *t) {
    KeyPress keyPress = {};
    keyPress.key = 's';
    keyPress.isKeyValid = true;
#ifdef GEDIT_MACOS
    keyPress.modifiers = Keyboard::kMod_LeftCommand;
#else
    keyPress.modifiers = Keyboard::kMod_LeftCtrl;
#endif
    for (auto &keymapName : { "default_keymap", "workspace_keymap", "terminal_keymap" }) {
        auto keymap = Editor::Instance().GetKeyMapping(keymapName);
        TR_ASSERT(t, keymap != nullptr);
        auto action = keymap->ActionFromKeyPress(keyPress);
        TR_ASSERT(t, action.has_value());
        TR_ASSERT(t, action->action == kAction::kActionSave);
    }
    return kTR_Pass;
}

// Alt+H in the workspace view only - it stays the hex view everywhere else
DLL_EXPORT int test_keymapping_toggleignored(ITesting *t) {
    KeyPress keyPress = {};
    keyPress.key = 'h';
    keyPress.isKeyValid = true;
    keyPress.modifiers = Keyboard::kMod_LeftAlt;

    auto workspaceAction = Editor::Instance().GetKeyMapping("workspace_keymap")->ActionFromKeyPress(keyPress);
    TR_ASSERT(t, workspaceAction.has_value());
    TR_ASSERT(t, workspaceAction->action == kAction::kActionToggleIgnored);

    auto defaultAction = Editor::Instance().GetKeyMapping("default_keymap")->ActionFromKeyPress(keyPress);
    TR_ASSERT(t, defaultAction.has_value());
    TR_ASSERT(t, defaultAction->action != kAction::kActionToggleIgnored);
    return kTR_Pass;
}

// A keymap keeps what its named modifiers stand for, so a mouse click can follow it (Cmd+click / Ctrl+click,
// docs/code-index.md §5.6). A modifier no table defines has no mask.
DLL_EXPORT int test_keymapping_modifiermask(ITesting *t) {
    KeyMapping keyMapping;
    auto cfgNode = ConfigNode::FromString(strKeymap);
    TR_ASSERT(t, cfgNode.has_value());
    TR_ASSERT(t, keyMapping.Initialize(cfgNode.value()));
    auto copyPaste = keyMapping.ModifierMask(kActionModifier::kActionModifierCopyPaste);
    auto selection = keyMapping.ModifierMask(kActionModifier::kActionModifierSelection);
    TR_ASSERT(t, copyPaste.has_value());
    TR_ASSERT(t, *copyPaste == (Keyboard::kMod_LeftCommand | Keyboard::kMod_RightCommand));
    TR_ASSERT(t, selection.has_value());
    TR_ASSERT(t, *selection == (Keyboard::kMod_LeftShift | Keyboard::kMod_RightShift));

    KeyMapping onlySelection;
    auto onlySelectionNode = ConfigNode::FromString("{ modifiers: { SelectionModifier: KeyCode_Shift }, "
                                                    "actions: { GotoFirstLine: KeyCode_Home } }");
    TR_ASSERT(t, onlySelectionNode.has_value());
    TR_ASSERT(t, onlySelection.Initialize(onlySelectionNode.value()));
    TR_ASSERT(t, !onlySelection.ModifierMask(kActionModifier::kActionModifierCopyPaste).has_value());
    return kTR_Pass;
}

// A child's own modifier wins over the inherited one, and what it doesn't define comes from the parent - both through
// the cache's resolver and through the legacy walk (no resolver).
DLL_EXPORT int test_keymapping_modifiermask_inherit(ITesting *t) {
#ifdef GEDIT_MACOS
    const int platformCopyPaste = Keyboard::kMod_LeftCommand | Keyboard::kMod_RightCommand;
#else
    const int platformCopyPaste = Keyboard::kMod_LeftCtrl | Keyboard::kMod_RightCtrl;
#endif
    const int alt = Keyboard::kMod_LeftAlt | Keyboard::kMod_RightAlt;
    const int shift = Keyboard::kMod_LeftShift | Keyboard::kMod_RightShift;

    auto childNode = ConfigNode::FromString("{ inherit: default_keymap, modifiers: { CopyPasteModifier: KeyCode_Alt } }");
    TR_ASSERT(t, childNode.has_value());
    auto resolved = KeyMapping::Create(childNode.value(), [](const std::string &name) {
        return KeyMappingCache::Instance().GetOrLoad(name);
    });
    TR_ASSERT(t, resolved != nullptr);
    TR_ASSERT(t, resolved->ModifierMask(kActionModifier::kActionModifierCopyPaste) == alt);
    TR_ASSERT(t, resolved->ModifierMask(kActionModifier::kActionModifierSelection) == shift);

    KeyMapping legacy;
    TR_ASSERT(t, legacy.Initialize(childNode.value()));
    TR_ASSERT(t, legacy.ModifierMask(kActionModifier::kActionModifierCopyPaste) == alt);
    TR_ASSERT(t, legacy.ModifierMask(kActionModifier::kActionModifierSelection) == shift);

    // Pure inheritance: everything from the platform's default_keymap
    auto plain = KeyMappingCache::Instance().GetOrLoad("workspace_keymap");
    TR_ASSERT(t, plain != nullptr);
    TR_ASSERT(t, plain->ModifierMask(kActionModifier::kActionModifierCopyPaste) == platformCopyPaste);
    return kTR_Pass;
}

namespace {
    // A press as the SDL backends hand it over: Cmd/Ctrl (+ Shift) + a letter arrives as the lower-case key
    KeyPress LetterPress(char32_t key, uint8_t modifiers) {
        KeyPress kp = {};
        kp.key = key;
        kp.isKeyValid = true;
        kp.modifiers = modifiers;
        return kp;
    }
    uint8_t PlatformCopyPaste() {
#ifdef GEDIT_MACOS
        return Keyboard::kMod_LeftCommand;
#else
        return Keyboard::kMod_LeftCtrl;
#endif
    }
}

// usability-round §11 asked whether GotoImplementation ('CopyPasteModifier + SelectionModifier + b') is tagged
// Selection and so starts a selection in Document::OnAction. It isn't: only an optional '@SelectionModifier' tags a
// binding, and a letter binding is never tagged. The other required-Shift letter bindings with it. Shift+Down - an
// '@SelectionModifier' binding - is tagged, so the test can tell the two apart.
DLL_EXPORT int test_keymapping_shiftedletter_untagged(ITesting *t) {
    auto keymap = KeyMappingCache::Instance().GetOrLoad("default_keymap");
    TR_ASSERT(t, keymap != nullptr);
    const uint8_t shift = Keyboard::kMod_LeftShift;

    struct Case { char32_t key; kAction action; };
    const Case cases[] = {
        {U'b', kAction::kActionGotoImplementation},
        {U'u', kAction::kActionGotoBase},
        {U'i', kAction::kActionGotoType},
        {U't', kAction::kActionShowRelationships},
    };
    for (auto &c : cases) {
        auto resolved = keymap->ActionFromKeyPress(LetterPress(c.key, PlatformCopyPaste() | shift));
        TR_ASSERT(t, resolved.has_value());
        TR_ASSERT(t, resolved->action == c.action);
        TR_ASSERT(t, !resolved->actionModifier.has_value());
    }
#ifdef GEDIT_MACOS
    auto prevResult = keymap->ActionFromKeyPress(LetterPress(U'g', Keyboard::kMod_LeftCommand | shift));
#else
    auto prevResult = keymap->ActionFromKeyPress(LetterPress(U'g', Keyboard::kMod_LeftCtrl | shift));
#endif
    TR_ASSERT(t, prevResult.has_value());
    TR_ASSERT(t, prevResult->action == kAction::kActionPrevSearchResult);
    TR_ASSERT(t, !prevResult->actionModifier.has_value());

    // The control: Shift+Down extends a selection, and is tagged so
    KeyPress shiftDown = {};
    shiftDown.isSpecialKey = true;
    shiftDown.isKeyValid = true;
    shiftDown.specialKey = Keyboard::kKeyCode_DownArrow;
    shiftDown.key = Keyboard::kKeyCode_DownArrow;
    shiftDown.modifiers = shift;
    auto down = keymap->ActionFromKeyPress(shiftDown);
    TR_ASSERT(t, down.has_value());
    TR_ASSERT(t, down->actionModifier == kActionModifier::kActionModifierSelection);
    return kTR_Pass;
}

//
// The 'mouse:' section (docs/usability-round.md §13)
//
namespace {
    MouseEvent Press(int button, int clicks, uint8_t modifiers) {
        MouseEvent ev;
        ev.kind = MouseEvent::kMouseEventKind_Press;
        ev.button = button;
        ev.clicks = clicks;
        ev.modifiers = modifiers;
        return ev;
    }
}

DLL_EXPORT int test_keymapping_mouse(ITesting *t) {
    KeyMapping keyMapping;
    auto cfgNode = ConfigNode::FromString("{ modifiers: { CopyPasteModifier: KeyCode_Ctrl }, "
                                          "mouse: { GotoToggle: \"CopyPasteModifier + Click\", CommitLine: DoubleClick, "
                                          "         GotoDefinition: [MiddleClick, \"KeyCode_Alt + TripleClick\"] } }");
    TR_ASSERT(t, cfgNode.has_value());
    // A keymap of clicks alone is a keymap
    TR_ASSERT(t, keyMapping.Initialize(cfgNode.value()));
    const int left = MouseEvent::kButtonLeft;

    // Either Ctrl, one click
    auto action = keyMapping.ActionFromMouse(Press(left, 1, Keyboard::kMod_LeftCtrl));
    TR_ASSERT(t, action.has_value() && (action->action == kAction::kActionGotoToggle));
    TR_ASSERT(t, action->uiAction == kUIAction::kUIActionNone);
    action = keyMapping.ActionFromMouse(Press(left, 1, Keyboard::kMod_RightCtrl));
    TR_ASSERT(t, action.has_value() && (action->action == kAction::kActionGotoToggle));
    // The modifiers match exactly, by kind: no Ctrl, Ctrl+Shift, Alt - none of them
    TR_ASSERT(t, !keyMapping.ActionFromMouse(Press(left, 1, 0)).has_value());
    TR_ASSERT(t, !keyMapping.ActionFromMouse(Press(left, 1, Keyboard::kMod_LeftCtrl | Keyboard::kMod_LeftShift)).has_value());
    TR_ASSERT(t, !keyMapping.ActionFromMouse(Press(left, 1, Keyboard::kMod_LeftAlt)).has_value());
    // The clicks match exactly: Ctrl+double-click is not Ctrl+click
    TR_ASSERT(t, !keyMapping.ActionFromMouse(Press(left, 2, Keyboard::kMod_LeftCtrl)).has_value());
    // Another button isn't the left one
    TR_ASSERT(t, !keyMapping.ActionFromMouse(Press(MouseEvent::kButtonRight, 1, Keyboard::kMod_LeftCtrl)).has_value());
    // Only presses
    auto release = Press(left, 1, Keyboard::kMod_LeftCtrl);
    release.kind = MouseEvent::kMouseEventKind_Release;
    TR_ASSERT(t, !keyMapping.ActionFromMouse(release).has_value());

    // A toolkit action; a double-click is exactly two - the third press of a triple-click is not one
    action = keyMapping.ActionFromMouse(Press(left, 2, 0));
    TR_ASSERT(t, action.has_value() && (action->uiAction == kUIAction::kUIActionCommitLine));
    TR_ASSERT(t, action->action == kAction::kActionNone);
    TR_ASSERT(t, !keyMapping.ActionFromMouse(Press(left, 3, 0)).has_value());

    // A list, a plain modifier, the middle button
    action = keyMapping.ActionFromMouse(Press(MouseEvent::kButtonMiddle, 1, 0));
    TR_ASSERT(t, action.has_value() && (action->action == kAction::kActionGotoDefinition));
    action = keyMapping.ActionFromMouse(Press(left, 3, Keyboard::kMod_RightAlt));
    TR_ASSERT(t, action.has_value() && (action->action == kAction::kActionGotoDefinition));
    return kTR_Pass;
}

DLL_EXPORT int test_keymapping_mouse_errors(ITesting *t) {
    const char *bad[] = {
        "{ mouse: { GotoToggle: \"KeyCode_Ctrl + Klick\" } }",            // no such click
        "{ mouse: { GotoToggle: \"Click + DoubleClick\" } }",             // two clicks
        "{ mouse: { GotoToggle: KeyCode_Ctrl } }",                        // no click
        "{ mouse: { NoSuchAction: Click } }",                             // no such action
        "{ mouse: { GotoToggle: \"KeyCode_Ctrl + 'a'\" } }",              // a key isn't a click
    };
    for (auto text : bad) {
        KeyMapping keyMapping;
        auto cfgNode = ConfigNode::FromString(text);
        TR_ASSERT(t, cfgNode.has_value());
        TR_ASSERT(t, !keyMapping.Initialize(cfgNode.value()));
    }
    return kTR_Pass;
}

// The real keymaps: the editor's go-to click is default_keymap's own; the workspace inherits default_keymap's keys but
// not its clicks - a Cmd/Ctrl+click on a tree row must not jump in the editor - and has its double-click
DLL_EXPORT int test_keymapping_mouse_notinherited(ITesting *t) {
#ifdef GEDIT_MACOS
    const uint8_t copyPaste = Keyboard::kMod_LeftCommand;
#else
    const uint8_t copyPaste = Keyboard::kMod_LeftCtrl;
#endif
    const int left = MouseEvent::kButtonLeft;
    auto defaultKeymap = KeyMappingCache::Instance().GetOrLoad("default_keymap");
    auto workspaceKeymap = KeyMappingCache::Instance().GetOrLoad("workspace_keymap");
    TR_ASSERT(t, (defaultKeymap != nullptr) && (workspaceKeymap != nullptr));

    auto action = defaultKeymap->ActionFromMouse(Press(left, 1, copyPaste));
    TR_ASSERT(t, action.has_value() && (action->action == kAction::kActionGotoToggle));
    TR_ASSERT(t, !defaultKeymap->ActionFromMouse(Press(left, 2, 0)).has_value());

    TR_ASSERT(t, !workspaceKeymap->ActionFromMouse(Press(left, 1, copyPaste)).has_value());
    action = workspaceKeymap->ActionFromMouse(Press(left, 2, 0));
    TR_ASSERT(t, action.has_value() && (action->uiAction == kUIAction::kUIActionCommitLine));
    // ...while its keys still come from default_keymap
    TR_ASSERT(t, workspaceKeymap->ModifierMask(kActionModifier::kActionModifierCopyPaste).has_value());
    return kTR_Pass;
}

// Hitlist #48: the terminal version on macOS takes the Linux keymaps (a terminal never sends Cmd) - the config section
// is plain data the backend glue sets; the cache is cleared after it
DLL_EXPORT int test_keymapping_section(ITesting *t) {
    // The platform's own section: macos / linux / windows
    auto osSection = KeyMapping::ConfigSection();
    TR_ASSERT(t, osSection == Platform::Name());
    KeyMapping::SetConfigSection("linux");
    KeyMappingCache::Instance().Clear();
    auto keymap = KeyMappingCache::Instance().GetOrLoad("default_keymap");
    KeyMapping::SetConfigSection(osSection);
    KeyMappingCache::Instance().Clear();
    TR_ASSERT(t, keymap != nullptr);
    // Ctrl is functionality in the Linux keymaps: Ctrl+Z undoes, Ctrl+/ comments - on every OS
    auto undo = keymap->ActionFromKeyPress(LetterPress(U'z', Keyboard::kMod_LeftCtrl));
    TR_ASSERT(t, undo.has_value() && undo->action == kAction::kActionUndo);
    auto comment = keymap->ActionFromKeyPress(LetterPress(U'/', Keyboard::kMod_LeftCtrl));
    TR_ASSERT(t, comment.has_value() && comment->action == kAction::kActionInsertLineComment);

    // An unknown section: no keymap, not a crash
    KeyMapping::SetConfigSection("nosuch");
    TR_ASSERT(t, !KeyMapping::LoadKeymapConfig("default_keymap").has_value());
    KeyMapping::SetConfigSection(osSection);
    return kTR_Pass;
}

// Hitlist #41: word left/right on macOS are Opt+arrows (CLion's default), Shift extends on both platforms; Tab leaves
// the project tree on Linux too. Each section's keymaps, loaded as the backend glue would pick them.
DLL_EXPORT int test_keymapping_usability_gaps(ITesting *t) {
    auto osSection = KeyMapping::ConfigSection();
    auto arrow = [](Keyboard::kKeyCode key, uint8_t modifiers) {
        KeyPress kp = {};
        kp.isSpecialKey = true;
        kp.specialKey = key;
        kp.modifiers = modifiers;
        return kp;
    };
    struct Section { const char *name; uint8_t wordModifier; };
    const Section sections[] = {{"macos", Keyboard::kMod_LeftAlt}, {"linux", Keyboard::kMod_LeftCtrl}};
    for (auto &section : sections) {
        KeyMapping::SetConfigSection(section.name);
        KeyMappingCache::Instance().Clear();
        auto keymap = KeyMappingCache::Instance().GetOrLoad("default_keymap");
        TR_ASSERT(t, keymap != nullptr);
        auto left = keymap->ActionFromKeyPress(arrow(Keyboard::kKeyCode_LeftArrow, section.wordModifier));
        TR_ASSERT(t, left.has_value() && left->uiAction == kUIAction::kUIActionLineWordLeft);
        auto right = keymap->ActionFromKeyPress(arrow(Keyboard::kKeyCode_RightArrow, section.wordModifier | Keyboard::kMod_LeftShift));
        TR_ASSERT(t, right.has_value() && right->uiAction == kUIAction::kUIActionLineWordRight);
        TR_ASSERT(t, right->actionModifier.has_value());       // Shift: extends the selection

        auto tree = KeyMappingCache::Instance().GetOrLoad("workspace_keymap");
        TR_ASSERT(t, tree != nullptr);
        auto tab = tree->ActionFromKeyPress(arrow(Keyboard::kKeyCode_Tab, 0));
        TR_ASSERT(t, tab.has_value() && tab->uiAction == kUIAction::kUIActionCycleActiveViewNext);
    }
    KeyMapping::SetConfigSection(osSection);
    KeyMappingCache::Instance().Clear();
    return kTR_Pass;
}

// AltGr that typed a character is text, not an Alt shortcut (Windows, Swedish layout: AltGr+8 = '[')
DLL_EXPORT int test_keymapping_altgrtext(ITesting *t) {
    // Windows' AltGr: right Alt + left Ctrl
    TR_ASSERT(t, Keyboard::IsAltGrText(Keyboard::kMod_RightAlt | Keyboard::kMod_LeftCtrl, true));
    TR_ASSERT(t, Keyboard::IsAltGrText(Keyboard::kMod_RightAlt, true));
    TR_ASSERT(t, Keyboard::IsAltGrText(Keyboard::kMod_RightAlt | Keyboard::kMod_LeftShift, true));
    // No character: still a shortcut
    TR_ASSERT(t, !Keyboard::IsAltGrText(Keyboard::kMod_RightAlt | Keyboard::kMod_LeftCtrl, false));
    // The left Alt is UI navigation - always a shortcut
    TR_ASSERT(t, !Keyboard::IsAltGrText(Keyboard::kMod_LeftAlt, true));
    TR_ASSERT(t, !Keyboard::IsAltGrText(Keyboard::kMod_LeftAlt | Keyboard::kMod_RightAlt, true));
    TR_ASSERT(t, !Keyboard::IsAltGrText(Keyboard::kMod_RightAlt | Keyboard::kMod_LeftCommand, true));
    TR_ASSERT(t, !Keyboard::IsAltGrText(0, true));
    return kTR_Pass;
}

// A bare letter binding (the image view's 'w' pans) doesn't take Alt+that letter from an Alt binding (Alt+W, view height)
// that comes after it - bindings come in action-name order and a child's before its parent's. Alt with a character no
// binding asks Alt for (AltGr's '[' on Linux) still reaches the plain one.
DLL_EXPORT int test_keymapping_altexact(ITesting *t) {
    KeyMapping keyMapping;
    auto cfgNode = ConfigNode::FromString("{ actions: { ImageZoomIn: \"'w'\", UIDecreaseViewHeight: \"KeyCode_Alt + 'w'\", "
                                          "             StartSearch: \"'['\" } }");
    TR_ASSERT(t, cfgNode.has_value());
    TR_ASSERT(t, keyMapping.Initialize(cfgNode.value()));
    auto press = [](char32_t key, uint8_t modifiers) {
        KeyPress kp = {};
        kp.isKeyValid = true;
        kp.key = key;
        kp.modifiers = modifiers;
        return kp;
    };
    auto action = keyMapping.ActionFromKeyPress(press('w', 0));
    TR_ASSERT(t, action.has_value() && (action->action == kAction::kActionImageZoomIn));
    action = keyMapping.ActionFromKeyPress(press('w', Keyboard::kMod_LeftAlt));
    TR_ASSERT(t, action.has_value() && (action->uiAction == kUIAction::kUIActionDecreaseViewHeight));
    action = keyMapping.ActionFromKeyPress(press('[', Keyboard::kMod_RightAlt));
    TR_ASSERT(t, action.has_value() && (action->action == kAction::kActionStartSearch));
    return kTR_Pass;
}

// Cmd+W (macOS) / Ctrl+W (Linux) closes the active file in the editor and the views that inherit default_keymap; the
// terminal and the messages tab close their tab with their own binding first. On Linux the terminal gives Ctrl+W back
// ('Unbound') - it is the shell's delete-word - and Ctrl+Shift+W closes the tab.
DLL_EXPORT int test_keymapping_closefile(ITesting *t) {
    auto osSection = KeyMapping::ConfigSection();
    struct Section { const char *name; uint8_t functionModifier; };
    const Section sections[] = {{"macos", Keyboard::kMod_LeftCommand}, {"linux", Keyboard::kMod_LeftCtrl}};
    for (auto &section : sections) {
        KeyMapping::SetConfigSection(section.name);
        KeyMappingCache::Instance().Clear();
        auto w = LetterPress(U'w', section.functionModifier);
        for (auto name : {"default_keymap", "workspace_keymap", "imageview_keymap", "hexview_keymap"}) {
            auto keymap = KeyMappingCache::Instance().GetOrLoad(name);
            TR_ASSERT(t, keymap != nullptr);
            auto action = keymap->ActionFromKeyPress(w);
            if (!action.has_value() || (action->action != kAction::kActionCloseFile)) {
                fprintf(stderr, "%s %s: the close key isn't CloseFile\n", section.name, name);
                TR_ASSERT(t, false);
            }
        }
        auto terminal = KeyMappingCache::Instance().GetOrLoad("terminal_keymap");
        TR_ASSERT(t, terminal != nullptr);
        auto inTerminal = terminal->ActionFromKeyPress(w);
        bool isLinux = std::string(section.name) == "linux";
        if (isLinux) {
            TR_ASSERT(t, !inTerminal.has_value());
            auto shiftW = terminal->ActionFromKeyPress(LetterPress(U'w', Keyboard::kMod_LeftCtrl | Keyboard::kMod_LeftShift));
            TR_ASSERT(t, shiftW.has_value() && (shiftW->action == kAction::kActionCloseTerminal));
        } else {
            TR_ASSERT(t, inTerminal.has_value() && (inTerminal->action == kAction::kActionCloseTerminal));
        }
        // The open-files list keeps its own: the selected file
        auto openFiles = KeyMappingCache::Instance().GetOrLoad("openfiles_keymap");
        TR_ASSERT(t, openFiles != nullptr);
        auto inList = openFiles->ActionFromKeyPress(w);
        TR_ASSERT(t, inList.has_value() && (inList->action == kAction::kActionCloseFile));
    }
    KeyMapping::SetConfigSection(osSection);
    KeyMappingCache::Instance().Clear();
    return kTR_Pass;
}
