// The steering wheel's motor board, on the arcade board's first serial port.
//
// The game sends four bytes, 80|command, a, b, and the exclusive or of the three in seven bits,
// and waits for four bytes back: a status (three bytes, all zero when well) and its check.
//
// While it starts, the game tests the motor: it turns the wheel one way, then the other, watches
// the steering channel move, takes the middle of the two ends as straight ahead, and turns the
// wheel back there. A cabinet whose wheel doesn't move stops with an error. Until that test is
// over this board turns a wheel of its own, evenly either side of the middle; after it, the
// steering is the player's.
#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace avf::triforce {

class WheelBoard {
public:
    // Bytes from the game; what it answers goes at the end of `reply`.
    void receive(std::span<const uint8_t> bytes, std::vector<uint8_t>& reply);
    // One frame passes: the motor turns the wheel while the test runs.
    void step();

    bool testing() const { return testing_; }
    int test_position() const { return position_; }  // -128 to 127, for the steering channel while testing()
    bool motor_on() const { return on_; }
    float force() const;  // -1 pushes left ... 1 right
    const std::string& problem() const { return problem_; }

private:
    void command(uint8_t code, uint8_t a, uint8_t b);

    std::array<uint8_t, 4> buffer_ = {};
    std::size_t filled_ = 0;
    bool on_ = false, testing_ = false;
    int force_ = 0;     // as sent, less its middle: above 0 pushes left
    int position_ = 0;
    std::string problem_;
};

}  // namespace avf::triforce
