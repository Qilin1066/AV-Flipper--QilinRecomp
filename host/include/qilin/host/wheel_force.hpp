// Force feedback on a steering wheel: how a force the game asks for becomes what the wheel is told.
// Apart from SDL (devices.hpp has that part), so that it is checked without a wheel
// (host/tests/devices_test.cpp).
//
// A wheel can hurt a hand, so nothing the game says reaches it unlooked at: the force is held within
// kForceMost of what the wheel has, changes by at most kForceChange a second, and starts from none.
// The wheel is told to push for kForceMs only, asked again while the game goes on, so that a program
// that hangs or dies lets go of the wheel without doing anything.
#pragma once

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <optional>
#include <thread>

namespace qilin::host {

inline constexpr float kForceMost = 0.5f;     // the largest force, at strength 100, of what the wheel can give
inline constexpr float kForceChange = 4.0f;   // the most it changes in a second, of what the wheel can give
inline constexpr unsigned kForceMs = 250;     // how long one push lasts by itself
inline constexpr unsigned kForceRenewMs = 100, kForceStepMs = 4, kForceRefusedMs = 1000;

// A wheel's motor: devices.hpp's is SDL's, the test's is made up.
class ForceDevice {
public:
    ForceDevice() = default;
    ForceDevice(const ForceDevice&) = delete;
    ForceDevice& operator=(const ForceDevice&) = delete;
    virtual ~ForceDevice() = default;  // (stopped first)
    // A steady push along the steering axis, -1 to 1 of what it can give. `renew`: for kForceMs from
    // now; otherwise only the level changes. False if the wheel refuses.
    virtual bool push(float level, bool renew) = 0;
    virtual void stop() = 0;
};

class WheelForce {
public:
    // Called again and again with the time in ms. No `device`: there is none any more, and it isn't
    // spoken to. No `asked` (the motor off, the menu open...): it is stopped at once.
    void update(uint64_t now, ForceDevice* device, std::optional<float> asked, unsigned strength, bool reverse) {
        if (!device) {
            on_ = false, level_ = 0;
            return;
        }
        if (!asked || !std::isfinite(*asked) || strength == 0) return stop(device);
        if (refused_until_ > now) return;
        const bool first = !on_ || now - last_ >= kForceMs;  // (the last push has run out: from none again)
        if (first) level_ = sent_ = 0;
        const auto passed = static_cast<float>(first ? 0 : std::min<uint64_t>(now - last_, 50));
        const float want = std::clamp(*asked, -1.0f, 1.0f) * (static_cast<float>(std::min(strength, 100u)) / 100.0f) * (reverse ? -kForceMost : kForceMost);
        const float step = kForceChange * passed / 1000.0f;
        level_ += std::clamp(want - level_, -step, step);
        last_ = now;
        const bool renew = first || now - renewed_ >= kForceRenewMs;
        if (!renew && (now - told_ < kForceStepMs || level_ == sent_)) return;
        if (!device->push(level_, renew)) {
            device->stop();
            on_ = false, level_ = 0, refused_until_ = now + kForceRefusedMs;
            return;
        }
        on_ = true, sent_ = level_, told_ = now;
        if (renew) renewed_ = now;
    }
    void stop(ForceDevice* device) {
        if (on_ && device) device->stop();
        on_ = false, level_ = 0;
    }
    bool on() const { return on_; }

private:
    bool on_ = false;
    float level_ = 0, sent_ = 0;
    uint64_t last_ = 0, renewed_ = 0, told_ = 0, refused_until_ = 0;
};

// The program's end. The wheel is the main thread's to speak to, and the game's end, a restart, an
// error or a crash can come on any thread: end() asks the main thread to let go of the wheel, and
// waits until it has, or until the last push has run out by itself.
class ForceGuard {
public:
    void set_on(bool on) { on_.store(on, std::memory_order_release); }
    bool ended() const { return ended_.load(std::memory_order_acquire); }
    void end() {
        ended_.store(true, std::memory_order_release);
        for (unsigned ms = 0; on_.load(std::memory_order_acquire) && ms < kForceMs + 50; ms += 10) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }

private:
    std::atomic<bool> on_{false}, ended_{false};
};
inline ForceGuard g_force_guard;

}  // namespace qilin::host
