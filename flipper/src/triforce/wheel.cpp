#include "triforce/wheel.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>

namespace avf::triforce {
namespace {
// How far the motor turns the wheel in the test, and how fast: the game pushes with 0x20 for 60
// frames each way, so both ends are reached; with less it creeps, one step a frame, so that the
// wheel can't jump over the middle.
constexpr int kTestEnd = 0x28, kForcePerStep = 0x10, kFastest = 4;
constexpr int kMiddle = 0x80;
}  // namespace

void WheelBoard::receive(std::span<const uint8_t> bytes, std::vector<uint8_t>& reply) {
    for (const uint8_t b : bytes) {
        if (b & 0x80) filled_ = 0;                // a command begins
        else if (filled_ == 0) continue;          // (the middle of one whose beginning was lost)
        buffer_[filled_++] = b;
        if (filled_ < buffer_.size()) continue;
        filled_ = 0;
        const uint8_t check = (buffer_[0] ^ buffer_[1] ^ buffer_[2]) & 0x7F;
        if (check != buffer_[3]) {
            problem_ = "a command to the wheel's motor has a wrong check byte";
            return;
        }
        command(buffer_[0] & 0x7F, buffer_[1], buffer_[2]);
        reply.insert(reply.end(), {0, 0, 0, 0});  // well, nothing to report, and the check
    }
}

void WheelBoard::command(uint8_t code, uint8_t a, uint8_t b) {
    switch (code) {
        case 0x7F:  // reset
            on_ = false;
            force_ = 0;
            position_ = 0;
            testing_ = true;
            return;
        case 0x00: on_ = b != 0; return;
        case 0x04: force_ = std::clamp((a << 7 | b) - kMiddle, -kMiddle, kMiddle); return;
        case 0x03:  // the first of the settings the game sends once the wheel is back in the middle
            testing_ = false;
            return;
        // The spring's, the damping's and the limits' strengths, and asking for the status:
        // nothing the host's wheel is told.
        case 0x01: case 0x02: case 0x06: case 0x07: case 0x09: case 0x0A: case 0x0B:
        case 0x70: case 0x7A: case 0x7C: return;
        default: break;
    }
    char text[96];
    std::snprintf(text, sizeof text, "the game sent the wheel's motor command %02X, which isn't known", static_cast<unsigned>(code));
    problem_ = text;
}

void WheelBoard::step() {
    if (!testing_ || force_ == 0) return;
    const int by = std::clamp(std::abs(force_) / kForcePerStep, 1, kFastest);
    position_ = std::clamp(position_ + (force_ > 0 ? -by : by), -kTestEnd, kTestEnd);
}

float WheelBoard::force() const {
    return on_ ? static_cast<float>(-force_) / static_cast<float>(kMiddle) : 0.0f;
}

}  // namespace avf::triforce
