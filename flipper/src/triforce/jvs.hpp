// The JVS I/O board of an F-Zero AX cabinet: the node on the cabinet's RS-485 bus that holds the
// switches, the coin counters, the wheel and pedals, and the lamps.
//
// Packets here are the bus's own (JAMMA Video Standard, 3rd edition): a sync byte E0, the
// destination, a count, the commands and a checksum, where E0 and D0 inside are written as D0
// and the value less one.
#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include "triforce/inputs.hpp"

namespace avf::triforce {

// The bytes between the sync byte and the end, unescaped (destination, count, ..., checksum);
// empty if the packet doesn't begin with a sync byte, is cut short, or its checksum is wrong.
std::vector<uint8_t> jvs_unpack(std::span<const uint8_t> packet);
// `body` (destination, count, ...; without the checksum) as a packet.
std::vector<uint8_t> jvs_pack(std::span<const uint8_t> body);

class JvsBoard {
public:
    // What the game reads until the next call. `wheel` is the wheel's position, -128 to 127.
    void set_inputs(const Inputs& inputs, int wheel);

    // Answer one packet; empty when the board stays silent (a broadcast reset, another node's
    // packet, a bad checksum).
    std::vector<uint8_t> exchange(std::span<const uint8_t> packet);

    // The bus's sense line: a board has no address yet.
    bool unaddressed() const { return address_ == 0; }
    // The first general-purpose output byte: the lamps.
    uint8_t lamps() const { return lamps_; }
    uint16_t coins(std::size_t slot) const { return coins_.at(slot); }
    // What the game asked that this board has no answer for; empty when nothing.
    const std::string& problem() const { return problem_; }

private:
    bool command(std::span<const uint8_t> request, std::size_t& at, std::vector<uint8_t>& reply);

    uint8_t address_ = 0;
    uint8_t lamps_ = 0;
    std::array<uint16_t, 2> coins_ = {};
    bool coin_was_down_ = false;
    uint8_t system_ = 0;
    std::array<std::array<uint8_t, 2>, 2> players_ = {};
    std::array<uint16_t, 8> analog_ = {};
    std::vector<uint8_t> last_reply_;
    std::string problem_;
};

}  // namespace avf::triforce
