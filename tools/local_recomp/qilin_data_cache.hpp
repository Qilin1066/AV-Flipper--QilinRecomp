#pragma once

#include <qilin/rt/cpu.hpp>

#include "gekko_data_cache.hpp"

namespace av_flipper {

inline qilin::rt::DataCacheHooks make_qilin_data_cache_hooks(GekkoDataCache& cache)
{
    return {
        &cache,
        [](void* context, bool enabled) {
            return static_cast<GekkoDataCache*>(context)->set_enabled(enabled).has_value();
        },
        [](void* context, std::uint32_t address, unsigned width, std::uint64_t& value) {
            const auto read = static_cast<GekkoDataCache*>(context)->read(address, width);
            if (!read) {
                return false;
            }
            value = *read;
            return true;
        },
        [](void* context, std::uint32_t address, unsigned width, std::uint64_t value) {
            return static_cast<GekkoDataCache*>(context)->write(address, width, value).has_value();
        },
        [](void* context, qilin::rt::DataCacheBlockOp operation, std::uint32_t address) {
            using Op = qilin::rt::DataCacheBlockOp;
            auto& model = *static_cast<GekkoDataCache*>(context);
            switch (operation) {
            case Op::zero: return model.zero_block(address).has_value();
            case Op::store: return model.store_block(address).has_value();
            case Op::flush: return model.flush_block(address).has_value();
            case Op::invalidate: return model.invalidate_block(address).has_value();
            case Op::touch: return model.touch_block(address).has_value();
            case Op::invalidate_all: return model.invalidate_all().has_value();
            }
            return false;
        },
    };
}

} // namespace av_flipper
