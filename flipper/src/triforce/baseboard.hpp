// The arcade board that stands where a GameCube's controller ports are, as the game sees it: it
// sends 128 bytes to serial-interface channel 0 once a frame and gets 128 back. Both hold a list
// of (tag, length, data): the operator's switches, the board's identity, packets for the JVS bus,
// and bytes for two serial ports, the wheel's motor and the card reader.
#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>

#include "triforce/card_reader.hpp"
#include "triforce/inputs.hpp"
#include "triforce/jvs.hpp"
#include "triforce/wheel.hpp"

namespace avf::triforce {

inline constexpr std::size_t kPacketBytes = 128;
using Packet = std::array<uint8_t, kPacketBytes>;

// The region the board says it is for, which picks the game's language and rules.
enum class Region : uint8_t { Japan = 1, Usa = 2, Export = 3 };

class Baseboard {
public:
    explicit Baseboard(Region region = Region::Japan) : region_(region) {}

    // The answer to "what are you": three bytes.
    static constexpr std::array<uint8_t, 3> kType = {0x10, 0x11, 0x00};

    // What crosses the wire at once: this request goes in, and the answer to the one before it comes
    // out (an empty list at first). The game's library counts on that: it looks a JVS answer up
    // among the commands of its previous packet (801AF69C), and one that came with its own request
    // would be read against the wrong commands and lost. The inputs are the newest, all the same.
    Packet transfer(const Packet& request, const Inputs& inputs);

    // What the board does with one request, with the player's inputs at that moment.
    Packet exchange(const Packet& request, const Inputs& inputs);

    Outputs outputs() const;
    CardReader& card_reader() { return cards_; }
    // What the game sent that nothing here answers; empty when nothing. The caller stops on it.
    const std::string& problem() const;

private:
    Region region_;
    JvsBoard jvs_;
    WheelBoard wheel_;
    CardReader cards_;
    std::vector<uint8_t> wheel_out_;
    std::optional<Packet> waiting_;  // the request of the last transfer, not answered yet
    std::string problem_;
};

}  // namespace avf::triforce
