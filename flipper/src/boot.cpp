// Booting the game: main.dol into MEM1, the boot information the console's
// boot ROM and the disc's apploader leave in low memory, then what __start
// does, natively (the plan replaces the start-up code).
#include "qilin/rt/report.hpp"
#include "boot.hpp"

#include <atomic>
#include <cstdint>
#include <cstring>
#include <exception>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "build.hpp"
#include "region.hpp"
#include "dol.hpp"
#include "../games/game.hpp"
#include "qilin/disc/disc.hpp"
#include "qilin/path.hpp"
#include "os.hpp"
#include "threads.hpp"
#include "qilin/rt/system.hpp"
#include "qilin/rt/thread.hpp"

namespace qilin::gen {
extern const char kDolSha256[];
}

namespace avf {
namespace rt = qilin::rt;

namespace {

uint32_t be32(std::span<const uint8_t> d, size_t at) {
    return uint32_t{d[at]} << 24 | uint32_t{d[at + 1]} << 16 | uint32_t{d[at + 2]} << 8 | d[at + 3];
}

// Low memory as a retail GameCube's boot ROM (the IPL) and the disc's
// apploader leave it, as the build's console has it (builds.hpp).
//  - The apploader's part is from the code of a retail disc's (GEZE8P's, the routine
//    at 81200778): the debug monitor's size and address and the simulated
//    memory size from BI2's first words; the file table at the top of memory,
//    32-byte aligned, with BI2's 0x2000 bytes straight below it; the boot
//    magic, arena and file-table words (the routine at 81200728). Arena high
//    is the file table's address, so BI2 lies inside the arena: OSInit and
//    __start read what they need from it before anything is allocated.
//  - The IPL's part (memory size, console type, clocks, video mode, ARAM
//    size) is the hardware's, as Dolphin documents it (facts only).
void write_boot_info(std::span<const uint8_t> header, std::span<const uint8_t> bi2, std::span<const uint8_t> fst) {
    const uint32_t memory_size = build::current().memory_size, memory_end = 0x80000000u + memory_size;
    std::memcpy(rt::guest_ptr(0x80000000u), header.data(), 0x20);  // the disc ID, to its magic (C2339F3D at +0x1C)
    rt::poke32(0x80000028u, memory_size);     // physical memory
    rt::poke32(0x8000002Cu, 0x00000003u);  // console type: retail, HW2 (OSGetConsoleType returns it)
    // Video mode: NTSC 0, PAL 1 (the IPL's; a PAL game switches to EuRGB60 itself, by its settings).
    rt::poke32(0x800000CCu, build::current().video == qilin::Video::Pal ? 1u : 0u);
    rt::poke32(0x800000D0u, 0x01000000u);  // ARAM: 16 MB
    rt::poke32(0x800000F8u, 162000000u);   // bus clock
    rt::poke32(0x800000FCu, 486000000u);   // CPU clock

    const uint32_t fst_max = be32(header, 0x42C);  // the disc header's FSTMaxLength
    if (fst.size() > fst_max || fst_max > 0x00400000u)
        rt::fatal(nullptr, "the disc's file table (%zu bytes) doesn't fit its header's limit (%u)", fst.size(), fst_max);
    rt::poke32(0x800000E8u, be32(bi2, 0));                     // debug monitor size (0)
    rt::poke32(0x800000ECu, (memory_end - be32(bi2, 0)) & ~31u);  // debug monitor address
    const uint32_t simulated = be32(bi2, 4) ? be32(bi2, 4) : memory_size;
    if (simulated != memory_size)
        rt::fatal(nullptr, "BI2 asks for %08X bytes of simulated memory: the console's is %08X", simulated, memory_size);
    rt::poke32(0x800000F0u, simulated);
    const uint32_t fst_at = (memory_end - fst_max) & ~31u, bi2_at = fst_at - 0x2000u;
    std::memcpy(rt::guest_ptr(fst_at), fst.data(), fst.size());
    std::memcpy(rt::guest_ptr(bi2_at), bi2.data(), 0x2000);
    rt::poke32(0x800000F4u, bi2_at);
    rt::poke32(0x80000020u, 0x0D15EA5Eu);  // booted from a disc by the apploader
    rt::poke32(0x80000024u, 1);
    rt::poke32(0x80000030u, 0);        // arena low: none, so OSInit uses the linker's
    rt::poke32(0x80000034u, fst_at);   // arena high
    rt::poke32(0x80000038u, fst_at);   // the file table
    rt::poke32(0x8000003Cu, fst_max);
    rt::poke32(0x800030D8u, 0);  // system time's offset from the time base (64 bits)
    rt::poke32(0x800030DCu, 0);
    rt::poke16(0x800030E4u, 0);  // controller 4's buttons at boot (__check_pad3): none held
}

std::optional<qilin::disc::Disc> g_disc;
std::atomic<int> g_unpacking{-1};

// The image as first read, or why it can't be. The thread shares it, so one still waiting for a
// drive when the player closes the window touches nothing that has gone.
struct Opened {
    std::filesystem::path path;
    std::optional<qilin::disc::Disc> disc;
    std::vector<uint8_t> dol;
    std::string disc_error, dol_error;
    std::atomic<bool> done{false};

