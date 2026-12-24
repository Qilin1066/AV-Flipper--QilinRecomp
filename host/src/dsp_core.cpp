// The DSP's hardware registers, its DMA and the ARAM sample accelerator: the
// slow paths behind dsp_core.hpp.
//
// 0xFFxx, as the microcode uses them (GameCube DSP User's Manual; the raw
// port's behaviour is Dolphin's Accelerator.cpp as fact):
//   C9 DSCR  bit 0 to the CPU, bit 1 instruction memory, bit 2 busy (never: a DMA is done at once)
//   CB DSBL  length in bytes; writing it does the DMA    CD DSPA  word address in the DSP
//   CE/CF    main memory address
//   D1 FORMAT (bits 0-1 the raw port's unit: 0 nibble, 1 byte, 2 word)
//   D3 ACDRAW a unit of ARAM at the current address, which then steps; written, it stores a word
//   D4/D5 start, D6/D7 end, D8/D9 current address (in units; bit 31 is set for writing)
//   DA predictor and scale, DB/DC sample history, DD decoded sample, DE gain, DF PCM input
//   FB DIRQ  bit 0: interrupt the CPU
//   FC/FD    mail to the CPU (FD sets "unread")    FE/FF  mail from the CPU (reading FF takes it)
#include "dsp_core.hpp"

#include <cmath>
#include <array>
#include <algorithm>
#include <bit>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#if defined(__SSE2__) || defined(_M_X64) || defined(__x86_64__)
#include <emmintrin.h>
#define QILIN_DSP_SWAP_SSE2 1
#elif defined(__ARM_NEON) || defined(_M_ARM64)
#include <arm_neon.h>
#define QILIN_DSP_SWAP_NEON 1
#endif

