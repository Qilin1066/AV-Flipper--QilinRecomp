#pragma once

#include <qilin/rt/cpu.hpp>

#include "gekko_l2_cache.hpp"

#include <array>

namespace av_flipper {

struct QilinL2Context {
    GekkoL2Cache& cache;
    void* clock_context = nullptr;
    void (*advance_devices)(void*, std::uint32_t) = nullptr;
};

inline qilin::rt::L2CacheHooks make_qilin_l2_cache_hooks(QilinL2Context& context)
{
    return {
        &context,
        [](void* context, std::uint32_t ticks) {
            auto& state = *static_cast<QilinL2Context*>(context);
            state.cache.advance_cycles(ticks);
            if (state.advance_devices) {
                state.advance_devices(state.clock_context, ticks);
            }
            return true;
        },
        [](void* context, std::uint32_t physical, bool line_fill) {
            auto& model = static_cast<QilinL2Context*>(context)->cache;
            if (line_fill) {
                std::array<std::uint8_t, 32> bytes;
                return model.fill_sector(physical, bytes).has_value();
            }
            return model.read(physical, 4, true).has_value();
        },
        [](void* context, std::uint32_t& value) {
            value = static_cast<QilinL2Context*>(context)->cache.read_control();
            return true;
        },
        [](void* context, std::uint32_t value) {
            return static_cast<QilinL2Context*>(context)->cache.write_control(value).has_value();
        },
#ifdef QILIN_RUNTIME_CHECKED_CODE
        [](void* context, std::uint32_t physical, bool cacheable, std::span<std::uint8_t> bytes) {
            auto& model = static_cast<QilinL2Context*>(context)->cache;
            if (bytes.size() == 32) {
                return cacheable && model.fill_sector(physical, bytes.first<32>()).has_value();
            }
            if (bytes.size() != 4) {
                return false;
            }
            const auto word = model.read(physical, 4, cacheable);
            if (!word) {
                return false;
            }
            for (unsigned i = 0; i < 4; ++i) {
                bytes[i] = static_cast<std::uint8_t>(*word >> (24 - 8 * i));
            }
            return true;
        },
#endif
    };
}

} // namespace av_flipper
