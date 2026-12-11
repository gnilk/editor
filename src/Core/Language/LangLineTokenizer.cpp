//
// See 'LangLineTokenizer.h' for details...
//
#include <stdlib.h>
#include <vector>
#include <string>
#include <algorithm>
#include <string.h>

#include "LangLineTokenizer.h"
#include "Core/Editor.h"
#include <assert.h>
#include "logger.h"
#include "Core/StrUtil.h"
#include "Core/Language/SyntaxRegion.h"
using namespace gedit;

size_t LangLineTokenizer::ParseRegion(const std::vector<Line::Ref> &lines, size_t idxLineStart, size_t idxLineEnd) {
    auto [idxStart, idxEnd] = ComputeParseRegion(lines, idxLineStart, idxLineEnd);
    auto logger = gnilk::Logger::GetLogger("LangLineRegion");

    if (!ResetStateStack()) {
        return 0;
    }

    size_t nMaxLines = Config::Instance()["languages"].GetInt("regionMaxLines", 1000);

    PushState(startState.c_str());
    int nextIndent = lines[idxStart]->GetIndent();

    logger->Debug("ParseRegion mapped, idxStart: %zu => %zu, idxEnd: %zu => %zu, stateStack=%zu",
                  idxLineStart, idxStart, idxLineEnd, idxEnd,stateStack.size());

    while(true) {
        if (idxStart >= lines.size()) {
            break;
        }
        auto l = lines[idxStart];

        l->SetIndent(nextIndent);
        ParseLine(l, nextIndent);
        idxStart++;
        if ((idxStart > idxEnd) && (stateStack.size() == 1)) break;
        if (nMaxLines == 0) break;
        nMaxLines--;
    }

    // Let's pop the  'start'
    auto top = stateStack.top();
    PopState();

    if (!stateStack.empty()) {
        // emit warning!
        logger->Debug("ParseRegion, done but state stack not empty!!");
    }
    return stateStack.size();
}

std::pair<size_t, size_t> LangLineTokenizer::ComputeParseRegion(const std::vector<Line::Ref> &lines, size_t idxStart, size_t idxEnd) {
    return { FindParseRegionStart(lines, idxStart), FindParseRegionEnd(lines, idxEnd) };
}

// Try calculate the start of the parse region given a bunch of lines and the idx to the start for the calculation
// Seeks backward to find the start of the re-parse region for the syntax highlighter. The clean-line seek is
// shared with the indent engine (SyntaxRegion); the near-top margin is highlighter policy and stays here.
size_t LangLineTokenizer::FindParseRegionStart(const std::vector<Line::Ref> &lines, size_t idxRegion) {
    if ((idxRegion < 5) || (idxRegion > lines.size())) {
        return 0;
    }
    return SyntaxRegion::SeekCleanBackward(lines, idxRegion);
}

// Seeks forward to find the end of the re-parse region for the syntax highlighter. The near-bottom margin
// and the active-selection extension are highlighter policy; the clean-line seek is shared (SyntaxRegion).
size_t LangLineTokenizer::FindParseRegionEnd(const std::vector<Line::Ref> &lines, size_t idxRegion) {
    if ((lines.size() < 5) || (idxRegion > lines.size())) {
        return lines.size();
    }
    if (idxRegion > (lines.size()-5)) {
        return lines.size();
    }

    auto currentDocument = Editor::Instance().GetActiveDocument();
    if ((currentDocument != nullptr) && currentDocument->IsSelectionActive()) {
        auto selection = currentDocument->GetSelection();
        idxRegion = selection.GetEnd().y;
    }

    return SyntaxRegion::SeekCleanForward(lines, idxRegion);
}

//
// Parse a set of lines
//
void LangLineTokenizer::ParseLines(const std::vector<Line::Ref> &lines) {
    if (!ResetStateStack()) {
        return;
    }

    PushState(startState.c_str());

    int nextIndent = 0;
    for(auto &l : lines) {
        if (l == nullptr) {
            // this can happen - seen it, not sure why...
            // seems to happen if we delete a line and then update, but should really cause npe..
            return;
        }
        l->SetIndent(nextIndent);
        ParseLine(l, nextIndent);
    }

    // Let's pop the  'start'
    auto top = stateStack.top();
    PopState();
    if (!stateStack.empty()) {
        // emit warning!
    }
}