namespace qilin::dsp {

uint32_t ector_hash(const uint8_t* p, size_t n) {
    uint32_t h = 0;
    for (size_t i = 0; i < n; ++i) {
        h ^= p[i];
        h = (h << 3) | (h >> 29);
    }
    return h;
}

void Core::die(const char* what, uint32_t a, uint32_t b) const {
    char text[256];
    std::snprintf(text, sizeof text, what, a, b);
    if (fatal) fatal(user, text);
    std::fprintf(stderr, "dsp: %s\n", text);
    std::abort();
}
void Core::bad_pc() const {
    die("the DSP reached %04X, which the lifter did not take for code (microcode %08X)", pc, program ? program->hash : 0);
}

void Core::boot(const Program* p, uint16_t start) {
    r = Regs{};
    r.sr = kIE | kEIE;
    r.config = 0x04;
    std::memset(stack, 0, sizeof stack);
    std::memset(sp, 0, sizeof sp);
    std::memset(dram, 0, sizeof dram);
    std::memset(ifx, 0, sizeof ifx);
    acc_start = acc_end = acc_current = 0;
    acc_samples_stopped = acc_sample_exception = false;
    program = p;
    pc = start;
    ext_int = false;
    progress = true;
    idle_seen = false;
    idle_edge = 0xFFFF;
}

void Core::run() {
    waiting = false;
    for (;;) {
        if (halted || !program || stop) return;
        if (pc >= 0x8000) {
            if (run_rom_mixer(pc)) continue;
            if (!rom) die("the microcode jumped into the DSP's ROM at %04X", pc);
            if (!rom(user, *this, pc)) return;
            continue;
        }
        if (int_due(r.sr)) {
            r.sr = take_int(r.sr, pc);
            pc = 0x000E;
        } else if (sample_exception_due(r.sr)) {
            r.sr = take_sample_exception(r.sr, pc);
            pc = 0x000A;
        }
        program->run(*this);
        if (halted) return;
        if (pc < 0x8000) {
            waiting = true;
            return;
        }
    }
}

bool Core::idle_slow() {
    if (idle_seen && r == idle_regs && !std::memcmp(sp, idle_sp, sizeof sp) && !std::memcmp(stack, idle_stack, sizeof stack)) return true;
    idle_regs = r;
    std::memcpy(idle_sp, sp, sizeof sp);
    std::memcpy(idle_stack, stack, sizeof stack);
    idle_seen = true;
    return false;
}

uint16_t resampler_coefficient(uint16_t address) {
    static const auto table = [] {
        std::array<uint16_t, kResamplerFiltersEnd - kResamplerFilters> t{};
        constexpr double pi = 3.14159265358979323846, cutoffs[3] = {0.5, 0.75, 1.0};
        for (size_t f = 0; f < 3; ++f) {
            for (size_t phase = 0; phase < 128; ++phase) {
                // The output lies phase/128 of the way from the second tap to the third.
                double h[4], sum = 0;
                for (size_t k = 0; k < 4; ++k) {
                    const double x = double(k) - 1.0 - double(phase) / 128.0, y = pi * cutoffs[f] * x, w = std::cos(pi * x / 4.0);
                    h[k] = (y == 0.0 ? 1.0 : std::sin(y) / y) * w * w;
                    sum += h[k];
                }
                for (size_t k = 0; k < 4; ++k)
                    t[f * 0x200 + phase * 4 + k] = static_cast<uint16_t>(static_cast<int16_t>(std::lround(h[k] / sum * 32767.0)));
            }
        }
        return t;
    }();
    return table[address - kResamplerFilters];
}

uint16_t Core::rd_slow(uint16_t a) {
    if (a >= 0xFF00) return hw_read(a);
    if (a >= kResamplerFilters && a < kResamplerFiltersEnd) return resampler_coefficient(a);
    if (a < 0x1800) die("the microcode reads the DSP's coefficient ROM at %04X (at %04X): the ROM is not here", a, pc);
    die("the microcode reads data memory at %04X, where there is none", a);
}
void Core::wr_slow(uint16_t a, uint16_t v) {
    if (a >= 0xFF00) return hw_write(a, v);
    die("the microcode writes %04X to data memory at %04X, where there is no RAM", v, a);
}

uint16_t Core::hw_read(uint16_t a) {
    switch (a & 0xFF) {
        case 0xFC: return static_cast<uint16_t>(dsp_mail.load() >> 16);
        case 0xFD: return static_cast<uint16_t>(dsp_mail.load());
        case 0xFE: return static_cast<uint16_t>(cpu_mail.load() >> 16);
        case 0xFF:
            progress = true;
            return static_cast<uint16_t>(cpu_mail.fetch_and(0x7FFFFFFFu));
        case 0xC9: return ifx[0xC9] & ~uint16_t(4);
        case 0xD3: return accelerator_read();
        case 0xD4: return static_cast<uint16_t>(acc_start >> 16);
        case 0xD5: return static_cast<uint16_t>(acc_start);
        case 0xD6: return static_cast<uint16_t>(acc_end >> 16);
        case 0xD7: return static_cast<uint16_t>(acc_end);
        case 0xD8: return static_cast<uint16_t>(acc_current >> 16);
        case 0xD9: return static_cast<uint16_t>(acc_current);
        case 0xDD: return accelerator_sample();
        case 0xCB: case 0xCD: case 0xCE: case 0xCF: case 0xD1: case 0xD2: case 0xDA: case 0xDB: case 0xDC: case 0xDE:
        case 0xDF: case 0xEF:
            return ifx[a & 0xFF];
        default:
            if ((a & 0xF0) == 0xA0) return ifx[a & 0xFF];
            die("the microcode reads hardware register %04X (at %04X): not known", a, pc);
    }
}

void Core::hw_write(uint16_t a, uint16_t v) {
    progress = true;
    const unsigned n = a & 0xFF;
    switch (n) {
        case 0xFB:
            if ((v & 1) && irq) irq(user);
            return;
        case 0xFC: dsp_mail = (dsp_mail.load() & 0xFFFF) | (uint32_t(v & 0x7FFF) << 16); return;
        case 0xFD: dsp_mail = (dsp_mail.load() & 0x7FFF0000u) | v | 0x80000000u; return;
        case 0xCB:
            ifx[n] = v;
            dma();
            return;
        case 0xD3: accelerator_write(v); return;
        case 0xD4: acc_start = (acc_start & 0xFFFF) | (uint32_t(v) << 16); return;
        case 0xD5: acc_start = (acc_start & 0xFFFF0000u) | v; return;
        case 0xD6: acc_end = (acc_end & 0xFFFF) | (uint32_t(v) << 16); return;
        case 0xD7: acc_end = (acc_end & 0xFFFF0000u) | v; return;
        case 0xD8: acc_current = (acc_current & 0xFFFF) | (uint32_t(v) << 16); return;
        case 0xD9: acc_current = (acc_current & 0xFFFF0000u) | v; return;
        case 0xDA: ifx[n] = v & 0x7Fu; return;
        case 0xDC: acc_samples_stopped = false; ifx[n] = v; return;
        case 0xC9: case 0xCD: case 0xCE: case 0xCF: case 0xD1: case 0xD2: case 0xDB: case 0xDE:
        case 0xDF: case 0xEF:
            ifx[n] = v;
            return;
        default:
            if ((n & 0xF0) == 0xA0) {
                ifx[n] = v;
                return;
            }
            die("the microcode writes %04X to hardware register %04X: not known", v, a);
    }
}

// The four mixers in the DSP's ROM that the AX microcodes call. The ROM isn't here: what they do is
// taken from what the calling microcodes hand them and use afterwards, and from the tests.
//   81F9 one bus, 845D one bus with a ramp, 80E7 two buses, 8282 two buses with ramps
//   ar0 the samples (32); ar1 the volume and its step, the second bus's two words on; ar2 the bus
//   (32 values of two words, the high one first); ar3 the results' place, or with a ramp 32 words of
//   work area; ix0 and ix1 the second samples and the second bus.
// Back come axl0 and, for two buses, axh1: the high word of each bus's last product (AX's click
// remover keeps it). A ramp leaves the volume it has reached. No other register changes: one caller
// uses ix0 again without setting it.
namespace {

constexpr unsigned kMixerSamples = 32;

// Words of data memory as an address register with this wrap goes over them.
struct Words {
    uint16_t at, wrap;
    bool plain(unsigned count) const { return wrap == 0xFFFF && at + count <= 0x1000u; }  // one after another, in the RAM
};
struct MixerBus {
    Words samples, bus, results;
    uint16_t volume, step;
};

// Mixes one bus and gives its last product. `Plain`: all of its words are plain, as AX's always are.
// Volume times sample is 16.16, doubled unless AM is set, and the volume has no sign while SU is set.
// The bus's value is a whole number, so the product's whole part (rounded down) is added. The sum
// passes through the 40-bit accumulator 16 bits up, which keeps its low 24 bits, sign-extended; the
// high word then always fits, so SXM's saturation never shows in it. (That rounding and the 24 bits
// are known from this project's earlier version alone.)
template <bool Plain>
int64_t mix_bus(Core& c, const MixerBus& m, bool ramped, Words work) {
    const auto place = [](Words w, unsigned i) -> unsigned {
        if constexpr (Plain) return w.at + i;
        else return ar_add(w.at, w.wrap, static_cast<uint16_t>(i));
    };
    const auto get = [&c](unsigned a) -> uint16_t {
        if constexpr (Plain) return c.dram[a];
        else return c.rd(static_cast<uint16_t>(a));
    };
    const auto put = [&c](unsigned a, int32_t v) {
        if constexpr (Plain) c.dram[a] = static_cast<uint16_t>(v);
        else c.wr(static_cast<uint16_t>(a), static_cast<uint16_t>(v));
    };
    const bool no_sign = (c.r.sr & kSU) != 0, doubled = !(c.r.sr & kAM);
    const unsigned fraction = doubled ? 15 : 16;
    uint16_t volume = m.volume;
    int32_t product = 0;
    for (unsigned i = 0; i < kMixerSamples; ++i) {
        if (ramped) put(place(work, i), volume);
        product = (no_sign ? int32_t{volume} : int32_t{static_cast<int16_t>(volume)}) * static_cast<int16_t>(get(place(m.samples, i)));
        const uint32_t before = (uint32_t{get(place(m.bus, 2 * i))} << 16) | get(place(m.bus, 2 * i + 1));
        const uint32_t sum = before + static_cast<uint32_t>(product >> fraction);
        const int32_t kept = static_cast<int32_t>(sum << 8) >> 8;
        put(place(m.results, 2 * i), kept >> 16);
        put(place(m.results, 2 * i + 1), kept);
        volume = static_cast<uint16_t>(volume + m.step);
    }
    c.progress = true;
    return int64_t{product} * (doubled ? 2 : 1);
}

}  // namespace

bool Core::run_rom_mixer(uint16_t address) {
    bool ramped = false, two = false;
    switch (address) {
        case 0x81F9: break;
        case 0x845D: ramped = true; break;
        case 0x80E7: two = true; break;
        case 0x8282: ramped = two = true; break;
        default: return false;
    }
    const Words work{r.ar3, r.wr3};
    const auto mix = [&](uint16_t entry, Words samples, Words bus, Words results) {
        const uint16_t volume = rd(entry), step = ramped ? rd(ar_inc(entry, r.wr1)) : uint16_t{0};
        const MixerBus m{samples, bus, results, volume, step};
        const bool plain = samples.plain(kMixerSamples) && bus.plain(2 * kMixerSamples) && results.plain(2 * kMixerSamples) &&
                           (!ramped || work.plain(kMixerSamples));
        const int64_t product = plain ? mix_bus<true>(*this, m, ramped, work) : mix_bus<false>(*this, m, ramped, work);
        if (ramped) wr(entry, static_cast<uint16_t>(volume + kMixerSamples * step));
        return acm_sat(r.sr, product);
    };
    const Words bus{r.ar2, r.wr2};
    const uint16_t first = mix(r.ar1, {r.ar0, r.wr0}, bus, ramped ? bus : Words{r.ar3, r.wr3});
    if (two) {
        // (Index registers have no wrap of their own; the first bus's are used. They are all FFFF in practice.)
        const Words second{r.ix1, r.wr2};
        r.axh1 = mix(ar_add(r.ar1, r.wr1, 2), {r.ix0, r.wr0}, second, second);
    }
    r.axl0 = first;
    pc = pop(0);
    return true;
}

void Core::dma() {
    const uint32_t address = (uint32_t(ifx[0xCE]) << 16) | ifx[0xCF];
    const unsigned control = ifx[0xC9] & 3, words = ifx[0xCB] / 2, at = ifx[0xCD];
    if (control & 2) die("the microcode starts a DMA on its instruction memory (DSCR %04X) at %04X: not handled", ifx[0xC9], pc);
    if (at + words > 0x1000) die("a DSP DMA of %u words at %04X leaves the data RAM", words, at);
    if (!words) return;
    if (!memory) die("a DSP DMA with no main memory to reach");
    uint8_t* p = memory(user, address, words * 2);
    dma_bytes += words * 2;
    if (dma_hook) dma_hook(user, control, at, words, p);
    // Main memory is big-endian, so every word is turned round: AX moves every voice's parameter
    // block both ways every frame. Eight words at a time where the host has 16-byte vectors
    // (x86-64 always does, and ARM64's NEON), then four within a 64-bit integer, then one.
    uint16_t* d = dram + at;
    unsigned i = 0;
#if defined(QILIN_DSP_SWAP_SSE2)
    const auto* src = control & 1 ? reinterpret_cast<const uint8_t*>(d) : p;
    auto* dst = control & 1 ? p : reinterpret_cast<uint8_t*>(d);
    for (; i + 8 <= words; i += 8) {
        const __m128i v = _mm_loadu_si128(reinterpret_cast<const __m128i*>(src + 2 * i));
        _mm_storeu_si128(reinterpret_cast<__m128i*>(dst + 2 * i), _mm_or_si128(_mm_slli_epi16(v, 8), _mm_srli_epi16(v, 8)));
    }
#elif defined(QILIN_DSP_SWAP_NEON)
    const auto* src = control & 1 ? reinterpret_cast<const uint8_t*>(d) : p;
    auto* dst = control & 1 ? p : reinterpret_cast<uint8_t*>(d);
    for (; i + 8 <= words; i += 8) vst1q_u8(dst + 2 * i, vrev16q_u8(vld1q_u8(src + 2 * i)));
#endif
    if constexpr (std::endian::native == std::endian::little) {
        constexpr uint64_t kLow = 0x00FF00FF00FF00FFull;
        const auto swap = [](uint64_t v) { return ((v & kLow) << 8) | ((v >> 8) & kLow); };
        if (control & 1) {
            for (; i + 4 <= words; i += 4) {
                uint64_t v;
                std::memcpy(&v, d + i, 8);
                v = swap(v);
                std::memcpy(p + 2 * i, &v, 8);
            }
        } else {
            for (; i + 4 <= words; i += 4) {
                uint64_t v;
                std::memcpy(&v, p + 2 * i, 8);
                v = swap(v);
                std::memcpy(d + i, &v, 8);
            }
        }
    }
    for (; i < words; ++i) {
        if (control & 1) {
            p[2 * i] = static_cast<uint8_t>(d[i] >> 8);
            p[2 * i + 1] = static_cast<uint8_t>(d[i]);
        } else {
            d[i] = static_cast<uint16_t>((p[2 * i] << 8) | p[2 * i + 1]);
        }
    }
}

// Runs of samples. Between two places where something happens (an ADPCM frame's last sample, the
// end address) a run only decodes and steps, so its state is in locals and the coefficients are
// read once; the sample at such a place is accelerator_sample()'s.
unsigned Core::accelerator_samples(uint16_t* out, unsigned n) {
    if (acc_samples_stopped) {
        std::fill_n(out, n, uint16_t{0});
        return n;
    }
    const uint16_t format = ifx[0xD1];
    const unsigned source = (format >> 2) & 3u, unit = format & 3u, kind = (format >> 4) & 3u;
    const bool from_aram = source == 0 || source == 2, adpcm = source == 0;
    // (Reserved formats, and ADPCM in units other than nibbles, are left to accelerator_sample.)
    const bool plain = adpcm ? unit == 0 : kind != 3 && !(source == 2 && unit == 3);
    const auto s16 = [this](unsigned reg) { return int64_t{static_cast<int16_t>(ifx[reg])}; };
    const uint8_t* const sound = aram;
    const auto byte = [sound](uint32_t at) { return uint32_t{sound[at & (kAramSize - 1)]}; };

    unsigned given = 0;
    while (given < n) {
        uint32_t at = acc_current;
        unsigned count = plain && !(at & 0x40000000u) ? n - given : 0;
        if (source != 1) {
            if (adpcm) count = std::min(count, 15u - (at & 15u));
            count = std::min(count, acc_end - at);  // (an end behind is as good as none: it wraps to a large number)
        }
        if (count) {
            const uint16_t scale = ifx[0xDA];
            const unsigned pair = 0xA0u + ((scale >> 4) & 7u) * 2u;
            const int64_t k1 = s16(pair), k2 = s16(pair + 1);
            int64_t last = s16(0xDB), before = s16(0xDC);
            const auto keep = [&](int64_t sample) {
                before = last, last = sample;
                out[given++] = static_cast<uint16_t>(sample);
            };
            if (adpcm) {
                const int64_t step = int64_t{1} << (scale & 15u);
                for (const uint32_t to = at + count; at != to; ++at) {
                    const auto nibble = static_cast<int8_t>(byte(at / 2) << ((at & 1u) * 4)) >> 4;
                    keep(std::clamp<int64_t>(nibble * step + ((k1 * last + k2 * before + 1024) >> 11), -32768, 32767));
                }
            } else {
                const unsigned shift = kind == 0 ? 11 : kind == 1 ? 0 : 16;
                const int64_t gain = s16(0xDE);
                const auto pcm = [&](int64_t value) {
                    keep(static_cast<int16_t>(((gain * value) >> shift) + ((k1 * last) >> shift) + ((k2 * before) >> shift)));
                };
                const uint32_t to = at + count;
                if (source != 2)
                    for (const int64_t value = s16(0xDF); at != to; ++at) pcm(value);
                else if (unit == 0)
                    for (; at != to; ++at) pcm((byte(at / 2) >> ((~at & 1u) * 4)) & 15u);
                else if (unit == 1)
                    for (; at != to; ++at) pcm(byte(at));
                else
                    for (; at != to; ++at) pcm(static_cast<int16_t>((byte(at * 2) << 8) | byte(at * 2 + 1)));
            }
            ifx[0xDB] = static_cast<uint16_t>(last), ifx[0xDC] = static_cast<uint16_t>(before);
            if (source != 1) acc_current = at & ~0x40000000u;
            if (from_aram) aram_reads += count;
            progress = true;
            if (given == n) break;
        }
        out[given++] = accelerator_sample();
        if (acc_sample_exception) break;
    }
    return given;
}

uint16_t Core::accelerator_read() {
    const auto value = accelerator_unit(acc_current, ifx[0xD1] & 3u);
    if (++acc_current >= acc_end)
        die("the accelerator's raw port reached its end address %08X (at %04X): not handled", acc_end, pc);
    return value;
}

void Core::accelerator_write(uint16_t v) {
    ++aram_writes;
    if ((ifx[0xD1] & 3) != 2) die("the accelerator's raw port is written with format %04X: only words are known", ifx[0xD1]);
    const uint32_t a = acc_current, mask = static_cast<uint32_t>(kAramSize - 1);
    aram[(a * 2) & mask] = static_cast<uint8_t>(v >> 8);
    aram[(a * 2 + 1) & mask] = static_cast<uint8_t>(v);
    if (++acc_current >= acc_end)
        die("the accelerator's raw port reached its end address %08X (at %04X): not handled", acc_end, pc);
}

}  // namespace qilin::dsp
