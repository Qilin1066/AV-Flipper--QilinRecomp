// The SDK's AX microcodes E2136399 and 07F88145 (their images' hashes; the second is a newer one),
// written for the job in C++ instead of lifted: the same programs as far as anything outside the
// DSP can tell. It runs on a dsp_core.hpp Core like a lifted program (Program::run), so the host's
// glue (mailboxes, the ROM's task loader, captures, the DSP's thread) is the same for both, and
// either can take over from the other at any point where the DSP waits for the CPU.
//
// What is the same: every mail and interrupt to the CPU, every DMA (its registers, order and
// data), the accelerator's registers, and data memory word for word, scratch included, after
// each run. What is not: the DSP's registers, except where the microcode keeps something in one
// across a wait for the CPU (the command list's length, the mails of a task switch), and the
// order of the reads from memory.
//
// Not here because the microcode can't do it either on this host (the lifted program stops with
// the same complaint): command 8, whose filter is in the DSP's coefficient ROM. The polyphase
// resampler's filters are in that ROM too; dsp_core.hpp has ours in their place.
//
// A third one, 4E8A8B21 (older; MusyX drives it), always runs lifted.
#pragma once

#include "dsp_core.hpp"

namespace qilin::dsp {

inline constexpr uint32_t kAxHash = 0xE2136399u, kAxBytes = 0x1EC0u;
inline constexpr uint32_t kAxNewHash = 0x07F88145u, kAxNewBytes = 0x1F20u;
inline constexpr uint32_t kAxOldHash = 0x4E8A8B21u, kAxOldBytes = 0x19E0u;
extern const Program kAxNative, kAxNewNative;

struct AxMicrocode {
    uint32_t hash, bytes;
    unsigned pb_words;      // a voice's parameter block, as the microcode reads it to 0x0B80
    const Program* native;  // null: it only runs lifted
};
// The one with this image, or null.
const AxMicrocode* ax_microcode(uint32_t hash, uint32_t bytes);

}  // namespace qilin::dsp