size_t LangLineTokenizer::TokenizeText(const std::u32string &text, const TokenSink &onToken) {
    if (!ResetStateStack()) {
        return 0;
    }
    PushState(startState.c_str());

    std::u32string line;
    std::vector<LangToken> tokens;
    size_t idxLine = 0;
    size_t idxStart = 0;
    while (idxStart <= text.size()) {
        auto idxEnd = text.find(U'\n', idxStart);
        if (idxEnd == std::u32string::npos) {
            idxEnd = text.size();
            // A trailing newline doesn't start another line
            if (idxStart == idxEnd) {
                break;
            }
        }
        auto len = idxEnd - idxStart;
        if ((len > 0) && (text[idxEnd - 1] == U'\r')) {
            len--;
        }
        line.assign(text, idxStart, len);

        // As ParseLine: an empty line leaves the state stack alone
        if (!line.empty()) {
            PopIndentScopedStates(line);
            tokens.clear();
            ParseLineWithCurrentState(tokens, line);
            for (auto &token : tokens) {
                onToken(idxLine, token);
            }
        }
        idxLine++;
        idxStart = idxEnd + 1;
    }

    // An unterminated construct (e.g. a block comment) leaves more than the start state - the next
    // call resets the stack anyway
    if (!stateStack.empty()) {
        PopState();
    }
    return idxLine;
}

// Parse a single line and compute the next line indentation..
void LangLineTokenizer::ParseLine(const Line::Ref l, int &nextIndent) {
    l->Lock();

    std::vector<LangToken> tokens;
    int currentIndentCounter = nextIndent;

    // Before stamping the depth: the line that ends an indent-scoped construct is itself clean
    PopIndentScopedStates(l->Buffer());
    l->SetStateStackDepth((int)stateStack.size());

    if (l->Buffer().empty()) {
        l->Release();
        return;
    }
    ParseLineWithCurrentState(tokens, l->Buffer());

    // Indent handling
    if (std::find_if(tokens.begin(), tokens.end(), [](LangToken &tClass)->bool {
        return ((tClass == kLanguageTokenClass::kCodeBlockEnd) || (tClass == kLanguageTokenClass::kArrayEnd));
    }) != std::end(tokens)) {
        nextIndent--;
        // NOTE: This can happen during editing when inserting multiple like: { } } }
        if (nextIndent < 0) {
            nextIndent = 0;
        }
        assert(nextIndent >= 0);
    }
    // Did we have a block end, then we should decrease indent for current line
    if (nextIndent < currentIndentCounter) {
        l->SetIndent(nextIndent);
    }

    // If this line also has a block start - increase indent for next line..
    if (std::find_if(tokens.begin(), tokens.end(), [l](LangToken &tClass)->bool {
        return ((tClass == kLanguageTokenClass::kCodeBlockStart) || (tClass == kLanguageTokenClass::kArrayStart));
    }) != std::end(tokens)) {
        nextIndent++;
    }

    // Done, convert to line-attributes..
    LangToken::ToLineAttrib(l->Attributes(), tokens);

    // Per-line post-process (line-anchored markup, e.g. markdown headings/lists). Runs while the line
    // is still locked; the callback must NOT re-lock or re-enter the tokenizer (the state stack is live).
    if (postLineCallback != nullptr) {
        postLineCallback(l);
    }

    // End shared.
    l->Release();
}

//
// ParseLine start from a specific state
// This should only be used by specific stuff - like 'makefile' output parsing and so forth...
//
// Instead we should have a parse function which start at a specific state and parses until that state is reached..
//
void LangLineTokenizer::ParseLineFromState(const std::string &lineStartState, Line::Ref line) {
    // Reset the state stack, start all over...
    if (!ResetStateStack()) {
        return;
    }
    // Push this first, IF we are in a block (like a block comment) we want to break out to the start state
    // And if we don't push this here - we will simply pop 'null' when (if) the block ends during editing...
    PushState(startState.c_str());

    PushState(lineStartState.c_str());
    std::vector<LangToken> tokens;

    ParseLineWithCurrentState(tokens, line->Buffer());
    LangToken::ToLineAttrib(line->Attributes(), tokens);

    PopState();
}

