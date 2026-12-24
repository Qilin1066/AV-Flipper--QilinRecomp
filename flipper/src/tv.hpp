// The TV modes VIConfigure is given (GXRenderModeObj's first word): which a console takes, their rate
// and their lines. Pure arithmetic, apart from vi.cpp so that it can be tested (tests/region_test.cpp).
#pragma once

#include <algorithm>
#include <cstdint>
#include <string>

namespace avf::tv {

// VI's formats (the bits above the scan mode's two).
inline constexpr uint32_t kNtsc = 0, kPal = 1, kEuRgb60 = 5, kArcade = 6;
inline constexpr uint32_t kInterlaced = 0, kDoubleStrike = 1, kProgressive = 2;

inline const char* name(uint32_t format) {
    switch (format) {
    case kNtsc: return "NTSC";
    case kPal: return "PAL";
    case 2: return "MPAL (Brazil)";
    case 3: return "a development board's NTSC";
    case 4: return "a development board's PAL";
    case kEuRgb60: return "EuRGB60";
    case kArcade: return "the arcade board's NTSC";
    default: return "unknown";
    }
}

// Why the console can't show a mode, or "" if it can. An NTSC console takes NTSC (the arcade board also
// a format of its own, with NTSC's lines and rate), a European one PAL and EuRGB60. PAL has no
// progressive scan; the fourth scan mode is for a 3D display that never came out.
inline std::string refused(uint32_t mode, bool european, bool arcade) {
    const uint32_t format = mode >> 2, scan = mode & 3;
    const bool taken = european ? format == kPal || format == kEuRgb60 : format == kNtsc || (arcade && format == kArcade);
    if (!taken)
        return "TV format " + std::to_string(format) + " (" + name(format) + ") on " +
               (european ? "a European console, which shows PAL (1) and EuRGB60 (5)" : "an NTSC console, which shows NTSC (0)");
    if (scan > kProgressive) return "scan mode 3 (a 3D display's), which isn't modelled";
    if (scan == kProgressive && format == kPal) return "PAL with progressive scan, which the console hasn't";
    return "";
}

// PAL's 50 fields a second; every other mode here has NTSC's 60000/1001.
inline constexpr bool at_50(uint32_t format) { return format == kPal; }
inline constexpr uint64_t field_ticks(bool at50, uint64_t timer_hz) { return at50 ? timer_hz / 50 : timer_hz * 1001 / 60000; }

// The line the beam is on, `since` ticks into a field of `period`: 262.5 lines a field (PAL 312.5),
// or 525 a picture with progressive scan.
inline constexpr uint32_t line_at(uint64_t since, uint64_t period, uint32_t format, bool progressive) {
    const uint64_t half_lines = progressive ? 1050 : at_50(format) ? 625 : 525;
    return static_cast<uint32_t>(since * half_lines / period / 2);
}

// How often the serial interface asks a steering wheel in a field, by SISetSamplingRate's setting (0
// to 11 ms): the SDK's two tables, which it chooses between by the mode's field rate.
inline constexpr unsigned wheel_polls(uint32_t setting, bool at50) {
    constexpr uint8_t ntsc[12] = {2, 19, 9, 6, 5, 4, 3, 3, 3, 2, 2, 2}, pal[12] = {2, 21, 11, 7, 6, 5, 4, 3, 3, 3, 3, 2};
    return (at50 ? pal : ntsc)[std::min(setting, 11u)];
}

}  // namespace avf::tv
