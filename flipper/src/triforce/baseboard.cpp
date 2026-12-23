#include "triforce/baseboard.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <utility>
#include <string_view>

namespace avf::triforce {
namespace {

// Sixteen characters; the game wants the fifth to be a dash.
constexpr std::string_view kSerial = "QAVF-00000000000";
static_assert(kSerial.size() == 16 && kSerial[4] == '-');
// The game empties a serial port once a frame into 48 bytes: at most this many at a time, so
// that a frame it misses loses none.
constexpr std::size_t kSerialBytesPerPacket = 23;

// The bytes that follow a tag's length. For two tags the game's library writes fewer than it
// sends: a length of 0 before the four bytes of 1F's address (801AF224), and of 2 before the
// three of 21's settings (801AEF6C). So the tag decides for those.
std::size_t operand_bytes(uint8_t tag, uint8_t length) {
    switch (tag) {
        case 0x1F: return 4;
        case 0x21: return 3;
        default: return length;
    }
}

// The reply's list, as long as the packet has room.
class Reply {
public:
    Reply() { bytes_[0] = 1; }  // well
    bool add(uint8_t tag, std::span<const uint8_t> data) {
        if (end_ + 2 + data.size() > kPacketBytes - 1) return false;
        bytes_[end_] = tag;
        bytes_[end_ + 1] = static_cast<uint8_t>(data.size());
        std::copy(data.begin(), data.end(), bytes_.begin() + static_cast<std::ptrdiff_t>(end_) + 2);
        end_ += 2 + data.size();
        return true;
    }
    std::size_t room() const { return end_ + 2 < kPacketBytes - 1 ? kPacketBytes - 1 - end_ - 2 : 0; }
    // The length, and the last byte that makes the sum FF.
    Packet finish() {
        bytes_[1] = static_cast<uint8_t>(end_ - 2);
        uint8_t sum = 0;
        for (std::size_t i = 0; i + 1 < kPacketBytes; ++i) sum = static_cast<uint8_t>(sum + bytes_[i]);
        bytes_[kPacketBytes - 1] = static_cast<uint8_t>(~sum);
        return bytes_;
    }

private:
    Packet bytes_ = {};
    std::size_t end_ = 2;
};

}  // namespace

Packet Baseboard::transfer(const Packet& request, const Inputs& inputs) {
    const std::optional<Packet> before = std::exchange(waiting_, request);
    return before ? exchange(*before, inputs) : Reply().finish();
}

Packet Baseboard::exchange(const Packet& request, const Inputs& inputs) {
    const auto stop = [&](const char* format, unsigned value) {
        char text[112];
        std::snprintf(text, sizeof text, format, value);
        if (problem_.empty()) problem_ = text;
    };
    wheel_.step();
    cards_.step();
    const float steering = std::isfinite(inputs.steering) ? std::clamp(inputs.steering, -1.0f, 1.0f) : 0.0f;
    jvs_.set_inputs(inputs, wheel_.testing() ? wheel_.test_position() : static_cast<int>(std::lround(steering * 127.0f)));

    Reply reply;
    unsigned sum = 0;
    for (const uint8_t b : request) sum += b;
    if ((sum & 0xFF) != 0xFF) stop("a packet to the arcade board has a wrong sum (%02X)", sum & 0xFF);
    if (request[0] != 0x70) stop("a packet to the arcade board begins with %02X, not 70", request[0]);
    const std::size_t end = std::size_t{2} + request[1];
    if (end > kPacketBytes - 1) stop("a packet to the arcade board says it holds %u bytes", request[1]);
    if (!problem_.empty()) return reply.finish();

    bool switches = false;
    for (std::size_t at = 2; at + 2 <= end;) {
        const uint8_t tag = request[at];
        const std::size_t length = operand_bytes(tag, request[at + 1]);
        if (at + 2 + length > end) {
            stop("the arcade board's tag %02X runs past its packet", tag);
            break;
        }
        const std::span<const uint8_t> data(request.data() + at + 2, length);
        at += 2 + length;
        bool fits = true;
        if ((tag & 0xE0) == 0x40) {  // the JVS bus
            const std::vector<uint8_t> answer = jvs_.exchange(data);
            if (!answer.empty()) fits = reply.add(tag, answer);  // (a node that stays silent has no entry)
        } else {
            switch (tag) {
                case 0x10: switches = true; break;  // answered last, once the JVS packets have run
                case 0x11: fits = reply.add(tag, {reinterpret_cast<const uint8_t*>(kSerial.data()), kSerial.size()}); break;
                case 0x12: break;                   // the bus's power and direction
                case 0x14: fits = reply.add(tag, std::array<uint8_t, 8>{}); break;  // four counters, at rest
                case 0x15: fits = reply.add(tag, std::array<uint8_t, 2>{0x00, 0x33}); break;  // firmware: before the serial ports' busy flags
                case 0x16: fits = reply.add(tag, std::array<uint8_t, 2>{0x00, 0x10}); break;  // logic
                case 0x1F: {
                    std::array<uint8_t, 20> about = {};
                    about[4] = static_cast<uint8_t>(region_);
                    fits = reply.add(tag, about);
                    break;
                }
                case 0x21: case 0x22: break;  // the serial ports' speeds
                case 0x23: case 0x24: fits = reply.add(tag, std::array<uint8_t, 3>{}); break;  // not busy
                case 0x31: wheel_.receive(data, wheel_out_); break;
                case 0x32: cards_.receive(data); break;
                case 0x60: break;  // an output port of the board's own, at the operator's levels
                default: stop("the game sent the arcade board tag %02X, which isn't known", tag); break;
            }
        }
        if (!fits) stop("the arcade board's answer to tag %02X doesn't fit its packet", tag);
    }
    if (switches) {
        // The operator's buttons and switches, a 0 for each that is on; then the bus: started, and whether a board waits for an address.
        const uint8_t held = static_cast<uint8_t>(inputs.test ? 0x40 : 0);
        const std::array<uint8_t, 2> state = {static_cast<uint8_t>(~held), static_cast<uint8_t>(0x10 | (jvs_.unaddressed() ? 1 : 0))};
        if (!reply.add(0x10, state)) stop("the arcade board's answer to tag %02X doesn't fit its packet", 0x10);
    }
    // What the serial ports have to say, whether asked or not.
    if (const std::size_t n = std::min({wheel_out_.size(), reply.room(), kSerialBytesPerPacket}); n > 0) {
        reply.add(0x31, std::span<const uint8_t>(wheel_out_).first(n));
        wheel_out_.erase(wheel_out_.begin(), wheel_out_.begin() + static_cast<std::ptrdiff_t>(n));
    }
    if (const std::vector<uint8_t> bytes = cards_.send(std::min(reply.room(), kSerialBytesPerPacket)); !bytes.empty())
        reply.add(0x32, bytes);
    return reply.finish();
}

Outputs Baseboard::outputs() const {
    Outputs out;
    const uint8_t lamps = jvs_.lamps();
    out.start_lamp = lamps & 0x80;
    out.boost_lamp = lamps & 0x40;
    for (std::size_t i = 0; i < kViewButtons; ++i) out.view_lamps[i] = lamps & (0x20u >> i);
    out.wheel_motor = wheel_.motor_on();
    // (The test at the start turns this board's own wheel, not the player's.)
    out.wheel_force = wheel_.testing() ? 0.0f : wheel_.force();
    return out;
}

const std::string& Baseboard::problem() const {
    if (!problem_.empty()) return problem_;
    if (!jvs_.problem().empty()) return jvs_.problem();
    if (!wheel_.problem().empty()) return wheel_.problem();
    return cards_.problem();
}

}  // namespace avf::triforce
