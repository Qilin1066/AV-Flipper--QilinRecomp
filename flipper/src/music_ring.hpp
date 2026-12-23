// The disc's streamed music in F-Zero GX and F-Zero AX (music_ring.cpp).
#pragma once
#include <cstdint>
#include <span>

#include "qilin/rt/system.hpp"

namespace avf::music_ring {

inline constexpr uint32_t kSamples = 0x1000, kHalf = kSamples / 2;  // a voice's ring in audio memory; it is filled a half at a time

// The library looks where a voice plays (`place`, 0 to 4095) and counts the halves it has gone through
// since `marker` (0 or 2048: the half it was in at the last look): each is taken out of the filled
// samples and filled again. Whether that count is right to make now:
// - the voice stands exactly on the marker: the library takes that for a whole ring played, not for none;
// - fewer samples are filled than would be taken out (the next half came late): the library moves its
//   marker all the same.
// After either it is a half out, and from then on fills the half that is playing: the start of every
// half is the sound of a ring before (93 ms), until the music stops. Left out, the look is made up
// for by the next: the place says how far the voice has gone.
constexpr bool look_counts(uint32_t place, uint32_t marker, uint32_t filled) {
    if (place >= kSamples || marker >= kSamples) return true;  // (not known here: the library's own answer)
    if (place == marker) return false;
    const uint32_t gone = (place - marker) % kSamples / kHalf * kHalf;
    return gone <= filled;
}

std::span<const qilin::rt::Provided> replacements();

}  // namespace avf::music_ring
