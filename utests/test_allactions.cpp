//
// All Actions (hitlist #111): the catalog of runnable actions - names, labels, the keys of the target view's keymap -
// its filter, the actions used last, the nearest name to a typo; the caret actions refusing when no text view is in
// front; the global handler saying whether it took an action.
//
#include <testinterface.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <set>
#include <string>
#include <vector>

#include "Core/ActionHelper.h"
#include "Core/Editor.h"
#include "Core/Editor/ActionCatalog.h"
#include "Core/KeyMapping.h"
#include "Core/KeyMappingCache.h"
#include "Core/UnicodeHelper.h"

using namespace gedit;
namespace fs = std::filesystem;

extern "C" {
    DLL_EXPORT int test_allactions(ITesting *t);
    DLL_EXPORT int test_allactions_names(ITesting *t);
    DLL_EXPORT int test_allactions_labels(ITesting *t);
    DLL_EXPORT int test_allactions_keys(ITesting *t);
    DLL_EXPORT int test_allactions_keys_ofview(ITesting *t);
    DLL_EXPORT int test_allactions_keys_notmodal(ITesting *t);
    DLL_EXPORT int test_allactions_viewown(ITesting *t);
    DLL_EXPORT int test_allactions_bound_first(ITesting *t);
    DLL_EXPORT int test_allactions_filter(ITesting *t);
    DLL_EXPORT int test_allactions_recent(ITesting *t);
    DLL_EXPORT int test_allactions_nearest(ITesting *t);
    DLL_EXPORT int test_allactions_byname(ITesting *t);
    DLL_EXPORT int test_allactions_caret_needs_text(ITesting *t);
    DLL_EXPORT int test_allactions_global_taken(ITesting *t);
}

namespace {
    const ActionCatalog::Entry *FindEntry(const std::vector<ActionCatalog::Entry> &entries, const std::string &name) {
        for (auto &entry : entries) {
            if (entry.name == name) {
                return &entry;
            }
        }
        return nullptr;
    }

    std::vector<std::string> Names(const std::vector<ActionCatalog::Entry> &entries, const std::vector<size_t> &rows) {
        std::vector<std::string> names;
        for (auto idx : rows) {
            names.push_back(entries[idx].name);
        }
        return names;
    }

    bool Contains(const std::vector<std::string> &names, const std::string &name) {
        return std::find(names.begin(), names.end(), name) != names.end();
    }

    std::string CopyPasteKey() {
#ifdef GEDIT_MACOS
        return "Cmd";
#else
        return "Ctrl";
#endif
    }

    void ClearPreCase(ITesting *) {
        ActionCatalog::ClearRecent();
    }
}

DLL_EXPORT int test_allactions(ITesting *t) {
    t->SetPreCaseCallback(ClearPreCase);
    return kTR_Pass;
}

// Every action a keymap can name is listed once, unless it means nothing without its key or click
DLL_EXPORT int test_allactions_names(ITesting *t) {
    auto names = KeyMapping::ActionNames();
    TR_ASSERT(t, names.size() > 60);
    for (auto &name : names) {
        TR_ASSERT(t, KeyMapping::ActionByName(name).has_value());
    }
    TR_ASSERT(t, !KeyMapping::ActionByName("NoSuchAction").has_value());
    auto entries = ActionCatalog::Entries(nullptr);
    std::set<std::string> listed;
    for (auto &entry : entries) {
        TR_ASSERT(t, listed.insert(entry.name).second);
        TR_ASSERT(t, entry.keys.empty());       // no keymap: no keys
    }
    for (auto &name : names) {
        TR_ASSERT(t, listed.contains(name) == ActionCatalog::IsRunnable(name));
    }
    TR_ASSERT(t, !listed.contains("SwitchToBuffer"));
    TR_ASSERT(t, !listed.contains("OpenPlaceAtClick"));
    TR_ASSERT(t, !listed.contains("ShowAllActions"));
    TR_ASSERT(t, listed.contains("GotoBase"));
    TR_ASSERT(t, listed.contains("NavigatePageUp"));       // a toolkit action too
    // A toolkit action comes back as one, an editor action as one
    TR_ASSERT(t, FindEntry(entries, "NavigatePageUp")->action.uiAction == kUIAction::kUIActionPageUp);
    TR_ASSERT(t, FindEntry(entries, "GotoBase")->action.action == kAction::kActionGotoBase);
    return kTR_Pass;
}

