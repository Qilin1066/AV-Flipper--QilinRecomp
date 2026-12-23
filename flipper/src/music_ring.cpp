// The streamed music's ring (music_ring.hpp): the library's look at how far a voice has played
// (game_MusicRingLook), left out where it would miscount.
//
// Its argument is the stream: the number of voices (a byte at +3), the marker (+4, -1 before the
// first look), and for each voice the AX voice (+8), its ring's first sample in audio memory (+0x18)
// and its buffer (+0x38), whose word at +0xC is how many bytes are filled. The last voice is looked at.
#include "music_ring.hpp"

#include <algorithm>
#include <vector>

#include "build.hpp"

namespace avf::music_ring {
namespace rt = qilin::rt;
namespace {

constexpr uint32_t kVoicePlace = 0x1B2;  // AXVPB's copy of the address the voice plays

void look(rt::Cpu& c) {
    const uint32_t stream = c.r[3], marker = rt::peek32(stream + 4);
    const unsigned voices = *rt::guest_ptr(stream + 3);
    if (marker != ~0u && voices >= 1 && voices <= 2) {
        const uint32_t last = stream + 4 * (voices - 1), voice = rt::peek32(last + 8);
        uint32_t filled = ~0u;
        for (unsigned i = 0; i < voices; ++i) filled = std::min(filled, rt::peek32(rt::peek32(stream + 0x38 + 4 * i) + 0xC) / 2);
        if (voice && !look_counts(rt::peek32(voice + kVoicePlace) - rt::peek32(last + 0x18), marker, filled)) return;
    }
    static const uint32_t place = build::at("game_MusicRingLook");
    rt::wrapped(place)(c);
}

constexpr build::Native kWrappers[] = {
    {"game_MusicRingLook", look, "the streamed music's look at how far it has played"},
};

}  // namespace

std::span<const rt::Provided> replacements() {
    static std::vector<rt::Provided> at;  // (the running build's addresses)
    return build::resolve_hooks(kWrappers, at);
}

}  // namespace avf::music_ring
