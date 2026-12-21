#include "gekko_vector_snapshot.hpp"

#include <array>
#include <cstdlib>
#include <iostream>
#include <string_view>

namespace {

using av_flipper::diff_gekko_vectors;
using av_flipper::GekkoVectorSnapshotError;
using av_flipper::snapshot_gekko_vectors;

void require(bool condition, std::string_view description)
{
    if (!condition) {
        std::cerr << description << '\n';
        std::exit(1);
    }
}

} // namespace

int main()
{
    std::array<std::uint8_t, 0x1801> memory{};
    memory[0x0100] = 0x8A;
    memory[0x0200] = 0x6B;
    memory[0x0C07] = 0x7F;
    const auto initial = snapshot_gekko_vectors(std::span{memory}.first<0x1800>());
    require(initial.has_value(), "Accept a span ending exactly after the last vector slot");
    require(snapshot_gekko_vectors(std::span{memory}.first<0x17FF>())
                == std::unexpected(GekkoVectorSnapshotError::incomplete_backing),
            "Reject an incomplete final vector slot");
    require(diff_gekko_vectors(*initial, *initial).empty(), "Identical snapshots report no changes");

    // General low memory, reserved addresses and bytes after the vector area are out of scope.
    for (const auto offset : {0x0000, 0x00FF, 0x0A00, 0x0BFF, 0x0E00, 0x1400, 0x16FF, 0x1800}) {
        memory[offset] = 0x81;
    }
    const auto reserved_only = snapshot_gekko_vectors(memory);
    require(reserved_only.has_value() && diff_gekko_vectors(*initial, *reserved_only).empty(),
            "Ignore changes outside implemented Gekko vector slots");

    memory[0x0100] = 0xAA;
    memory[0x01FF] = 0xBB;
    memory[0x0C07] = 0;
    memory[0x17FF] = 0xCC;
    const auto installed = snapshot_gekko_vectors(memory);
    require(installed.has_value(), "Capture changes at probe exit");
    const auto changes = diff_gekko_vectors(*initial, *installed);
    require(changes.size() == 3, "Report every changed vector and only changed vectors");
    require(changes[0].region.physical_address == 0x0100 && changes[0].changed_bytes == 2 &&
                changes[0].first_changed == 0 && changes[0].end_changed == 0x100,
            "Count disjoint changes and bound the changed range within the correct slot");
    require(changes[1].region.physical_address == 0x0C00 && changes[1].changed_bytes == 1 &&
                changes[1].first_changed == 7 && changes[1].end_changed == 8,
            "Report a byte change to zero just as a change to any other value");
    require(changes[2].region.physical_address == 0x1700 && changes[2].changed_bytes == 1 &&
                changes[2].first_changed == 0xFF && changes[2].end_changed == 0x100,
            "Include the last byte of the final vector slot");

    memory.fill(0xFF);
    const auto all_installed = snapshot_gekko_vectors(memory);
    require(all_installed.has_value(), "Capture all vectors in the same snapshot");
    const auto full = diff_gekko_vectors(*initial, *all_installed);
    require(full.size() == av_flipper::gekko_vector_regions.size(), "Store changes for every slot at once");
    for (const auto& change : full) {
        require(change.changed_bytes == 0x100, "Each entire slot was changed");
    }
}
