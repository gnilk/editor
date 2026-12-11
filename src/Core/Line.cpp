//
// Created by gnilk on 14.01.23.
//

#include <algorithm>
#include <string_view>
#include <string>

#include "Core/StrUtil.h"
#include "Core/Line.h"
#include "Core/UnicodeHelper.h"
#include "logger.h"
#include "Core/Editor.h"
#include "Core/Theme/Theme.h"

using namespace gedit;

Line::Line() {

}

Line::LineAttrib::LineAttrib() {
    auto theme = Editor::Instance().GetTheme();

    // Set these to default..
    backgroundColor = theme->GetGlobalColors().GetColor("background");
    foregroundColor = theme->GetGlobalColors().GetColor("foreground");
    tokenClass = kLanguageTokenClass::kRegular;
}

// The text as given - trailing white space is a save's business (TextBuffer::TextToSave, hitlist #83)
Line::Line(const std::u32string &data) {
    buffer = data;
}
Line::Line(const Line::Ref &other) {
    buffer = other->buffer;
    attribs = other->attribs;
    indent = other->indent;
    selected = other->selected;
    lineEnding = other->lineEnding;
    cbChanged = other->cbChanged;
    stateDepthAtStart = other->stateDepthAtStart;
}


Line::Ref Line::Create() {
    return std::make_shared<Line>();
}

Line::Ref Line::Create(const std::u32string &data) {
    return std::make_shared<Line>(data);
}
Line::Ref Line::Create(const Line::Ref &other) {
    return std::make_shared<Line>(other);
}


void Line::Lock() {
    lock.lock();
    isLocked = true;
}
void Line::Release() {
    lock.unlock();
    isLocked = false;
}

void Line::NotifyChangeHandler() {
    isHashValid = false;
    if (cbChanged == nullptr) {
        return;
    }
   cbChanged(*this);
}

// Every write to 'buffer' holds 'lock': the parse thread reads it under the same lock (LangLineTokenizer::ParseLine) -
// a Clear without it left the thread's iterator past the new end (MSVC's checked iterators caught it, 2026-11-27)
void Line::Clear() {
    std::lock_guard<std::mutex> guard(lock);
    buffer.clear();
    isHashValid = false;
}

void Line::Replace(const std::u32string &text) {
    {
        std::lock_guard<std::mutex> guard(lock);
        buffer = text;
    }
    NotifyChangeHandler();
}

uint64_t Line::ContentHashLocked() {
    if (!isHashValid) {
        contentHash = HashOf(buffer);
        isHashValid = true;
    }
    return contentHash;
}

uint64_t Line::HashOf(const std::u32string_view &text) {
    return std::hash<std::u32string_view>{}(text);
}

void Line::Append(char32_t ch) {
    {
        std::lock_guard<std::mutex> guard(lock);
        buffer += ch;
    }
    NotifyChangeHandler();
}

void Line::Append(const std::u32string &srcdata) {
    {
        std::lock_guard<std::mutex> guard(lock);
        buffer += srcdata;
    }
    NotifyChangeHandler();
}

void Line::Append(const std::u32string_view &srcdata) {
    {
        std::lock_guard<std::mutex> guard(lock);
        buffer += srcdata;

    }
    NotifyChangeHandler();
}


void Line::Append(Line::Ref other) {
    Append(other->Buffer());
}


void Line::Insert(int at, char32_t ch) {
    {
        std::lock_guard<std::mutex> guard(lock);
        buffer.insert(at, 1, ch);
    }
    NotifyChangeHandler();
}

int Line::Insert(int at, int n, char32_t ch) {
    {
        std::lock_guard<std::mutex> guard(lock);
        buffer.insert(at, n, ch);
    }
    NotifyChangeHandler();
    return n;
}

void Line::Insert(int at, const std::u32string_view &srcdata) {
    {
        std::lock_guard<std::mutex> guard(lock);
        buffer.insert(at, srcdata);
    }
    NotifyChangeHandler();
}

void Line::Move(Line::Ref dst, int dstOfs, int srcOfs, int nChar) {
    {
        std::lock_guard<std::mutex> guard(lock);

        if (nChar == -1) {
            nChar = buffer.size() - srcOfs;
            if (nChar < 0) {
                return;
            }
        }
        // nChar now holds the length from srcOfs
        std::u32string str(buffer, srcOfs, nChar);
        dst->Append(str);
        buffer.erase(srcOfs, nChar);
    }
    NotifyChangeHandler();
}

void Line::Delete(int at) {
    {
        std::lock_guard<std::mutex> guard(lock);
        buffer.erase(at, 1);
    }
    NotifyChangeHandler();
}

void Line::Delete(int at, int n) {
    {
        std::lock_guard<std::mutex> guard(lock);
        buffer.erase(at, n);
    }
    NotifyChangeHandler();
}

