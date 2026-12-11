#pragma once

#include <vector>
#include <string>
#include <map>
#include <unordered_map>
#include <stack>
#include <memory>
#include <functional>
#include "Core/StrUtil.h"
#include "Core/Line.h"
#include "Core/Language/LangToken.h"
#include "Core/Language/NumberMatcherBase.h"
#include <string.h>
//
// General purpose stateful stack based language parser/tokenizer.
// The aim was to be fast on regular files (less than 1000 loc per file/unit).
// Can probably be driven straight from JSON/YAML or something..
//
namespace gedit {

#ifndef GEDIT_MAX_LANG_TOKEN_LENGTH
// define the maximum length of a single token
#define GEDIT_MAX_LANG_TOKEN_LENGTH 256
#endif

    // Consider placing this in a namespace instead of using internal classes...
    class LangLineTokenizer {
    public:
        static const int RootStateDepth = 1;

    public:
        enum class kAction {
            kNone,          // No action - this is used by EOL states..
            kPushState,
            kPopState,
            // Push at END of line, and only if no other token follows on the line (a comment may). For a
            // header that opens a multi-line construct only when it ends the line - YAML's 'key: |'.
            kPushStateAtEOL,
        };

        struct Action {
            kAction action;             // push/pop
            std::string stateName;      // Internal
        };

        // Consider: Ability to set user supplied matching function...
        struct IdentifierList {
            using Ref = std::shared_ptr<IdentifierList>;
            static IdentifierList::Ref Create(kLanguageTokenClass tokenClass, const std::u32string &strTokens) {
                auto instance = std::make_shared<IdentifierList>();

                instance->isWholeWord = false;
                instance->classification = tokenClass;
                strutil::splitToStringList(instance->tokens, strTokens);

                return instance;
            }

            static IdentifierList::Ref Create(kLanguageTokenClass tokenClass, bool wholeWord, const std::u32string &strTokens) {
                auto instance = std::make_shared<IdentifierList>();

                instance->isWholeWord = wholeWord;
                instance->classification = tokenClass;
                strutil::splitToStringList(instance->tokens, strTokens);

                return instance;
            }


            __inline bool IsPartialMatch(const std::u32string_view &input, int &outSzToken) {
                for (auto &s: tokens) {
                    if (!input.compare(0,s.size(), s)) {
                        outSzToken = static_cast<int>(s.size());
                        return true;
                    }
                }
                return false;
            }
            __inline bool IsFullMatch(const std::u32string_view &input, int &outSzToken) {
                if (isCaseInsensitive) {
                    return IsFoldedFullMatch(input, outSzToken);
                }
                for (auto &s: tokens) {
                    if (input  == s) {
                        outSzToken = static_cast<int>(s.size());
                        return true;
                    }
                }
                return false;
            }

            // A whole-word list that ignores ASCII case (CMake's commands: 'add_executable' = 'ADD_EXECUTABLE').
            // The tokens are kept folded; a word is folded as it is compared, without a copy.
            void SetCaseInsensitive() {
                isCaseInsensitive = true;
                for (auto &token : tokens) {
                    for (auto &ch : token) {
                        ch = FoldAscii(ch);
                    }
                }
            }

            static char32_t FoldAscii(char32_t ch) {
                return ((ch >= U'A') && (ch <= U'Z')) ? (ch - U'A' + U'a') : ch;
            }

            bool IsFoldedFullMatch(const std::u32string_view &input, int &outSzToken) const {
                for (auto &s: tokens) {
                    if (input.size() != s.size()) {
                        continue;
                    }
                    size_t idx = 0;
                    while ((idx < s.size()) && (FoldAscii(input[idx]) == s[idx])) {
                        idx++;
                    }
                    if (idx == s.size()) {
                        outSzToken = static_cast<int>(s.size());
                        return true;
                    }
                }
                return false;
            }

