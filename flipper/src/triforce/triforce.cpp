// Between the game and the devices: the few library functions of F-Zero AX through which
// everything arcade goes. The library above them (its packets, records and state machines) stays
// the game's own.
#include "triforce/triforce.hpp"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <iterator>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "build.hpp"
#include "os.hpp"
#include "qilin/rt/file.hpp"
#include "save_history.hpp"
#include "triforce/host_ram.hpp"

namespace avf {
namespace rt = qilin::rt;
using rt::Cpu;

namespace triforce {
namespace {

constexpr std::size_t kBackupBytes = 0x10000;  // what its sixteen-bit addresses reach
// The end of the media board's memory, which the game keeps its rankings in, and where this one
// says it is.
constexpr std::size_t kMediaBytes = 0x300000;
constexpr uint32_t kMediaBase = 0x0F000000;

struct Cabinet {
    std::mutex mutex;
    Baseboard board;
    HostRam backup, media;
    std::filesystem::path card_file;
    Inputs (*source)() = nullptr;
    Outputs outputs;
    bool card_was_down = false;
    // The player's card, out of the reader, that couldn't be saved (a full disk): tried again when it is next
    // asked for and at the program's end. `is_new`: store_card's.
    struct Unsaved {
        LicenceCard card;
        bool is_new;
    };
    std::optional<Unsaved> unsaved;
    bool tell_unsaved = false;  // (take_card_unsaved)
    bool tell_not_a_card = false;  // (take_card_refused)
    bool busy = false;  // an exchange whose end the game hasn't been told (its thread only)
};
Cabinet& cabinet() {
    static Cabinet it;
    return it;
}

// A guest range in main memory, for `bytes` bytes.
uint8_t* guest_range(Cpu& c, uint32_t address, uint32_t bytes, const char* what) {
    const uint32_t at = address & 0x3FFFFFFF;
    if (address < 0x80000000u || at >= 0x01800000u || bytes > 0x01800000u - at)
        rt::fatal(&c, "%s: %u bytes at %08X are not in memory", what, bytes, address);
    return rt::guest_ptr(address);
}

// The player's card back as its file. A card the machine sold doesn't replace the one there:
// that one moves aside, under the first free number, with the copies kept of it. One written over
// is kept in the save history first, as a memory card's file
// is. Unlike the game's own saves, this one goes on without the copy: the card is out of the reader
// by now.
bool store_card(const std::filesystem::path& file, const LicenceCard& card, bool is_new) {
    std::error_code ec;
    if (is_new && std::filesystem::exists(file, ec)) {
        for (int n = 1; n < 1000; ++n) {
            std::filesystem::path aside = file.parent_path() / ("licence-card-" + std::to_string(n) + ".bin");
            if (std::filesystem::exists(aside, ec)) continue;
            if (!ec) rt::rename_file(file, aside, ec);
            if (std::string why; !ec && !move_save_history(file.parent_path(), file, aside, why))
                rt::log("arcade card: the old licence card's kept copies stay under its first name (%s)", why.c_str());
            break;
        }
        if (ec || std::filesystem::exists(file, ec)) {
            rt::log("arcade card: the old licence card couldn't be moved aside, so the new one wasn't saved");
            return false;
        }
    }
    const std::vector<uint8_t> bytes = card_to_bytes(card);
    if (std::string before; rt::read_file(file, before)) {
        if (std::equal(before.begin(), before.end(), bytes.begin(), bytes.end(), [](char a, uint8_t b) { return static_cast<uint8_t>(a) == b; })) return true;
        if (std::string why; !backup_save(file.parent_path(), file, why))
            rt::log("arcade card: the licence card as it was couldn't be kept in save-backups (%s)", why.c_str());
    }
    if (rt::write_file_atomically(file, {reinterpret_cast<const char*>(bytes.data()), bytes.size()}, &ec)) return true;
    rt::log("arcade card: the licence card couldn't be saved (%s)", ec.message().c_str());
    return false;
}

// The same, the card kept for another try if it couldn't be.
bool keep_card(Cabinet& cab, const LicenceCard& card, bool is_new) {
    if (store_card(cab.card_file, card, is_new)) {
        cab.unsaved.reset();
        return true;
    }
    cab.unsaved = {card, is_new};
    cab.tell_unsaved = true;
    return false;
}
bool try_unsaved(Cabinet& cab) {
    if (!cab.unsaved) return true;
    const Cabinet::Unsaved again = *cab.unsaved;
    return keep_card(cab, again.card, again.is_new);
}

// The card button: take the card in the mouth, or put the player's own there.
void use_card(Cabinet& cab) {
    CardReader& reader = cab.board.card_reader();
    const bool is_new = reader.card_is_new();
    if (const auto card = reader.take()) {
        keep_card(cab, *card, is_new);
        return;
    }
    if (!try_unsaved(cab)) return;  // (the file is an older card than the player's, or another)
    std::string bytes;
    std::error_code ec;
    constexpr std::size_t kMostBytes = 4096;  // (a card's file is far smaller)
    const bool too_large = std::filesystem::file_size(cab.card_file, ec) > kMostBytes && !ec;
    if (!too_large && !rt::read_file(cab.card_file, bytes, kMostBytes)) return;  // (the player has none yet)
    const auto card = card_from_bytes({reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size()});
    if (card) {
        reader.insert(*card);
        return;
    }
    rt::log("arcade card: licence-card.bin isn't a card; it is left alone");
    cab.tell_not_a_card = true;
}

// (channel, out, out bytes, in, in bytes, callback, delay) -> BOOL.
void Transfer(Cpu& c) {
    const uint32_t channel = c.r[3], out = c.r[4], out_bytes = c.r[5], in = c.r[6], in_bytes = c.r[7], callback = c.r[8];
    Cabinet& cab = cabinet();
    if (channel != 0) rt::fatal(&c, "SITransfer on channel %u: the arcade board is on channel 0 and nothing on the others", channel);
    if (cab.busy) {
        c.r[3] = 0;
        return;
    }
    const uint8_t* const request = guest_range(c, out, out_bytes, "SITransfer");
    uint8_t* const answer = guest_range(c, in, in_bytes, "SITransfer");
    if (out_bytes == 1 && request[0] == 0 && in_bytes == Baseboard::kType.size()) {
        std::copy(Baseboard::kType.begin(), Baseboard::kType.end(), answer);
    } else if (out_bytes == kPacketBytes && in_bytes == kPacketBytes) {
        Packet packet;
        std::memcpy(packet.data(), request, packet.size());
        const Inputs inputs = cab.source ? cab.source() : Inputs{};
        std::string problem;
        {
            const std::scoped_lock lock(cab.mutex);
            if (inputs.card && !cab.card_was_down) use_card(cab);
            cab.card_was_down = inputs.card;
            packet = cab.board.transfer(packet, inputs);
            CardReader& reader = cab.board.card_reader();
            const bool is_new = reader.card_is_new();
            if (const auto card = reader.taken()) keep_card(cab, *card, is_new);
            const uint32_t packets = cab.outputs.packets + 1;
            cab.outputs = cab.board.outputs();
            cab.outputs.packets = packets;
            problem = cab.board.problem();
        }
        if (!problem.empty()) rt::fatal(&c, "%s", problem.c_str());
        std::memcpy(answer, packet.data(), packet.size());
    } else {
        rt::fatal(&c, "SITransfer sends %u bytes (%02X...) for %u: not a packet the arcade board has", out_bytes,
                  out_bytes ? request[0] : 0u, in_bytes);
    }
    cab.busy = true;
    post_interrupt([callback, channel](Cpu& cpu) {
        cabinet().busy = false;
        if (callback) guest_callback(cpu, callback, channel, 0);  // 0: no error
    });
    // It ends here and now where interrupts may come. The library starts on its next packet without
    // asking whether this one is over: while the bus starts up only a counted loop is between them
    // (801BBB54, some 20 ms on the console and next to nothing here), and an answer that came after
    // that would be looked up among the wrong commands.
    deliver_interrupts(c);
    c.r[3] = 1;
}
// (channel) -> BOOL. The game waits on it, so it is where the end of the exchange arrives.
void Busy(Cpu& c) {
    if (cabinet().busy) status_poll(c);
    c.r[3] = cabinet().busy ? 1 : 0;
}

// (channel, device) -> BOOL: the board's EXI side is there.
void Identify(Cpu& c) {
    if (c.r[3] != 0 || c.r[4] != 2) rt::fatal(&c, "the arcade board was looked for on EXI %u, device %u; it is on 0, device 2", c.r[3], c.r[4]);
    c.r[3] = 1;
}
void backup(Cpu& c, uint32_t at, uint8_t* bytes, uint32_t n, bool write) {
    HostRam& ram = cabinet().backup;
    if (!ram.opened()) rt::fatal(&c, "the arcade board's backup memory was used before triforce::start");
    if (!(write ? ram.write(at, bytes, n) : ram.read(at, bytes, n)))
        rt::fatal(&c, "%u bytes at %X are outside the arcade board's backup memory", n, at);
    c.r[3] = 1;
}
// (channel, device, address, buffer, bytes, async) -> BOOL. Done when it returns, either way.
void BackupWrite(Cpu& c) { backup(c, c.r[5] & 0xFFFF, guest_range(c, c.r[6], c.r[7], "backup write"), c.r[7], true); }
void BackupRead(Cpu& c) { backup(c, c.r[5] & 0xFFFF, guest_range(c, c.r[6], c.r[7], "backup read"), c.r[7], false); }
// (channel, device, address, byte) and (channel, device, address, byte*) -> BOOL.
void BackupWriteByte(Cpu& c) {
    uint8_t b = static_cast<uint8_t>(c.r[6]);
    backup(c, c.r[5] & 0xFFFF, &b, 1, true);
}
void BackupReadByte(Cpu& c) { backup(c, c.r[5] & 0xFFFF, guest_range(c, c.r[6], 1, "backup read"), 1, false); }
void BackupWait(Cpu&) {}

// The media board's interrupt: with no network board it never has one, so its mask is only taken.
// (channel, device, command) -> BOOL.
void MediaControl(Cpu& c) { c.r[3] = 1; }
// (channel, device, command, buffer, bytes) -> BOOL: nothing pending, nothing masked.
void MediaStatus(Cpu& c) {
    std::memset(guest_range(c, c.r[6], c.r[7], "media status"), 0, c.r[7]);
    c.r[3] = 1;
}
void MediaInterrupt(Cpu& c) { c.r[3] = 0; }  // (the handler before: none)

// The media board's side of the drive library: the disc's identity, the first twelve bytes of
// memory, kept at the start and put back before the console restarts.
constexpr uint32_t kDiscId = 0x80000000;
uint8_t g_disc_id[12];
void MediaInit(Cpu&) { std::memcpy(g_disc_id, rt::guest_ptr(kDiscId), sizeof g_disc_id); }
void MediaRestoreDiskID(Cpu&) { std::memcpy(rt::guest_ptr(kDiscId), g_disc_id, sizeof g_disc_id); }

// The media board. Its type is 0, none, so the library's own start for it (which would send it a
// program from the disc, and look for a network) ends at once; the memory the game keeps its
// rankings in is answered here.
void MediaType(Cpu& c) { c.r[3] = 0; }
void MediaReady(Cpu& c) { c.r[3] = 1; }
void MediaBase(Cpu& c) { c.r[3] = kMediaBase; }
void media(Cpu& c, uint32_t at, uint32_t buffer, bool write) {
    const uint32_t n = c.r[5];
    uint8_t* const bytes = guest_range(c, buffer, n, "media board memory");
    HostRam& ram = cabinet().media;
    if (!ram.opened()) rt::fatal(&c, "the media board's memory was used before triforce::start");
    if (at < kMediaBase || !(write ? ram.write(at - kMediaBase, bytes, n) : ram.read(at - kMediaBase, bytes, n)))
        rt::fatal(&c, "%u bytes at %08X are outside the media board's ranking memory", n, at);
}
void MediaWrite(Cpu& c) { media(c, c.r[4], c.r[3], true); }   // (buffer, address, bytes)
void MediaRead(Cpu& c) { media(c, c.r[3], c.r[4], false); }  // (address, buffer, bytes)
// (block, argument) -> result: run a program in the board's memory, or go back to the disc. Asked
// only as the game restarts itself, with no board: there is nothing to run.
void MediaExecute(Cpu& c) { c.r[3] = 0; }
// Anything else for the board goes through this.
void MediaSend(Cpu& c) { rt::fatal(&c, "a write of %u bytes to the media board at %08X: only its ranking memory is there", c.r[5], c.r[6]); }

constexpr rt::Provided kReplacements[] = {
    {0x80191480, "SITransfer", Transfer},
    {0x801904B4, "SIIsChanBusy", Busy},
    {0x801ADB64, "arcade board: identify", Identify},
    {0x801ADBD4, "arcade board: backup write byte", BackupWriteByte},
    {0x801ADDD8, "arcade board: backup read byte", BackupReadByte},
    {0x801ADFE4, "arcade board: backup write", BackupWrite},
    {0x801AE2C0, "arcade board: backup read", BackupRead},
    {0x801AE5DC, "arcade board: backup wait", BackupWait},
    {0x801AE614, "media board: interrupt control", MediaControl},
    {0x801AE730, "media board: interrupt status", MediaStatus},
    {0x801AEA4C, "media board: interrupt handler", MediaInterrupt},
    {0x80185238, "media_Init", MediaInit},
    {0x801861CC, "media_RestoreDiskID", MediaRestoreDiskID},
    {0x8018638C, "media_WriteAsync", MediaSend},
    {0x801863F8, "media_Inquiry", MediaType},
    {0x801864CC, "media_Execute", MediaExecute},
    {0x801B6C24, "media board: memory write", MediaWrite},
    {0x801B6D94, "media board: memory read", MediaRead},
    {0x801BBC88, "media board: memory base", MediaBase},
    {0x801BBCFC, "media board: ready", MediaReady},
};

}  // namespace

void start(const std::filesystem::path& folder, Region region) {
    Cabinet& cab = cabinet();
    cab.board = Baseboard(region);
    cab.card_file = folder / "licence-card.bin";
    const auto open = [&](HostRam& ram, const char* name, std::size_t bytes) {
        // As the last run left it, kept in the save history before this one changes it. (The memory is
        // saved without the copy too: the game can't be told that it wasn't.)
        const auto keep = [folder, name] {
            const std::filesystem::path file = folder / name;
            std::error_code ec;
            if (std::string why; std::filesystem::exists(file, ec) && !backup_save(folder, file, why))
                rt::log("arcade memory: %s as it was couldn't be kept in save-backups (%s)", name, why.c_str());
        };
        const std::string why = ram.open(folder / name, bytes, keep);
        if (!why.empty()) rt::fatal(nullptr, "%s in the data folder: %s", name, why.c_str());
    };
    open(cab.backup, "arcade-backup.bin", kBackupBytes);
    open(cab.media, "arcade-rankings.bin", kMediaBytes);
}

bool flush() {
    Cabinet& cab = cabinet();
    bool ok = true;
    {
        const std::scoped_lock lock(cab.mutex);
        CardReader& reader = cab.board.card_reader();
        // The program ends with a card in the reader: the player has it back.
        if (const auto card = reader.recall()) ok = keep_card(cab, *card, reader.card_is_new());
        else ok = try_unsaved(cab);
    }
    if (cab.backup.opened()) ok = cab.backup.flush() && ok;
    if (cab.media.opened()) ok = cab.media.flush() && ok;
    return ok;
}

bool save_now() {
    Cabinet& cab = cabinet();
    bool ok = true;
    {
        const std::scoped_lock lock(cab.mutex);
        CardReader& reader = cab.board.card_reader();
        if (const LicenceCard* card = reader.card()) {
            // (Not kept for another try if it can't be: it is still in the reader.)
            ok = store_card(cab.card_file, *card, reader.card_is_new());
            if (ok) reader.card_kept();
        } else {
            ok = try_unsaved(cab);
        }
    }
    if (cab.backup.opened()) ok = cab.backup.flush() && ok;
    if (cab.media.opened()) ok = cab.media.flush() && ok;
    return ok;
}

bool take_memory_unsaved() {
    Cabinet& cab = cabinet();
    const bool backup = cab.backup.take_unsaved(), media = cab.media.take_unsaved();
    return backup || media;
}

bool take_card_unsaved() {
    Cabinet& cab = cabinet();
    const std::scoped_lock lock(cab.mutex);
    return std::exchange(cab.tell_unsaved, false);
}

bool take_card_refused() {
    Cabinet& cab = cabinet();
    const std::scoped_lock lock(cab.mutex);
    return std::exchange(cab.tell_not_a_card, false);
}

void set_input_source(Inputs (*source)()) { cabinet().source = source; }

Outputs outputs() {
    Cabinet& cab = cabinet();
    const std::scoped_lock lock(cab.mutex);
    return cab.outputs;
}

}  // namespace triforce

std::span<const rt::Provided> triforce_replacements() {
    static const std::vector<rt::Provided> at = [] {
        std::vector<rt::Provided> all(std::begin(triforce::kReplacements), std::end(triforce::kReplacements));
        for (rt::Provided& p : all) p.address = build::here(p.address);  // (another revision's: elsewhere)
        return all;
    }();
    return at;
}

}  // namespace avf
