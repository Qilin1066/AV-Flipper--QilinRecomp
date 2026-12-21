#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>
#include <string>

namespace av_flipper {

struct DolTextRange {
    std::uint32_t address = 0;
    std::uint32_t size = 0;
};

using DolTextRanges = std::array<DolTextRange, 7>;

// Load a big-endian DOL into guest_memory starting at guest_base and return its
// entry point. Initialized sections take precedence over BSS. Other bytes in
// guest_memory stay as they were. On validation failure, no bytes are written.
// If provided, text_ranges receives the validated text slots on success.
// The input and outputs must use separate storage.
std::expected<std::uint32_t, std::string> load_dol(
    std::span<const std::byte> image,
    std::uint32_t guest_base,
    std::span<std::byte> guest_memory,
    DolTextRanges* text_ranges = nullptr);

} // namespace av_flipper
