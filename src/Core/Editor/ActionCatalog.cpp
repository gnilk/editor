//
// ActionCatalog - see ActionCatalog.h
//
#include <algorithm>
#include <cctype>
#include <set>

#include "Core/UnicodeHelper.h"
#include "ActionCatalog.h"

using namespace gedit;

namespace {
    // The key or click behind them is the point - run by name they would do nothing, or the wrong thing
    const std::set<std::string> kNotRunnable = {
            "SwitchToBuffer",           // the digit pressed is the tab
            "Unbound",                  // a key given back to the view
            "OpenPlaceAtClick",         // the place under the pointer
            "ShellCompletion",          // Tab to the shell
            "CloseModal",               // a modal's own
            "LeaveCommandMode",         // quick mode's own
            "ShowAllActions",           // this list
    };

    std::vector<std::string> &RecentNames() {
        static std::vector<std::string> recent;
        return recent;
    }

    std::string Lower(std::string text) {
        std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) {
            return (char)std::tolower(c);
        });
        return text;
    }

    std::vector<std::string> Words(const std::string &text) {
        std::vector<std::string> words;
        std::string word;
        for (auto c : text) {
            if (std::isspace((unsigned char)c)) {
                if (!word.empty()) {
                    words.push_back(word);
                }
                word.clear();
                continue;
            }
            word.push_back(c);
        }
        if (!word.empty()) {
            words.push_back(word);
        }
        return words;
    }

    size_t EditDistance(const std::string &a, const std::string &b) {
        std::vector<size_t> row(b.size() + 1);
        for (size_t j = 0; j <= b.size(); j++) {
            row[j] = j;
        }
        for (size_t i = 1; i <= a.size(); i++) {
            size_t diagonal = row[0];
            row[0] = i;
            for (size_t j = 1; j <= b.size(); j++) {
                size_t above = row[j];
                row[j] = std::min({row[j] + 1, row[j - 1] + 1, diagonal + ((a[i - 1] == b[j - 1]) ? 0 : 1)});
                diagonal = above;
            }
        }
        return row[b.size()];
    }

    std::vector<std::string> RunnableNames() {
        std::vector<std::string> names;
        for (auto &name : KeyMapping::ActionNames()) {
            if (ActionCatalog::IsRunnable(name)) {
                names.push_back(name);
            }
        }
        return names;
    }
}

int ActionCatalog::Group(const Entry &entry) {
    if (entry.isViewOwn) {
        return 0;
    }
    return entry.keys.empty() ? 2 : 1;
}

std::vector<ActionCatalog::Entry> ActionCatalog::Entries(const KeyMapping::Ref &keymap) {
    std::vector<Entry> entries;
    for (auto &name : RunnableNames()) {
        auto action = KeyMapping::ActionByName(name);
        if (!action.has_value()) {
            continue;
        }
        Entry entry;
        entry.name = name;
        entry.label = LabelOf(name);
        entry.action = *action;
        if (keymap != nullptr) {
            entry.keys = keymap->KeyTexts(name);
            entry.isViewOwn = keymap->IsOwnBinding(name);
        }
        entries.push_back(std::move(entry));
    }
    std::stable_sort(entries.begin(), entries.end(), [](const Entry &a, const Entry &b) {
        if (Group(a) != Group(b)) {
            return Group(a) < Group(b);
        }
        return a.label < b.label;
    });
    return entries;
}

std::optional<ActionCatalog::Entry> ActionCatalog::Find(const std::string &name) {
    auto names = RunnableNames();
    auto it = std::find(names.begin(), names.end(), name);
    if (it == names.end()) {
        auto lower = Lower(name);
        it = std::find_if(names.begin(), names.end(), [&lower](const std::string &candidate) {
            return Lower(candidate) == lower;
        });
    }
    if (it == names.end()) {
        return {};
    }
    auto action = KeyMapping::ActionByName(*it);
    if (!action.has_value()) {
        return {};
    }
    return Entry{*it, LabelOf(*it), {}, *action};
}

