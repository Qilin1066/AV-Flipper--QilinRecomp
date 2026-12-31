// The motion sensors and the wheels as the display reads them (host/src/devices.hpp), on SDL's
// virtual devices: a controller with an accelerometer and a gyroscope, and a wheel with pedals that
// SDL has no layout for. No window. Skips (77) where SDL has no virtual joysticks.
#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "devices.hpp"
#include "qilin/host/display.hpp"
#include "qilin/host/joystick.hpp"
#include "qilin/host/motion.hpp"
#include "qilin/host/wheel_force.hpp"

namespace {
namespace host = qilin::host;
int g_failures = 0;
void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) ++g_failures;
}
// A made-up wheel's motor, and what it was last told. Two at most are ever open here, one after another.
struct Told {
    float level = 0;
    bool pushing = false, open = false, refuses = false;
    int renewed = 0, stops = 0;
} g_told;
struct MadeUpForce final : host::ForceDevice {
    MadeUpForce() { g_told.open = true; }
    ~MadeUpForce() override { g_told.open = g_told.pushing = false; }
    bool push(float level, bool renew) override {
        if (g_told.refuses) return false;
        g_told.level = level, g_told.pushing = true, g_told.renewed += renew;
        return true;
    }
    void stop() override { g_told.pushing = false, ++g_told.stops; }
};
std::unique_ptr<host::ForceDevice> open_made_up(SDL_Joystick*) { return std::make_unique<MadeUpForce>(); }