            // A prefix list: a token takes the name glued to it ('@' + 'app.route' - a Python decorator). A name is
            // letters, digits, '_' (any non-ASCII character too) and a '.' between two of them. Without a name the
            // prefix doesn't match - '@' alone is left to the other lists ('a @ b').
            size_t PrefixMatchSize(const std::u32string_view &input) const {
                int szPrefix = 0;
                for (auto &s: tokens) {
                    if (!input.compare(0, s.size(), s)) {
                        szPrefix = static_cast<int>(s.size());
                        break;
                    }
                }
                if (szPrefix == 0) {
                    return 0;
                }
                size_t end = (size_t)szPrefix;
                while (end < input.size()) {
                    if (IsNameChar(input[end])) {
                        end++;
                    } else if ((input[end] == U'.') && (end > (size_t)szPrefix) && ((end + 1) < input.size()) && IsNameChar(input[end + 1])) {
                        end++;
                    } else {
                        break;
                    }
                }
                return (end > (size_t)szPrefix) ? end : 0;
            }

            static bool IsNameChar(char32_t ch) {
                return ((ch >= U'a') && (ch <= U'z')) || ((ch >= U'A') && (ch <= U'Z')) || ((ch >= U'0') && (ch <= U'9')) ||
                       (ch == U'_') || (ch >= 0x80);
            }

            bool isWholeWord = false;
            bool isCaseInsensitive = false;
            bool isPrefix = false;
            kLanguageTokenClass classification;
            std::vector<std::u32string> tokens;

        };

        // TO-DO: Quite a large internal class - consider putting it somewhere else??
        // Some notes about when and where to use certain functions.
        //
        // use the Tokenizer class to create a state by calling 'GetOrAddState'
        //
        // Define state behaviour through these functions.
        //   'SetIdentifiers' - Set a list of space-delimited token that should be classified accordingly
        //   'SetAction' - Define an action (Push/Pop of state) when a certain token is matched
        //   'SetEOLAction' - Set special action for when EOL is found
        //   'SetRegularTokenClass' - Define what classification a regular token should have, used when inside a comment or string - we don't want to recognize keywords - instead classify with this
        //   'SetPostFixIdentifiers' - Define a set of tokens that can occur at the end, like myVariable++ or just 'myVariable;' Generally they are the same as operators - but I've opted to keep them separate..
        //
        // A state can have multiple lists of 'Identifiers' and 'Actions' but only one of 'EOLAction', 'RegularTokenClass' and 'PostFixIdentifiers'.
        //
        struct State {
            // Reference
            using Ref = std::shared_ptr<State>;

            static State::Ref Factory() {
                return std::make_shared<State>();
            }

            // LangToken class if we don't find any kind of mapping...
            // i.e. normal text
            kLanguageTokenClass regularTokenClass = kLanguageTokenClass::kRegular;

            std::string name;
            std::map<kLanguageTokenClass, IdentifierList::Ref> identifiers;

            // This list is a list of all allowed postfix tokens
            // Used to abort regular value, like variable names and such (i.e. not language components)
            IdentifierList::Ref postfixIdentifiers = nullptr;

            // Optional per-state number matcher - consulted in GetNextToken before identifier matching.
            // null means this state does not classify numbers (e.g. inside strings/comments).
            NumberMatcherBase::Ref numberMatcher = nullptr;

            // Actions that should happen on specific tokens in this state
            std::unordered_map<std::u32string, Action> actions;
            Action eolAction = {.action = kAction::kNone, .stateName = ""};
            // What the first regular word in this state does - a name, not on any list ('func (r *T) Name(': the
            // word after the receiver). kPopState pops; kPushState switches to the named state (pop, then push).
            // The word takes this state's regular class. kNone: regular words don't move the state.
            Action afterNameAction = {.action = kAction::kNone, .stateName = ""};

            // An indent-scoped state ends at the start of the first non-blank line indented no deeper than
            // the line that pushed it (YAML block scalars). Blank lines never end it.
            bool isIndentScoped = false;