std::string ActionCatalog::Nearest(const std::string &name) {
    auto lower = Lower(name);
    if (lower.empty()) {
        return {};
    }
    std::string best;
    size_t bestDistance = SIZE_MAX;
    for (auto &candidate : RunnableNames()) {
        auto lowerCandidate = Lower(candidate);
        // A part of the name ('base' for GotoBase) beats any number of edits
        if (lowerCandidate.find(lower) != std::string::npos) {
            return candidate;
        }
        auto distance = EditDistance(lower, lowerCandidate);
        if (distance < bestDistance) {
            bestDistance = distance;
            best = candidate;
        }
    }
    // Further than half the name away is a guess, not a typo
    return (bestDistance <= std::max<size_t>(2, lower.size() / 2)) ? best : std::string();
}

std::u32string ActionCatalog::LabelOf(const std::string &name) {
    // Words at a lower -> upper change, and before the last capital of a run followed by a small letter ('UIView')
    std::vector<std::string> words;
    std::string word;
    for (size_t i = 0; i < name.size(); i++) {
        auto c = name[i];
        bool isUpper = std::isupper((unsigned char)c);
        bool isBreak = false;
        if ((i > 0) && isUpper) {
            auto before = name[i - 1];
            bool isAfterSmall = std::islower((unsigned char)before) || std::isdigit((unsigned char)before);
            bool isRunEnd = std::isupper((unsigned char)before) && (i + 1 < name.size()) && std::islower((unsigned char)name[i + 1]);
            isBreak = isAfterSmall || isRunEnd;
        }
        if (isBreak && !word.empty()) {
            words.push_back(word);
            word.clear();
        }
        word.push_back(c);
    }
    if (!word.empty()) {
        words.push_back(word);
    }
    if (!words.empty() && (words.front() == "UI")) {
        words.erase(words.begin());
    }
    std::string text;
    for (auto &each : words) {
        if (!text.empty()) {
            text += ' ';
        }
        text += each;
    }
    text = Lower(text);
    if (!text.empty()) {
        text[0] = (char)std::toupper((unsigned char)text[0]);
    }
    return UnicodeHelper::utf8to32(text);
}

bool ActionCatalog::IsRunnable(const std::string &name) {
    return !kNotRunnable.contains(name) && KeyMapping::ActionByName(name).has_value();
}

std::vector<size_t> ActionCatalog::Filter(const std::vector<Entry> &entries, const std::u32string &query) {
    auto words = Words(Lower(UnicodeHelper::utf32to8(query)));
    auto &recent = RecentNames();
    // Lower rank first; ties in the list's order
    std::vector<std::pair<int, size_t>> ranked;
    for (size_t idx = 0; idx < entries.size(); idx++) {
        auto &entry = entries[idx];
        auto label = Lower(UnicodeHelper::utf32to8(entry.label));
        auto name = Lower(entry.name);
        std::string haystack = label + " " + name;
        for (auto &key : entry.keys) {
            haystack += " " + Lower(key);
        }
        bool isMatch = std::all_of(words.begin(), words.end(), [&haystack](const std::string &word) {
            return haystack.find(word) != std::string::npos;
        });
        if (!isMatch) {
            continue;
        }
        auto itRecent = std::find(recent.begin(), recent.end(), entry.name);
        int recentRank = (itRecent != recent.end()) ? (int)(itRecent - recent.begin()) : -1;
        int rank = 3000;
        if (!words.empty() && (words.size() == 1) && (name == words.front())) {
            rank = 0;
        } else if (!words.empty() && (label.rfind(words.front(), 0) == 0)) {
            rank = 1000 + ((recentRank >= 0) ? recentRank : (int)kMaxRecent);
        } else if (recentRank >= 0) {
            rank = 2000 + recentRank;
        }
        // The view's own, then the ones with a key, then by name only - but an exact name first
        if (rank > 0) {
            rank += 10000 * Group(entry);
        }
        ranked.emplace_back(rank, idx);
    }
    std::stable_sort(ranked.begin(), ranked.end(), [](const std::pair<int, size_t> &a, const std::pair<int, size_t> &b) {
        return a.first < b.first;
    });
    std::vector<size_t> result;
    for (auto &[rank, idx] : ranked) {
        result.push_back(idx);
    }
    return result;
}

void ActionCatalog::NoteUsed(const std::string &name) {
    auto &recent = RecentNames();
    recent.erase(std::remove(recent.begin(), recent.end(), name), recent.end());
    recent.insert(recent.begin(), name);
    if (recent.size() > kMaxRecent) {
        recent.resize(kMaxRecent);
    }
}

const std::vector<std::string> &ActionCatalog::Recent() {
    return RecentNames();
}

void ActionCatalog::ClearRecent() {
    RecentNames().clear();
}
