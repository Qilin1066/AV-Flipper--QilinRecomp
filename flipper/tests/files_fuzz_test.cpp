// The player's own files, damaged or made up (fuzz.hpp): saves brought in (.gci, .gcs, .sav), F-Zero AX's
// licence card, the settings file, the hash in front of the pipeline cache. Each reads or is refused in
// words, and nothing is written but in the card's own folder. No player's file: all are made here.
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <random>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "boot.hpp"
#include "builds.hpp"
#include "card.hpp"
#include "device_harness.hpp"
#include "fuzz.hpp"
#include "later.hpp"
#include "qilin/host/cache_file.hpp"
#include "qilin/rt/file.hpp"
#include "settings.hpp"
#include "triforce/card_reader.hpp"

namespace rt = qilin::rt;
namespace fs = std::filesystem;
using fuzz::Bytes;

namespace {
fs::path folder;
int failures = 0;
void check(bool ok, const char* what, const std::string& detail = {}) {
    if (ok) return;
    ++failures;
    std::fprintf(stderr, "FAIL: %s%s%s\n", what, detail.empty() ? "" : ": ", detail.c_str());
}
void os_get_time(rt::Cpu& c) { c.r[3] = 0, c.r[4] = 0; }
const rt::FunctionEntry kFunctions[] = {{0x800C997Cu, os_get_time}, {0x8018DF14u, os_get_time}, {0x801D98B8u, os_get_time}};

void write(const fs::path& file, const Bytes& bytes) {
    std::ofstream out(file, std::ios::binary | std::ios::trunc);
    out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
}
std::string text_of(const Bytes& b) { return std::string(b.begin(), b.end()); }
Bytes bytes_of(std::string_view s) { return Bytes(s.begin(), s.end()); }

// A save of one block as each form holds it.
Bytes make_save(size_t header, bool swapped) {
    Bytes b(header + 64 + 8192, 0x5A);
    uint8_t* const e = b.data() + header;
    std::memset(e, 0, 64);
    std::memcpy(e, "GEZE8P", 6), std::memcpy(e + 8, "fuzz.dat", 8);
    e[6] = 0xFF, e[0x34] = 4, e[0x37] = 5, e[0x39] = 1, e[0x3E] = 0, e[0x3F] = 0x20;
    if (swapped) {
        std::swap(e[6], e[7]);
        for (size_t at = 0x2C; at < 64; at += 2) std::swap(e[at], e[at + 1]);
    }
    return b;
}
}  // namespace
namespace avf {
uint64_t calendar_lag_ticks() { return 0; }
}
namespace qilin::host {
fs::path user_folder() { return folder; }
}

