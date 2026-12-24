// The words on a memory card (a save's name and comment) for the settings menu: UTF-8, in letters its
// font has (Latin-1). A Japanese release writes Shift JIS, every other Windows-1252: which one it was is
// told by the game code's last letter, as nothing on the card's file says it.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace avf {

inline bool writes_shift_jis(const uint8_t* game_code) { return game_code[3] == 'J'; }

struct CardText {
    std::string text;
    size_t letters = 0, unknown = 0;  // characters, and those the menu can't show ('?')
    bool readable() const { return unknown * 3 <= letters; }
};

// `bytes` up to a NUL or `most`. Shift JIS: its full-width Latin letters, digits and signs as the
// ordinary ones, and one '?' for each kana or kanji.
inline CardText card_text(const uint8_t* bytes, size_t most, bool shift_jis) {
    CardText out;
    const auto unknown = [&] { out.text += '?', ++out.unknown; };
    for (size_t i = 0; i < most && bytes[i]; ++i, ++out.letters) {
        const uint8_t b = bytes[i];
        if (b >= 0x20 && b < 0x7F) {
            out.text += static_cast<char>(b);
        } else if (b < 0x80) {
            unknown();
        } else if (!shift_jis) {
            if (b >= 0xA0) {
                out.text += static_cast<char>(0xC0 | b >> 6);
                out.text += static_cast<char>(0x80 | (b & 0x3F));
                continue;
            }
            constexpr const char* kSigns[32] = {"EUR", nullptr, ",", "f", ",,", "...", nullptr, nullptr, "^", nullptr, "S", "<", "OE", nullptr, "Z", nullptr,
                                                nullptr, "'", "'", "\"", "\"", "\xC2\xB7", "-", "-", "~", "(TM)", "s", ">", "oe", nullptr, "z", "Y"};
            if (const char* sign = kSigns[b - 0x80]) out.text += sign;
            else unknown();
        } else if (b == 0x80 || b == 0xA0 || (b > 0xA0 && b < 0xE0) || b > 0xFC) {
            unknown();  // (half-width kana, or no character)
        } else {
            if (i + 1 >= most || !bytes[i + 1]) {  // (cut in the middle of a character)
                unknown();
                ++out.letters;
                break;
            }
            const unsigned pair = unsigned{b} << 8 | bytes[++i];
            constexpr unsigned kDigits = 0x824F, kCapitals = 0x8260, kSmall = 0x8281;
            struct Sign {
                unsigned pair;
                const char* as;
            };
            constexpr Sign kSigns[] = {{0x8140, " "}, {0x8143, ","}, {0x8144, "."}, {0x8145, "\xC2\xB7"}, {0x8146, ":"}, {0x8147, ";"}, {0x8148, "?"},
                                       {0x8149, "!"}, {0x8151, "_"}, {0x815E, "/"}, {0x8160, "~"}, {0x8166, "'"}, {0x8168, "\""}, {0x8169, "("},
                                       {0x816A, ")"}, {0x817B, "+"}, {0x817C, "-"}, {0x8181, "="}, {0x8193, "%"}, {0x8194, "#"}, {0x8195, "&"},
                                       {0x8196, "*"}, {0x8197, "@"}};
            const char* as = nullptr;
            for (const Sign& s : kSigns)
                if (s.pair == pair) as = s.as;
            if (pair >= kDigits && pair < kDigits + 10) out.text += static_cast<char>('0' + (pair - kDigits));
            else if (pair >= kCapitals && pair < kCapitals + 26) out.text += static_cast<char>('A' + (pair - kCapitals));
            else if (pair >= kSmall && pair < kSmall + 26) out.text += static_cast<char>('a' + (pair - kSmall));
            else if (as) out.text += as;
            else unknown();
        }
    }
    return out;
}

}  // namespace avf
