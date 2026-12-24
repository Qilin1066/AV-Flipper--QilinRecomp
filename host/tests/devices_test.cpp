// The motion sensors and the wheels as the display reads them (host/src/devices.hpp), on SDL's
// virtual devices: a controller with an accelerometer and a gyroscope, and a wheel with pedals that
// SDL has no layout for. No window. Skips (77) where SDL has no virtual joysticks.
#include <SDL3/SDL.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <string>
#include <vector>

#include "devices.hpp"
#include "qilin/host/display.hpp"
#include "qilin/host/joystick.hpp"
#include "qilin/host/motion.hpp"

namespace {
namespace host = qilin::host;
int g_failures = 0;
void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) ++g_failures;
}
}  // namespace

int main() {
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    if (!SDL_Init(SDL_INIT_GAMEPAD)) {
        std::printf("devices_test: SDL can't start (%s): skipped\n", SDL_GetError());
        return 77;
    }
    // ---- a controller's sensors
    const SDL_VirtualJoystickSensorDesc sensors[] = {{SDL_SENSOR_GYRO, 250.0f}, {SDL_SENSOR_ACCEL, 250.0f}};
    SDL_VirtualJoystickDesc desc;
    SDL_INIT_INTERFACE(&desc);
    desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
    desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
    desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
    desc.nsensors = 2;
    desc.sensors = sensors;
    desc.name = "Virtual pad with sensors";
    const SDL_JoystickID pad_id = SDL_AttachVirtualJoystick(&desc);
    if (!pad_id) {
        std::printf("devices_test: SDL has no virtual joysticks here: skipped\n");
        SDL_Quit();
        return 77;
    }
    SDL_Gamepad* pad = SDL_OpenGamepad(pad_id);
    SDL_Joystick* joystick = SDL_OpenJoystick(pad_id);
    {
        host::PadMotion motion;
        uint64_t now = 1;
        // The right side down by `degrees`, still: what an accelerometer says of it.
        const auto hold = [&](float degrees) {
            const float r = degrees * 0.0174533f;
            const float push[3] = {-9.80665f * std::sin(r), 9.80665f * std::cos(r), 0};
            const float still[3] = {0, 0, 0};
            for (int i = 0; i < 750; ++i) {  // three seconds
                now += 4000000;
                SDL_SendJoystickVirtualSensorData(joystick, SDL_SENSOR_GYRO, now, still, 3);
                SDL_SendJoystickVirtualSensorData(joystick, SDL_SENSOR_ACCEL, now, push, 3);
                SDL_UpdateJoysticks();
                for (SDL_Event e; SDL_PollEvent(&e);)
                    if (e.type == SDL_EVENT_GAMEPAD_SENSOR_UPDATE && e.gsensor.which == pad_id) motion.take(e.gsensor);
            }
        };
        check(host::PadMotion::has(pad), "the controller has motion sensors");
        hold(0);
        check(!motion.up(), "not asked for, they aren't read");
        motion.set(pad, true);
        check(SDL_GamepadSensorEnabled(pad, SDL_SENSOR_ACCEL) && SDL_GamepadSensorEnabled(pad, SDL_SENSOR_GYRO) && !motion.up(), "asked for, both are switched on");
        hold(0);
        const std::optional<host::Vec3> level = motion.up();
        hold(20);
        const std::optional<host::Vec3> tilted = motion.up();
        const host::Tilt tilt = level && tilted ? host::tilt_between(*level, *tilted) : host::Tilt{};
        check(std::fabs(tilt.right - 20.0f) < 0.5f && std::fabs(tilt.forward) < 0.5f, "tilted 20 degrees to the right, it reads so");
        motion.set(pad, false);
        check(!SDL_GamepadSensorEnabled(pad, SDL_SENSOR_ACCEL) && !motion.up(), "and off again");
    }
    check(host::quarter_turns(SDL_ORIENTATION_PORTRAIT, SDL_ORIENTATION_LANDSCAPE) == 1 &&
              host::quarter_turns(SDL_ORIENTATION_PORTRAIT, SDL_ORIENTATION_LANDSCAPE_FLIPPED) == 3 &&
              host::quarter_turns(SDL_ORIENTATION_LANDSCAPE, SDL_ORIENTATION_LANDSCAPE) == 0 &&
              host::quarter_turns(SDL_ORIENTATION_LANDSCAPE, SDL_ORIENTATION_LANDSCAPE_FLIPPED) == 2,
          "a phone's and a tablet's turns");

    // ---- a wheel
    SDL_INIT_INTERFACE(&desc);
    desc.type = SDL_JOYSTICK_TYPE_WHEEL;
    desc.vendor_id = 0x1209, desc.product_id = 0x4711;
    desc.naxes = 3, desc.nbuttons = 12, desc.nhats = 1;
    desc.name = "Virtual wheel #1";
    const SDL_JoystickID wheel_id = SDL_AttachVirtualJoystick(&desc);
    check(wheel_id && !SDL_IsGamepad(wheel_id), "SDL has no layout for the wheel");
    host::Joysticks sticks(host::controller_key);
    sticks.open_all();
    std::vector<host::Joystick> list;  // (what is plugged into this computer is none of the test's)
    for (const host::Joystick& s : sticks.list())
        if (s.name.starts_with("Virtual")) list.push_back(s);
    check(list.size() == 1 && list[0].name == "Virtual wheel #1" && list[0].axes == 3 && list[0].buttons == 12 && list[0].hats == 1 &&
              list[0].key.find_first_of(" ,/#") == std::string::npos,
          "it is opened, the controller left to the display, its key one the settings can hold");
    if (list.size() == 1) {
        const std::string key = list[0].key;
        SDL_Joystick* wheel = SDL_OpenJoystick(wheel_id);
        const auto poll = [&](bool focused = true) {
            sticks.begin();
            SDL_UpdateJoysticks();
            for (SDL_Event e; SDL_PollEvent(&e);)
                if (e.type == SDL_EVENT_JOYSTICK_BUTTON_DOWN) sticks.take(e.jbutton);
            sticks.read(focused);
        };
        constexpr int kBase = 0x10000;
        const int button = sticks.code(key, 5, kBase), hat = sticks.code(key, host::kJoystickHat + 3, kBase), other = sticks.code("another", 5, kBase);
        poll();
        SDL_SetJoystickVirtualAxis(wheel, 0, -20000);
        SDL_SetJoystickVirtualButton(wheel, 5, true);
        SDL_SetJoystickVirtualHat(wheel, 0, SDL_HAT_RIGHT);
        poll();
        int value = 0;
        check(sticks.axis(key, 0, value) && value == -20000 && !sticks.axis(key, 7, value) && !sticks.axis("another", 0, value), "an axis, by its number");
        check(sticks.down(button, kBase) && sticks.down(hat, kBase) && !sticks.down(other, kBase) && !sticks.down(12, kBase) && sticks.press().has_value(),
              "a button and the hat, by code");
        poll();
        check(sticks.down(button, kBase) && !sticks.press(), "held, it is no new press");
        poll(false);
        check(!sticks.down(button, kBase) && !sticks.axis(key, 0, value), "without the focus everything is let go");
        SDL_SetJoystickVirtualButton(wheel, 5, false);
        poll();
        SDL_CloseJoystick(wheel);
        sticks.close(wheel_id);
        SDL_DetachVirtualJoystick(wheel_id);
        poll();
        check(!sticks.connected(key) && !sticks.down(hat, kBase), "unplugged, nothing is held");
        const SDL_JoystickID again = SDL_AttachVirtualJoystick(&desc);
        sticks.open(again);
        check(sticks.connected(key), "plugged in again, it is the same device");
        sticks.close_all();
        SDL_DetachVirtualJoystick(again);
    }
    SDL_CloseJoystick(joystick);
    SDL_CloseGamepad(pad);
    SDL_DetachVirtualJoystick(pad_id);
    SDL_Quit();
    std::printf("devices_test: %s\n", g_failures ? "FAILED" : "passed");
    return g_failures ? 1 : 0;
}
