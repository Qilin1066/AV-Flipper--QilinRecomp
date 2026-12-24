// What a release's region changes, without a disc: the TV modes a console takes, their field rates and
// lines (tv.hpp), the display's refresh they are run at (pacing.hpp), a steering wheel's polls, and
// the letters of a save from Japan or Europe (card_text.hpp).
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

#include "card_text.hpp"
#include "qilin/host/pacing.hpp"
#include "tv.hpp"
#include "video.hpp"

namespace tv = avf::tv;

namespace {

int failures = 0;
void check(bool ok, const char* what) {
    if (!ok) std::printf("FAIL: %s\n", what), ++failures;
}

void modes() {
    const auto mode = [](uint32_t format, uint32_t scan) { return format << 2 | scan; };
    // NTSC, as the USA and Japanese releases and the arcade's: as before.
    for (const uint32_t scan : {tv::kInterlaced, tv::kDoubleStrike, tv::kProgressive}) {
        check(tv::refused(mode(tv::kNtsc, scan), false, false).empty(), "an NTSC console shows NTSC");
        check(tv::refused(mode(tv::kEuRgb60, scan), true, false).empty(), "a European one shows EuRGB60");
    }
    check(tv::refused(mode(tv::kArcade, 0), false, true).empty() && !tv::refused(mode(tv::kArcade, 0), false, false).empty(),
          "only the arcade board has its format");
    check(tv::refused(mode(tv::kPal, tv::kInterlaced), true, false).empty() && tv::refused(mode(tv::kPal, tv::kDoubleStrike), true, false).empty(),
          "a European console shows PAL");
    // What isn't shown is named.
    check(tv::refused(mode(tv::kPal, 0), false, false).find("PAL") != std::string::npos, "PAL on an NTSC console is refused by name");
    check(tv::refused(mode(tv::kNtsc, 0), true, false).find("NTSC") != std::string::npos, "NTSC on a European one too");
    check(tv::refused(mode(2, 0), false, false).find("MPAL") != std::string::npos && tv::refused(mode(2, 0), true, false).find("MPAL") != std::string::npos,
          "MPAL is refused by name");
    check(!tv::refused(mode(tv::kPal, tv::kProgressive), true, false).empty(), "PAL has no progressive scan");
    check(!tv::refused(mode(tv::kNtsc, 3), false, false).empty(), "nor has any console the 3D scan here");
}

void timing() {
    constexpr uint64_t kTimer = 40500000;  // the time base's ticks a second
    const uint64_t ntsc = tv::field_ticks(tv::at_50(tv::kNtsc), kTimer), pal = tv::field_ticks(tv::at_50(tv::kPal), kTimer);
    check(ntsc == 675675 && tv::field_ticks(tv::at_50(tv::kEuRgb60), kTimer) == ntsc, "a field of NTSC, and of EuRGB60: 1001/60000 s");
    check(pal == 810000, "a field of PAL: 1/50 s");
    check(tv::line_at(0, ntsc, tv::kNtsc, false) == 0 && tv::line_at(ntsc - 1, ntsc, tv::kNtsc, false) == 262, "NTSC's 262.5 lines a field");
    check(tv::line_at(pal - 1, pal, tv::kPal, false) == 312 && tv::line_at(pal / 2, pal, tv::kPal, false) == 156, "PAL's 312.5");
    check(tv::line_at(ntsc - 1, ntsc, tv::kEuRgb60, false) == 262 && tv::line_at(ntsc - 1, ntsc, tv::kNtsc, true) == 524, "EuRGB60's as NTSC's; 525 progressive");
    check(tv::wheel_polls(0, false) == 2 && tv::wheel_polls(1, false) == 19 && tv::wheel_polls(1, true) == 21 && tv::wheel_polls(10, true) == 3 &&
              tv::wheel_polls(99, true) == 2, "a wheel is asked as often a second with either");
    avf::g_at_50 = false;
    check(avf::game_rate() == 60 && avf::tick_ms() == 17 && !avf::faster_than_game(60.0) && avf::faster_than_game(75.0), "60 pictures a second");
    avf::g_at_50 = true;
    check(avf::game_rate() == 50 && avf::tick_ns() == 2e7 && !avf::faster_than_game(50.0) && avf::faster_than_game(60.0), "and 50");
}

void displays() {
    using qilin::host::even_refresh;
    using qilin::host::retrace_rate;
    const auto at100 = retrace_rate(100, 1, true, false, true), at50 = retrace_rate(50000, 1001, true, false, true);
    check(at100.locked && at100.every == 2 && at100.hz() == 50.0 && at50.locked && at50.every == 1, "50 Hz on a display of 50 or 100 Hz");
    const auto at60 = retrace_rate(60, 1, true, false, true), loose = retrace_rate(100, 1, false, false, true);
    check(!at60.locked && at60.hz() == 50.0 && !loose.locked && loose.hz() == 50.0, "elsewhere, and without vsync, the console's own 50");
    check(!retrace_rate(100, 1, true, false).locked && retrace_rate(60, 1, true, false).locked, "60 Hz as before");
    check(even_refresh(100.0, true) && even_refresh(200.0, true) && !even_refresh(60.0, true) && !even_refresh(100.0), "the fullscreen mode's choice");
}

std::string text(const char* bytes, bool japanese) { return avf::card_text(reinterpret_cast<const uint8_t*>(bytes), std::strlen(bytes), japanese).text; }

void letters() {
    const auto code = [](const char* c) { return avf::writes_shift_jis(reinterpret_cast<const uint8_t*>(c)); };
    check(code("GFZJ01") && !code("GFZE01") && !code("GFZP01"), "a Japanese release is told by its code");
    check(text("SUPER 1", false) == "SUPER 1" && text("SUPER 1", true) == "SUPER 1", "plain letters are the same in both");
    check(text("d\xE9" "j\xE0 \x93" "vu\x94 \x85", false) == "d\xC3\xA9" "j\xC3\xA0 \"vu\" ...", "a European one's accents and signs");
    check(text("\x82\x65\x81\x7C\x82\x79\x82\x85\x82\x92\x82\x8F\x81\x40\x82\x66\x82\x77", true) == "F-Zero GX", "full-width letters as ordinary ones");
    check(text("\x83\x5C\x83\x42" "A", true) == "??A", "a kana is one mark, also with a backslash in it");
    const uint8_t cut[] = {'A', 0x82};
    check(avf::card_text(cut, sizeof cut, true).text == "A?", "a character cut in two ends there");
    const uint8_t kana[] = {0x83, 0x5C, 0x83, 0x42, 0x83, 0x5C, 'A', 0};
    check(!avf::card_text(kana, sizeof kana, true).readable() && avf::card_text(cut, 1, true).readable(), "a line mostly of kana isn't shown");
}

}  // namespace

int main() {
    modes();
    timing();
    displays();
    letters();
    std::printf("%s\n", failures ? "FAILED" : "region test: all passed");
    return failures ? 1 : 0;
}
