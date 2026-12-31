// What the display reads through SDL besides the controllers' buttons and sticks: their motion
// sensors (or the phone's own), and the wheels, pedals and other joysticks that are no controllers.
// Apart from the display, so that both are tested with SDL's virtual devices and without a window
// (devices_test.cpp).
#pragma once

#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "qilin/host/joystick.hpp"
#include "qilin/host/motion.hpp"
#include "qilin/host/wheel_force.hpp"

namespace qilin::host {

// A device's identity without its number among several of a kind: its GUID, and its serial or name
// in hexadecimal, which keeps any character safe in the settings file (#, commas and spaces).
inline std::string device_family(SDL_GUID guid, const char* serial, const char* name) {
    char text[33]{};
    SDL_GUIDToString(guid, text, sizeof text);
    const bool numbered = serial && *serial;
    std::string key = std::string(text) + (numbered ? ":s:" : ":n:");
    constexpr char hex[] = "0123456789abcdef";
    if (const char* identity = numbered ? serial : name)
        for (const unsigned char* at = reinterpret_cast<const unsigned char*>(identity); *at; ++at) key += hex[*at >> 4], key += hex[*at & 15];
    return key;
}

// A controller's sensors. A pair of Joy-Cons has a set in each half: the pair's own, or the right one's.
class PadMotion {
public:
    static bool has(SDL_Gamepad* pad) { return find(pad, kAccelerometers) != SDL_SENSOR_INVALID; }
    void set(SDL_Gamepad* pad, bool on) {
        if (on == on_) return;
        on_ = on;
        up_.reset();
        if (on) accelerometer_ = find(pad, kAccelerometers), gyro_ = find(pad, kGyros);
        for (const SDL_SensorType type : {accelerometer_, gyro_})
            if (type != SDL_SENSOR_INVALID) SDL_SetGamepadSensorEnabled(pad, type, on);
    }
    void take(const SDL_GamepadSensorEvent& e) {
        if (!on_) return;
        const Vec3 v{e.data[0], e.data[1], e.data[2]};
        if (e.sensor == accelerometer_) up_.accelerometer(v, e.sensor_timestamp);
        else if (e.sensor == gyro_) up_.gyro(v, e.sensor_timestamp);
    }
    std::optional<Vec3> up() const { return on_ && up_.known() ? std::optional<Vec3>(up_.up()) : std::nullopt; }

private:
    static constexpr SDL_SensorType kAccelerometers[] = {SDL_SENSOR_ACCEL, SDL_SENSOR_ACCEL_R, SDL_SENSOR_ACCEL_L};
    static constexpr SDL_SensorType kGyros[] = {SDL_SENSOR_GYRO, SDL_SENSOR_GYRO_R, SDL_SENSOR_GYRO_L};
    static SDL_SensorType find(SDL_Gamepad* pad, const SDL_SensorType (&types)[3]) {
        for (const SDL_SensorType type : types)
            if (SDL_GamepadHasSensor(pad, type)) return type;
        return SDL_SENSOR_INVALID;
    }
    UpFilter up_;
    SDL_SensorType accelerometer_ = SDL_SENSOR_INVALID, gyro_ = SDL_SENSOR_INVALID;
    bool on_ = false;
};

// How often a phone is turned a quarter to the left from the way it was made to be held.
inline int quarter_turns(SDL_DisplayOrientation natural, SDL_DisplayOrientation now) {
    const auto quarters = [](SDL_DisplayOrientation o) {
        switch (o) {
        case SDL_ORIENTATION_LANDSCAPE: return 1;  // (its right side up)
        case SDL_ORIENTATION_PORTRAIT_FLIPPED: return 2;
        case SDL_ORIENTATION_LANDSCAPE_FLIPPED: return 3;
        default: return 0;
        }
    };
    return (quarters(now) - quarters(natural)) & 3;
}

// The phone's or tablet's own sensors.
class PhoneMotion {
public:
    ~PhoneMotion() { set(false); }
    PhoneMotion() = default;
    PhoneMotion(const PhoneMotion&) = delete;
    PhoneMotion& operator=(const PhoneMotion&) = delete;
    void set(bool on) {
        if (on == on_) return;
        on_ = on;
        up_.reset();
        if (!on) {
            for (SDL_Sensor* sensor : {accelerometer_, gyro_})
                if (sensor) SDL_CloseSensor(sensor);
            accelerometer_ = gyro_ = nullptr;
            if (started_) SDL_QuitSubSystem(SDL_INIT_SENSOR);
            started_ = false;
            return;
        }
        started_ = SDL_InitSubSystem(SDL_INIT_SENSOR);
        int count = 0;
        SDL_SensorID* ids = started_ ? SDL_GetSensors(&count) : nullptr;
        for (int i = 0; ids && i < count; ++i) {
            const SDL_SensorType type = SDL_GetSensorTypeForID(ids[i]);
            if (type == SDL_SENSOR_ACCEL && !accelerometer_) accelerometer_ = SDL_OpenSensor(ids[i]);
            else if (type == SDL_SENSOR_GYRO && !gyro_) gyro_ = SDL_OpenSensor(ids[i]);
        }
        SDL_free(ids);
    }
    bool has() const { return accelerometer_ != nullptr; }
    void take(const SDL_SensorEvent& e, int turns) {
        if (!on_) return;
        if (turns != turns_) turns_ = turns, up_.reset();  // the picture turned over: every axis is another
        const Vec3 v = phone_axes({e.data[0], e.data[1], e.data[2]}, turns);
        if (accelerometer_ && e.which == SDL_GetSensorID(accelerometer_)) up_.accelerometer(v, e.sensor_timestamp);
        else if (gyro_ && e.which == SDL_GetSensorID(gyro_)) up_.gyro(v, e.sensor_timestamp);
    }
    std::optional<Vec3> up() const { return on_ && up_.known() ? std::optional<Vec3>(up_.up()) : std::nullopt; }

private:
    UpFilter up_;
    SDL_Sensor* accelerometer_ = nullptr;
    SDL_Sensor* gyro_ = nullptr;
    int turns_ = 0;
    bool on_ = false, started_ = false;
};

// A wheel's motor through SDL's haptics: one constant force along the steering axis.
class SdlForce final : public ForceDevice {
public:
    // Whether a push on a wheel of this maker ends by itself if this program doesn't live to end it (wheel_force.hpp).
    static constexpr bool ends_with_program(Uint16 vendor, bool mac) { return !mac || vendor != 0x046D; }
    static bool may_push(SDL_Joystick* joystick) {
#if defined(__APPLE__)
        constexpr bool mac = true;
#else
        constexpr bool mac = false;
#endif
        return ends_with_program(SDL_GetJoystickVendor(joystick), mac);
    }
    // None if the wheel takes no such force.
    static std::unique_ptr<ForceDevice> open(SDL_Joystick* joystick) {
        if (!may_push(joystick) || !SDL_IsJoystickHaptic(joystick) || !SDL_InitSubSystem(SDL_INIT_HAPTIC)) return nullptr;
        SDL_Haptic* const haptic = SDL_OpenHapticFromJoystick(joystick);
        if (haptic && (SDL_GetHapticFeatures(haptic) & SDL_HAPTIC_CONSTANT)) return std::unique_ptr<ForceDevice>(new SdlForce(haptic));
        if (haptic) SDL_CloseHaptic(haptic);
        SDL_QuitSubSystem(SDL_INIT_HAPTIC);
        return nullptr;
    }
    ~SdlForce() override {
        SdlForce::stop();
        SDL_CloseHaptic(haptic_);
        SDL_QuitSubSystem(SDL_INIT_HAPTIC);
    }
    bool push(float level, bool renew) override {
        SDL_HapticEffect effect;
        std::memset(&effect, 0, sizeof effect);  // (all of the union: {} may set its first member alone)
        effect.constant.type = SDL_HAPTIC_CONSTANT;
        effect.constant.direction.type = SDL_HAPTIC_STEERING_AXIS;
        effect.constant.length = kForceMs;
        effect.constant.level = static_cast<Sint16>(std::lround(std::clamp(level, -1.0f, 1.0f) * 32767.0f));
        if (effect_ < 0) effect_ = SDL_CreateHapticEffect(haptic_, &effect);
        else if (!SDL_UpdateHapticEffect(haptic_, effect_, &effect)) return false;
        return effect_ >= 0 && (!renew || SDL_RunHapticEffect(haptic_, effect_, 1));
    }
    void stop() override {
        if (effect_ >= 0) SDL_StopHapticEffect(haptic_, effect_);
    }

private:
    explicit SdlForce(SDL_Haptic* haptic) : haptic_(haptic) {}
    SDL_Haptic* haptic_;
    SDL_HapticEffectID effect_ = -1;
};

// The joysticks SDL has no controller layout for, by the inputs' numbers.
class Joysticks {
public:
    using MakeKey = std::string (*)(const std::string& family, const char* path, const std::vector<std::string>& open,
                                    const std::map<std::string, std::string>& last_paths);
    using OpenForce = std::unique_ptr<ForceDevice> (*)(SDL_Joystick*);
    explicit Joysticks(MakeKey make_key, OpenForce open_force = &SdlForce::open) : make_key_(make_key), open_force_(open_force) {
#if !defined(__APPLE__)
        // Logitech's wheels by the system's driver, not by SDL's own (wheel_force.hpp). Before SDL looks for joysticks: the
        // display has this object before it starts them. (Windows' build of SDL has it off by itself.)
        SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_LG4FF, "0");
#endif
    }
    ~Joysticks() { close_all(); }
    Joysticks(const Joysticks&) = delete;
    Joysticks& operator=(const Joysticks&) = delete;