DLL_EXPORT int test_allactions_labels(ITesting *t) {
    TR_ASSERT(t, ActionCatalog::LabelOf("GotoBase") == U"Goto base");
    TR_ASSERT(t, ActionCatalog::LabelOf("UIViewModeHex") == U"View mode hex");
    TR_ASSERT(t, ActionCatalog::LabelOf("UIIncreaseViewWidth") == U"Increase view width");
    TR_ASSERT(t, ActionCatalog::LabelOf("ShowAllActions") == U"Show all actions");
    TR_ASSERT(t, ActionCatalog::LabelOf("Undo") == U"Undo");
    return kTR_Pass;
}

// The shipped keymap: every key an action has, each once
DLL_EXPORT int test_allactions_keys(ITesting *t) {
    auto keymap = KeyMappingCache::Instance().GetOrLoad("default_keymap");
    TR_ASSERT(t, keymap != nullptr);
    auto shortcut = keymap->KeyTexts("ShowAllActions");
    TR_ASSERT(t, shortcut.size() == 1);
    TR_ASSERT(t, shortcut.front() == CopyPasteKey() + "+Shift+A");
    auto entries = ActionCatalog::Entries(keymap);
    auto pageUp = FindEntry(entries, "NavigatePageUp");
    TR_ASSERT(t, (pageUp != nullptr) && !pageUp->keys.empty());
    std::set<std::string> unique(pageUp->keys.begin(), pageUp->keys.end());
    TR_ASSERT(t, unique.size() == pageUp->keys.size());
    TR_ASSERT(t, keymap->KeyTexts("NoSuchAction").empty());
    return kTR_Pass;
}

// The keys are the target view's: the graph's own keys show in the graph view's keymap, not in the text view's
DLL_EXPORT int test_allactions_keys_ofview(ITesting *t) {
    auto text = ActionCatalog::Entries(KeyMappingCache::Instance().GetOrLoad("default_keymap"));
    auto graph = ActionCatalog::Entries(KeyMappingCache::Instance().GetOrLoad("graphview_keymap"));
    TR_ASSERT(t, FindEntry(text, "GraphFocus")->keys.empty());
    TR_ASSERT(t, !FindEntry(graph, "GraphFocus")->keys.empty());
    // What the graph view inherits shows there too
    TR_ASSERT(t, !FindEntry(graph, "ShowOpenFiles")->keys.empty());
    return kTR_Pass;
}

// The view's own actions - bound in its keymap or one it inherits short of the base (default_keymap) - first, so a
// special view's keys are what the list opens on (2026-12-31, the user: "I can hardly remember how to navigate them").
// The text view's keymap is the base: nothing is its own, the list as before
DLL_EXPORT int test_allactions_viewown(ITesting *t) {
    auto graph = ActionCatalog::Entries(KeyMappingCache::Instance().GetOrLoad("graphview_keymap"));
    TR_ASSERT(t, FindEntry(graph, "GraphCommitAlone")->isViewOwn);
    TR_ASSERT(t, FindEntry(graph, "GraphFocus")->isViewOwn);
    // The image view's, which the graph view inherits - the zoom keys are its own too
    TR_ASSERT(t, FindEntry(graph, "ImageZoomIn")->isViewOwn);
    // The base's, though shown with their keys
    TR_ASSERT(t, !FindEntry(graph, "ShowOpenFiles")->isViewOwn && !FindEntry(graph, "ShowOpenFiles")->keys.empty());
    TR_ASSERT(t, !FindEntry(graph, "GotoBase")->isViewOwn);
    // First in the list, and in the empty query's order
    auto firstOther = std::find_if(graph.begin(), graph.end(), [](const ActionCatalog::Entry &entry) { return !entry.isViewOwn; });
    TR_ASSERT(t, std::none_of(firstOther, graph.end(), [](const ActionCatalog::Entry &entry) { return entry.isViewOwn; }));
    auto rows = ActionCatalog::Filter(graph, U"");
    TR_ASSERT(t, !rows.empty() && graph[rows.front()].isViewOwn);
    // A query still filters - the view's own matches first
    auto commit = Names(graph, ActionCatalog::Filter(graph, U"commit"));
    TR_ASSERT(t, !commit.empty() && FindEntry(graph, commit.front())->isViewOwn);

    auto text = ActionCatalog::Entries(KeyMappingCache::Instance().GetOrLoad("default_keymap"));
    TR_ASSERT(t, std::none_of(text.begin(), text.end(), [](const ActionCatalog::Entry &entry) { return entry.isViewOwn; }));
    return kTR_Pass;
}

