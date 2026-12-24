// F-Zero AX's cabinet (triforce/inputs.hpp) from the player's keyboard and controller, by the default
// bindings of docs/triforce.md. The main thread maps and publishes; the arcade board asks once a frame.
//
//   at start-up:   triforce::set_input_source(cabinet_inputs);
//                  CabinetControls bound = cabinet_controls([&](const char* key) { return display->key_code(key); });
//   at each poll:  set_cabinet(merge_cabinet(map_cabinet(bound, pad, keys, deadzone, seconds, ramp), cabinet_from_pad(scripted)))
#pragma once

#include <functional>
#include <vector>

#include "input.hpp"
#include "input_map.hpp"
#include "triforce/inputs.hpp"

namespace avf {

// What was only inferred from the game's code, each to be turned over here if a cabinet says otherwise.
struct CabinetWiring {
    bool reverse_steering = false, swap_paddles = false, swap_pedals = false;
};
inline constexpr CabinetWiring kCabinetWiring{};
triforce::Inputs wire_cabinet(triforce::Inputs in, const CabinetWiring& wiring);

enum CabinetControl : unsigned {
    kCabLeft, kCabRight, kCabDown, kCabUp, kCabAccelerator, kCabBrake, kCabPaddleLeft, kCabPaddleRight, kCabBoost, kCabStart,
    kCabView1, kCabView2, kCabView3, kCabView4, kCabCoin, kCabService, kCabTest, kCabCard, kCabinetControls
};
struct CabinetControls {
    std::vector<BoundInput> controls[kCabinetControls];
};
// The defaults, each key looked up by its name (SDL's; -1: this keyboard has none, and it is left out).
CabinetControls cabinet_controls(const std::function<int(const char*)>& key_code);

// Steering and tilt by keys, which move over about 0.15 s instead of at once.
struct CabinetRamp {
    float steering = 0, pitch = 0;
};
// `seconds`: since the last call.
triforce::Inputs map_cabinet(const CabinetControls& bound, const qilin::host::PadState& pad, const KeySource& keys, unsigned stick_deadzone,
                             double seconds, CabinetRamp& ramp);
// The settings' wheel buttons are in its order, from the paddles on.
static_assert(kCabPaddleLeft + kWheelButtonNames.size() == kCabinetControls);
// A steering wheel and its pedals, as they are (their buttons are bound as keys are).
triforce::Inputs cabinet_from_wheel(const WheelState& state);
// The same from a GameCube controller, for the input scripts (AVF_INPUT) and the touch controls, which
// make one: the stick steers, R and L are the pedals, the C stick the paddles, A boosts, Start, the D-pad
// is the view, Z a coin, Y the card, and Z with the C stick up the test button (with
// B as well, test and service at once), down the service button.
triforce::Inputs cabinet_from_pad(const GcPad& pad);
// Both at once: the further of each.
triforce::Inputs merge_cabinet(const triforce::Inputs& a, const triforce::Inputs& b);

// The main thread's latest, for the game's (any thread). A button pressed and let go between two of the
// game's looks is still seen by the next one.
void set_cabinet(const triforce::Inputs& in);
triforce::Inputs cabinet_inputs();

}  // namespace avf