//
// ParseLine start from current state on the stack..
//
// This is the heavy lifting, part 1
// Internal, assumes the current state has been properly set-up
//
void LangLineTokenizer::ParseLineWithCurrentState(std::vector<LangToken> &tokens, const std::u32string &input) {
    std::u32string nextToken;
    //char *parsepoint = (char *) input;
    auto it = input.begin();
    pendingEOLPush.clear();

    while(true) {
        // Raw pointers in the per-token path: the states are owned by 'states' and live as long as the
        // tokenizer; copying the shared_ptr costs an atomic ref count per token, contended between threads
        auto currentState = stateStack.top().get();
        if (currentState == nullptr) {
            return;
        }

        nextToken.clear();
        auto [ok, classification] = GetNextToken(nextToken, input, it, input.end());
        if (!ok) {
            break;
        }
//        auto tmp = UnicodeHelper::utf32toascii(nextToken);
//        printf("s: %s, nexttok: '%s'\n", currentState->name.c_str(), tmp.c_str());

        if (nextToken.empty()) {
            // Stuck token (iterator didn't advance, e.g. a postfix char with no matching
            // identifier/action). Stop scanning this line but break out so the EOL flush below
            // still unwinds any line-terminal states - 'return' here would leak them to the next line.
            break;
        }

        // Get a token and the classification...
        int pos = static_cast<int>(it - input.begin());
        pos -= nextToken.size();

        // Anything after a push-at-EOL header on the same level, other than a comment or another header,
        // means it wasn't one. Depth is taken BEFORE the token's own action ('| "x"' pushes a string).
        bool isFollowingHeader = !pendingEOLPush.empty() && (stateStack.size() == pendingEOLPushDepth);
        bool isHeader = false;
        if (isFollowingHeader) {
            auto action = currentState->GetAction(nextToken);
            isHeader = (action != nullptr) && (action->action == kAction::kPushStateAtEOL);
        }
        auto isName = (classification == kLanguageTokenClass::kRegular) && (currentState->afterNameAction.action != kAction::kNone);
        classification = CheckExecuteActionForToken(currentState, nextToken, classification);
        // A name in a state waiting for one: it takes the state's class, then the state moves on - unless the word
        // had an action of its own, which moved the state already
        if (isName && (stateStack.top().get() == currentState)) {
            classification = currentState->regularTokenClass;
            ExecuteAfterNameAction(currentState);
        }
        if (isFollowingHeader && !isHeader && (classification != kLanguageTokenClass::kLineComment)) {
            pendingEOLPush.clear();
        }

        // If this is regular text - reclassify it depending on the state (this allows for comments/string and other
        // encapsulation statements to override... (#include)
        if (classification == kLanguageTokenClass::kRegular) {
            classification = currentState->regularTokenClass;
        }
        LangToken token { .string = nextToken, .idxOrigStr = pos, .classification = classification };
        //tokens.push_back(token);
        tokens.emplace_back(token);
    }

    // Flush any EOL-terminated states. Nested line-terminal states (e.g. preprocessor -> include)
    // must all unwind at end-of-line, so keep popping while the top state defines an EOL action.
    // States without an EOL action (main, block comments) deliberately survive across lines.
    while (!stateStack.empty()) {
        auto currentState = stateStack.top().get();
        if (currentState->eolAction.action == kAction::kNone) {
            break;
        }
        PopState();
    }

    // A push-at-EOL header that nothing followed opens its construct now
    if (!pendingEOLPush.empty() && (stateStack.size() == pendingEOLPushDepth) && HasState(pendingEOLPush.c_str())) {
        PushState(states[pendingEOLPush], ScopeIndentOf(input));
    }
    pendingEOLPush.clear();
}

//
// At the start of a non-blank line: end every indent-scoped state the line is not indented deeper than.
// Called by ParseLine and TokenizeText alike, so the highlighter and the index never disagree.
//
void LangLineTokenizer::PopIndentScopedStates(const std::u32string &line) {
    size_t indent = 0;
    while ((indent < line.size()) && ((line[indent] == U' ') || (line[indent] == U'\t'))) {
        indent++;
    }
    if (indent == line.size()) {
        return;     // blank lines belong to the construct
    }
    while ((stateStack.size() > 1) && stateStack.top()->isIndentScoped && (static_cast<int>(indent) <= scopeIndents.top())) {
        PopState();
    }
}

int LangLineTokenizer::ScopeIndentOf(const std::u32string &line) const {
    if (scopeIndentFunction != nullptr) {
        return scopeIndentFunction(line);
    }
    int indent = 0;
    while ((indent < static_cast<int>(line.size())) && ((line[indent] == U' ') || (line[indent] == U'\t'))) {
        indent++;
    }
    return indent;
}

