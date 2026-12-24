// Tilt from a controller's or a phone's motion sensors, without SDL (tested as it is).
//
// Every vector here is in the axes SDL gives a controller held in front of the player: x to the
// right, y up out of its face, z towards the player. Lying still, a sensor reads gravity as an
// acceleration upwards, so the accelerometer says which way is up; it is also shaken by every
// movement of the hands. The gyroscope says how fast the controller turns, without that noise, but
// what is added up from it drifts. UpFilter follows the gyroscope and lets the accelerometer pull it right.
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace qilin::host {

using Vec3 = std::array<float, 3>;

inline float dot(const Vec3& a, const Vec3& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
inline Vec3 cross(const Vec3& a, const Vec3& b) {
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}
// At length 1; false (and `v` as it was) for one with no direction.
inline bool normalise(Vec3& v) {
    const float length = std::sqrt(dot(v, v));
    if (!std::isfinite(length) || length < 1e-4f) return false;
    for (float& x : v) x /= length;
    return true;
}

// A phone's own axes (x to the right of the screen, y to its top and z out of it, as the phone is
// held the way it was made to be) as a controller's, for a picture turned by `quarter_turns`: how
// often the phone is turned a quarter to the left (counter-clockwise) from that way. The side of the
// screen nearest the player is a controller's nearest side, and out of the screen is up out of its face.
inline Vec3 phone_axes(const Vec3& v, int quarter_turns) {
    float right = v[0], top = v[1];
    switch (quarter_turns & 3) {
    case 1: right = -v[1], top = v[0]; break;
    case 2: right = -v[0], top = -v[1]; break;
    case 3: right = v[1], top = -v[0]; break;
    default: break;
    }
    return {right, v[2], -top};
}

class UpFilter {
public:
    void reset() { *this = UpFilter{}; }
    // Radians a second about each axis; when, in nanoseconds of the sensor's clock.
    void gyro(const Vec3& turn, uint64_t ns) {
        const float dt = step(gyro_at_, ns);
        if (!finite(turn)) return;
        gyro_seen_ = true;
        if (!known_ || dt <= 0) return;
        // What stands still in the room turns the other way in the controller's axes.
        const Vec3 moved = cross(turn, up_);
        Vec3 next = up_;
        for (std::size_t i = 0; i < 3; ++i) next[i] -= dt * moved[i];
        if (normalise(next)) up_ = next;
    }
    // Metres a second squared, gravity among it.
    void accelerometer(const Vec3& push, uint64_t ns) {
        const float dt = step(accelerometer_at_, ns);
        constexpr float kGravity = 9.80665f;
        const float strength = std::sqrt(dot(push, push)) / kGravity;
        Vec3 up = push;
        if (!finite(push) || !normalise(up)) return;
        if (!known_) {
            up_ = up, known_ = true;
            return;
        }
        // Shaken or thrown, it says little of which way is up.
        const float trust = gyro_seen_ ? 0.2f : 0.5f;
        if (std::fabs(strength - 1.0f) > trust) return;
        // With a gyroscope half a second is soon enough to take its drift out; without one the
        // accelerometer is all there is, and only its noise is smoothed.
        const float share = 1.0f - std::exp(-dt / (gyro_seen_ ? 0.5f : 0.06f));
        Vec3 next = up_;
        for (std::size_t i = 0; i < 3; ++i) next[i] += share * (up[i] - next[i]);
        up_ = normalise(next) ? next : up;  // (exactly the other way up: no way between the two)
    }
    bool known() const { return known_; }
    const Vec3& up() const { return up_; }

private:
    static bool finite(const Vec3& v) { return std::isfinite(v[0]) && std::isfinite(v[1]) && std::isfinite(v[2]); }
    // Seconds since the last, none for the first and at most a tenth (a sensor that stopped for a while).
    static float step(uint64_t& last, uint64_t ns) {
        const uint64_t since = last && ns > last ? ns - last : 0;
        last = ns;
        return std::min(static_cast<float>(static_cast<double>(since) * 1e-9), 0.1f);
    }
    Vec3 up_{0, 1, 0};
    bool known_ = false, gyro_seen_ = false;
    uint64_t gyro_at_ = 0, accelerometer_at_ = 0;
};

// How far a controller is tilted from the position called level, in degrees: right side down and
// far side down count up. Turning it like a page on a table is no tilt, and changes nothing.
struct Tilt {
    float right = 0, forward = 0;
};
inline Tilt tilt_between(const Vec3& level_up, const Vec3& up_now) {
    Vec3 level = level_up, up = up_now;
    if (!normalise(level) || !normalise(up)) return {};
    // Level's own axes: the controller's right side made to lie across `level`; held on its side, from the near side instead.
    Vec3 right{1, 0, 0};
    float along = level[0];
    for (std::size_t i = 0; i < 3; ++i) right[i] -= along * level[i];
    if (std::fabs(along) > 0.95f || !normalise(right)) {
        right = cross(level, {0, 0, 1});
        if (!normalise(right)) return {};
    }
    const Vec3 near_side = cross(right, level);
    const float x = -dot(up, right), y = dot(up, near_side), across = std::sqrt(x * x + y * y);
    if (across < 1e-6f) return {};
    const float degrees = std::atan2(across, dot(up, level)) * 57.29578f;
    return {x / across * degrees, y / across * degrees};
}

}  // namespace qilin::host