            void SetIndentScoped(bool newIsIndentScoped) {
                isIndentScoped = newIsIndentScoped;
            }

            void SetRegularTokenClass(kLanguageTokenClass newRegularClass) {
                regularTokenClass = newRegularClass;
            }

            //
            // Actions are stack related...  currently only push/pop implemented...
            //
            const Action &GetOrAddAction(const std::u32string &token, kAction action, const char *nextState = nullptr) {
                if (actions.find(token) == actions.end()) {
                    if (((action == kAction::kPushState) || (action == kAction::kPushStateAtEOL)) && (nextState == nullptr)) {
                        fprintf(stderr, "ERR: PushState can't push nullptr as state name\n");
                        exit(1);
                    }
                    actions[token] = {.action = action, .stateName = (nextState == nullptr) ? "" : nextState};
                }
                return actions[token];
            }

            const Action *GetAction(const std::u32string &token) {
                if (actions.find(token) == actions.end()) {
                    return nullptr;
                }
                return &actions[token];
            }

            bool HasActionForToken(const std::u32string &token) {
                if (actions.find(token) == actions.end()) {
                    return false;
                }
                return true;
            }

            // Set action for what happens at end-of-line in this state
            // like, when you have line-comments the state should be popped at the end of line...
            void SetEOLAction(kAction action, const char *nextState = nullptr) {
                eolAction.action = action;
                if (nextState != nullptr) {
                    eolAction.stateName = nextState;
                }
            }

            // See 'afterNameAction'
            void SetAfterNameAction(kAction action, const char *nextState = nullptr) {
                afterNameAction.action = action;
                afterNameAction.stateName = (nextState == nullptr) ? "" : nextState;
            }

            //
            // Post fix identifiers are identifiers that should break regular text parsing.
            // Normally this is your regular 'operators' but in case of comments you might want to
            // set something else...
            // Like for CPP you want '*/' as postfix-operator in the block_comment state...
            //
            void SetPostFixIdentifiers(const std::u32string &strTokens) {
                postfixIdentifiers = IdentifierList::Create(kLanguageTokenClass::kRegular, strTokens);
            }

            // Assign a number matcher to this state - enables number classification while parsing in it
            void SetNumberMatcher(NumberMatcherBase::Ref matcher) {
                numberMatcher = matcher;
            }

            //
            // Identifiers should be declared in length order
            // like:
            // "++= <<= >>= ++ << >> + < >"
            // Other wise you will have false positives
            //
            // Each identifier list belongs to a classification
            //
            void SetIdentifiers(kLanguageTokenClass classification, const std::u32string &strTokens) {
                auto identifierList = IdentifierList::Create(classification, strTokens);
                identifiers[classification] = identifierList;
            }

            void SetIdentifiers(kLanguageTokenClass classification, bool wholeWord, const std::u32string &strTokens) {
                auto identifierList = IdentifierList::Create(classification, wholeWord, strTokens);
                identifiers[classification] = identifierList;
            }

            std::pair<bool, kLanguageTokenClass> ClassifyToken(const std::u32string &token) {
                int bestSz = 0;
                kLanguageTokenClass bestClass = kLanguageTokenClass::kUnknown;
                for (auto &kvp: identifiers) {
                    int sz = 0;
                    if (kvp.second->IsPartialMatch(token, sz) && sz > bestSz) {
                        bestSz = sz;
                        bestClass = kvp.second->classification;
                    }
                }
                return {bestSz > 0, bestClass};
            }
        };  // State


        std::unordered_map<std::string, State::Ref> states;
        std::stack<State::Ref> stateStack;

    public:

    public:
        LangLineTokenizer() = default;
        virtual ~LangLineTokenizer() = default;

        void ParseLines(const std::vector<Line::Ref> &lines);

