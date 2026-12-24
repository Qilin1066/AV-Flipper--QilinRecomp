// The magnetic card reader, on the arcade board's second serial port: it reads and writes the
// players' licence cards, and sells new ones.
//
// The game sends 02, a length, a command, three zeros, its data, 03 and a check; the reader
// says 06. The game then asks with 05 until the reader answers 02, a length, the command, where
// the card is, whether the tracks were well, whether the job is done, data, 03 and a check. The
// length counts itself to the 03; the check is the exclusive or of the same bytes.
//
// A reader with no card in it is this one's normal state. A card is the three tracks a card file
// holds; whoever owns the reader loads and stores the file (triforce.cpp).
#pragma once

#include <array>
#include <cstdint>
#include <deque>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace avf::triforce {

inline constexpr std::size_t kTracks = 3, kTrackBytes = 69;

struct LicenceCard {
    std::array<uint8_t, kTracks * kTrackBytes> data = {};
    uint8_t written = 0;  // bit n: track n holds something
    bool operator==(const LicenceCard&) const = default;
};
// A card as its file's bytes, and back (none if they aren't one).
std::vector<uint8_t> card_to_bytes(const LicenceCard& card);
std::optional<LicenceCard> card_from_bytes(std::span<const uint8_t> bytes);

class CardReader {
public:
    enum class Place { None, Mouth, Inside };

    // Bytes from the game.
    void receive(std::span<const uint8_t> bytes);
    // Up to `most` bytes for the game.
    std::vector<uint8_t> send(std::size_t most);
    // One frame passes: a card given back is taken after two seconds.
    void step();

    // The player puts a card in the mouth; false if there is one, or the shutter is closed.
    bool insert(const LicenceCard& card);
    // The player takes the card from the mouth; none if there isn't one there.
    std::optional<LicenceCard> take();
    // The card wherever it is, out of the reader: the program ends.
    std::optional<LicenceCard> recall();
    // The card step() took from the mouth, once.
    std::optional<LicenceCard> taken();

    Place place() const { return place_; }
    // The card wherever it is in the reader, left there; null: none.
    const LicenceCard* card() const { return place_ == Place::None ? nullptr : &card_; }
    // It has been saved as the player's own: a card sold is no longer new.
    void card_kept() { new_ = false; }
    // Whether the card in the reader is one it sold, not one put in.
    bool card_is_new() const { return new_; }
    const std::string& problem() const { return problem_; }

private:
    void message(std::span<const uint8_t> packet);  // command, zeros, data
    void run_job();
    void answer();

    Place place_ = Place::None;
    bool shutter_open_ = true, given_back_ = false, new_ = false;
    unsigned at_mouth_ = 0;
    LicenceCard card_;
    std::optional<LicenceCard> taken_;

    std::vector<uint8_t> in_;
    std::deque<uint8_t> out_;
    std::vector<uint8_t> job_;       // the last command, with its data; empty before the first
    bool done_ = false;
    uint8_t tracks_status_ = 0x30;
    std::vector<uint8_t> result_;
    std::string problem_;
};

}  // namespace avf::triforce
