// The disc drive's audio streaming: music the drive decodes itself and the audio interface mixes
// with the DMA's sound (the SDK's DTK library drives it). A track is a run of the disc: 32-byte
// blocks, each two channel headers (and copies of them) and 28 samples of 4-bit ADPCM for both
// channels, 0.6 ms of stereo at 48 kHz.
//
// The drive plays a track while the audio interface's stream clock runs, then goes on with the
// track it was told of last (the same one, if none: that is how it loops), or stops there if it
// was told to stop at the end. Positions here follow that clock whether or not the bytes have
// come from the disc: bytes that are late are silence, never a wait on the game's thread.
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

#include "qilin/rt/thread.hpp"

namespace avf {

// One channel of the drive's ADPCM.
struct StreamAdpcm {
    int32_t h1 = 0, h2 = 0;  // the last two outputs, times 64
    int16_t next(uint8_t header, unsigned nibble) {
        static constexpr int32_t c1[4] = {0, 0x3C, 0x73, 0x62}, c2[4] = {0, 0, -0x34, -0x37};
        const unsigned filter = header >> 4;
        const int32_t predicted = filter < 4 ? std::clamp((h1 * c1[filter] + h2 * c2[filter] + 32) >> 6, -0x200000, 0x1FFFFF) : 0;
        const int32_t step = static_cast<int16_t>(static_cast<uint16_t>(nibble << 12)) >> (header & 15);
        h2 = std::exchange(h1, step * 64 + predicted);
        return static_cast<int16_t>(std::clamp(h1 >> 6, -32768, 32767));
    }
};

// The disc's bytes, fetched ahead on a thread of their own.
class StreamBytes {
public:
    using Reader = bool (*)(uint64_t offset, uint8_t* out, size_t bytes);
    static constexpr uint32_t kChunk = 32768;
    using Chunk = std::shared_ptr<const std::vector<uint8_t>>;

    void set_reader(Reader reader) {
        const std::lock_guard lock(s_->mutex);
        s_->reader = reader;
    }
    // The chunks (by offset) needed now and soon, soonest first; the others are let go.
    void want(const std::vector<uint64_t>& chunks) {
        {
            const std::lock_guard lock(s_->mutex);
            if (s_->wanted == chunks) return;
            s_->wanted = chunks;
            std::erase_if(s_->have, [&](const auto& c) { return std::find(chunks.begin(), chunks.end(), c.first) == chunks.end(); });
            start();
        }
        s_->wake.notify_one();
    }
    Chunk get(uint64_t chunk) const {
        const std::lock_guard lock(s_->mutex);
        const auto found = s_->have.find(chunk);
        return found == s_->have.end() ? nullptr : found->second;
    }
    bool ready() {  // (asked again and again until it is)
        const std::lock_guard lock(s_->mutex);
        start();
        return std::all_of(s_->wanted.begin(), s_->wanted.end(), [&](uint64_t c) { return s_->have.contains(c); });
    }
    uint64_t failures() const {
        const std::lock_guard lock(s_->mutex);
        return s_->failures;
    }

private:
    struct Shared {
        std::mutex mutex;
        std::condition_variable wake;
        Reader reader = nullptr;
        std::vector<uint64_t> wanted;
        std::map<uint64_t, Chunk> have;
        uint64_t failures = 0;
        bool running = false;
    };
    // The thread, from the first chunk wanted (under the lock). Where the system has none to give, the
    // next call tries again: a stream waits for its bytes, it doesn't end the game.
    void start() {
        if (s_->running || !s_->reader || s_->wanted.empty()) return;
        try {
            qilin::rt::start_thread([s = s_] { fetch(*s); }).detach();
            s_->running = true;
        } catch (const std::system_error&) {
        }
    }
    // (Never ends: it sleeps while nothing is wanted, and owns what it uses.)
    static void fetch(Shared& s) {
        std::unique_lock lock(s.mutex);
        for (;;) {
            const auto missing = std::find_if(s.wanted.begin(), s.wanted.end(), [&](uint64_t c) { return !s.have.contains(c); });
            if (missing == s.wanted.end()) {
                s.wake.wait(lock);
                continue;
            }
            const uint64_t chunk = *missing;
            const Reader reader = s.reader;
            lock.unlock();
            auto bytes = std::make_shared<std::vector<uint8_t>>(kChunk);
            const bool ok = reader(chunk, bytes->data(), kChunk);
            if (!ok) std::fill(bytes->begin(), bytes->end(), uint8_t{0});  // (silence: a zero block)
            lock.lock();
            s.failures += !ok;
            if (std::find(s.wanted.begin(), s.wanted.end(), chunk) != s.wanted.end()) s.have[chunk] = std::move(bytes);
        }
    }
    std::shared_ptr<Shared> s_ = std::make_shared<Shared>();
};

// The drive's side: which track plays, and where it is.
class DiscStream {
public:
    static constexpr uint32_t kBlock = 32, kBlockSamples = 28;