    void run() {
        try {
            qilin::disc::OpenOptions options;
            options.progress = [](uint64_t bytes, uint64_t all) {
                const int percent = all ? static_cast<int>(bytes * 100 / all) : -1;
                if (percent / 10 != g_unpacking.exchange(percent) / 10 && percent >= 0) rt::log("the disc image is unpacked from its archive: %d%%", percent);
            };
            auto found = qilin::disc::Disc::open(path, options);
            g_unpacking = -1;
            if (!found) {
                disc_error = found.error();
            } else {
                disc.emplace(std::move(*found));
                if (auto file = disc->dol()) dol.assign(file->begin(), file->end());
                else dol_error = file.error();
            }
        } catch (const std::exception& e) {  // (out of memory: on this thread nobody else would catch it)
            disc.reset();
            disc_error = std::string("the disc can't be opened: ") + e.what();
        }
        done.store(true, std::memory_order_release);
    }
};

std::shared_ptr<Opened> open_disc(const std::filesystem::path& path, const std::function<void()>& waiting) {
    auto opened = std::make_shared<Opened>();
    opened->path = path;
    if (waiting) {
        try {
            rt::start_thread([opened] { opened->run(); }).detach();
        } catch (const std::system_error&) {  // (no thread to be had: here, then, with nobody told meanwhile)
            opened->run();
        }
        while (!opened->done.load(std::memory_order_acquire)) waiting();
    } else {
        opened->run();
    }
    return opened;
}

}  // namespace

int unpacking_percent() { return g_unpacking; }

const qilin::disc::Disc& game_disc() {
    if (!g_disc) rt::fatal(nullptr, "the disc is read before it's opened");
    return *g_disc;
}

void load_game(const std::filesystem::path& path, const std::function<void()>& waiting) {
    const std::shared_ptr<Opened> opened = open_disc(path, waiting);
    if (!opened->disc) rt::fatal(nullptr, "%s", opened->disc_error.c_str());
    g_disc.emplace(std::move(*opened->disc));
    const qilin::disc::Header& header = g_disc->header();
    // This program holds one game's code (game.hpp): its disc, and no other.
    const Game& g = game();
    // The build it was lifted from: the one the port knows, or another region's or revision's, whose
    // description the program carries (region.hpp).
    std::string report, problem;
    const qilin::Build* const found = qilin::added_region(report, problem);
    if (!problem.empty()) rt::fatal(nullptr, "the description this program carries of its disc can't be read: %s. Build it again", problem.c_str());
    const qilin::Build* expected = found ? found : qilin::region_for(g.disc_id, 0);
    if (!expected) rt::fatal(nullptr, "%s's build, %s, isn't described", g.title, g.disc_id);
    if (header.game_id != expected->disc_id || header.revision != expected->revision) {
        const qilin::Build* other = qilin::region_for(header.game_id, header.revision);
        rt::fatal(nullptr, "%s is %s%s%s%s revision %u, and this program is %s, disc %s revision %u: start it with that disc",
                  qilin::utf8_path(path).c_str(), other ? std::string(other->title).c_str() : "", other ? " (" : "disc ",
                  header.game_id.c_str(), other ? ")" : "", header.revision, std::string(expected->title).c_str(),
                  std::string(expected->disc_id).c_str(), expected->revision);
    }
    if (!opened->dol_error.empty()) rt::fatal(nullptr, "%s", opened->dol_error.c_str());
    auto dol = qilin::Dol::parse(opened->dol);
    if (!dol) rt::fatal(nullptr, "%s: main.dol: %s", qilin::utf8_path(path).c_str(), dol.error().c_str());
    // main.dol chooses the description, by its SHA-256, never the disc ID alone.
    if (dol->sha256 != expected->sha256)
        rt::fatal(nullptr, "%s: main.dol isn't the supported build's (%s, %s revision %u): SHA-256 %s. "
                  "The disc says it is that game, so the image was changed (a patch, mod or translation) or badly dumped: "
                  "use an unmodified image",
                  qilin::utf8_path(path).c_str(), std::string(expected->title).c_str(), std::string(expected->disc_id).c_str(),
                  expected->revision, dol->sha256.c_str());
    if (const std::string missing = expected->missing_module(); !missing.empty()) rt::fatal(nullptr, "%s", missing.c_str());
    if (dol->sha256 != qilin::gen::kDolSha256)
        rt::fatal(nullptr, "%s: main.dol (SHA-256 %s) differs from the one used to build this executable. Rebuild with this disc.",
                  qilin::utf8_path(path).c_str(), dol->sha256.c_str());
    if (found) {
        rt::log("%s (%s revision %u) hasn't been tried by the project: this program was made for it by its likeness to %s", std::string(found->title).c_str(),
                std::string(found->disc_id).c_str(), found->revision, std::string(found->like).c_str());
        rt::log("to send to the project if something is wrong: %s", report.c_str());
        for (const std::string& line : qilin::unfound_lines(*found)) rt::log("WARNING: %s", line.c_str());
    }
    qilin::set_running_build(*expected);
    // The image covers every section and the BSS; bytes outside the sections are zero.
    std::memcpy(rt::guest_ptr(dol->base()), dol->image().data(), dol->image().size());
    write_boot_info(g_disc->boot_bin(), g_disc->bi2_bin(), g_disc->fst());
}

[[noreturn]] void start_game() {
    rt::Cpu c = rt::new_cpu();
    rt::set_thread_cpu(&c);  // for a crash report's call stack
    init_threads(c);
    // __init_registers: the stack and the two small-data bases.
    c.r[1] = build::at("_stack_addr");
    c.r[2] = build::at("_SDA2_BASE_");
    c.r[13] = build::at("_SDA_BASE_");
    // __init_hardware (FP on, paired singles on, FPRs and caches cleared) has
    // nothing left to do: the Cpu starts zeroed, with both on.
    // The outermost frame: a back chain and LR of -1 end the stack.
    c.r[1] -= 8;
    rt::poke32(c.r[1], 0xFFFFFFFFu);
    rt::poke32(c.r[1] + 4, 0xFFFFFFFFu);
    // __init_data: copy each ROM section to its address (none moves in a DOL),
    // zero each BSS range.
    for (uint32_t e = build::at("_rom_copy_info"); rt::peek32(e + 8) != 0; e += 12) {
        const uint32_t rom = rt::peek32(e), to = rt::peek32(e + 4), size = rt::peek32(e + 8);
        if (rom != to) std::memmove(rt::guest_ptr(to), rt::guest_ptr(rom), size);
    }
    for (uint32_t e = build::at("_bss_init_info"); rt::peek32(e + 4) != 0; e += 8)
        std::memset(rt::guest_ptr(rt::peek32(e)), 0, rt::peek32(e + 4));
    rt::poke32(0x80000044u, 0);  // the debugger's exception mask
    // BI2's debug flag is 0 on a retail disc (no MetroTRK) and it gives no
    // arguments: checked, since the rest of __start is skipped on that account.
    const uint32_t bi2 = rt::peek32(0x800000F4u);
    if (rt::peek32(bi2 + 0x0C) != 0 || rt::peek32(bi2 + 8) != 0)
        rt::fatal(&c, "BI2 asks for a debugger (%u) or passes arguments (at %u): not a retail disc", rt::peek32(bi2 + 0x0C),
                  rt::peek32(bi2 + 8));
    rt::call(c, build::at("DBInit"));
    rt::call(c, build::at("OSInit"));
    // __check_pad3 resets the console when controller 4 holds a button
    // combination at boot (0x800030E4): none is held.
    rt::call(c, build::at("__init_user"));  // static constructors
    c.r[3] = 0;                 // argc
    c.r[4] = 0;                 // argv
    rt::call(c, build::at("main"));
    rt::call(c, build::at("exit"));  // exit(main's result)
    rt::fatal(&c, "exit returned");
}

}  // namespace avf
