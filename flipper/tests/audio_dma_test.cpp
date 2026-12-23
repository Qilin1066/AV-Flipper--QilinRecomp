// flipper_audio_dma_test: the audio interface's real registers and DMA clock (dsp.cpp) with
// made-up stereo buffers: the order of left and right, a buffer's end asking for the next, a stall
// of 150 ms (the buffer due is played, the interrupt comes at once, the next period starts
// then; none is lost or played twice), and the AI's sample counter across a change of the stream's rate and its interrupt, and the disc's
// audio stream (blocks made here) decoded, mixed in, held over a stall, looped and stopped. No game data, no
// microcode, no host device. (From Mario Kart: Double Dash!! QilinRecomp.)
#include <algorithm>
#include <cstring>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <thread>

#include "audio.hpp"
#include "device_harness.hpp"
#include "disc_stream.hpp"
#include "hw.hpp"
#include "music_ring.hpp"
#include "os.hpp"
#include "priority.hpp"

namespace {
std::vector<avf::MmioRange> ranges;
unsigned interrupts = 0, counter_interrupts = 0;
unsigned slow_answers = 0;   // so many of the next audio interrupts' handlers take 5 ms
unsigned played_in_handler = 0;  // buffers played while such a handler ran, before it could name the next
unsigned stalled_answers = 0;  // so many take 150 ms
int fills = 0;               // not 0: the handler fills a buffer with this number, counting up, and names it, two in turn
bool never_answers = false;  // the handler takes 2 ms and leaves its interrupt raised
uint32_t counter_seen = 0;
std::vector<int16_t> played;

// The disc: at 0x8000 and 0x10000, 32 KB tracks. Header 0x00 (no prediction, no shift): a nibble
// n is the sample n * 4096. The first track is 1 on the left and 2 on the right, the second 3 and -1.
bool disc_bytes(uint64_t offset, uint8_t* out, size_t bytes) {
    for (size_t i = 0; i < bytes; ++i) out[i] = (offset + i) % 32 < 4 ? 0 : offset + i < 0x10000 ? 0x21 : 0xF3;
    return true;
}
}  // namespace
namespace avf {
void map_mmio(const MmioRange& range) { ranges.push_back(range); }
uint32_t interrupt_mask() { return 0; }
void wake_idle() {}
int seen_waiting = -1;  // what main memory held when a transfer from ARAM waited for the GPU
void sync_decoder() { seen_waiting = *qilin::rt::guest_ptr(0x80104000u); }  // gpu.cpp's
bool set_this_thread_priority(Priority) { return true; }
bool call_interrupt_handler(qilin::rt::Cpu& c, uint32_t n) {
    if (n == 8) {  // as the SDK's handler: the flag written back as 1
        ++counter_interrupts;
        counter_seen = ranges[1].read(c, 0xCC006C08, 4);
        ranges[1].write(c, 0xCC006C00, ranges[1].read(c, 0xCC006C00, 4) | 8, 4);
        return true;
    }
    harness::check(n == 5, "the audio DMA's interrupt is number 5");
    ++interrupts;
    if (never_answers) {
        harness::now += harness::ms(2);
        for (auto& s : harness::sources) s.first();
        return true;
    }
    ranges[0].write(c, 0xCC00500A, 0x18, 2);  // AID acknowledged, its enable kept
    if (slow_answers) {
        --slow_answers;
        const size_t before = played.size();
        harness::now += harness::ms(5);
        for (auto& s : harness::sources) s.first();
        played_in_handler += played.size() != before;
    }
    if (stalled_answers) {
        --stalled_answers;
        harness::now += harness::ms(150);
        for (auto& s : harness::sources) s.first();
    }
    if (fills) {
        const uint32_t buffer = 0x00102000u + (fills & 1) * 0x1000u;
        for (uint32_t i = 0; i < 320; ++i) qilin::rt::poke16(0x80000000u + buffer + i * 2, static_cast<uint16_t>(fills));
        ++fills;
        ranges[0].write(c, 0xCC005030, buffer >> 16, 2), ranges[0].write(c, 0xCC005032, buffer & 0xFFFF, 2);
    }
    return true;
}
}  // namespace avf
int main(int argc, char** argv) {
    using namespace harness;
    namespace rt = qilin::rt;
    rt::init({{}, {}});
    auto c = rt::new_cpu();
    const bool stuck = argc > 1 && std::string(argv[1]) == "stuck";
    if (argc > 1 && !stuck) {
        (void)avf::dsp::physical(&c, 0x80000004, UINT32_MAX);
        return 1;
    }
    check(avf::dsp::physical(&c, 0x817FFFFF, 1) == rt::guest_ptr(0x817FFFFF),
          "the DSP can read the last byte of main memory");
    // AVF_AUDIO_DUMP: the sound played, as a WAV whose header is finished when the program ends
    // by before_exit (the game's every way out is std::_Exit, past atexit).
    const std::filesystem::path wav = std::filesystem::temp_directory_path() / ("avf-audio-dma-test-" + std::to_string(std::rand()) + ".wav");
#if defined(_WIN32)
    _wputenv_s(L"AVF_AUDIO_DUMP", wav.c_str());
#else
    setenv("AVF_AUDIO_DUMP", wav.c_str(), 1);
#endif
    avf::init_audio();
    avf::set_audio_sink([](const int16_t* lr, size_t frames, unsigned rate, void*) {
        check(rate == 32028 && frames == 160, "a DMA buffer of 20 blocks is 160 frames at the console's own 32 kHz");
        played.insert(played.end(), lr, lr + 2 * frames);
    }, nullptr);
    const auto write = [&](uint32_t offset, uint32_t v) { ranges[0].write(c, 0xCC005000 + offset, v, 2); };
    constexpr uint32_t a = 0x00100000, b = 0x00101000;
    for (uint32_t i = 0; i < 160; ++i) {
        rt::poke16(0x80000000 + a + i * 4, 200);
        rt::poke16(0x80000000 + a + i * 4 + 2, 100);
        rt::poke16(0x80000000 + b + i * 4, 400);
        rt::poke16(0x80000000 + b + i * 4 + 2, 300);
    }
    const auto ai_write = [&](uint32_t v) { ranges[1].write(c, 0xCC006C00, v, 4); };
    const auto counter = [&] { return ranges[1].read(c, 0xCC006C08, 4); };
    ai_write(0x40);  // the DMA at 32 kHz, the stream stopped
    write(0x0A, 0x10);
    write(0x30, a >> 16), write(0x32, a & 0xFFFF);
    write(0x36, 0x8000 | 20);
    deliver(c);
    check(interrupts == 1, "starting the DMA asks for the next buffer at once");
    write(0x30, b >> 16), write(0x32, b & 0xFFFF);
    advance(c, ms(5));
    check(played.size() == 320 && played[0] == 100 && played[1] == 200, "the DMA's right-then-left words come out left then right");
    check(interrupts == 2, "a buffer's end asks for the next");
    write(0x30, a >> 16), write(0x32, a & 0xFFFF);
    // A stall (pipelines compiling, the disc): nothing polls the timers for 150 ms, then once.
    now += ms(150);
    deliver(c);
    check(interrupts == 3, "after a stall the next buffer is asked for at once");
    // 160 samples of 54 MHz / 1686: 1264.5 ticks of the time base each.
    check(next_deadline() == now + 202320, "and the next period starts at that moment, 4.9956 ms long");
    const auto recovered = played.size();
    check(recovered == 640 && played[320] == 300 && played[321] == 400, "the buffer the stall overran is played: the next goes on from it");
    advance(c, ms(5));
    check(interrupts == 4 && played.size() == recovered + 320 && played[recovered] == 100 && played[recovered + 1] == 200,
          "the buffer loaded at the recovery plays as ever");
    // Interrupts off (the timers are polled, nothing is delivered) while three buffers' time passes.
    for (unsigned i = 0; i < 3; ++i) {
        now += ms(5);
        for (auto& s : sources) s.first();
    }
    check(played.size() == recovered + 2 * 320, "the next buffer isn't played before the game has answered for the last");
    deliver(c);
    check(interrupts == 7 && played.size() == recovered + 4 * 320, "then the sound catches up, asking for each buffer");
    // Always one buffer behind, for more than the 64 runs in a row that would mean a stuck interrupt.
    slow_answers = 100;
    now = next_deadline();
    deliver(c);
    check(slow_answers == 0 && interrupts >= 107 && played.size() == recovered + (interrupts - 3) * 320,
          "a long catching up isn't taken for a stuck interrupt, and each buffer brings one interrupt");
    check(played_in_handler == 0, "no buffer is played while the handler that names it still runs");
    // A game that numbers its buffers, two in turn: every number is heard once and in order, wherever
    // a stall of 150 ms falls: between two interrupts, before one is answered, and in its handler.
    {
        fills = 1;
        advance(c, ms(5)), advance(c, ms(5)), advance(c, ms(5));
        const size_t from = played.size();
        const auto stalls = [&](const char* where, auto stall) {
            const size_t before = played.size();
            stall();
            for (unsigned i = 0; i < 4; ++i) advance(c, ms(5));
            bool whole = played.size() >= before + 4 * 320;
            for (size_t i = before; i < played.size(); i += 320) whole &= played[i] == played[i - 320] + 1;
            check(whole, (std::string("no buffer is lost or heard twice over a stall ") + where).c_str());
        };
        stalls("between two interrupts", [&] { now += ms(150), deliver(c); });
        stalls("before the game answers", [&] {
            now = next_deadline();
            for (auto& s : sources) s.first();  // (raised, not delivered)
            now += ms(150);
            for (auto& s : sources) s.first();
            deliver(c);
        });
        stalls("in the handler, before it names the next buffer", [&] { stalled_answers = 1, now = next_deadline(), deliver(c); });
        check(played.size() > from && stalled_answers == 0, "(all three were)");
        fills = 0;
    }
    if (stuck) {  // stops the program (the test expects that)
        never_answers = true;
        now = next_deadline();
        deliver(c);
        return 0;
    }
    const unsigned caught_up = interrupts;
    write(0x36, 0);
    advance(c, ms(20));
    check(interrupts == caught_up, "stopping the DMA stops its clock");
    ai_write(0x41);  // running, the stream at 32 kHz
    const uint64_t started = now;
    advance(c, ms(10));
    check(avf::ai_counter_next_step() == UINT64_MAX, "a counter nobody reads says no loop is timing it");
    check(counter() == 320, "the AI's sample counter counts at 32 kHz");
    // AIInit times one step of the counter to within microseconds: a loop polling it must wake at
    // that step (os.cpp's poll_loop), not a millisecond's sleep after it (it retried for 30 s).
    check(avf::ai_counter_next_step() == started + (321 * 2529 + 1) / 2,
          "a counter just read says when it next moves on");
    now += avf::kTimerHz / 5000;  // 200 us with no read
    check(avf::ai_counter_next_step() == UINT64_MAX, "nor once nobody has read it for a while");
    now -= avf::kTimerHz / 5000;
    ai_write(0x43);  // the stream at 48 kHz, still running
    check(counter() == 320, "another stream rate keeps the count");
    advance(c, ms(10));
    check(counter() == 800, "only the time after it is counted at the new rate");
    ai_write(0x42);  // stopped, the rate kept
    advance(c, ms(10));
    check(counter() == 800, "a stopped counter keeps its count");
    check(avf::ai_counter_next_step() == UINT64_MAX, "a stopped counter says no step is coming");
    ai_write(0x4B);  // running at 48 kHz (bit 3 clears the counter's interrupt)
    advance(c, ms(3));
    avf::ai_line_up_clocks(c);
    check((ranges[1].read(c, 0xCC006C00, 4) & 0x43u) == 0x40u, "lining up the clocks leaves the counter stopped, the stream at 32 kHz and the DMA's rate");
    advance(c, ms(3));
    check(counter() == 0, "and the count at 0");
    ai_write(0x63);  // started again from 0
    advance(c, ms(3));
    check(counter() == 144, "a reset counts anew at the rate chosen");
    ai_write(0x63);
    constexpr uint64_t long_seconds = 200ull * 24 * 60 * 60;
    now += long_seconds * avf::kTimerHz;
    check(counter() == static_cast<uint32_t>(long_seconds * avf::kTimerHz / 843), "the AI sample counter tracks long runs modulo 32 bits");

    // The counter's interrupt: at the count asked for, once, and again only at a new one.
    ai_write(0x20);  // stopped, 32 kHz, from 0
    ranges[1].write(c, 0xCC006C0C, 100, 4);
    ai_write(0x05);  // running, the interrupt enabled
    advance(c, ms(3));
    check(counter_interrupts == 0, "no interrupt before the counter reaches the timing");
    advance(c, ms(1));
    check(counter_interrupts == 1 && counter_seen == 100, "the interrupt comes when the counter reaches the timing");
    check(!(ranges[1].read(c, 0xCC006C00, 4) & 8), "writing the flag clears it");
    advance(c, ms(50));
    check(counter_interrupts == 1, "and doesn't come again");
    ranges[1].write(c, 0xCC006C0C, counter() + 320, 4);
    avf::dsp_interrupt_enables(0x80000000u >> 8);
    advance(c, ms(20));
    check(counter_interrupts == 1, "not while the OS masks it");
    ai_write(0x08);  // stopped, disabled, the flag cleared
    avf::dsp_interrupt_enables(0xFFFFFFFFu);

    // The disc's stream.
    {
        check(avf::StreamAdpcm{}.next(0x04, 7) == 7 * 256, "the drive's ADPCM: the header's low half shifts the step");
        avf::StreamAdpcm a1;
        a1.next(0x10, 1);
        check(a1.next(0x10, 0) == 3840, "and its high half chooses the prediction: 60/64 of the last sample");
        avf::set_disc_stream_reader(disc_bytes);
        const auto ready = [] {
            for (int i = 0; i < 2000 && !avf::disc_stream_ready(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(1));
            check(avf::disc_stream_ready(), "the disc's reader thread fetches what is needed next");
        };
        for (uint32_t i = 0; i < 160; ++i) rt::poke32(0x80000000 + a + i * 4, (200u << 16) | 100u);  // right 200, left 100
        write(0x30, a >> 16), write(0x32, a & 0xFFFF);
        ai_write(0x42);  // the stream at 48 kHz, stopped; the DMA at 32 kHz
        ranges[1].write(c, 0xCC006C04, 0x80FF, 4);  // left 255, right 128
        write(0x36, 0x8000 | 20);
        rt::g_refuse_threads = 2;  // no thread for the disc's bytes, twice
        avf::disc_stream_expect(0x8000, 0x8000);
        check(!avf::disc_stream_ready() && rt::g_refuse_threads == 0, "without a thread to be had, the stream isn't ready");
        ready();
        check(!avf::disc_stream_playing(), "a track expected is fetched, and doesn't play");
        avf::disc_stream_prepare(0x8000, 0x8000);
        check(avf::disc_stream_ready(), "its first bytes are there when it is prepared");
        check(avf::disc_stream_playing() && avf::disc_stream_address() == 0x8000, "a track prepared is at its start");
        const size_t before = played.size();
        advance(c, ms(20));
        check(played.size() == before + 4 * 320 && played.back() == 200 && avf::disc_stream_address() == 0x8000,
              "it doesn't move while the AI's stream clock is stopped");
        ai_write(0x43);
        advance(c, ms(20));
        const size_t n = played.size();
        check(n == before + 8 * 320 && std::abs(played[n - 2] - (100 + 4080)) <= 1 && std::abs(played[n - 1] - (200 + 4096)) <= 1,
              "the stream plays into the DMA's sound at the AI's volume, left and right");
        // The track is 1024 blocks: 28672 samples, 596.8 ms. The next one asked for follows it.
        avf::disc_stream_prepare(0x10000, 0x8000);
        ready();
        check(avf::disc_stream_start() == 0x8000, "a track prepared while one plays waits for its end");
        // Two stalls of 150 ms, the second before the game answers: the stream stands still over them.
        const size_t stalled_at = played.size();
        now += ms(150);
        deliver(c);
        advance(c, ms(5));
        now = next_deadline();
        for (auto& s : sources) s.first();
        now += ms(150);
        for (auto& s : sources) s.first();
        deliver(c);
        advance(c, ms(5));
        bool even = played.size() >= stalled_at + 3 * 320;
        for (size_t i = stalled_at; i + 1 < played.size(); i += 2) even &= std::abs(played[i] - (100 + 4080)) <= 1 && std::abs(played[i + 1] - (200 + 4096)) <= 1;
        check(even, "the stream's sound has no hole after a stall");
        // A stall in which the game asks where the stream is before the DMA's interrupt comes: what it
        // tells the stream after that is heard in the next buffers, not a stall later.
        now += ms(150);
        (void)avf::disc_stream_address();
        deliver(c);
        ranges[1].write(c, 0xCC006C04, 0, 4);  // both volumes 0
        advance(c, ms(15));
        check(played.back() == 200 && played[played.size() - 2] == 100, "a volume set after a stall is heard at once");
        ranges[1].write(c, 0xCC006C04, 0x80FF, 4);
        advance(c, ms(15));
        check(std::abs(played.back() - (200 + 4096)) <= 1, "and so is the next");
        advance(c, ms(570) - (played.size() - stalled_at) / 320 * ms(5));
        check(avf::disc_stream_start() == 0x8000, "the first track plays to its end");
        advance(c, ms(20));
        check(avf::disc_stream_start() == 0x10000 && avf::disc_stream_length() == 0x8000 && std::abs(played[played.size() - 2] - (100 + 12240)) <= 1 &&
                  std::abs(played.back() - (200 - 2048)) <= 1,
              "then the next one plays");
        ready();
        advance(c, ms(600));
        check(avf::disc_stream_playing() && avf::disc_stream_address() == 0x10000, "which repeats");
        avf::disc_stream_stop_at_end();
        ready();
        advance(c, ms(600));
        check(!avf::disc_stream_playing() && played.back() == 200, "until told to stop at its end");
        avf::disc_stream_prepare(0x8000, 0x8000);
        avf::disc_stream_cancel();
        check(!avf::disc_stream_playing(), "a cancel stops it at once");
        write(0x36, 0);
        ai_write(0x40);
        deliver(c);
    }

    avf::dsp::trace::take_lateness();
    ai_write(0x40);
    write(0x36, 0x8000 | 20);
    deliver(c);
    check(avf::dsp::trace::take_lateness().poll_gap_us == 0,
          "the first poll after a DMA restart excludes the stopped interval");
    now += ms(2 * 60 * 60 * 1000);
    deliver(c);
    const auto late = avf::dsp::trace::take_lateness();
    check(late.poll_gap_us == UINT32_MAX && late.dma_late_us == UINT32_MAX,
          "long timing diagnostics saturate instead of rolling over");
    const auto remaining = [&] { return ranges[0].read(c, 0xCC00503A, 2); };
    check(remaining() == 19, "the reloaded buffer starts with all blocks remaining");
    now += uint64_t{1} << 58;
    check(remaining() == 0, "a long unpolled interval cannot make DMA blocks reappear");
    avf::before_exit();
    {
        std::ifstream in(wav, std::ios::binary);
        const std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        const auto le32 = [&](size_t at) {
            return bytes.size() < at + 4 ? 0u : uint32_t(uint8_t(bytes[at])) | uint32_t(uint8_t(bytes[at + 1])) << 8 |
                                                   uint32_t(uint8_t(bytes[at + 2])) << 16 | uint32_t(uint8_t(bytes[at + 3])) << 24;
        };
        const uint32_t data = static_cast<uint32_t>(played.size() * 2);
        check(bytes.size() == 44 + data && le32(40) == data && le32(4) == 36 + data,
              "AVF_AUDIO_DUMP: before_exit finishes the WAV's header with all the sound played");
    }
    std::error_code removed;
    std::filesystem::remove(wav, removed);
    // The audio RAM's transfers started by its registers: into main memory only once the GPU has read
    // what it was given; out of it at once.
    {
        const auto transfer = [&](bool to_main) {
            write(0x20, 0x0010), write(0x22, 0x4000), write(0x24, 0x0000), write(0x26, 0x5000), write(0x28, to_main ? 0x8000 : 0), write(0x2A, 0x20);
        };
        uint8_t* const memory = qilin::rt::guest_ptr(0x80104000u);
        std::memset(memory, 0x21, 32);
        transfer(false);
        check(avf::aram_base()[0x5000] == 0x21 && avf::seen_waiting == -1, "a transfer to ARAM doesn't wait for the GPU");
        std::memset(memory, 0xEE, 32);
        transfer(true);
        check(memory[0] == 0x21 && memory[31] == 0x21 && avf::seen_waiting == 0xEE, "one to main memory writes only once the GPU has read what it was given");
    }
    // The streamed music's ring, as F-Zero's library keeps it: a look takes out the halves gone through, the
    // next tick fills one. How many halves are filled while they play, long after a gap in the music:
    {
        const auto late_fills = [](bool guarded, int gap_from, int gap_ticks, bool look_twice, uint32_t step = 512) {
            constexpr uint32_t ring = avf::music_ring::kSamples, half = avf::music_ring::kHalf;
            uint32_t place = 0, marker = 0, filled = ring, next = 0;  // `next`: the half to fill, by its first sample
            int late = 0;
            const auto look = [&](uint32_t at) {
                if (guarded && !avf::music_ring::look_counts(at, marker, filled)) return;
                const uint32_t gone = (at > marker ? at - marker : ring - (marker - at)) / half * half;
                marker = (marker + gone) % ring;
                filled -= std::min(filled, gone);
            };
            for (int tick = 0; tick < 400; ++tick) {
                place = (place + step) % ring;
                look(place);
                if (look_twice && tick == 103) look(place);  // (on the ring's start, the half before not filled again yet)
                if (tick >= gap_from && tick < gap_from + gap_ticks) continue;
                if (filled > ring - half) continue;
                if (tick > 200 && place / half == next / half) ++late;
                next = (next + half) % ring, filled += half;
            }
            return late;
        };
        check(late_fills(false, 0, 0, false) == 0 && late_fills(true, 0, 0, false) == 0, "the music's ring is filled behind the voice");
        check(late_fills(false, 100, 0, true) > 20, "the library's second look at the same place puts it a half out");
        check(late_fills(true, 100, 0, true) == 0, "with that look left out it isn't");
        bool wrong = false, right = true;
        for (int gap = 1; gap < 30; ++gap) wrong |= late_fills(false, 100, gap, false) > 20, right &= late_fills(true, 100, gap, false) == 0;
        check(wrong && right, "after a gap of any length the ring is filled behind the voice again");
        // F-Zero AX's: the same library and ring, its 44.1 kHz tracks looked at once a frame (735 samples).
        wrong = false, right = late_fills(true, 0, 0, false, 735) == 0;
        for (int gap = 1; gap < 30; ++gap) wrong |= late_fills(false, 100, gap, false, 735) > 20, right &= late_fills(true, 100, gap, false, 735) == 0;
        check(wrong && right, "and at the pace of F-Zero AX's tracks");
    }
    std::puts(failures ? "FAILED" : "all passed");
    return failures ? 1 : 0;
}
