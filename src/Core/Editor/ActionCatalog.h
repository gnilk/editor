//
// Every action a person can run by name (hitlist #111, All Actions): its name as the keymaps write it ('GotoBase'), a
// label to read ('Goto base', as docs/keys.md writes it) and the keys a keymap binds it to - the keymap of the view the
// action is for, so the keys shown are the ones that work there. Plain data over KeyMapping's tables: the list, a filter
// over it, the actions used last, the nearest name to a typo. Running one is ActionHelper's.
//
// Left out: actions that only mean something with the key or click behind them (SwitchToBuffer takes its digit from
// the press, OpenPlaceAtClick the place under the pointer), what a modal or quick mode takes, and All Actions itself.
//
#ifndef GOATEDIT_ACTIONCATALOG_H
#define GOATEDIT_ACTIONCATALOG_H

#include <optional>
#include <string>
#include <vector>

#include "Core/EditorAction.h"
#include "Core/KeyMapping.h"

namespace gedit {
    class ActionCatalog {
    public:
        struct Entry {
            std::string name;
            std::u32string label;
            std::vector<std::string> keys;      // empty: not bound in that keymap
            EditorAction action;
            bool isViewOwn = false;             // the view's own (KeyMapping::IsOwnBinding) - listed first
        };

        static constexpr size_t kMaxRecent = 10;
    public:
        // Every runnable action with the keys 'keymap' binds (none: no keys shown) - the view's own first, then the ones
        // with a key there, then the ones run by name only (Group); each part by label
        static std::vector<Entry> Entries(const KeyMapping::Ref &keymap);
        // A runnable action by its name - as written, else ignoring case ('gotobase')
        static std::optional<Entry> Find(const std::string &name);
        // The runnable name closest to 'name' (a prefix or a part of it first, then the fewest edits); empty: none near
        static std::string Nearest(const std::string &name);
        // 'GotoBase' -> 'Goto base', 'UIViewModeHex' -> 'View mode hex'
        static std::u32string LabelOf(const std::string &name);
        static bool IsRunnable(const std::string &name);
        // Where an entry is listed: 0 the view's own, 1 another with a key in that view, 2 run by name only
        static int Group(const Entry &entry);

        // The entries that match 'query', best first: every word of it (any order, any case) in the label, the name or
        // a key. An exact name first, then by Group (the view's own, with a key, by name only), each: labels starting
        // with the first word, then the ones used last, the rest in the list's order. An empty query: the ones used last
        // in each group, then the rest of it.
        static std::vector<size_t> Filter(const std::vector<Entry> &entries, const std::u32string &query);

        // The actions run from the list or by name, last first - for this run of the editor
        static void NoteUsed(const std::string &name);
        static const std::vector<std::string> &Recent();
        static void ClearRecent();
    };
}

#endif //GOATEDIT_ACTIONCATALOG_H
