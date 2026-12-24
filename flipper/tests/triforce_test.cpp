// The arcade hardware (triforce/) over synthetic packets: the serial packet's framing, the JVS
// board, the wheel motor's start-up test, the card reader with and without a card, the saved
// memories, and the replacements over synthetic guest memory.
#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <cstdint>
#include <initializer_list>
#include <iterator>
#include <string>
#include <vector>

#include "builds.hpp"
#include "device_harness.hpp"
#include "qilin/rt/file.hpp"
#include "qilin/rt/thread.hpp"
#include "save_history.hpp"
#include "triforce/host_ram.hpp"
#include "triforce/triforce.hpp"

namespace avf {
bool g_interrupts_on = false;
void deliver_interrupts(qilin::rt::Cpu& c) {
    if (g_interrupts_on) harness::deliver(c);
}
void status_poll(qilin::rt::Cpu& c, uint32_t) { harness::deliver(c); }
}  // namespace avf

namespace {
namespace rt = qilin::rt;
namespace fs = std::filesystem;
using namespace avf::triforce;
using harness::check;
using Bytes = std::vector<uint8_t>;

struct Entry {
    uint8_t tag;
    Bytes data;
};
Packet request(const std::vector<Entry>& entries) {
    Packet p = {0x70};
    std::size_t at = 2;
    for (const Entry& e : entries) {
        p[at++] = e.tag;
        p[at++] = static_cast<uint8_t>(e.data.size());
        for (const uint8_t b : e.data) p[at++] = b;
    }
    p[1] = static_cast<uint8_t>(at - 2);
    unsigned sum = 0;
    for (const uint8_t b : p) sum += b;
    p[127] = static_cast<uint8_t>(~sum);
    return p;
}
bool sound(const Packet& p) {
    unsigned sum = 0;
    for (const uint8_t b : p) sum += b;
    return p[0] == 1 && (sum & 0xFF) == 0xFF;
}
Bytes entry(const Packet& p, uint8_t tag) {
    for (std::size_t at = 2; at < std::size_t{2} + p[1]; at += std::size_t{2} + p[at + 1])
        if (p[at] == tag) return {p.begin() + static_cast<std::ptrdiff_t>(at) + 2, p.begin() + static_cast<std::ptrdiff_t>(at) + 2 + p[at + 1]};
    return {};
}
Bytes jvs(uint8_t to, std::initializer_list<uint8_t> commands) {
    Bytes body{to, static_cast<uint8_t>(commands.size() + 1)};
    body.insert(body.end(), commands);
    return jvs_pack(body);
}
// The reports of an answer, without its destination, count, status and checksum.
Bytes reports(const Bytes& packet) {
    const Bytes body = jvs_unpack(packet);
    return body.size() < 4 ? Bytes{} : Bytes(body.begin() + 3, body.end() - 1);
}

void test_jvs() {
    const Bytes escaped = jvs_pack(Bytes{1, 3, 0xE0, 0xD0});
    check(escaped == Bytes{0xE0, 1, 3, 0xD0, 0xDF, 0xD0, 0xCF, 0xB4}, "JVS: E0 and D0 inside a packet are escaped");
    check(jvs_unpack(escaped) == Bytes{1, 3, 0xE0, 0xD0, 0xB4}, "JVS: and read back");
    Bytes wrong = escaped;
    wrong.back() ^= 1;
    check(jvs_unpack(wrong).empty() && jvs_unpack(Bytes{0xE0, 1, 9, 0}).empty() && jvs_unpack(Bytes{0xE0, 1, 3, 0xD0}).empty(),
          "JVS: a wrong checksum and a packet cut short are refused");

    JvsBoard b;
    check(b.unaddressed() && b.exchange(jvs(1, {0x10})).empty(), "JVS: a board without an address stays silent");
    check(b.exchange(jvs(0xFF, {0xF0, 0xD9})).empty(), "JVS: nobody answers a reset");
    check(b.exchange(jvs(0xFF, {0xF1, 1})) == Bytes{0xE0, 0, 3, 1, 1, 5} && !b.unaddressed(), "JVS: the board takes its address");
    check(b.exchange(jvs(0xFF, {0xF1, 2})).empty() && b.exchange(jvs(2, {0x10})).empty(), "JVS: and answers to no other");
    const Bytes name = reports(b.exchange(jvs(1, {0x10})));
    check(name.size() > 2 && name.front() == 1 && name.back() == 0, "JVS: its name is a string");
    check(reports(b.exchange(jvs(1, {0x14}))) == Bytes{1, 1, 2, 12, 0, 2, 2, 0, 0, 3, 8, 16, 0, 0x12, 8, 0, 0, 0}, "JVS: what it has");

    Inputs in;
    in.start = in.boost = in.paddle_right = in.coin = in.test = true;
    in.view[2] = true;
    in.steering = 1, in.accelerator = 1, in.brake = 0;
    b.set_inputs(in, 127);
    b.set_inputs(in, 127);
    check(reports(b.exchange(jvs(1, {0x20, 2, 2, 0x21, 2, 0x22, 8}))) ==
              Bytes{1, 0x80, 0x8A, 0, 0x10, 0, 1, 0, 1, 0, 0, 1, 0xFF, 0, 0x80, 0, 0, 0, 0, 0, 0xFF, 0xFF, 0, 0, 0x80, 0, 0, 0},
          "JVS: switches, one coin for one press, and the analogue channels");
    in.coin = false;
    b.set_inputs(in, 0);
    in.coin = true;
    b.set_inputs(in, 0);
    check(b.coins(0) == 2, "JVS: a second press is a second coin");
    check(reports(b.exchange(jvs(1, {0x30, 1, 0, 1, 0x32, 1, 0xC0}))) == Bytes{1, 1} && b.coins(0) == 1 && b.lamps() == 0xC0,
          "JVS: a coin spent, and the lamps");
    b.exchange(jvs(1, {0x30, 1, 0, 9}));
    check(b.coins(0) == 0, "JVS: the counter stops at none");
    check(reports(b.exchange(jvs(1, {0x20, 9, 9}))) == Bytes{2}, "JVS: more players than it has is a bad parameter");
    const Bytes last = b.exchange(jvs(1, {0x11}));
    check(b.exchange(jvs(1, {0x2F})) == last && b.problem().empty(), "JVS: an answer repeated");
    b.exchange(jvs(1, {0x7E}));
    check(b.problem().find("7E") != std::string::npos, "JVS: a command it doesn't have is named");
}

Bytes wheel_command(uint8_t code, uint8_t a, uint8_t b) {
    const uint8_t first = static_cast<uint8_t>(0x80 | code);
    return {first, a, b, static_cast<uint8_t>((first ^ a ^ b) & 0x7F)};
}

void test_wheel() {
    // The game's own test, in outline: push one way and the other for 60 frames, take the middle
    // of the ends, and creep back to it.
    Baseboard board;
    const auto send = [&](const Bytes& bytes) { return board.exchange(request({{0x31, bytes}}), {}); };
    check(entry(send(wheel_command(0x7F, 0, 0)), 0x31) == Bytes{0, 0, 0, 0}, "wheel: a reset is answered");
    board.exchange(request({{0x40, jvs(0xFF, {0xF1, 1})}}), {});
    Inputs held;
    held.steering = 1;  // (a player leaning on the wheel must not spoil the test)
    const auto stick = [&] {
        const Bytes r = reports(entry(board.exchange(request({{0x41, jvs(1, {0x22, 1})}}), held), 0x41));
        return r.size() == 3 ? r[1] - 0x80 : 999;
    };
    int low = 0, high = 0;
    check(stick() == 0, "wheel: it starts in the middle");
    for (const int force : {0xA0, 0x60}) {
        send(wheel_command(0x04, static_cast<uint8_t>(force >> 7), static_cast<uint8_t>(force & 0x7F)));
        for (int i = 0; i < 59; ++i) low = std::min(low, stick()), high = std::max(high, stick());
    }
    check(low <= -10 && high >= 10 && low + high == 0, "wheel: it turns as far one way as the other");
    send(wheel_command(0x04, 1, 8));
    int frames = 0;
    while (stick() > 0 && frames < 200) ++frames;
    send(wheel_command(0x04, 1, 0));
    check(frames < 200 && std::abs(stick()) < 2, "wheel: a small push brings it back to the middle");
    check(board.outputs().wheel_force == 0, "wheel: the player's own isn't pushed meanwhile");
    send(wheel_command(0x03, 0x5F, 0));
    check(stick() == 127, "wheel: then the steering is the player's");
    send(wheel_command(0x00, 0, 1));
    send(wheel_command(0x04, 1, 0x40));
    check(board.outputs().wheel_motor && board.outputs().wheel_force == -0.5f, "wheel: above the middle pushes left");
    send(wheel_command(0x00, 0, 0));
    check(!board.outputs().wheel_motor && board.outputs().wheel_force == 0, "wheel: the motor off");
    const Bytes on = wheel_command(0x00, 0, 1);
    send({on[0], on[1]});
    check(entry(send({on[2], on[3]}), 0x31).size() == 4 && board.outputs().wheel_motor, "wheel: a command in two packets");
    send(wheel_command(0x55, 0, 0));
    check(board.problem().find("55") != std::string::npos, "wheel: a command that isn't known is named");
}

Bytes card_command(uint8_t code, const Bytes& data) {
    Bytes p{0x02, static_cast<uint8_t>(6 + data.size()), code, 0, 0, 0};
    p.insert(p.end(), data.begin(), data.end());
    p.push_back(0x03);
    uint8_t check_byte = 0;
    for (std::size_t i = 1; i < p.size(); ++i) check_byte ^= p[i];
    p.push_back(check_byte);
    return p;
}

void test_card() {
    CardReader r;
    const auto ask = [&] {
        r.receive(Bytes{0x05});
        const Bytes a = r.send(1000);
        uint8_t x = 0;
        for (std::size_t i = 1; i < a.size(); ++i) x ^= a[i];
        return x == 0 && a.size() >= 8 && a.size() == std::size_t{a[1]} + 2 && a[0] == 2 && a[a.size() - 2] == 3 ? a : Bytes{};
    };
    const auto job = [&](uint8_t code, const Bytes& data = {}) {
        r.receive(card_command(code, data));
        if (r.send(1000) != Bytes{0x06}) return Bytes{};
        return ask();
    };
    check(job(0x10, {0x30}) == Bytes{2, 6, 0x10, 0xA0, 0x30, 0x30, 3, 0x10 ^ 0xA0 ^ 6 ^ 3}, "card: no card is a well reader, open and in stock");
    check(job(0x20).at(3) == 0xA0, "card: and stays so");
    check(job(0xA0).at(5) == 0x30 && job(0x20).at(3) == 0xA0, "card: the day's cleaning needs no card");
    check(job(0x33, {0x32, 0x31, 0x36}).at(5) == 0x33 && ask().at(5) == 0x33, "card: drawing one in waits");
    check(job(0x40).at(5) == 0x30, "card: until it is told to stop");
    check(job(0xD0, {0x30}).at(3) == 0x60 && !r.insert({}), "card: none goes in at a closed shutter");
    check(job(0xD0, {0x31}).at(3) == 0xA0, "card: opened again");

    check(job(0xB0, {0x31}).at(3) == 0xB8 && r.card_is_new(), "card: a new one is sold");
    check(job(0x33, {0x30, 0x31, 0x36}).at(4) == 0x31, "card: its tracks are empty");
    Bytes write{0x30, 0x31, 0x36};
    for (unsigned i = 0; i < kTracks * kTrackBytes; ++i) write.push_back(static_cast<uint8_t>(i));
    check(job(0x53, write).at(5) == 0x30, "card: written");
    const Bytes back = job(0x33, {0x30, 0x31, 0x36});
    check(back.size() == 8 + kTracks * kTrackBytes && back[4] == 0x30 && std::equal(write.begin() + 3, write.end(), back.begin() + 6),
          "card: and read back");
    check(job(0x80).at(3) == 0xA1, "card: given back, it stands in the mouth");
    for (int i = 0; i < 200; ++i) r.step();
    const auto card = r.taken();
    check(card && card->written == 7 && !r.taken() && r.place() == CardReader::Place::None, "card: and is taken");
    if (!card) return;
    check(card_from_bytes(card_to_bytes(*card)) == card && !card_from_bytes(Bytes(3)), "card: as a file and back");
    check(r.insert(*card) && job(0x20).at(3) == 0xA1 && job(0x33, {0x32, 0x31, 0x36}).at(3) == 0xB8 && !r.card_is_new(),
          "card: the player's own is drawn in");
    check(r.problem().empty(), "card: nothing unknown so far");

    // Through the packets a few bytes at a time, as the game's buffer needs.
    Baseboard board;
    board.card_reader().insert(*card);
    Bytes in;
    const Packet first = board.exchange(request({{0x32, card_command(0x33, {0x30, 0x31, 0x36})}}), {});
    check(entry(first, 0x32) == Bytes{0x06}, "card: heard, through the packet");
    std::size_t most = 0, frames = 0;
    for (Packet p = board.exchange(request({{0x32, {0x05}}}), {}); !entry(p, 0x32).empty(); p = board.exchange(request({}), {})) {
        const Bytes part = entry(p, 0x32);
        in.insert(in.end(), part.begin(), part.end());
        most = std::max(most, part.size());
        ++frames;
    }
    check(in == back && most <= 47 && frames < 12, "card: a whole card fits the game's buffer and patience");
    r.receive(card_command(0xC5, {}));
    check(r.problem().find("C5") != std::string::npos, "card: a command that isn't known is named");
}

void test_board() {
    Baseboard board(Region::Usa);
    Inputs in;
    const Packet first = board.exchange(request({{0x10, {}}, {0x11, {}}, {0x15, {}}, {0x16, {}}, {0x1F, {0, 0, 0x30, 0}}}), in);
    check(sound(first) && entry(first, 0x10) == Bytes{0xFF, 0x11}, "board: no switch held, and a JVS board without an address");
    check(entry(first, 0x11).size() == 16 && entry(first, 0x11)[4] == '-', "board: its serial number");
    check(entry(first, 0x1F).size() == 20 && entry(first, 0x1F)[4] == 2, "board: its region");
    // The first packet of a start, byte for byte as the library lays it out: 1F's and 21's lengths
    // don't count their operands.
    Packet start_up = {0x70, 14, 0x10, 0, 0x15, 0, 0x16, 0, 0x11, 0, 0x1F, 0, 0, 0, 0x30, 0};
    start_up[127] = 0xFF;
    for (std::size_t i = 0; i < 127; ++i) start_up[127] = static_cast<uint8_t>(start_up[127] - start_up[i]);
    const Packet started = Baseboard(Region::Japan).exchange(start_up, in);
    check(sound(started) && entry(started, 0x1F).size() == 20 && entry(started, 0x16).size() == 2, "board: the first packet of a start");
    Packet speeds = {0x70, 7, 0x21, 2, 0, 0, 0x1B, 0x10, 0};
    speeds[127] = 0xFF;
    for (std::size_t i = 0; i < 127; ++i) speeds[127] = static_cast<uint8_t>(speeds[127] - speeds[i]);
    Baseboard ports;
    check(entry(ports.exchange(speeds, in), 0x10).size() == 2 && ports.problem().empty(), "board: a port's settings, then the next tag");
    Baseboard wire;
    const Packet none = wire.transfer(start_up, in), late = wire.transfer(speeds, in);
    check(sound(none) && none[1] == 0 && entry(late, 0x1F).size() == 20 && entry(wire.transfer(start_up, in), 0x10).size() == 2,
          "board: a transfer brings the answer to the one before");
    in.test = true;
    const Packet second = board.exchange(request({{0x10, {}}, {0x40, jvs(0xFF, {0xF0, 0xD9})}, {0x40, jvs(0xFF, {0xF1, 1})}}), in);
    check(sound(second) && entry(second, 0x10) == Bytes{0xBF, 0x10}, "board: the test button, and the address given in the same packet");
    check(reports(entry(second, 0x40)) == Bytes{1}, "board: a silent reset leaves no entry");
    board.exchange(request({{0x41, jvs(1, {0x32, 1, 0x80 | 0x20 | 0x04})}}), in);
    const Outputs o = board.outputs();
    check(o.start_lamp && !o.boost_lamp && o.view_lamps == std::array{true, false, false, true}, "board: the lamps");
    check(board.problem().empty(), "board: nothing unknown so far");
    Packet bad = request({{0x10, {}}});
    ++bad[127];
    check(sound(board.exchange(bad, in)) && !board.problem().empty(), "board: a packet with a wrong sum is named");
    Baseboard other;
    other.exchange(request({{0x77, {}}}), in);
    check(other.problem().find("77") != std::string::npos, "board: a tag that isn't known is named");
    Baseboard cut;
    Packet p = request({{0x10, {}}});
    p[3] = 100, p[127] = static_cast<uint8_t>(p[127] - 100);
    cut.exchange(p, in);
    check(!cut.problem().empty(), "board: an entry longer than its packet is named");
}

Inputs player;

void test_natives(const fs::path& folder) {
    rt::init({{}, {}});
    auto cpu = rt::new_cpu();
    const auto call = [&](uint32_t address, std::initializer_list<uint32_t> args) {
        std::size_t r = 3;
        for (const uint32_t a : args) cpu.r[r++] = a;
        for (const auto& n : avf::triforce_replacements())
            if (n.address == address) {
                n.fn(cpu);
                return cpu.r[3];
            }
        check(false, "a replacement is missing");
        return 0u;
    };
    constexpr uint32_t out = 0x80100000, in = 0x80100100, callback = 0x80005000;
    start(folder);
    set_input_source([] { return player; });

    rt::poke8(out, 0);
    check(call(0x80191480, {0, out, 1, in, 3, callback, 0, 0}) == 1 && *rt::guest_ptr(in) == 0x10 && *rt::guest_ptr(in + 1) >> 4 == 1,
          "natives: the board says what it is");
    check(harness::callbacks.empty() && call(0x80191480, {0, out, 1, in, 3, callback, 0, 0}) == 0, "natives: one exchange at a time");
    check(call(0x801904B4, {}) == 0 && harness::callbacks.size() == 1 && harness::callbacks[0].fn == callback && harness::callbacks[0].a1 == 0,
          "natives: its end is told while the game waits");
    const Packet p = request({{0x10, {}}});
    std::memcpy(rt::guest_ptr(out), p.data(), p.size());
    player.test = true;
    avf::g_interrupts_on = true;
    call(0x80191480, {0, out, 128, in, 128, callback, 0, 0});
    check(harness::callbacks.size() == 2 && call(0x80191480, {0, out, 128, in, 128, callback, 0, 0}) == 1 && harness::callbacks.size() == 3,
          "natives: an exchange is over when it returns, its end told, where interrupts may come");
    Packet answer;
    std::memcpy(answer.data(), rt::guest_ptr(in), answer.size());
    check(sound(answer) && entry(answer, 0x10).at(0) == 0xBF, "natives: a packet, with what the player holds");

    rt::poke32(out, 0x12345678);
    check(call(0x801ADFE4, {0, 2, 0x7FF0, out, 4, 0}) == 1 && call(0x801ADBD4, {0, 2, 0x7FF1, 0xEE}) == 1 &&
              call(0x801AE2C0, {0, 2, 0x7FF0, in, 4, 1}) == 1 && rt::peek32(in) == 0x12EE5678,
          "natives: backup memory");
    check(call(0x801ADDD8, {0, 2, 0x7FF3, in}) == 1 && *rt::guest_ptr(in) == 0x78, "natives: one byte of it");
    rt::poke32(0x80000000, 0x47465A4A);
    call(0x80185238, {});
    rt::poke32(0x80000000, 0);
    call(0x801861CC, {});
    check(rt::peek32(0x80000000) == 0x47465A4A, "natives: the disc's identity put back before a restart");
    const uint32_t base = call(0x801BBC88, {});
    check(base != 0 && base < 0x80000000u && call(0x801BBCFC, {}) == 1 && call(0x801863F8, {0}) == 0, "natives: ranking memory, and no board behind it");
    call(0x801B6C24, {out, base + 0x2FFFFC, 4});
    call(0x801B6D94, {base + 0x2FFFFC, in, 4});
    check(rt::peek32(in) == 0x12345678, "natives: its last word");
    check(flush() && fs::file_size(folder / "arcade-backup.bin") == 0x10000 && fs::file_size(folder / "arcade-rankings.bin") == 0x300000,
          "natives: both are files");
    // The run began without them: their first saves had nothing to keep. A file there before is kept once a run.
    check(avf::save_backups(folder).empty(), "natives: nothing was there to keep");
    {
        const fs::path kept = folder / "kept.bin";
        std::ofstream(kept, std::ios::binary) << std::string(16, 'a');
        int calls = 0;
        char seen = 0;
        HostRam ram;
        check(ram.open(kept, 16, [&] { ++calls, seen = char(std::ifstream(kept, std::ios::binary).get()); }).empty() && ram.flush() && calls == 0,
              "memory: unchanged, nothing is kept");
        check(ram.write(0, "bb", 2) && ram.flush() && ram.write(0, "cc", 2) && ram.flush() && calls == 1 && seen == 'a',
              "memory: the file as it was is there to be kept before the first write of a run, and only then");
    }
}

// The card button's file: kept in the save history before it changes, and put back from there.
void test_card_file(const fs::path& folder) {
    auto cpu = rt::new_cpu();
    constexpr uint32_t out = 0x80100000, in = 0x80100100;
    const auto send = [&](const std::vector<Entry>& entries) {
        const Packet p = request(entries);
        std::memcpy(rt::guest_ptr(out), p.data(), p.size());
        const uint32_t args[] = {0, out, 128, in, 128, 0, 0, 0};
        for (std::size_t i = 0; i < std::size(args); ++i) cpu.r[3 + i] = args[i];
        for (const auto& n : avf::triforce_replacements())
            if (n.address == 0x80191480) n.fn(cpu);
    };
    const auto job = [&](uint8_t command, const Bytes& settings) {
        send({{0x32, card_command(command, settings)}});
        send({{0x32, {0x05}}});
    };
    const auto press = [&] {
        player.card = true;
        send({});
        player.card = false;
        send({});
    };
    const auto file_bytes = [](const fs::path& file) {
        std::string s;
        rt::read_file(file, s);
        return s;
    };
    const fs::path file = folder / "licence-card.bin";
    LicenceCard card;
    card.written = 7;
    const Bytes as_file = card_to_bytes(card);
    const std::string before(as_file.begin(), as_file.end());
    check(rt::write_file_atomically(file, before), "card file: there");
    press();                               // into the mouth
    press();                               // and out again, unchanged
    check(file_bytes(file) == before && avf::save_backups(folder).empty(), "card file: a card not written to leaves nothing to keep");
    press();
    job(0x33, {0x32, 0x31, 0x36});         // drawn in
    Bytes track{0x30, 0x31, 0x30};
    track.insert(track.end(), kTrackBytes, 0x5A);
    job(0x53, track);
    job(0x80, {});                         // given back
    send({});
    press();                               // and taken
    const auto kept = avf::save_backups(folder);
    const std::string after = file_bytes(file);
    check(after != before && after.find(std::string(kTrackBytes, '\x5A')) != std::string::npos, "card file: written");
    check(kept.size() == 1 && file_bytes(kept[0].file) == before, "card file: as it was, in the save history");
    std::string error;
    check(!kept.empty() && avf::request_save_restore(folder, kept[0].file, error) && avf::apply_save_restore(folder, error) && file_bytes(file) == before,
          "card file: put back at the next start");

    // It can't be saved as it is taken (a folder in the file's place stands for a full disk): it isn't lost.
    press();
    job(0x33, {0x32, 0x31, 0x36});
    job(0x53, track);
    job(0x80, {});
    send({});
    check(!take_card_unsaved(), "card file: nothing unsaved yet");
    fs::rename(file, folder / "older.bin");
    fs::create_directories(file / "in the way");
    press();
    check(take_card_unsaved() && !take_card_unsaved() && !flush(), "card file: one that couldn't be saved is told of, once");
    fs::remove_all(file);
    fs::rename(folder / "older.bin", file);
    check(flush() && file_bytes(file) == after, "card file: and saved once it can be, over the older one");

    // The app sent to the background with the card in the reader: saved, and still in it.
    press();
    job(0x33, {0x32, 0x31, 0x36});
    track.assign({0x30, 0x31, 0x30});
    track.insert(track.end(), kTrackBytes, 0x3C);
    job(0x53, track);
    check(file_bytes(file) == after && save_now(), "card file: a card being used is saved in mid-game");
    const std::string meanwhile = file_bytes(file);
    check(meanwhile.find(std::string(kTrackBytes, '\x3C')) != std::string::npos, "card file: as it is by then");
    job(0x80, {});
    send({});
    press();
    check(file_bytes(file) == meanwhile && !fs::exists(folder / "licence-card-1.bin"), "card file: and is given back as ever");
}

void test_ram(const fs::path& folder) {
    const fs::path file = folder / "ram.bin";
    {
        HostRam ram;
        check(ram.open(file, 64).empty() && !fs::exists(file), "memory: no file until it is written");
        const uint32_t v = 0xCAFEF00D;
        check(ram.write(60, &v, 4) && !ram.write(61, &v, 4) && !ram.read(65, nullptr, 0), "memory: its end");
    }  // (closing it saves)
    HostRam again;
    uint32_t v = 0;
    check(again.open(file, 64).empty() && again.read(60, &v, 4) && v == 0xCAFEF00D, "memory: read back from its file");
    HostRam unsaved;
    qilin::rt::g_refuse_threads = 1;
    const std::string why = unsaved.open(folder / "unsaved.bin", 64);
    check(why.starts_with("there is no thread to save it with") && !unsaved.opened(), "memory: without a thread to save it, that is said");
    {   // a folder in the file's place stands for a full disk
        HostRam failing;
        check(failing.open(folder / "failing.bin", 16).empty() && !failing.take_unsaved(), "memory: nothing unsaved yet");
        fs::create_directories(folder / "failing.bin" / "in the way");
        check(failing.write(0, "a", 1) && !failing.flush() && !failing.flush() && failing.take_unsaved() && !failing.take_unsaved(),
              "memory: one that can't be saved is told of, once");
        fs::remove_all(folder / "failing.bin");
        check(failing.flush() && !failing.take_unsaved(), "memory: and saved once it can be");
        fs::remove(folder / "failing.bin");
        fs::create_directories(folder / "failing.bin" / "in the way");
        check(failing.write(0, "b", 1) && !failing.flush() && failing.take_unsaved(), "memory: a later failure is told of again");
        fs::remove_all(folder / "failing.bin");
    }
    HostRam other;
    check(!other.open(file, 32).empty() && !other.opened() && fs::file_size(file) == 64, "memory: a file of another size is left alone");
}

}  // namespace

int main() {
    qilin::set_running_build(*qilin::region_for("GFZJ8P", 0));  // (whose addresses the replacements have)
    std::error_code ec;
    const fs::path folder = fs::temp_directory_path() / ("avf-triforce-test-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::create_directories(folder);
    test_jvs();
    test_wheel();
    test_card();
    test_board();
    test_ram(folder);
    test_natives(folder);
    test_card_file(folder);
    fs::remove_all(folder, ec);
    std::printf("%d failures\n", harness::failures);
    return harness::failures ? 1 : 0;
}
