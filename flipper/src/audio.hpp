// Sound: the DSP's and the audio interface's registers and ARAM (dsp.cpp),
// under the game's AX microcode, written natively (dsp_ax.hpp) where there is a
// native one, or lifted (always with AVF_AX=lifted), on dsp_core.hpp's DSP. The game's AX, AI and DSP
// libraries are lifted and drive this hardware unchanged.
#pragma once

#include <cstddef>
#include <cstdint>

#include "qilin/rt/system.hpp"

namespace qilin::dsp {}

namespace avf {

// Map the DSP (0xCC005000) and AI (0xCC006C00) registers; init_hardware calls it.
void init_audio();

// The OS's interrupt mask changed: set the DSP control register's enables
// for interrupts 5, 6 and 7 (AI DMA, ARAM, DSP) to match, as the OS does.
void dsp_interrupt_enables(uint32_t os_mask);

// A loop reading the AI's sample counter, timing its next step to a few microseconds, as the SDK's
// __AI_SRC_INIT did before ai_line_up_clocks took its place: the time base at which the running counter steps next, if it was read in
// the last 100 microseconds, else UINT64_MAX. poll_loop wakes then, on time.
uint64_t ai_counter_next_step();
// __AI_SRC_INIT, inside the SDK's AISetStreamSampleRate family: on the console it starts the sample
// counter at 32 and then 48 kHz over and over until one step comes at the right moment, to line up two
// hardware clocks. There is only one clock here. Lifted, it needed a step measured to within 8 us and
// tried until it had one: on a loaded PC that could take long, and with the clock sped up it never
// ended (F-Zero AX at 13 times and over). This leaves the registers as it does and measures nothing.
void ai_line_up_clocks(qilin::rt::Cpu& c);

// The disc drive's audio streaming (disc_stream.hpp), for the DVD library's stream commands
// (dvd.cpp): music the drive plays from the disc by itself, mixed into the DMA's sound at the
// AI's stream volume while the AI's stream clock runs. For the game's threads only; none of
// these waits for the disc. The queue and the callbacks are the caller's.
//   prepare: starts the track if none plays; else it plays when the one playing ends (a track
//   repeats until told otherwise). Bytes on the disc, multiples of 32.
void disc_stream_prepare(uint32_t disc_offset, uint32_t bytes);
//   expect: a prepare is coming. If nothing plays, the track's first bytes are fetched, and
//   disc_stream_ready() says when they have come: a track prepared before that starts silent.
void disc_stream_expect(uint32_t disc_offset, uint32_t bytes);
void disc_stream_stop_at_end();
void disc_stream_cancel();
bool disc_stream_playing();
uint32_t disc_stream_address();  // where on the disc the drive reads (or stopped), to 32 KB
uint32_t disc_stream_start();    // the track playing
uint32_t disc_stream_length();
bool disc_stream_ready();        // the next bytes to play have come from the disc
// Reads the disc's bytes; false if it couldn't. Called on a host thread of the stream's own.
using DiscStreamReader = bool (*)(uint64_t offset, uint8_t* out, size_t bytes);
void set_disc_stream_reader(DiscStreamReader reader);

// Where the audio DMA's samples go: interleaved left, right, host byte
// order, at `rate` Hz. Called on a guest thread. Without a sink, sound is
// computed and discarded (headless).
using AudioSink = void (*)(const int16_t* left_right, size_t frames, unsigned rate, void* user);
void set_audio_sink(AudioSink sink, void* user);

// What the DSP did, counted since the start (all cheap enough to count always).
//   ax_lists: command lists the AX library sent (its 0xBABE mail, one an AX frame);
//   ax_frames: frames the microcode reported done (its mail DCD10002);
//   voice_frames: voices the microcode mixed, summed over frames (parameter blocks it read
//   with the voice running); voices_max: the most in one frame since audio_report() last ran;
//   late_buffers: DMA buffers that started playing with no AX frame finished since the one
//   before (the AX frame was late: the buffer repeats old samples), and stalls the DMA skipped.
struct AudioStats {
    uint64_t dma_periods = 0, frames = 0, ax_lists = 0, ax_frames = 0, voice_frames = 0, late_buffers = 0;
    uint64_t mails_in = 0, mails_out = 0, dsp_runs = 0;
    unsigned voices_max = 0;
    uint64_t dsp_ns = 0;  // host time spent in the microcode
    uint32_t ucode_crc = 0;
};
const AudioStats& audio_stats();
// The periodic report's lines on sound (vi.cpp, every 5 s): what AX asked of the DSP since the
// last one, and the DSP's host time.
void audio_report();

// ARAM: the 16 MB of audio memory behind the DSP, as bytes at their ARAM
// addresses. The DSP's accelerator reads sample data from it; the AR library
// (or its replacement) fills it. Zeroed at start; valid for the program's life.
inline constexpr size_t kAramSize = 16u << 20;
uint8_t* aram_base();

namespace dsp {
// The DSP core and the lifted microcode are the shared ones (host/src/dsp_core.hpp,
// qilin::dsp); what follows is this game's glue around them.
using namespace qilin::dsp;

// Guest memory at a physical address (the segment bits are ignored).
uint8_t* physical(qilin::rt::Cpu* c, uint32_t address, uint32_t size);

// Development: AVF_AUDIO_DUMP and AVF_AUDIO_TRACE (dsp_trace.cpp). init() is true if either is set.
namespace trace {
bool init();
void event(const char* what, uint32_t value);
// AVF_AUDIO_TRACE: something the game did to the disc's stream, with `at`, the frame of the sound
// played (and so of the dump) it happens at. Never limited, unlike event().
void stream(const char* what, uint32_t a, uint32_t b, uint64_t at);
void samples(const int16_t* left_right, size_t frames, unsigned rate);
void dma(unsigned control, unsigned at, unsigned words, const uint8_t* main, bool voice);
void mail_from_dsp(uint32_t mail);
void mail_to_dsp(uint32_t mail, bool lifted);
void interrupt_dsp(uint32_t waiting_mail);
// The worst, in microseconds, since last asked (dsp.cpp): the timers not polled; a finished DMA
// buffer noticed late; from the AI DMA interrupt to AX's command list for the next frame.
struct Lateness {
    uint32_t poll_gap_us, dma_late_us, request_us;
};
Lateness take_lateness();
}  // namespace trace
}  // namespace dsp

}  // namespace avf