int main() {
    qilin::set_running_build(qilin::pinned_build());
    const fs::path root = fs::temp_directory_path() / ("avf-files-fuzz-" + std::to_string(std::random_device{}()));
    folder = root / "data";
    fs::create_directories(folder / "card-a");
    rt::init({kFunctions, {}});
    std::memcpy(rt::guest_ptr(0x80000000u), "GEZE8P", 6);
    fuzz::Random random(0x53415645);

    // ---- saves
    const struct {
        const char* extension;
        size_t header;
        bool swapped;
    } forms[] = {{".gci", 0, false}, {".gcs", 0x110, false}, {".sav", 0x80, true}};
    for (const auto& form : forms) {
        const Bytes good = make_save(form.header, form.swapped);
        const fs::path from = root / (std::string("save") + form.extension);
        std::string said, error;
        write(from, good);
        check(avf::card_import(0, from, true, said, error), "the save they are all made from is taken", error);
        int taken = 0;
        for (int i = 0; i < 8; ++i) {
            Bytes b = good;
            const Bytes head = fuzz::altered(Bytes(good.begin(), good.begin() + static_cast<std::ptrdiff_t>(form.header + 64)), form.header + 64, random);
            if (i % 8 == 0) b = head;
            else for (size_t k = 0; k < std::min(head.size(), form.header + 64); ++k) b[k] = head[k];
            write(from, b);
            error.clear();
            if (avf::card_import(0, from, true, said, error)) ++taken;
            else check(!error.empty(), "a save refused says why");
            if (i % 4 == 3) {
                std::vector<std::string> problems;
                (void)avf::card_saves(0, &problems);
                check(problems.empty(), "what was put on the card reads as a card file", problems.empty() ? "" : problems.front());
                fs::remove_all(folder / "card-a"), fs::create_directories(folder / "card-a");
            }
        }
        std::printf("%s: %d of 8 altered saves taken\n", form.extension, taken);
        fs::remove(from);
    }
    check(std::distance(fs::directory_iterator(root), fs::directory_iterator()) == 1, "nothing was written beside the data folder");
    {
        // Codes and a name that would be a path, or a device's name, as a host file's.
        Bytes b = make_save(0, false);
        std::memcpy(b.data(), "CON.AB", 6), std::memcpy(b.data() + 8, "../../x:\\y", 11);
        const fs::path from = root / "device.gci";
        std::string said, error;
        write(from, b);
        check(avf::card_import(0, from, false, said, error) && fs::exists(folder / "card-a" / "CON%2EAB-..%2F..%2Fx%3A%5Cy.gci"),
              "a save's codes and name are only ever a plain file's name", error);
        fs::remove(from);
    }
    // Damaged files already in the folder, as the menu lists them.
    for (int i = 0; i < 10; ++i) write(folder / "card-a" / ("f" + std::to_string(i) + ".gci"), fuzz::altered(make_save(0, false), 64, random));
    std::vector<std::string> problems;
    (void)avf::card_saves(0, &problems);
    (void)avf::card_blocks_used(0);

    // ---- the licence card
    {
        namespace tri = avf::triforce;
        tri::LicenceCard card;
        card.written = 5;
        for (size_t i = 0; i < card.data.size(); ++i) card.data[i] = static_cast<uint8_t>(i);
        const Bytes good = tri::card_to_bytes(card);
        int read = 0;
        for (int i = 0; i < 1000; ++i) {
            const auto got = tri::card_from_bytes(fuzz::altered(good, 12, random));
            if (got) ++read, check(got->written <= 7, "a card has three tracks");
        }
        std::printf("licence cards: %d of 1000 altered ones read\n", read);
    }

    // ---- the settings
    {
        const Bytes good = bytes_of(avf::settings_text(avf::default_settings()));
        for (int i = 0; i < 40; ++i) {
            Bytes b = fuzz::altered(good, good.size(), random);
            for (size_t more = random.below(12); more && !b.empty(); --more) {  // a value in another's place
                const size_t at = random.below(b.size()), from = random.below(b.size());
                b[at] = random.below(3) ? b[from] : static_cast<uint8_t>("0123456789-:=[]\"#x,\n\r"[random.below(21)]);
            }
            if (i % 5 == 0) {
                const uint8_t mark = i % 2 ? 0xFF : 0xFE;  // (UTF-16's, in either order)
                b.insert(b.begin(), {mark, static_cast<uint8_t>(mark ^ 1)});
            }
            std::vector<std::string> errors;
            const std::string text = avf::settings_text_from_file(text_of(b));
            const avf::Settings s = avf::parse_settings_keeping_going(text, errors);
            avf::Settings back;
            std::string error;
            check(avf::parse_settings(avf::settings_text(s), back, error), "what was made of a damaged file is written so that it reads", error);
        }
        const fs::path file = avf::settings_file(folder);
        write(file, Bytes(1u << 20, 'x'));
        problems.clear();
        (void)avf::load_settings(folder, &problems);
        fs::path bad = file;
        bad += ".bad";
        check(problems.size() == 1 && fs::file_size(bad) == 1u << 20 && fs::file_size(file) < 1u << 20,
              "a file far too large for the settings is moved aside and the defaults written, and the player told");
    }

    // ---- the pipeline cache's seal
    {
        namespace cache = qilin::host::cache_file;
        const fs::path file = folder / "sealed.bin";
        std::string inside(10'003, '\0');
        for (size_t i = 0; i < inside.size(); ++i) inside[i] = static_cast<char>(i * 31 + i / 251);
        check(cache::write_sealed(file, inside), "a sealed file is written");
        std::string whole;
        check(rt::read_file(file, whole) && cache::unsealed(whole) == inside, "and opens as it was");
        check(!rt::read_file(file, whole, 10'000) && cache::unsealed("an earlier version's") == "an earlier version's" && cache::unsealed("") == "",
              "a file longer than asked for isn't read; one without a seal is given as it is");
        const Bytes good = bytes_of(whole);
        for (int i = 0; i < 200; ++i) {
            const Bytes b = fuzz::altered(good, 40, random);
            const std::string text = text_of(b);
            const auto got = cache::unsealed(text);
            check(b == good || !got || !text.starts_with("QILSEAL1") || *got == inside, "a changed file doesn't open");
        }
    }

    check(fuzz::memory_stayed_under(500), "no file made it take gigabytes");
    std::error_code ec;
    fs::remove_all(root, ec);
    std::printf("%s\n", failures ? "FAILED" : "files fuzz test: all passed");
    return failures ? 1 : 0;
}