    StreamBytes bytes;

    // A track the drive is about to be told of: if nothing plays, its first bytes are fetched now,
    // so that they are here when it starts (bytes.ready()).
    void expect(uint32_t offset, uint32_t length) {
        if (playing_) return;
        stop_at_end_ = false;
        next_ = {offset, length};
        start(next_);
        read_ahead();
    }
    void prepare(uint32_t offset, uint32_t length) {
        next_ = {offset, length};
        if (!playing_) {
            playing_ = true;
            stop_at_end_ = false;
            start(next_);
        }
        read_ahead();
    }
    void stop_at_end() { stop_at_end_ = playing_; }
    void cancel() {
        playing_ = stop_at_end_ = false;
        bytes.want({});
    }
    bool playing() const { return playing_; }
    // Where the drive is, as it reports it: the 32 KB block it reads (or stopped in).
    uint32_t address() const { return position() & ~(StreamBytes::kChunk - 1); }
    uint32_t track_start() const { return track_.offset; }
    uint32_t track_length() const { return track_.length; }
    uint64_t late_samples() const { return late_; }

    // The next sample pair. Silence once the drive has stopped, and where the bytes are late.
    std::array<int16_t, 2> next() {
        if (!playing_) return {};
        std::array<int16_t, 2> out{};
        const uint32_t in_block = static_cast<uint32_t>(sample_ % kBlockSamples);
        if (in_block == 0) load_block();
        if (have_block_) {
            const uint8_t b = block_[4 + in_block];
            out = {left_.next(block_[0], b & 15u), right_.next(block_[1], b >> 4)};
        } else {
            ++late_;
        }
        move(1);
        return out;
    }
    // Time passing with nobody listening.
    void skip(uint64_t samples) {
        while (samples && playing_) {
            const uint64_t n = std::min(samples, track_samples() - sample_);
            have_block_ = false;  // (silent to the end of the block it lands in)
            left_ = right_ = {};
            move(n);
            samples -= n;
        }
        if (playing_) read_ahead();
    }

private:
    struct Track {
        uint32_t offset = 0, length = 0;
    };
    uint64_t track_samples() const { return uint64_t{track_.length / kBlock} * kBlockSamples; }
    uint32_t position() const { return track_.offset + static_cast<uint32_t>(sample_ / kBlockSamples * kBlock); }
    void start(Track t) {
        track_ = t;
        sample_ = 0;
        left_ = right_ = {};
        have_block_ = false;
    }
    void move(uint64_t samples) {
        sample_ += samples;
        if (sample_ < track_samples()) return;
        if (stop_at_end_) return cancel();
        start(next_);
    }
    void load_block() {
        const uint32_t at = position(), chunk = at & ~(StreamBytes::kChunk - 1);
        if (!chunk_ || chunk_at_ != chunk || !have_block_) {
            read_ahead();
            chunk_ = bytes.get(chunk);
            chunk_at_ = chunk;
        }
        have_block_ = chunk_ != nullptr;
        if (have_block_) std::copy_n(chunk_->begin() + static_cast<std::ptrdiff_t>(at - chunk), kBlock, block_.begin());
    }
    // This chunk and the two that play after it, over the end of the track.
    void read_ahead() {
        std::vector<uint64_t> chunks;
        Track t = track_;
        uint64_t at = position();
        for (unsigned i = 0; i < 3; ++i) {
            const uint64_t chunk = at & ~uint64_t{StreamBytes::kChunk - 1};
            if (std::find(chunks.begin(), chunks.end(), chunk) == chunks.end()) chunks.push_back(chunk);
            at = chunk + StreamBytes::kChunk;
            if (at >= uint64_t{t.offset} + t.length) {
                if (stop_at_end_) break;
                t = next_;
                at = t.offset;
            }
        }
        bytes.want(chunks);
    }

