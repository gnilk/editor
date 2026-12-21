//
// Base64 (RFC 4648, the standard alphabet) - what a terminal app's OSC 52 copy carries (hitlist #98).
//

#ifndef GOATEDIT_BASE64_H
#define GOATEDIT_BASE64_H

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace gedit::Base64 {
    // The bytes 'text' encodes; '=' padding optional. nullopt for a character outside the alphabet or a stray length.
    inline std::optional<std::string> Decode(std::string_view text) {
        auto valueOf = [](char ch) -> int {
            if ((ch >= 'A') && (ch <= 'Z')) { return ch - 'A'; }
            if ((ch >= 'a') && (ch <= 'z')) { return ch - 'a' + 26; }
            if ((ch >= '0') && (ch <= '9')) { return ch - '0' + 52; }
            if (ch == '+') { return 62; }
            if (ch == '/') { return 63; }
            return -1;
        };
        while (!text.empty() && (text.back() == '=')) {
            text.remove_suffix(1);
        }
        if ((text.size() % 4) == 1) {
            return std::nullopt;
        }
        std::string bytes;
        bytes.reserve(text.size() * 3 / 4);
        uint32_t bits = 0;
        int nBits = 0;
        for (char ch : text) {
            int value = valueOf(ch);
            if (value < 0) {
                return std::nullopt;
            }
            bits = (bits << 6) | (uint32_t)value;
            nBits += 6;
            if (nBits >= 8) {
                nBits -= 8;
                bytes.push_back((char)((bits >> nBits) & 0xff));
            }
        }
        return bytes;
    }
}

#endif //GOATEDIT_BASE64_H