    // Its name if it was opened now.
    std::optional<std::string> open(SDL_JoystickID id) {
        if (SDL_IsGamepad(id)) return std::nullopt;
        for (const Device& d : devices_)
            if (d.id == id) return std::nullopt;
        SDL_Joystick* joystick = SDL_OpenJoystick(id);
        if (!joystick) return std::nullopt;
        const char* name = SDL_GetJoystickName(joystick);
        const char* path = SDL_GetJoystickPath(joystick);
        std::vector<std::string> open;
        for (const Device& d : devices_) open.push_back(d.info.key);
        Device d;
        d.joystick = joystick, d.id = id;
        d.info.key = make_key_(device_family(SDL_GetJoystickGUID(joystick), SDL_GetJoystickSerial(joystick), name), path, open, last_paths_);
        d.info.name = name && *name ? name : "Joystick";
        const auto count = [](int n, unsigned most) { return n < 0 ? 0u : std::min(static_cast<unsigned>(n), most); };
        d.info.axes = count(SDL_GetNumJoystickAxes(joystick), 64);
        d.info.buttons = count(SDL_GetNumJoystickButtons(joystick), kJoystickHat);
        d.info.hats = count(SDL_GetNumJoystickHats(joystick), kJoystickHats);
        if (path && *path) last_paths_[d.info.key] = path;
        d.held.assign(kJoystickInputs, false);
        d.tapped.assign(kJoystickInputs, false);
        d.axes.resize(d.info.axes);
        devices_.push_back(std::move(d));
        return devices_.back().info.name;
    }
    void open_all() {
        int count = 0;
        SDL_JoystickID* ids = SDL_GetJoysticks(&count);
        for (int i = 0; ids && i < count; ++i) open(ids[i]);
        SDL_free(ids);
    }
    // Its name if it was open.
    std::optional<std::string> close(SDL_JoystickID id) {
        const auto at = std::find_if(devices_.begin(), devices_.end(), [&](const Device& d) { return d.id == id; });
        if (at == devices_.end()) return std::nullopt;
        std::string name = at->info.name;
        if (at->info.key == force_key_) release_force();  // (before the joystick it was opened from)
        SDL_CloseJoystick(at->joystick);
        devices_.erase(at);
        return name;
    }
    void close_all() {
        release_force();
        for (const Device& d : devices_) SDL_CloseJoystick(d.joystick);
        devices_.clear();
    }

