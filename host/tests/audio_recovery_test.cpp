// A failed audio driver must leave the game playable and permit a later retry.
#include <SDL3/SDL.h>  // (first: its intrin.h declares __cpuid, which the cpuid.h of thread.hpp's headers makes a macro)
#include "qilin/host/audio.hpp"
#include "qilin/rt/thread.hpp"
#include <cstdio>
#include <string>

namespace { struct AudioFailure {}; }
namespace qilin::host {
[[noreturn]] void die(const char*, ...) { throw AudioFailure{}; }
void note(const char*, ...) {}
}

int main() {
    using qilin::host::AudioOut;
    SDL_SetHintWithPriority(SDL_HINT_AUDIO_DRIVER, "qilin-no-such-driver", SDL_HINT_OVERRIDE);
    try {
        { AudioOut silent; if (silent.device_name() != "none") return 1; }
        if (SDL_WasInit(SDL_INIT_AUDIO)) return 1;
        {
            AudioOut recovering;
            SDL_SetHintWithPriority(SDL_HINT_AUDIO_DRIVER, "dummy", SDL_HINT_OVERRIDE);
            std::string note;
            for (unsigned i = 0; i < 9 && recovering.device_name() == "none"; ++i) {
                SDL_Delay(500);
                note = recovering.keep_playing();
            }
            if (recovering.device_name() == "none") { std::fprintf(stderr,"sound output never retried subsystem initialization\n"); return 1; }
            // Logged as a device that came, not as "none" that stopped.
            if (note.find("a device is connected: now on") == std::string::npos) {
                std::fprintf(stderr, "the recovery was logged as \"%s\"\n", note.c_str());
                return 1;
            }
        }
        if (SDL_WasInit(SDL_INIT_AUDIO)) { std::fprintf(stderr,"audio subsystem reference leaked after recovery\n"); return 1; }
    } catch (const AudioFailure&) {
        std::fprintf(stderr,"audio initialization stopped the game\n"); return 1;
    }
#if defined(_WIN32)
    {  // Exclusive mode without a thread to be had for the device: refused with the reason, for SDL to share it.
        qilin::rt::g_refuse_threads = 1;
        std::string why;
        const SDL_AudioSpec spec{SDL_AUDIO_S16, 2, 32000};
        if (qilin::host::wasapi::Exclusive::open("", spec, why) || why.empty() || qilin::rt::g_refuse_threads != 0) {
            std::fprintf(stderr, "exclusive mode without a thread: \"%s\"\n", why.c_str());
            return 1;
        }
    }
#endif
    SDL_Quit();
    return 0;
}
