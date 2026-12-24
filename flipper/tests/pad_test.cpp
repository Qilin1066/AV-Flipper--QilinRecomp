// The controller replacements (pad.cpp) over synthetic guest memory: ports
// coming and going through the SDK's reset protocol, the status PADRead
// assembles from the host's GcPad, rumble, and the serial interface's type
// queries (a controller or nothing: no Game Boy Advance is ever fitted).
#include <cstdlib>
#include <cstring>

#include "boot.hpp"
#include "input.hpp"
#include "recorder.hpp"
#include "device_harness.hpp"
#include "builds.hpp"

namespace rt = qilin::rt;
using namespace harness;

namespace {
avf::GcPad pads[4] = {};
bool rumble[4] = {};
}
namespace avf {
GcPad gc_pad(int port) { return pads[port]; }
GcPad consume_gc_pad(int port) { return pads[port]; }
void gc_rumble(int port, bool on) { rumble[port] = on; }
// (latency.cpp's report of slow frames reads them; the recorder isn't in this test)
gx::RecorderStats& gx::recorder_stats() {
    static RecorderStats stats;
    return stats;
}
}

int main() {
    qilin::set_running_build(qilin::pinned_build());  // (the places of GEZE8P, the build these tests are written for: builds.cpp)
    // PADRead watches AVF_WATCH's words (later.cpp): a list with a trailing comma, or spaces around
    // an item, reads as one without (it stopped the game, '' isn't an address).
#if defined(_WIN32)
    _putenv("AVF_WATCH=80100000:2, ,");
#else
    setenv("AVF_WATCH", "80100000:2, ,", 1);
#endif
    rt::init({{}, {}});
    auto cpu = rt::new_cpu();
    constexpr uint32_t status = 0x80100000;
    const auto call = [&](const char* name, uint32_t a = 0, uint32_t b = 0, uint32_t c = 0) {
        cpu.r[3] = a, cpu.r[4] = b, cpu.r[5] = c;
        for (const auto& r : avf::pad_replacements())
            if (std::strcmp(name, r.name) == 0) { r.fn(cpu); return cpu.r[3]; }
        std::fprintf(stderr, "unknown replacement: %s\n", name);
        ++failures;
        return 0xDEADBEEFu;
    };
    const auto err = [&](uint32_t port) { return static_cast<int8_t>(*rt::guest_ptr(status + port * 12 + 10)); };
    const auto read = [&] { std::memset(rt::guest_ptr(status), 0xAA, 48); return call("PADRead", status); };

    pads[0] = {true, 0xFFFF, -128, 127, -37, 90, 0x7B, 0xFF};
    check(read() == 0 && err(0) == -1 && err(3) == -1, "before PADInit every port reads as no controller");
    call("PADSetSpec", 5);
    check(call("PADInit") == 1, "PADInit succeeds");
    check(read() == 0 && err(0) == -2 && err(1) == -2 && err(2) == -2 && err(3) == -2, "ports are not ready while they reset");
    check(rt::peek16(status) == 0 && *rt::guest_ptr(status + 2) == 0, "a port that isn't ready reads as zeros");
    advance(cpu, ms(1));
    check(read() == 0x80000000u && err(0) == 0 && err(1) == -2, "ports finish their resets one after the other");
    advance(cpu, ms(5));
    check(read() == 0x80000000u && err(0) == 0 && err(1) == -1 && err(2) == -1 && err(3) == -1,
          "the port with a controller is enabled and can rumble; the others are empty");
    check(rt::peek16(status) == 0x1F7F, "only a controller's own buttons are reported");
    check(static_cast<int8_t>(*rt::guest_ptr(status + 2)) == -128 && static_cast<int8_t>(*rt::guest_ptr(status + 3)) == 127 &&
          static_cast<int8_t>(*rt::guest_ptr(status + 4)) == -37 && static_cast<int8_t>(*rt::guest_ptr(status + 5)) == 90,
          "sticks pass through signed");
    // (AV-Flipper never calls PADSetAnalogMode: the controller stays in the SDK's default, mode 3.)
    check(*rt::guest_ptr(status + 6) == 0x7B && *rt::guest_ptr(status + 7) == 0xFF && *rt::guest_ptr(status + 8) == 0 && *rt::guest_ptr(status + 9) == 0,
          "analogue mode 3: triggers at eight bits, no pressure on A and B");
    check(*rt::guest_ptr(status + 11) == 0xAA, "a status is twelve bytes with one of padding, left alone");

    call("PADControlMotor", 0, 1);
    check(rumble[0], "rumble starts on an enabled port");
    call("PADControlMotor", 0, 2);
    check(!rumble[0], "stop hard stops it");
    call("PADControlMotor", 1, 1);
    check(!rumble[1], "an empty port has no motor to start");

    // A second controller is plugged in: found by the reset the game issues on "no controller".
    pads[1] = {true, 0x0100, 5, -5, 0, 0, 0, 0};
    check(read() == 0x80000000u && err(1) == -1, "a new controller isn't seen until its port is reset");
    check(call("PADReset", 0x40000000u) == 1 && (read(), err(1)) == -2 && err(0) == 0, "PADReset makes only that port not ready");
    advance(cpu, ms(1));
    check(read() == 0xC0000000u && err(1) == 0 && rt::peek16(status + 12) == 0x0100, "the new controller reads after its reset");

    // PADControlAllMotors: one command a port, from an array.
    constexpr uint32_t commands = 0x80100200;
    const auto all_motors = [&](uint32_t a, uint32_t b, uint32_t c, uint32_t d) {
        rt::poke32(commands, a), rt::poke32(commands + 4, b), rt::poke32(commands + 8, c), rt::poke32(commands + 12, d);
        call("PADControlAllMotors", commands);
    };
    all_motors(1, 1, 1, 0);
    check(rumble[0] && rumble[1] && !rumble[2], "PADControlAllMotors starts each enabled port's motor; an empty port has none");
    all_motors(0, 2, 1, 1);
    check(!rumble[0] && !rumble[1] && !rumble[2] && !rumble[3], "and stops them, softly or hard");

    // The first is pulled out while it rumbles.
    call("PADControlMotor", 0, 1);
    pads[0].connected = false;
    check(read() == 0x40000000u && err(0) == -1 && !rumble[0], "a controller that goes reads as none, and its rumble stops");
    pads[0].connected = true;
    check((read(), err(0)) == -1, "and stays disabled until reset");
    call("PADRecalibrate", 0x80000000u);
    advance(cpu, ms(1));
    check((read(), err(0)) == 0, "PADRecalibrate brings it back like a reset");

    // The serial interface's type queries (AV-Flipper's GBA library asks them): a controller or nothing.
    check(call("SIProbe", 0) == 0x09000000u && call("SIProbe", 2) == 0x00000008u, "SIProbe: a standard controller, or no response");
    check(call("SIGetType", 1) == 0x09000000u && call("SIGetType", 3) == 0x00000008u, "SIGetType answers as SIProbe");
    // SIGetTypeAsync as the game's SDK (8023C310 over SIGetType 8023C118): from the type cache at once, or after a type command.
    advance(cpu, ms(100));
    callbacks.clear();
    check(call("SIGetTypeAsync", 0, 0x80200000u) == 0x09000000u && callbacks.size() == 1 &&
              callbacks[0] == Callback{0x80200000u, 0, 0x09000000u, now},
          "SIGetTypeAsync on a polled controller: its known type, and the callback (port, type) at once");
    callbacks.clear();
    const uint64_t asked = now, answered = asked + 65 * avf::kTimerHz / 1000000;
    check(call("SIGetTypeAsync", 2, 0x80200040u) == 0x80u && call("SIGetTypeAsync", 2, 0x80200040u) == 0x80u &&
              call("SIGetTypeAsync", 2, 0x80200080u) == 0x80u && callbacks.empty(),
          "an unpolled port asked 75 ms after its last type command is BUSY: a new command goes out");
    advance(cpu, ms(1));
    check(callbacks.size() == 2 && callbacks[0] == Callback{0x80200040u, 2, 0x00000008u, answered} &&
              callbacks[1] == Callback{0x80200080u, 2, 0x00000008u, answered},
          "its callbacks hear the result 65 microseconds later, each once however often it was registered");
    callbacks.clear();
    check(call("SIGetTypeAsync", 2, 0x80200040u) == 0x00000008u && callbacks.empty() && (advance(cpu, ms(1)), callbacks.size()) == 1,
          "no response isn't cached: within 75 ms the old type comes back and the callback waits for another command");

    // A controller in a port PAD doesn't poll: cached for 50 ms after a command finds it.
    pads[3].connected = true;
    callbacks.clear();
    check(call("SIGetTypeAsync", 3, 0x802000C0u) == 0x80u && (advance(cpu, ms(1)), callbacks.size()) == 1 &&
              callbacks[0].a1 == 0x09000000u,
          "an unpolled controller is found by a type command");
    callbacks.clear();
    advance(cpu, ms(48));
    check(call("SIGetTypeAsync", 3, 0x802000C0u) == 0x09000000u && callbacks.size() == 1, "and answered from the cache within 50 ms");
    callbacks.clear();
    advance(cpu, ms(2));
    check(call("SIGetTypeAsync", 3, 0x802000C0u) == 0x09000000u && callbacks.empty() && (advance(cpu, ms(1)), callbacks.size()) == 1,
          "after 50 ms it is asked again: the old type within 75 ms, the callback when the command ends");
    pads[3].connected = false;
    callbacks.clear();
    check(call("SIGetTypeAsync", 1, 0) == 0x09000000u && (advance(cpu, ms(1)), callbacks.empty()), "without a callback it only answers");

    // Four players at once; the analogue modes; and F-Zero GX's search for a steering wheel.
    qilin::set_running_build(*qilin::region_for("GFZE01", 0));
    for (int port = 0; port < 4; ++port) pads[port] = {true, static_cast<uint16_t>(0x0100 << port), 1, 2, 0x37, -0x35, 0x9C, static_cast<uint8_t>(0x41 + port)};
    call("PADReset", 0xF0000000u);
    advance(cpu, ms(10));
    check(read() == 0xF0000000u && err(0) == 0 && err(1) == 0 && err(2) == 0 && err(3) == 0 && rt::peek16(status + 24) == 0x0400 &&
              *rt::guest_ptr(status + 36 + 7) == 0x44,
          "four controllers read at once, each its own");
    call("PADControlMotor", 3, 1);
    check(rumble[3] && !rumble[0], "and each rumbles by itself");
    const auto in_mode = [&](uint32_t mode) {
        call("PADSetAnalogMode", mode);
        const bool off = read() == 0 && err(0) == -1 && !rumble[3];
        call("PADReset", 0xF0000000u);
        advance(cpu, ms(10));
        return off && read() == 0xF0000000u;
    };
    const auto byte = [&](uint32_t at) { return *rt::guest_ptr(status + at); };
    check(in_mode(3) && byte(4) == 0x37 && byte(6) == 0x9C && byte(7) == 0x41,
          "PADSetAnalogMode disables the ports until they are reset; mode 3: the C stick and triggers whole");
    check(in_mode(0) && byte(4) == 0x37 && byte(6) == 0x90 && byte(7) == 0x40, "mode 0: the triggers in sixteen steps");
    check(in_mode(1) && byte(4) == 0x30 && byte(5) == 0xC0 && byte(6) == 0x9C, "mode 1: the C stick in sixteen steps");
    check(in_mode(3), "and back");
    callbacks.clear();
    constexpr uint32_t wheel = 0x80100300, reset_done = 0x80200100, sampled = 0x80200140;
    check(call("SIResetSteeringAsync", 0, reset_done) == 0 && call("SIResetSteeringAsync", 0, reset_done) == 0xFFFFFFFEu && callbacks.empty() &&
              (advance(cpu, ms(2)), callbacks.size()) == 1 && callbacks[0].a0 == 0 && callbacks[0].a1 == 0xFFFFFFFFu,
          "a wheel's reset ends with no controller, and is refused while one is under way");
    rt::poke8(wheel + 8, 0);
    check(call("SIReadSteering", 0, wheel) == 0xFFFFFFFFu && *rt::guest_ptr(wheel + 8) == 0xFF && call("SIReadSteering", 0, 0) == 0xFFFFFFFFu,
          "reading one says the same, in the status too");
    call("SIControlSteering", 0, 0x600, 0);
    callbacks.clear();
    check(call("SISetSteeringSamplingCallback", sampled) == 0, "a sampling callback is registered");
    advance(cpu, ms(100));
    check(callbacks.size() >= 11 && callbacks.size() <= 12 && callbacks[0].fn == sampled, "and called with the polls: twice a field");
    check(call("SISetSteeringSamplingCallback", 0) == sampled, "until it is taken away");
    callbacks.clear();
    advance(cpu, ms(100));
    check(callbacks.empty(), "then no more");
    return failures ? 1 : 0;
}