    // A poll: begin, each event, then read (without the window's focus: everything let go).
    void begin() {
        press_.reset();
        for (Device& d : devices_) std::fill(d.tapped.begin(), d.tapped.end(), false);
    }
    void take(const SDL_JoyButtonEvent& e) {  // (a button down and up again between two polls is held for one)
        if (!e.down) return;
        for (Device& d : devices_)
            if (d.id == e.which && e.button < d.info.buttons) d.tapped[e.button] = true;
    }
    void read(bool focused) {
        for (Device& d : devices_) {
            for (unsigned a = 0; a < d.info.axes; ++a) {
                Sint16 first = 0;
                d.axes[a].known = focused && SDL_GetJoystickAxisInitialState(d.joystick, static_cast<int>(a), &first);
                d.axes[a].first = first;
                d.axes[a].value = d.axes[a].known ? SDL_GetJoystickAxis(d.joystick, static_cast<int>(a)) : 0;
            }
            const auto set = [&](unsigned input, bool down) {
                down = focused && (down || d.tapped[input]);
                if (down && !d.held[input]) press_ = JoystickPress{d.info.key, input};
                d.held[input] = down;
            };
            for (unsigned b = 0; b < d.info.buttons; ++b) set(b, SDL_GetJoystickButton(d.joystick, static_cast<int>(b)));
            for (unsigned h = 0; h < d.info.hats; ++h) {
                const Uint8 hat = SDL_GetJoystickHat(d.joystick, static_cast<int>(h));
                constexpr Uint8 kWays[4] = {SDL_HAT_UP, SDL_HAT_DOWN, SDL_HAT_LEFT, SDL_HAT_RIGHT};
                for (unsigned way = 0; way < 4; ++way) set(kJoystickHat + 4 * h + way, (hat & kWays[way]) != 0);
            }
        }
    }