        // Index fast path (docs/code-index.md §4.1): the same states as ParseLines over a whole text, without
        // Line objects, locks or attributes. Lines split on '\n' ('\r' before it dropped); every token is
        // handed to 'onToken' with its 0-based line. No post-line callback (that's for rendering). A copy of
        // the tokenizer has its own state stack and shares the (immutable) states - one per thread.
        // Returns the number of lines.
        using TokenSink = std::function<void(size_t idxLine, const LangToken &token)>;
        size_t TokenizeText(const std::u32string &text, const TokenSink &onToken);
        size_t ParseRegion(const std::vector<Line::Ref> &lines, size_t idxLineStart, size_t idxLineEnd);
        void ParseLine(const Line::Ref l, int &indentCounter);
        void ParseLineFromState(const std::string &newStartState, Line::Ref line);

        // Returns the actual start/end indices that would be used for a ParseRegion call,
        // after extending backward/forward to cover complete language constructs (e.g. block comments).
        std::pair<size_t, size_t> ComputeParseRegion(const std::vector<Line::Ref> &lines, size_t idxStart, size_t idxEnd);

        // State management - this is available
        void SetStartState(const std::string &newStartState);
        State::Ref GetOrAddState(const char *stateName);
        bool HasState(const char *stateName);
        State::Ref GetState(const char *stateName);

        // Optional per-line post-process hook, invoked at the end of ParseLine (while the line is still
        // locked) for every line ParseLines/ParseRegion touches. Injected by LanguageBase to bridge to
        // LanguageBase::OnPostProcessParsedLine without the tokenizer depending on the language type -
        // plain callback, data flows out. Used for line-anchored markup (e.g. markdown headings/lists).
        using PostLineCallback = std::function<void(const Line::Ref &)>;
        void SetPostLineCallback(PostLineCallback newCallback) { postLineCallback = std::move(newCallback); }

        // The indent an indent-scoped state records when it is pushed, from the pushing line. Default: the
        // line's leading blanks. A language can say better - in YAML the scope of '- key: |' is the key's
        // column, not the dash's. Ending the scope always compares plain leading blanks against it.
        using ScopeIndentFunction = std::function<int(const std::u32string &line)>;
        void SetScopeIndentFunction(ScopeIndentFunction newFunction) { scopeIndentFunction = std::move(newFunction); }

    protected:
        bool ResetStateStack();
        void PopIndentScopedStates(const std::u32string &line);
        int ScopeIndentOf(const std::u32string &line) const;

        void ParseLineWithCurrentState(std::vector<LangToken> &tokens, const std::u32string &input);

        kLanguageTokenClass CheckExecuteActionForToken(State *currentState, const std::u32string &token, kLanguageTokenClass tokenClass);
        void ExecuteAfterNameAction(State *currentState);
        std::pair<bool, kLanguageTokenClass> GetNextToken(std::u32string &dst, const std::u32string &strInput, std::u32string::const_iterator &it, const std::u32string::const_iterator &last);


        size_t FindParseRegionStart(const std::vector<Line::Ref> &lines, size_t idxRegion);
        size_t FindParseRegionEnd(const std::vector<Line::Ref> &lines, size_t idxRegion);

        // State stack manipulation - internal!
        bool PushState(const char *stateName);
        void PushState(State::Ref state, int scopeIndent = -1);
        State::Ref PopState();
        State::Ref CurrentState();

    protected:
        std::string startState = "main";
        PostLineCallback postLineCallback = nullptr;
        ScopeIndentFunction scopeIndentFunction = nullptr;

        // Runs in lockstep with stateStack: the scope indent of each pushed state, -1 if not indent-scoped.
        std::stack<int> scopeIndents;

        // A kPushStateAtEOL seen on the current line, waiting for end of line (empty = none), and the stack
        // depth it was seen at - a later token at that depth (not a comment) cancels it.
        std::string pendingEOLPush;
        size_t pendingEOLPushDepth = 0;
    };
}