int Line::Unindent(size_t tabSize) {
    size_t maxLen = 0;
    {
        std::lock_guard<std::mutex> guard(lock);
        if (buffer.size() == 0) {
            return 0;
        }
        // A leading tab is one level by itself; otherwise up to tabSize spaces (not into a tab after them)
        if (buffer[0] == U'\t') {
            maxLen = 1;
        } else {
            while ((maxLen < buffer.size()) && (maxLen < tabSize) && (buffer[maxLen] == U' ')) {
                maxLen++;
            }
        }
        if (maxLen == 0) {
            return 0;
        }
        buffer.erase(0, maxLen);
    }
    NotifyChangeHandler();
    return maxLen;
}

int Line::Indent(size_t tabSize) {

    auto nChars = tabSize * indent;
    {
        std::lock_guard<std::mutex> guard(lock);
        buffer.insert(0, nChars, U' ');
    }
    NotifyChangeHandler();
    return indent;
}

// Visual column where the character at 'charIdx' begins. Tabs advance to the next
// multiple of tabSize; every other character is one column wide. Positions at or past
// end-of-line count as single columns (the cursor can sit one past the last character).
int Line::CharToVisualColumn(int charIdx, int tabSize) const {
    if (tabSize < 1) {
        tabSize = 1;
    }
    int col = 0;
    for (int i = 0; i < charIdx; i++) {
        if ((i < (int)buffer.size()) && (buffer[i] == U'\t')) {
            col += tabSize - (col % tabSize);
        } else {
            col++;
        }
    }
    return col;
}

// Inverse of CharToVisualColumn: the character index whose cell contains 'visualCol'.
// Used for mapping a screen column (e.g. a mouse click) back to a buffer position.
int Line::VisualToCharIndex(int visualCol, int tabSize) const {
    if (tabSize < 1) {
        tabSize = 1;
    }
    int col = 0;
    for (int i = 0; i < (int)buffer.size(); i++) {
        int next = (buffer[i] == U'\t') ? (col + (tabSize - (col % tabSize))) : (col + 1);
        if (visualCol < next) {
            return i;
        }
        col = next;
    }
    return (int)buffer.size();
}

// The span covering 'pos': the last one whose start is at or before it - the last span runs to the end of the line.
// Past the end of the line (or before the first span, or on a line without spans): end(). It returned the FIRST span
// for any position in the last one (open-bugs #1).
Line::LineAttribIterator Line::AttributeAt(int pos) {
    if (attribs.empty() || (pos < 0) || ((size_t)pos >= Length())) {
        return attribs.end();
    }
    auto it = std::upper_bound(attribs.begin(), attribs.end(), pos, [](int x, const LineAttrib &attrib) {
        return x < attrib.idxOrigString;
    });
    if (it == attribs.begin()) {
        return attribs.end();
    }
    return it - 1;
}

bool Line::StartsWith(const std::u32string &prefix) {
    std::lock_guard<std::mutex> guard(lock);
    return strutil::startsWith(buffer, prefix);
}

const std::string Line::BufferAsUTF8() const {
    return UnicodeHelper::utf32to8(buffer);
}


void Line::IterateWithAttributes(LineIteratorDelegate callback) {
    auto itAttrib = attribs.begin();

    while (itAttrib != attribs.end()) {
        auto next = itAttrib + 1;
        size_t len = std::string::npos;
        // Not at the end - replace with length of this attribute
        if (next != attribs.end()) {
            // Some kind of assert!
            if (itAttrib->idxOrigString > next->idxOrigString) {
                auto logger = gnilk::Logger::GetLogger("Line");
                logger->Error("IterateWithAttributes, attribute index is wrong for line: '%s'", UnicodeHelper::utf32to8(Buffer()).c_str());
                return;
            }
            len = next->idxOrigString - itAttrib->idxOrigString;
        }
        // we need reparse!
        if (static_cast<size_t>(itAttrib->idxOrigString) > Length()) {
            return;
        }
        // Grab the substring for this attribute range
        auto strOut = std::u32string(Buffer(), itAttrib->idxOrigString, len);

        callback(itAttrib, strOut);
        itAttrib = next;
    }

}

Line::Ref Line::CopyOfRange(size_t idxStart, size_t idxEnd) const {
    idxEnd = std::min(idxEnd, buffer.size());
    idxStart = std::min(idxStart, idxEnd);
    auto copy = Line::Create(buffer.substr(idxStart, idxEnd - idxStart));
    for (size_t i = 0; i < attribs.size(); i++) {
        auto spanStart = (size_t)attribs[i].idxOrigString;
        auto spanEnd = ((i + 1) < attribs.size()) ? (size_t)attribs[i + 1].idxOrigString : buffer.size();
        if ((spanStart >= idxEnd) || (spanEnd <= idxStart)) {
            continue;
        }
        auto attrib = attribs[i];
        attrib.idxOrigString = (int)(std::max(spanStart, idxStart) - idxStart);
        copy->attribs.push_back(attrib);
    }
    return copy;
}