// The actions with a key in the view before the ones run by name only - in the text view, whose keymap is the base,
// the keys that work there are what the list opens on (2026-12-31, the user)
DLL_EXPORT int test_allactions_bound_first(ITesting *t) {
    auto text = ActionCatalog::Entries(KeyMappingCache::Instance().GetOrLoad("default_keymap"));
    auto firstUnbound = std::find_if(text.begin(), text.end(), [](const ActionCatalog::Entry &entry) { return entry.keys.empty(); });
    TR_ASSERT(t, firstUnbound != text.begin() && firstUnbound != text.end());
    TR_ASSERT(t, std::all_of(firstUnbound, text.end(), [](const ActionCatalog::Entry &entry) { return entry.keys.empty(); }));
    auto rows = ActionCatalog::Filter(text, U"");
    TR_ASSERT(t, !text[rows.front()].keys.empty() && text[rows.back()].keys.empty());
    // A filtered list too: 'goto' - one with a key first
    auto names = Names(text, ActionCatalog::Filter(text, U"goto"));
    TR_ASSERT(t, !names.empty() && !FindEntry(text, names.front())->keys.empty());
    // In the graph view: its own, then the base's with a key, then the rest
    auto graph = ActionCatalog::Entries(KeyMappingCache::Instance().GetOrLoad("graphview_keymap"));
    for (size_t i = 1; i < graph.size(); i++) {
        TR_ASSERT(t, ActionCatalog::Group(graph[i - 1]) <= ActionCatalog::Group(graph[i]));
    }
    return kTR_Pass;
}

// While a modal is up (the list itself), the keys shown are still the view's behind it - never the modal's
DLL_EXPORT int test_allactions_keys_notmodal(ITesting *t) {
    auto &editor = Editor::Instance();
    editor.SetModalActive(true, "modal_keymap");
    auto keymap = ActionHelper::KeymapOfTopView("");
    editor.SetModalActive(false, "");
    TR_ASSERT(t, keymap != nullptr);
    auto modal = KeyMappingCache::Instance().GetOrLoad("modal_keymap");
    TR_ASSERT(t, keymap != modal);
    TR_ASSERT(t, !keymap->KeyTexts("ShowOpenFiles").empty());
    return kTR_Pass;
}

DLL_EXPORT int test_allactions_filter(ITesting *t) {
    auto entries = ActionCatalog::Entries(KeyMappingCache::Instance().GetOrLoad("default_keymap"));
    // Empty: all
    TR_ASSERT(t, ActionCatalog::Filter(entries, U"").size() == entries.size());
    // Words in any order, any case
    auto names = Names(entries, ActionCatalog::Filter(entries, U"BASE goto"));
    TR_ASSERT(t, Contains(names, "GotoBase"));
    for (auto &name : names) {
        auto label = UnicodeHelper::utf32to8(ActionCatalog::LabelOf(name));
        std::transform(label.begin(), label.end(), label.begin(), ::tolower);
        auto lower = name;
        std::transform(lower.begin(), lower.end(), lower.begin(), ::tolower);
        TR_ASSERT(t, (label + lower).find("base") != std::string::npos);
    }
    // By the key: the open files' shortcut finds it
    names = Names(entries, ActionCatalog::Filter(entries, UnicodeHelper::utf8to32(CopyPasteKey() + "+e")));
    TR_ASSERT(t, Contains(names, "ShowOpenFiles"));
    // The name as written, first
    names = Names(entries, ActionCatalog::Filter(entries, U"gotobase"));
    TR_ASSERT(t, !names.empty() && (names.front() == "GotoBase"));
    // A label starting with the word before one that only has it inside
    names = Names(entries, ActionCatalog::Filter(entries, U"view mode"));
    TR_ASSERT(t, !names.empty() && (names.front().find("ViewMode") != std::string::npos));
    TR_ASSERT(t, ActionCatalog::Filter(entries, U"nothing matches this").empty());
    return kTR_Pass;
}

// The ones used last come first - in an empty list, and among those that match
DLL_EXPORT int test_allactions_recent(ITesting *t) {
    auto entries = ActionCatalog::Entries(nullptr);
    ActionCatalog::NoteUsed("Undo");
    ActionCatalog::NoteUsed("GotoBase");
    auto names = Names(entries, ActionCatalog::Filter(entries, U""));
    TR_ASSERT(t, names.size() == entries.size());
    TR_ASSERT(t, (names[0] == "GotoBase") && (names[1] == "Undo"));
    // Used again: to the front, once
    ActionCatalog::NoteUsed("Undo");
    TR_ASSERT(t, ActionCatalog::Recent().size() == 2);
    TR_ASSERT(t, ActionCatalog::Recent().front() == "Undo");
    names = Names(entries, ActionCatalog::Filter(entries, U"goto"));
    TR_ASSERT(t, names.front() == "GotoBase");
    for (int i = 0; i < 20; i++) {
        ActionCatalog::NoteUsed("Action" + std::to_string(i));
    }
    TR_ASSERT(t, ActionCatalog::Recent().size() == ActionCatalog::kMaxRecent);
    return kTR_Pass;
}