//
// Reset the state stack, empty any left-overs (this is not good) and set the proper start state..
//
bool LangLineTokenizer::ResetStateStack() {
    while (!stateStack.empty()) {
        stateStack.pop();
    }
    while (!scopeIndents.empty()) {
        scopeIndents.pop();
    }
    pendingEOLPush.clear();

    if (!HasState(startState.c_str())) {
        // This is developer related, we can exit here...
        printf("ERR: Illegal start state!\n");
        exit(1);
    }

    return true;
}

//
// A Pop action will reclassify the token using the popped state as that's where the classification belongs..
// Generally an operator is causing a push and there is another operator causing the pop...
// Example:
//   Comments, start/end - block comment operators
//   assume we have a comment like this:  /* this is a block comment */
//
//  1) We will hit '/*' and push new state 'block_comment' on to the stack
//  2) block comment will ignore everything until it finds '*/' where it will break
//
//  now - '*/' is consumed and parsed by the 'block_comment' state (which is all good)
//  but we really want it classified by the outer/parent state.
//
kLanguageTokenClass LangLineTokenizer::CheckExecuteActionForToken(State *currentState, const std::u32string &token, kLanguageTokenClass tokenClass) {
    // Check if we have an action for this token
    if (!currentState->HasActionForToken(token)) {
        return tokenClass;
    }

    auto action = currentState->GetAction(token);
    if (action->action == kAction::kPopState) {

        auto oldState  = PopState();
        currentState = stateStack.top().get();

        // printf("PopState, %s -> %s (at token: %s)\n", oldState->name.c_str(), stateStack.top()->name.c_str(), token);

        // When we pop, the token causing the pop belongs to the popped-context
        // As it is the tail end of the token causing the push in the first place...   <- read several times...

        // Rewrite classification...
        auto [ok, newTokenClass] = currentState->ClassifyToken(token);
        if (ok) {
            // printf("  Reclassification: %d -> %d\n", tokenClass, newTokenClass);
            tokenClass = newTokenClass;
        }
    } else if (action->action == kAction::kPushState) {
        // printf("PushState, %s -> %s (at token: %s)\n", currentState->name.c_str(), action->stateName.c_str(), token);
        PushState(action->stateName.c_str());
    } else if (action->action == kAction::kPushStateAtEOL) {
        // Deferred to the end of the line - see ParseLineWithCurrentState
        pendingEOLPush = action->stateName;
        pendingEOLPushDepth = stateStack.size();
    }

    return tokenClass;
}

// The state saw its name: pop, or switch to the next state (pop, then push)
void LangLineTokenizer::ExecuteAfterNameAction(State *currentState) {
    auto &action = currentState->afterNameAction;
    if (stateStack.size() <= 1) {
        return;     // never the start state
    }
    PopState();
    if ((action.action == kAction::kPushState) && HasState(action.stateName.c_str())) {
        PushState(states[action.stateName]);
    }
}

