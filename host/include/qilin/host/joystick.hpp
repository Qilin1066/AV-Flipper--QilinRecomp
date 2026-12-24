// Steering wheels, pedals and other devices SDL has no controller layout for: numbered axes, buttons
// and hats, which the player assigns (display.hpp's joysticks). No SDL here.
#pragma once

#include <string>

namespace qilin::host {

// A device's inputs that are pressed, by one number: its buttons from 0, then each hat's up,
// down, left and right.
inline constexpr unsigned kJoystickHat = 0x100, kJoystickHats = 32, kJoystickInputs = kJoystickHat + 4 * kJoystickHats;

struct Joystick {
    std::string key, name;  // key: which device, kept in the settings (as Display::Controller's)
    unsigned axes = 0, buttons = 0, hats = 0;
};

// An axis as of the last poll, -32768 to 32767. A device says nothing of an axis until it moves:
// `known` is false until then, and `value` means nothing.
struct JoystickAxis {
    std::string device;
    unsigned axis = 0;
    int value = 0;
    int first = 0;  // the first value it gave, most likely at rest
    bool known = false;
};

struct JoystickPress {
    std::string device;
    unsigned input = 0;
};

}  // namespace qilin::host
