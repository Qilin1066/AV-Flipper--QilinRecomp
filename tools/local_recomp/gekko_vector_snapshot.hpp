#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>
#include <string_view>

namespace av_flipper {

struct GekkoVectorRegion {
    std::uint32_t physical_address;
    std::string_view name;
};

inline constexpr std::size_t gekko_vector_slot_size = 0x100;

// Low-prefix physical MEM1 slots for implemented vectors in IBM Gekko table 4-2.
// Reserved offsets and the high-prefix ROM region are outside this snapshot.
inline constexpr std::array gekko_vector_regions{
    GekkoVectorRegion{0x0100, "System reset"},
    GekkoVectorRegion{0x0200, "Machine check"},
    GekkoVectorRegion{0x0300, "Data storage"},
    GekkoVectorRegion{0x0400, "Instruction storage"},
    GekkoVectorRegion{0x0500, "External interrupt"},
    GekkoVectorRegion{0x0600, "Alignment"},
    GekkoVectorRegion{0x0700, "Program"},
    GekkoVectorRegion{0x0800, "Floating-point unavailable"},
    GekkoVectorRegion{0x0900, "Decrementer"},
    GekkoVectorRegion{0x0C00, "System call"},
    GekkoVectorRegion{0x0D00, "Trace"},
    GekkoVectorRegion{0x0F00, "Performance monitor"},
    GekkoVectorRegion{0x1300, "Instruction address breakpoint"},
    GekkoVectorRegion{0x1700, "Thermal management"},
};

using GekkoVectorSnapshot = std::array<
    std::array<std::uint8_t, gekko_vector_slot_size>, gekko_vector_regions.size()>;

enum class GekkoVectorSnapshotError { incomplete_backing };

struct GekkoVectorChange {
    GekkoVectorRegion region;
    std::size_t changed_bytes;
    std::size_t first_changed;
    std::size_t end_changed;
};

struct GekkoVectorChanges {
    std::array<GekkoVectorChange, gekko_vector_regions.size()> records{};
    std::size_t count = 0;

    std::size_t size() const noexcept { return count; }
    bool empty() const noexcept { return count == 0; }
    const GekkoVectorChange* begin() const noexcept { return records.data(); }
    const GekkoVectorChange* end() const noexcept { return records.data() + count; }
    const GekkoVectorChange& operator[](std::size_t index) const noexcept { return records[index]; }
};

// The span starts at physical zero. This samples backing bytes without draining
// cache state or assuming the contents are valid or executable handlers.
inline std::expected<GekkoVectorSnapshot, GekkoVectorSnapshotError> snapshot_gekko_vectors(
    std::span<const std::uint8_t> physical_mem1) noexcept
{
    constexpr auto required_size = gekko_vector_regions.back().physical_address + gekko_vector_slot_size;
    if (physical_mem1.size() < required_size) {
        return std::unexpected(GekkoVectorSnapshotError::incomplete_backing);
    }

    GekkoVectorSnapshot result{};
    for (std::size_t index = 0; index < result.size(); ++index) {
        const auto slot = physical_mem1.subspan(gekko_vector_regions[index].physical_address, gekko_vector_slot_size);
        std::ranges::copy(slot, result[index].begin());
    }
    return result;
}

// Records are sorted by physical address. First/end offsets bound changed bytes
// within each slot; the interval may also contain bytes that did not change.
inline GekkoVectorChanges diff_gekko_vectors(
    const GekkoVectorSnapshot& before, const GekkoVectorSnapshot& after) noexcept
{
    GekkoVectorChanges changes;
    for (std::size_t index = 0; index < gekko_vector_regions.size(); ++index) {
        GekkoVectorChange change{gekko_vector_regions[index], 0, gekko_vector_slot_size, 0};
        for (std::size_t offset = 0; offset < gekko_vector_slot_size; ++offset) {
            if (before[index][offset] != after[index][offset]) {
                ++change.changed_bytes;
                change.first_changed = std::min(change.first_changed, offset);
                change.end_changed = offset + 1;
            }
        }
        if (change.changed_bytes != 0) {
            changes.records[changes.count++] = change;
        }
    }
    return changes;
}

} // namespace av_flipper