    Track track_, next_;
    bool playing_ = false, stop_at_end_ = false, have_block_ = false;
    uint64_t sample_ = 0, late_ = 0;  // (sample_: in the track)
    StreamAdpcm left_, right_;
    std::array<uint8_t, kBlock> block_{};
    StreamBytes::Chunk chunk_;
    uint32_t chunk_at_ = 0;
};

// Brings the stream's samples (48 or 32 kHz) to the DMA's rate, to be added to its sound: a
// windowed sinc over 24 of them. Equal rates pass through unchanged.
class StreamMixer {
public:
    void restart(unsigned from, unsigned to) {
        step_ = from / kUnit, phases_ = to / kUnit;
        phase_ = 0;
        queue_.assign(kTaps, {});
        const double cutoff = from > to ? double(to) / from : 1.0;
        constexpr double pi = 3.14159265358979323846;
        for (unsigned p = 0; p < phases_; ++p) {
            double sum = 0;
            for (unsigned k = 0; k < kTaps; ++k) {
                const double x = double(k) - (kTaps / 2 - 1) - double(p) / phases_, w = std::cos(pi * x / (kTaps + 2));
                kernel_[p][k] = (x == 0.0 ? 1.0 : std::sin(pi * cutoff * x) / (pi * cutoff * x)) * w * w;
                sum += kernel_[p][k];
            }
            for (double& c : kernel_[p]) c /= sum;
        }
    }
    void push(int left, int right) { queue_.push_back({static_cast<float>(left), static_cast<float>(right)}); }
    // Adds what has been pushed to `frames` of interleaved sound.
    void add_to(int16_t* out, size_t frames) {
        size_t at = 0;
        for (size_t i = 0; i < frames && at + kTaps <= queue_.size(); ++i) {
            double sum[2] = {};
            for (unsigned k = 0; k < kTaps; ++k)
                for (unsigned c = 0; c < 2; ++c) sum[c] += kernel_[phase_][k] * double(queue_[at + k][c]);
            for (unsigned c = 0; c < 2; ++c)
                out[2 * i + c] = static_cast<int16_t>(std::clamp(static_cast<int>(out[2 * i + c]) + static_cast<int>(std::lround(sum[c])), -32768, 32767));
            phase_ += step_;
            at += phase_ / phases_;
            phase_ %= phases_;
        }
        queue_.erase(queue_.begin(), queue_.begin() + static_cast<std::ptrdiff_t>(std::min(at, queue_.size())));
    }
    size_t queued() const { return queue_.size(); }

private:
    static constexpr unsigned kTaps = 24, kUnit = 16000;  // both rates are multiples of 16 kHz
    unsigned step_ = 3, phases_ = 3, phase_ = 0;
    std::array<std::array<double, kTaps>, 3> kernel_{};
    std::vector<std::array<float, 2>> queue_;
};

}  // namespace avf
