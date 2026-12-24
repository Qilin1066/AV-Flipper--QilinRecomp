// How often, and after how long, a read of the disc image that failed is tried again (dvd.cpp).
#pragma once

#include <chrono>

#include "qilin/rt/options.hpp"

namespace avf::dvd_retry {

inline constexpr unsigned kTimes = 6;
inline constexpr unsigned kFirstMs = 100;  // the wait before the first; each after it is twice as long

constexpr std::chrono::milliseconds wait(unsigned retry, unsigned first_ms) { return std::chrono::milliseconds(first_ms << retry); }
constexpr std::chrono::milliseconds whole(unsigned first_ms) {
    std::chrono::milliseconds sum{0};
    for (unsigned i = 0; i < kTimes; ++i) sum += wait(i, first_ms);
    return sum;
}
static_assert(whole(kFirstMs) == std::chrono::milliseconds(6300));

// AVF_DVD_RETRY_MS=<n>: another first wait, for tests (0 to 1000).
inline unsigned first_ms() {
    const auto value = qilin::rt::env_integer<unsigned>("AVF_DVD_RETRY_MS");
    return value && *value <= 1000 ? *value : kFirstMs;
}

}  // namespace avf::dvd_retry
