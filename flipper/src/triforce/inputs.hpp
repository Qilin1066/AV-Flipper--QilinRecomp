// What a player does at an F-Zero AX cabinet, and what the cabinet does back.
//
// The input layer (input.*) fills Inputs from the keyboard, a gamepad or a wheel; the arcade
// board (baseboard.hpp) reads it once for each exchange with the game, one a frame. The default
// bindings are described in docs/triforce.md. All values are levels, not events: a coin counts
// when `coin` goes from false to true.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace avf::triforce {

inline constexpr std::size_t kViewButtons = 4;

struct Inputs {
    float steering = 0;     // -1 full left ... 1 full right
    float pitch = 0;        // the wheel tilted: -1 ... 1 (the board's second channel)
    float accelerator = 0;  // 0 ... 1
    float brake = 0;        // 0 ... 1
    bool paddle_left = false, paddle_right = false;
    bool boost = false, start = false;
    std::array<bool, kViewButtons> view = {};  // the view-change buttons, 1 to 4; also up, down, left, right in menus
    bool coin = false;
    bool service = false;  // a credit without a coin
    bool test = false;     // the operator's test menu
    bool card = false;     // put the player's licence card in the reader's mouth, or take it from there
};

struct Outputs {
    bool start_lamp = false, boost_lamp = false;
    std::array<bool, kViewButtons> view_lamps = {};
    bool wheel_motor = false;  // the wheel's motor is switched on
    float wheel_force = 0;     // -1 pushes the wheel full left ... 1 full right; 0 with the motor off
    uint32_t packets = 0;      // the game's exchanges with the board so far: no more of them, and these are old
};

}  // namespace avf::triforce