    // Two of one name are told apart by a number, in the order they were opened: "Racing Wheel (2)".
    std::vector<Joystick> list() const {
        std::vector<Joystick> out;
        for (const Device& d : devices_) {
            out.push_back(d.info);
            std::size_t same = 0, before = 0;
            for (const Device& other : devices_)
                if (other.info.name == d.info.name) ++same, before += &other < &d;
            if (same > 1) out.back().name += " (" + std::to_string(before + 1) + ")";
        }
        return out;
    }
    std::vector<JoystickAxis> axes() const {
        std::vector<JoystickAxis> out;
        for (const Device& d : devices_)
            for (unsigned a = 0; a < d.info.axes; ++a) out.push_back({d.info.key, a, d.axes[a].value, d.axes[a].first, d.axes[a].known});
        return out;
    }
    bool axis(const std::string& key, unsigned axis, int& value) const {
        const Device* d = find(key);
        if (!d || axis >= d->info.axes || !d->axes[axis].known) return false;
        value = d->axes[axis].value;
        return true;
    }
    bool connected(const std::string& key) const { return find(key) != nullptr; }
    // The last input pressed in this poll that wasn't before it.
    const std::optional<JoystickPress>& press() const { return press_; }

    // Force feedback on the wheel `key` (wheel_force.hpp), once a pass: opened when first asked for, and
    // let go of when another is, or none (an empty key). After the program's end has begun, none is.
    void force(uint64_t now, const std::string& key, std::optional<float> asked, unsigned strength, bool reverse) {
        if (key != force_key_) release_force();
        Device* const d = key.empty() || g_force_guard.ended() ? nullptr : find(key);
        if (!d) return release_force();
        if (force_key_.empty()) force_key_ = key, force_device_ = open_force_(d->joystick);
        force_.update(now, force_device_.get(), asked, strength, reverse);
        g_force_guard.set_on(force_.on());
    }
    void stop_force() {
        force_.stop(force_device_.get());
        g_force_guard.set_on(false);
    }
    void release_force() {
        force_.stop(force_device_.get());
        if (force_device_) force_device_.reset(), g_force_guard.set_on(false);
        force_key_.clear();
    }
    bool takes_force(const std::string& key) const {
        const Device* d = find(key);
        return d && SdlForce::may_push(d->joystick) && SDL_IsJoystickHaptic(d->joystick);
    }

    // An input as one number, from `base` on, whether the device is connected or not.
    int code(const std::string& key, unsigned input, int base) {
        if (input >= kJoystickInputs) return -1;
        auto at = std::find(numbered_.begin(), numbered_.end(), key);
        if (at == numbered_.end()) at = numbered_.insert(numbered_.end(), key);
        return base + static_cast<int>(at - numbered_.begin()) * static_cast<int>(kJoystickInputs) + static_cast<int>(input);
    }
    bool down(int code, int base) const {
        if (code < base) return false;
        const auto number = static_cast<std::size_t>(code - base);
        if (number / kJoystickInputs >= numbered_.size()) return false;
        const Device* d = find(numbered_[number / kJoystickInputs]);
        return d && d->held[number % kJoystickInputs];
    }

private:
    struct Axis {
        int value = 0, first = 0;
        bool known = false;
    };
    struct Device {
        SDL_Joystick* joystick = nullptr;
        SDL_JoystickID id = 0;
        Joystick info;
        std::vector<Axis> axes;
        std::vector<bool> held, tapped;
    };
    const Device* find(const std::string& key) const {
        for (const Device& d : devices_)
            if (d.info.key == key) return &d;
        return nullptr;
    }
    Device* find(const std::string& key) {
        for (Device& d : devices_)
            if (d.info.key == key) return &d;
        return nullptr;
    }
    MakeKey make_key_;
    OpenForce open_force_;
    std::vector<Device> devices_;
    std::string force_key_;  // the wheel force feedback was asked for on, whether it takes any or not
    std::unique_ptr<ForceDevice> force_device_;
    WheelForce force_;
    std::map<std::string, std::string> last_paths_;  // a device's key: its path when last opened
    std::vector<std::string> numbered_;              // those asked for by code
    std::optional<JoystickPress> press_;
};

}  // namespace qilin::host
