#include "triforce/card_reader.hpp"

#include <algorithm>
#include <cstdio>
#include <string_view>

namespace avf::triforce {
namespace {

constexpr uint8_t kStart = 0x02, kEnd = 0x03, kAsk = 0x05, kHeard = 0x06, kAgain = 0x15;
constexpr uint8_t kWell = 0x30, kJobDone = 0x30, kJobRunning = 0x33;
constexpr unsigned kTakenAfter = 120;  // frames
constexpr std::string_view kMagic = "AVFCARD1";

// Which tracks a digit names: 0, 1, 2 one track; 3, 4, 5 a pair; 6 all three.
constexpr uint8_t kTrackSets[] = {1, 2, 4, 3, 5, 6, 7};
// The digit that says which tracks couldn't be read, by those tracks' bits.
constexpr uint8_t kUnread[] = {kWell, 0x51, 0x52, 0x54, 0x53, 0x55, 0x56, 0x31};

}  // namespace

std::vector<uint8_t> card_to_bytes(const LicenceCard& card) {
    std::vector<uint8_t> out(kMagic.begin(), kMagic.end());
    out.push_back(card.written);
    out.insert(out.end(), card.data.begin(), card.data.end());
    return out;
}

std::optional<LicenceCard> card_from_bytes(std::span<const uint8_t> bytes) {
    LicenceCard card;
    if (bytes.size() != kMagic.size() + 1 + card.data.size() || !std::equal(kMagic.begin(), kMagic.end(), bytes.begin()))
        return std::nullopt;
    card.written = bytes[kMagic.size()];
    if (card.written > 7) return std::nullopt;
    std::copy(bytes.begin() + static_cast<std::ptrdiff_t>(kMagic.size()) + 1, bytes.end(), card.data.begin());
    return card;
}

bool CardReader::insert(const LicenceCard& card) {
    if (place_ != Place::None || !shutter_open_) return false;
    card_ = card;
    new_ = false;
    given_back_ = false;
    place_ = Place::Mouth;
    return true;
}

std::optional<LicenceCard> CardReader::take() {
    if (place_ != Place::Mouth) return std::nullopt;
    place_ = Place::None;
    return card_;
}

std::optional<LicenceCard> CardReader::recall() {
    if (place_ == Place::None) return std::nullopt;
    place_ = Place::None;
    return card_;
}

std::optional<LicenceCard> CardReader::taken() {
    std::optional<LicenceCard> card;
    card.swap(taken_);
    return card;
}

void CardReader::step() {
    if (place_ == Place::Mouth && given_back_ && ++at_mouth_ >= kTakenAfter) taken_ = take();
}

void CardReader::receive(std::span<const uint8_t> bytes) {
    for (const uint8_t b : bytes) {
        if (in_.empty()) {
            if (b == kAsk || b == kAgain) {
                // (Asked again while an answer is still on its way: that one goes on.)
                if (out_.empty() && !job_.empty()) answer();
                continue;
            }
            if (b != kStart) {
                char text[80];
                std::snprintf(text, sizeof text, "the game sent the card reader a stray byte %02X", static_cast<unsigned>(b));
                problem_ = text;
                continue;
            }
        }
        in_.push_back(b);
        // The start, the length's count, and the check.
        if (in_.size() < 2 || in_.size() < std::size_t{in_[1]} + 2) continue;
        const std::vector<uint8_t> packet = std::move(in_);
        in_.clear();
        const std::size_t length = packet[1];
        uint8_t check = 0;
        for (std::size_t i = 1; i <= length; ++i) check ^= packet[i];
        if (length < 6 || packet[length] != kEnd || check != packet[length + 1]) {
            problem_ = "a command to the card reader is malformed";
            continue;
        }
        message(std::span(packet).subspan(2, length - 2));
    }
}

std::vector<uint8_t> CardReader::send(std::size_t most) {
    const std::size_t n = std::min(most, out_.size());
    std::vector<uint8_t> bytes(out_.begin(), out_.begin() + static_cast<std::ptrdiff_t>(n));
    out_.erase(out_.begin(), out_.begin() + static_cast<std::ptrdiff_t>(n));
    return bytes;
}

// A new command replaces the one before, finished or not: so the game stops waiting for a card.
void CardReader::message(std::span<const uint8_t> packet) {
    job_.assign(packet.begin(), packet.end());
    done_ = false;
    tracks_status_ = kWell;
    result_.clear();
    out_.clear();
    out_.push_back(kHeard);
    run_job();
}

void CardReader::run_job() {
    if (done_ || job_.empty()) return;
    const std::span<const uint8_t> data = std::span(job_).subspan(4);
    const auto digit = [&](std::size_t i) { return i < data.size() ? data[i] - 0x30 : -1; };
    const auto unknown = [&] {
        char text[96];
        std::snprintf(text, sizeof text, "the game sent the card reader command %02X with settings that aren't known", static_cast<unsigned>(job_[0]));
        problem_ = text;
    };
    switch (job_[0]) {
        case 0x10:  // start afresh: a card inside comes back out
        case 0x80:  // give the card back
            if (place_ == Place::Inside) {
                place_ = Place::Mouth;
                shutter_open_ = true;
                given_back_ = true;
                at_mouth_ = 0;
            }
            break;
        case 0x20: case 0x40: break;  // the state; stop what is under way
        case 0x33: {  // read; or, with a 2, draw a card in from the mouth
            const int mode = digit(0), set = digit(2);
            if ((mode != 0 && mode != 2) || set < 0 || set > 6) return unknown();
            if (place_ == Place::Mouth && !given_back_) place_ = Place::Inside;
            if (place_ != Place::Inside) return;  // (it waits for a card)
            if (mode == 2) break;
            const uint8_t wanted = kTrackSets[set];
            tracks_status_ = kUnread[wanted & ~card_.written & 7];
            for (std::size_t t = 0; t < kTracks; ++t) {
                if (!(wanted >> t & 1)) continue;
                const auto from = card_.data.begin() + static_cast<std::ptrdiff_t>(t * kTrackBytes);
                result_.insert(result_.end(), from, from + static_cast<std::ptrdiff_t>(kTrackBytes));
            }
            break;
        }
        case 0x53: {  // write
            const int set = digit(2);
            if (digit(0) != 0 || set < 0 || set > 6) return unknown();
            if (place_ != Place::Inside) return;
            std::size_t from = 3;
            for (std::size_t t = 0; t < kTracks; ++t) {
                if (!(kTrackSets[set] >> t & 1)) continue;
                if (data.size() < from + kTrackBytes) return unknown();
                std::copy_n(data.begin() + static_cast<std::ptrdiff_t>(from), kTrackBytes,
                            card_.data.begin() + static_cast<std::ptrdiff_t>(t * kTrackBytes));
                card_.written = static_cast<uint8_t>(card_.written | 1u << t);
                from += kTrackBytes;
            }
            break;
        }
        case 0x78: case 0x7A: case 0x7C: break;  // the printing on the card's face: not kept
        case 0xA0: break;                        // clean the heads. The game asks for the cleaning card at the first start
                                                 // of each day and waits until it has been through: these heads are clean
        case 0xB0:                               // a new card from the stock
            if (place_ == Place::None) {
                card_ = {};
                new_ = true;
                given_back_ = false;
                place_ = Place::Inside;
            }
            break;
        case 0xD0:
            if (digit(0) != 0 && digit(0) != 1) return unknown();
            shutter_open_ = digit(0) == 1;
            break;
        default: return unknown();
    }
    done_ = true;
}

void CardReader::answer() {
    run_job();
    // Where the card is, the shutter (80 open, 40 closed), and 20: there are new cards in stock.
    uint8_t where = static_cast<uint8_t>((shutter_open_ ? 0x80 : 0x40) | 0x20);
    if (place_ == Place::Mouth) where |= 0x01;
    if (place_ == Place::Inside) where |= 0x18;
    std::vector<uint8_t> body{static_cast<uint8_t>(result_.size() + 6), job_[0], where, tracks_status_, done_ ? kJobDone : kJobRunning};
    body.insert(body.end(), result_.begin(), result_.end());
    body.push_back(kEnd);
    uint8_t check = 0;
    for (const uint8_t b : body) check ^= b;
    out_.push_back(kStart);
    out_.insert(out_.end(), body.begin(), body.end());
    out_.push_back(check);
}

}  // namespace avf::triforce
