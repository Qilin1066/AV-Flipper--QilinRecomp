#pragma once

#include "guest_bus.hpp"
#include "qilin/rt/cpu.hpp"

#include <cstdio>

namespace av_flipper {

inline qilin::rt::DataMmioHooks make_qilin_data_mmio_hooks(GuestBus& bus)
{
    return {
        &bus,
        [](void* context, std::uint32_t address, unsigned width, std::uint64_t& value) {
            const auto result = static_cast<GuestBus*>(context)->read(address, width);
            if (!result) {
                std::fprintf(stderr, "  rejected %u-byte MMIO read at 0x%08X\n", width,
                             static_cast<unsigned>(address));
                return false;
            }
            value = *result;
            return true;
        },
        [](void* context, std::uint32_t address, unsigned width, std::uint64_t value) {
            const auto result = static_cast<GuestBus*>(context)->write(address, width, value);
            if (!result) {
                std::fprintf(stderr, "  rejected %u-byte MMIO write at 0x%08X, value 0x%llX\n",
                             width, static_cast<unsigned>(address),
                             static_cast<unsigned long long>(value));
            }
            return result.has_value();
        },
    };
}

} // namespace av_flipper