void test_force() {
    MadeUpForce motor;
    host::WheelForce force;
    uint64_t now = 1000;
    float most = 0, jump = 0;
    const auto run = [&](std::optional<float> asked, unsigned ms, unsigned strength = 100, bool reverse = false) {
        most = jump = 0;
        for (unsigned i = 0; i < ms; i += 5, now += 5) {
            const float before = g_told.pushing ? g_told.level : 0;
            force.update(now, &motor, asked, strength, reverse);
            const float after = g_told.pushing ? g_told.level : 0;
            most = std::max(most, std::fabs(after)), jump = std::max(jump, std::fabs(after - before));
        }
        return g_told.pushing ? g_told.level : 0;
    };
    const auto is = [](float a, float b) { return std::fabs(a - b) < 0.001f; };
    check(is(run(1.0f, 500), 0.5f) && jump <= 0.021f && g_told.renewed == 5, "the full force is half the wheel's, comes on gradually, and is renewed");
    check(is(run(-1.0f, 500), -0.5f) && jump <= 0.021f && most <= 0.5f, "over to the other side as gradually");
    check(is(run(1000.0f, 500), 0.5f) && jump <= 0.021f && is(run(1000.0f, 500, 900), 0.5f), "a wrong value or strength gives no more");
    check(is(run(1.0f, 500, 40, true), -0.2f), "strength and reverse");
    check(run(std::nullopt, 5) == 0 && !g_told.pushing && g_told.stops == 1, "the motor off: stopped at once");
    run(1.0f, 500);
    check(run(std::numeric_limits<float>::quiet_NaN(), 5) == 0 && !g_told.pushing, "not a number is no force");
    run(1.0f, 500);
    now += 5000;
    check(run(1.0f, 5) == 0 && g_told.pushing, "after a pause longer than a push it starts from none");
    g_told.refuses = true;
    run(1.0f, 500);
    check(!force.on(), "a wheel that refuses is stopped");
    g_told.refuses = false;
    run(1.0f, 1200);
    check(force.on(), "and asked again later");
    const int stops = g_told.stops;
    force.update(now, nullptr, 1.0f, 100, false);
    check(!force.on() && g_told.stops == stops, "with the wheel gone nothing is sent");

    host::ForceGate gate;
    uint64_t talks = 0, pictures = 0;
    const auto play = [&](unsigned ms, bool talking, bool drawing, bool motor = true) {
        std::optional<float> last;
        for (unsigned i = 0; i < ms; i += 10, now += 10) last = gate.look(motor, 0.25f, talks += talking, pictures += drawing, now);
        return last;
    };
    check(play(1000, true, true) == 0.25f, "a game that plays: the force it asks for");
    check(play(400, true, false) == 0.25f && !play(200, true, false), "no new picture for half a second (it loads, or hangs): none");
    check(play(10, true, true) == 0.25f && !play(300, false, true), "nothing more said to the motor: none");
    check(play(10, true, true) == 0.25f && !play(10, true, true, false), "the motor off: none");
    check(host::SdlForce::ends_with_program(0x046D, false) && host::SdlForce::ends_with_program(0x0EB7, true) && !host::SdlForce::ends_with_program(0x046D, true),
          "on a Mac a Logitech wheel, which would push on after a crash, is given no force");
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
#if !defined(__APPLE__)
    check(!SDL_GetHintBoolean(SDL_HINT_JOYSTICK_HIDAPI_LG4FF, true), "SDL's own driver for Logitech's wheels, whose forces outlive a crash, is off");
#endif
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
    // ---- force feedback: SDL's virtual wheel has no motor, so it is given one here
    test_force();
    {
        SDL_VirtualJoystickDesc other = desc;
        other.name = "Virtual wheel #2";
        const SDL_JoystickID one = SDL_AttachVirtualJoystick(&desc), two = SDL_AttachVirtualJoystick(&other);
        host::Joysticks wheels(host::controller_key, open_made_up);
        wheels.open(one), wheels.open(two);
        const SDL_JoystickID twin = SDL_AttachVirtualJoystick(&desc);
        wheels.open(twin);
        const auto three = wheels.list();
        check(three.size() == 3 && three[0].name == "Virtual wheel #1 (1)" && three[1].name == "Virtual wheel #2" && three[2].name == "Virtual wheel #1 (2)" &&
                  three[0].key != three[2].key,
              "two of one name have a number each");
        wheels.close(twin);
        SDL_DetachVirtualJoystick(twin);
        const auto all = wheels.list();
        check(all.size() == 2 && all[0].name == "Virtual wheel #1", "and alone again, none");
        check(all.size() == 2 && !wheels.takes_force(all[0].key), "SDL says such a wheel takes no force");
        if (all.size() == 2) {
            const auto ask = [&](const std::string& key) { wheels.force(SDL_GetTicks(), key, 1.0f, 100, false); };
            g_told = {};
            ask("");
            check(!g_told.open, "switched off, the wheel isn't touched");
            ask(all[0].key);
            check(g_told.open && g_told.pushing, "switched on, it is opened and pushed");
            wheels.stop_force();
            check(g_told.open && !g_told.pushing, "the menu open: stopped");
            ask(all[0].key), ask(all[1].key);
            check(g_told.open && g_told.stops == 2, "the steering set to another wheel: the first is stopped");
            wheels.close(two);
            check(!g_told.open, "unplugged, it is let go of");
            ask(all[1].key);
            check(!g_told.open, "and not opened again while it is away");
            ask(all[0].key);
            std::thread ending([] { host::g_force_guard.end(); });  // (the game ends the program on its own thread)
            while (!host::g_force_guard.ended()) std::this_thread::yield();
            ask(all[0].key);
            ending.join();
            check(!g_told.open, "the program ending: let go of");
            ask(all[0].key);
            check(!g_told.open, "for good");
        }
        wheels.close_all();
        SDL_DetachVirtualJoystick(one), SDL_DetachVirtualJoystick(two);
    }
    SDL_CloseJoystick(joystick);
    SDL_CloseGamepad(pad);
    SDL_DetachVirtualJoystick(pad_id);
    SDL_Quit();
    std::printf("devices_test: %s\n", g_failures ? "FAILED" : "passed");
    return g_failures ? 1 : 0;
}
