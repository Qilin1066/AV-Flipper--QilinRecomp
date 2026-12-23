// What holds a thread up, by name, in the log. A freeze is one thread waiting for something slow
// (the GPU, the drive the disc image is on, a file being saved); the log used to show only that
// the picture or the sound had stopped.
#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>

#include "qilin/rt/system.hpp"

namespace avf::held {

constexpr int64_t kLongNs = 250'000'000;  // a wait this long is said
constexpr unsigned kMost = 12;            // lines a run, of each kind

// Whether another line of this kind may be said: a kind that comes often leaves the others room.
// `kind` lives for the program, and is told by its address (past sixteen kinds, the last is shared).
inline bool may_say(const char* kind) {
    struct Kind {
        std::atomic<const char*> name{nullptr};
        std::atomic<unsigned> said{0};
    };
    static Kind kinds[16];
    Kind* k = &kinds[15];
    for (Kind& each : kinds) {
        const char* seen = nullptr;
        if (each.name.compare_exchange_strong(seen, kind, std::memory_order_relaxed) || seen == kind) {
            k = &each;
            break;
        }
    }
    return k->said.fetch_add(1, std::memory_order_relaxed) < kMost;
}
inline int64_t now_ns() {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

// Around a wait: `who` waits for `what` (both live for the program). Said once it is over.
class Wait {
public:
    Wait(const char* who, const char* what) : who_(who), what_(what), t0_(now_ns()) {}
    ~Wait() {
        const int64_t ns = now_ns() - t0_;
        if (ns >= kLongNs && may_say(what_))
            qilin::rt::log("held up: %s waited %lld ms for %s", who_, static_cast<long long>(ns / 1'000'000), what_);
    }
    Wait(const Wait&) = delete;
    Wait& operator=(const Wait&) = delete;

private:
    const char *who_, *what_;
    int64_t t0_;
};

}  // namespace avf::held