DLL_EXPORT int test_allactions_nearest(ITesting *t) {
    TR_ASSERT(t, ActionCatalog::Nearest("GotoBsae") == "GotoBase");
    TR_ASSERT(t, ActionCatalog::Nearest("gotobas") == "GotoBase");
    TR_ASSERT(t, ActionCatalog::Nearest("xyzzyplugh-nothing") == "");
    TR_ASSERT(t, ActionCatalog::Nearest("") == "");
    // Never one that can't be run
    TR_ASSERT(t, ActionCatalog::Nearest("SwitchToBuffer") != "SwitchToBuffer");
    return kTR_Pass;
}

// '.ea <name>': as written or in any case; an unknown one names the nearest
DLL_EXPORT int test_allactions_byname(ITesting *t) {
    TR_ASSERT(t, ActionCatalog::Find("GotoBase").has_value());
    TR_ASSERT(t, ActionCatalog::Find("gotobase").has_value());
    TR_ASSERT(t, ActionCatalog::Find("gotobase")->name == "GotoBase");
    TR_ASSERT(t, !ActionCatalog::Find("SwitchToBuffer").has_value());
    auto lines = ActionHelper::RunActionByName("GotoBsae");
    TR_ASSERT(t, lines.size() == 1);
    TR_ASSERT(t, lines.front().find("did you mean 'GotoBase'") != std::string::npos);
    lines = ActionHelper::RunActionByName("xyzzyplugh-nothing");
    TR_ASSERT(t, (lines.size() == 1) && (lines.front().find("No action") == 0));
    return kTR_Pass;
}

// A caret action with a drawing in front says so, and doesn't read the drawing's hidden text caret
DLL_EXPORT int test_allactions_caret_needs_text(ITesting *t) {
    auto root = fs::canonical(fs::temp_directory_path()) / "goatedit_allactions";
    fs::create_directories(root);
    auto path = root / "caret.svg";
    {
        std::ofstream out(path, std::ios::binary);
        out << "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 10 10\"/>\n";
    }
    auto &editor = Editor::Instance();
    auto node = editor.GetWorkspace()->NewDocumentWithFileRef(path);
    TR_ASSERT(t, (node != nullptr) && node->LoadData());
    auto document = node->GetDocument();
    auto previous = editor.GetActiveDocument();
    editor.GetWorkspace()->AddOpenDocument(document);
    editor.SetActiveDocument(document);
    TR_ASSERT(t, editor.GetActiveDocument() == document);
    document->SetViewMode(DocumentViewMode::kGraph);
    TR_ASSERT(t, ActionHelper::TextCaretDocument(U"Go to base") == nullptr);
    TR_ASSERT(t, editor.GetStatusMessage().find(U"Go to base needs the text view - the graph view") == 0);
    ActionHelper::GoToRelatedAtCursor(GoToResolver::kRelated::kImplementation);
    TR_ASSERT(t, editor.GetStatusMessage().find(U"Go to implementation needs the text view") == 0);
    // Shown as text, the caret is there to read
    document->SetViewMode(DocumentViewMode::kText);
    TR_ASSERT(t, ActionHelper::TextCaretDocument(U"Go to base") == document);
    editor.GetWorkspace()->RemoveOpenDocument(document);
    if (previous != nullptr) {
        editor.SetActiveDocument(previous);
    }
    return kTR_Pass;
}

// The global handler says whether it took an action - '.ea' tells 'does nothing here' from done
DLL_EXPORT int test_allactions_global_taken(ITesting *t) {
    auto &editor = Editor::Instance();
    EditorAction none;
    TR_ASSERT(t, !editor.HandleGlobalAction(none));
    // A view's own action isn't the editor's
    TR_ASSERT(t, !editor.HandleGlobalAction(*KeyMapping::ActionByName("GraphFocus")));
    TR_ASSERT(t, !editor.HandleGlobalAction(*KeyMapping::ActionByName("ImageZoomIn")));
    return kTR_Pass;
}