//
//
// state handling and also (presumable) state handling between call's into the instance...
//        reasons:
//        - Keep C/CPP strings "\""  - strings have 'escape' operator
//        - /*   - is multi-line
//        - probably a lot more...
//
// - Basically
// - 1) There is an inital state (main - or whatever)
// - 2) Each state have their own set of 'operators', 'keywords', etc...
// - 3) Each operator (or group thereof) can push a new state
// - 4) Each push must have a rule to pop the state back to main..
//
// Example: main (rules should be more complex)
//          - name: block comment start
//            - state: main
//            - match: /*
//            - result: operator.block_comment_start
//            - action: push state.block_comment
//          - name: block comment end
//            - state: block_comment
//            - match: */
//            - result: operator.block_comment_end
//            - action: pop
//          - name: string operator
//            - state: main
//            - match: "
//            - result: operator.string
//            - action: push state.inside_c_string
//          - name: string end operator
//            - state: inside_c_string
//            - match: " but not \"
//            - action: pop
//          - name: raw_string
//            - state: main
//            - match: R"_<prefix>
//            - result: operator.raw_string
//            - action: push state.inside_cpp_rawstring
//          - name: raw_string_end_operator
//            - state: inside_cpp_rawstring
//            - match: <prefix>_"
//            - result: operator.raw_string
//            - action: push state.inside_cpp_rawstring
//
//
// If I adopt this way of dealing with it - I can reuse the language definitions from Sublime..
// Which obviously would save me quite a lot of time...
//
//
//
//
std::pair<bool, kLanguageTokenClass> LangLineTokenizer::GetNextToken(std::u32string &dst, const std::u32string &currentLine, std::u32string::const_iterator &itInput, const std::u32string::const_iterator &last) {

    auto currentState = stateStack.top().get();
    assert(currentState != nullptr);

    if (!strutil::skipWhiteSpace(itInput, last)) {
        return {false, kLanguageTokenClass::kUnknown};
    }

    auto strInput = std::u32string_view(itInput, last);

    // Pre-classification: numbers can't be expressed as a static identifier list, so a
    // state-supplied matcher gets first attempt - before operators (so '.5' is a number, not '.' '5').
    if (currentState->numberMatcher != nullptr) {
        int szNum = currentState->numberMatcher->Match(strInput);
        if (szNum > 0) {
            dst = strInput.substr(0, szNum);
            itInput += szNum;
            return {true, kLanguageTokenClass::kNumber};
        }
    }

    // Classify identifiers which can be attached, like operators: ++token  <- ++ is an attached
    // Use longest-match: iterate all non-whole-word identifiers and keep the longest match.
    // This ensures '/*' (2-char, kBlockComment) beats '/' (1-char, kOperator).
    int bestSz = 0;
    kLanguageTokenClass bestClass = kLanguageTokenClass::kUnknown;
    for(auto &kvp : currentState->identifiers) {
        if (kvp.second->isWholeWord) {
            continue;
        }
        int sz = 0;
        if (kvp.second->isPrefix) {
            sz = static_cast<int>(kvp.second->PrefixMatchSize(strInput));
            if (sz == 0) {
                continue;
            }
        } else if (!kvp.second->IsPartialMatch(strInput, sz)) {
            continue;
        }
        if (sz > bestSz) {
            bestSz = sz;
            bestClass = kvp.second->classification;
        }
    }
    if (bestSz > 0) {
        dst = strInput.substr(0, bestSz);
        itInput += bestSz;
        return {true, bestClass};
    }

    //
    // No identifier, so just a regular token (something user defined)
    // Such tokens can have a post-fix operator so we need something that 'breaks' parsing...
    // Each state has a set of post-fix operators that are allowed to be place directly in conjunction with the
    // token itself...
    // like: variable++;  where '++' is a postfix token..
    // or:   myInstance;  where ';' is a postfix token..
    //
    // generally the postfix tokens are same as operators - but I've opted to put them separate - not sure if this
    // always holds true...
    //

    int szPostFix = 0;
    auto chkPostFix= [currentState,&szPostFix,&last](const std::u32string::const_iterator it)->bool {
        // Currentstate can't be null here...
        if (currentState->postfixIdentifiers == nullptr) {
            return false;
        }
        auto str = std::u32string_view(it, last);
        return currentState->postfixIdentifiers->IsPartialMatch(str, szPostFix);
    };

    dst.clear();
    while((itInput != last) && !strutil::isspace(*itInput) && !chkPostFix(itInput)) {
        dst.push_back(*itInput);
        itInput++;
    }

    // classify whole word tokens
    int szWhole = 0;
    for(auto &kvp : currentState->identifiers) {
        if (!kvp.second->isWholeWord) {
            continue;
        }
        if (!kvp.second->IsFullMatch(dst, szWhole)) {
            continue;
        }
        return {true, kvp.second->classification};
    }

    return {true, kLanguageTokenClass::kRegular};
}

//
// State handling follows below
//
void LangLineTokenizer::SetStartState(const std::string &newStartState) {
    startState = newStartState;
}


LangLineTokenizer::State::Ref LangLineTokenizer::GetOrAddState(const char *stateName) {
    if (states.find(stateName) == states.end()) {
        auto state = State::Factory();
        state->name = stateName;
        states[stateName] = state;
    }
    return states[stateName];
}

bool LangLineTokenizer::HasState(const char *stateName) {
    if (states.find(stateName) == states.end()) {
        return false;
    }
    return true;
}

LangLineTokenizer::State::Ref LangLineTokenizer::GetState(const char *stateName) {
    return states[stateName];
}

bool LangLineTokenizer::PushState(const char *stateName) {
    if (!HasState(stateName)) {
        return false;
    }
    PushState(states[stateName]);
    return true;
}

void LangLineTokenizer::PushState(State::Ref state, int scopeIndent) {
    stateStack.push(state);
    scopeIndents.push(state->isIndentScoped ? scopeIndent : -1);
}

LangLineTokenizer::State::Ref LangLineTokenizer::PopState() {
    auto top = stateStack.top();
    stateStack.pop();
    scopeIndents.pop();
    return top;
}

LangLineTokenizer::State::Ref LangLineTokenizer::CurrentState() {
    return stateStack.top();
}
