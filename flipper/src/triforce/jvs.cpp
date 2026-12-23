#include "triforce/jvs.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string_view>

namespace avf::triforce {
namespace {

constexpr uint8_t kSync = 0xE0, kEscape = 0xD0, kBroadcast = 0xFF, kHost = 0x00;
enum : uint8_t { kStatusOk = 1 };
enum : uint8_t { kReportOk = 1, kReportBadParameter = 2 };

// The board's name. The game compares it with that of the board in the deluxe cabinet, whose
// moving seat and belt it then drives and waits for; any other name is the standard cabinet.
constexpr std::string_view kName = "AVF;I/O BOARD;Ver1.00;standard cabinet";
// Function, then three parameters: what the board has.
constexpr std::array<uint8_t, 4> kFunctions[] = {
    {0x01, 2, 12, 0},   // two players' switches, twelve each
    {0x02, 2, 0, 0},    // two coin slots
    {0x03, 8, 16, 0},   // eight analogue channels of sixteen bits
    {0x12, 8, 0, 0},    // eight outputs
};
constexpr uint16_t kCoinLimit = 0x3FFF;

uint16_t channel(float v, float low, float high) {
    if (!(v >= low)) v = low;  // (also not a number)
    v = std::min(v, high);
    return static_cast<uint16_t>(std::lround((v - low) / (high - low) * 65535.0f));
}

}  // namespace

std::vector<uint8_t> jvs_unpack(std::span<const uint8_t> packet) {
    if (packet.size() < 2 || packet[0] != kSync) return {};
    std::vector<uint8_t> body;
    for (std::size_t i = 1; i < packet.size(); ++i) {
        uint8_t b = packet[i];
        if (b == kSync) return {};
        if (b == kEscape) {
            if (++i == packet.size()) return {};
            b = static_cast<uint8_t>(packet[i] + 1);
        }
        body.push_back(b);
    }
    // (Destination, count and at least the checksum; the count is of what follows it.)
    if (body.size() < 3 || body[1] == 0 || body.size() < std::size_t{2} + body[1]) return {};
    body.resize(std::size_t{2} + body[1]);
    uint8_t sum = 0;
    for (std::size_t i = 0; i + 1 < body.size(); ++i) sum = static_cast<uint8_t>(sum + body[i]);
    if (sum != body.back()) return {};
    return body;
}

std::vector<uint8_t> jvs_pack(std::span<const uint8_t> body) {
    std::vector<uint8_t> out{kSync};
    const auto put = [&](uint8_t b) {
        if (b == kSync || b == kEscape) {
            out.push_back(kEscape);
            out.push_back(static_cast<uint8_t>(b - 1));
        } else {
            out.push_back(b);
        }
    };
    uint8_t sum = 0;
    for (const uint8_t b : body) {
        put(b);
        sum = static_cast<uint8_t>(sum + b);
    }
    put(sum);
    return out;
}

void JvsBoard::set_inputs(const Inputs& in, int wheel) {
    if (in.coin && !coin_was_down_ && coins_[0] < kCoinLimit) ++coins_[0];
    coin_was_down_ = in.coin;

    system_ = in.test ? 0x80 : 0;
    uint8_t one = 0, two = 0;
    if (in.start) one |= 0x80;
    if (in.service) one |= 0x40;
    for (std::size_t i = 0; i < kViewButtons; ++i)
        if (in.view[i]) one = static_cast<uint8_t>(one | (0x20u >> i));
    if (in.boost) one |= 0x02;
    if (in.paddle_left) two |= 0x20;
    if (in.paddle_right) two |= 0x10;
    players_ = {};
    players_[0][0] = one;
    players_[1][0] = two;

    analog_ = {};
    // The game takes the high byte less 0x80.
    analog_[0] = static_cast<uint16_t>((std::clamp(wheel, -128, 127) + 128) << 8);
    analog_[1] = channel(in.pitch, -1, 1);
    analog_[4] = channel(in.accelerator, 0, 1);
    analog_[5] = channel(in.brake, 0, 1);
    analog_[6] = 0x8000;  // (the deluxe cabinet's seat, at rest)
}

// One command of the request at `at`, answered at the end of `reply`. False when the rest of the
// packet can't be read: the command isn't known, or is cut short.
bool JvsBoard::command(std::span<const uint8_t> request, std::size_t& at, std::vector<uint8_t>& reply) {
    const uint8_t code = request[at];
    const std::span<const uint8_t> left = request.subspan(at + 1);
    const auto need = [&](std::size_t n) {
        if (left.size() >= n) {
            at += 1 + n;
            return true;
        }
        char text[80];
        std::snprintf(text, sizeof text, "JVS command %02X is cut short", static_cast<unsigned>(code));
        problem_ = text;
        return false;
    };
    const auto text = [&](std::string_view s) {
        reply.push_back(kReportOk);
        reply.insert(reply.end(), s.begin(), s.end());
        reply.push_back(0);
    };
    const auto bad = [&] { reply.push_back(kReportBadParameter); };
    switch (code) {
        case 0x10: at += 1; text(kName); return true;
        case 0x11: at += 1; reply.insert(reply.end(), {kReportOk, 0x13}); return true;  // command format 1.3
        case 0x12: at += 1; reply.insert(reply.end(), {kReportOk, 0x30}); return true;  // JVS 3.0
        case 0x13: at += 1; reply.insert(reply.end(), {kReportOk, 0x10}); return true;  // communication 1.0
        case 0x14:
            at += 1;
            reply.push_back(kReportOk);
            for (const auto& f : kFunctions) reply.insert(reply.end(), f.begin(), f.end());
            reply.push_back(0);
            return true;
        case 0x15: {  // the main board's own name, a string: nothing here needs it
            const auto end = std::find(left.begin(), left.end(), uint8_t{0});
            if (end == left.end()) return need(left.size() + 1);
            at += 2 + static_cast<std::size_t>(end - left.begin());
            reply.push_back(kReportOk);
            return true;
        }
        case 0x20: {
            if (!need(2)) return false;
            const std::size_t players = left[0], bytes = left[1];
            if (players > players_.size() || bytes > players_[0].size()) return bad(), true;
            reply.insert(reply.end(), {kReportOk, system_});
            for (std::size_t p = 0; p < players; ++p)
                reply.insert(reply.end(), players_[p].begin(), players_[p].begin() + static_cast<std::ptrdiff_t>(bytes));
            return true;
        }
        case 0x21: {
            if (!need(1)) return false;
            if (left[0] > coins_.size()) return bad(), true;
            reply.push_back(kReportOk);
            // (The top two bits are the slot's condition: 0, working.)
            for (std::size_t s = 0; s < left[0]; ++s)
                reply.insert(reply.end(), {static_cast<uint8_t>(coins_[s] >> 8), static_cast<uint8_t>(coins_[s])});
            return true;
        }
        case 0x22: {
            if (!need(1)) return false;
            if (left[0] > analog_.size()) return bad(), true;
            reply.push_back(kReportOk);
            for (std::size_t a = 0; a < left[0]; ++a)
                reply.insert(reply.end(), {static_cast<uint8_t>(analog_[a] >> 8), static_cast<uint8_t>(analog_[a])});
            return true;
        }
        case 0x30:    // take coins from a slot's counter
        case 0x35: {  // add them
            if (!need(3)) return false;
            if (left[0] < 1 || left[0] > coins_.size()) return bad(), true;
            uint16_t& n = coins_[left[0] - 1u];
            const unsigned by = (left[1] * 256u + left[2]) & kCoinLimit;
            n = static_cast<uint16_t>(code == 0x30 ? n - std::min<unsigned>(n, by) : std::min<unsigned>(kCoinLimit, n + by));
            reply.push_back(kReportOk);
            return true;
        }
        case 0x32: {
            const std::size_t n = left.empty() ? 0 : left[0];
            if (!need(1 + n)) return false;
            if (n) lamps_ = left[1];
            reply.push_back(kReportOk);
            return true;
        }
        default: break;
    }
    char message[96];
    std::snprintf(message, sizeof message, "the game sent the JVS board command %02X, which it doesn't have", static_cast<unsigned>(code));
    problem_ = message;
    return false;
}

std::vector<uint8_t> JvsBoard::exchange(std::span<const uint8_t> packet) {
    const std::vector<uint8_t> body = jvs_unpack(packet);
    if (body.empty()) return {};
    const uint8_t to = body[0];
    const std::span<const uint8_t> request(body.data() + 2, body.size() - 3);
    if (request.empty()) return {};

    if (to == kBroadcast && request[0] == 0xF0) {  // reset: every board forgets its address, and none answers
        address_ = 0;
        lamps_ = 0;
        last_reply_.clear();
        return {};
    }
    std::vector<uint8_t> reply{kHost, 0, kStatusOk};
    if (to == kBroadcast && request[0] == 0xF1) {
        if (request.size() < 2 || address_ != 0 || request[1] == 0) return {};
        address_ = request[1];
        reply.push_back(kReportOk);
    } else if (to == kBroadcast) {
        char text[96];
        std::snprintf(text, sizeof text, "the game sent every JVS board the command %02X, which isn't known", static_cast<unsigned>(request[0]));
        problem_ = text;
        return {};
    } else {
        if (to != address_ || address_ == 0) return {};
        if (request[0] == 0x2F) return last_reply_;  // say that again
        for (std::size_t at = 0; at < request.size();)
            if (!command(request, at, reply)) return {};  // (problem_ says why)
    }
    if (reply.size() - 1 > 0xFF) {
        problem_ = "a JVS answer is longer than a packet holds";
        return {};
    }
    reply[1] = static_cast<uint8_t>(reply.size() - 1);  // the status, the reports and the checksum
    last_reply_ = jvs_pack(reply);
    return last_reply_;
}

}  // namespace avf::triforce
