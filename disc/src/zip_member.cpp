// A file inside a .zip (zip_member.hpp). Written from PKWARE's APPNOTE.TXT. Runtime code: no std::format.
#include "zip_member.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <mutex>
#include <string_view>
#include <utility>
#include <vector>

#include <miniz.h>  // its inflate and CRC-32

namespace qilin::compressed {

namespace {

constexpr uint32_t kLocalHeader = 0x04034B50u, kCentralHeader = 0x02014B50u, kEnd = 0x06054B50u, kEnd64 = 0x06064B50u,
                   kEnd64Locator = 0x07064B50u;
constexpr uint64_t kMaxDirectory = 64ull << 20;  // a larger central directory is refused
constexpr uint64_t kStateEvery = 4ull << 20;     // unpacked bytes between two noted decoder states
constexpr uint64_t kWindow = TINFL_LZ_DICT_SIZE;
constexpr size_t kInput = 64 * 1024;
constexpr size_t kCursors = 3;  // decoders kept where the last reads ended

uint16_t le16(const uint8_t* p) { return static_cast<uint16_t>(p[0] | p[1] << 8); }
uint32_t le32(const uint8_t* p) { return uint32_t{le16(p)} | uint32_t{le16(p + 2)} << 16; }
uint64_t le64(const uint8_t* p) { return uint64_t{le32(p)} | uint64_t{le32(p + 4)} << 32; }
std::unexpected<std::string> fail(std::string message) { return std::unexpected(std::move(message)); }

bool disc_name(std::string_view name) {
    if (name.empty() || name.back() == '/' || name.starts_with("__MACOSX/")) return false;
    const size_t slash = name.find_last_of("/\\");
    const std::string_view leaf = slash == name.npos ? name : name.substr(slash + 1);
    const size_t dot = leaf.rfind('.');
    if (dot == leaf.npos || dot == 0) return false;  // (".iso" or macOS's "._x.iso" companions aren't images)
    if (leaf.starts_with("._")) return false;
    std::string extension(leaf.substr(dot + 1));
    for (char& c : extension)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    static constexpr std::string_view kDiscs[] = {"iso", "gcm", "ciso", "gcz", "wia", "rvz"};
    return std::ranges::find(kDiscs, extension) != std::end(kDiscs);
}
// A name for a message: control characters and bytes outside ASCII as '?' (the archive needn't say its encoding).
std::string plain(std::string_view text) {
    std::string out(text);
    for (char& c : out)
        if (c < 0x20 || c > 0x7E) c = '?';
    return out;
}

struct Found {
    std::string name;
    uint16_t flags = 0, method = 0;
    uint32_t crc = 0;
    uint64_t packed = 0, unpacked = 0, header = 0;
};

// A deflate decoder somewhere in the file: `window` holds the last 32 KB unpacked, `at` bytes are
// unpacked so far, and the next packed byte is `next` (relative to the member's data).
struct State {
    tinfl_decompressor decoder{};
    std::array<uint8_t, kWindow> window{};
    uint64_t at = 0, next = 0;
    // The earliest unpacked byte still in the window.
    uint64_t from() const { return at - std::min(at, kWindow); }
};
struct Cursor {
    State state;
    std::vector<uint8_t> input;  // packed bytes from input_at
    uint64_t input_at = 0;
    uint64_t used = 0;           // when it last served a read; 0: never set
};

}  // namespace

bool is_zip(std::span<const uint8_t> b) {
    return b.size() >= 4 && (le32(b.data()) == kLocalHeader || le32(b.data()) == kEnd);  // (kEnd: an empty one)
}

struct ZipMember::Impl {
    ReadFn file;
    Found entry;
    uint64_t data = 0;  // where the member's bytes start in the archive

    // A deflated member's decoders.
    std::mutex mutex;
    std::vector<std::unique_ptr<const State>> states;  // in the file's order, about kStateEvery apart; the first is its start
    std::array<Cursor, kCursors> cursors;
    uint64_t tick = 0;
    uint64_t crc_at = 0;  // unpacked bytes the CRC covers so far
    mz_ulong crc = MZ_CRC32_INIT;
    std::string damaged;  // why nothing more can be read

    std::unexpected<std::string> broken(const std::string& why) {
        damaged = plain(entry.name) + " in this .zip " + why + ": unpack or download it again";
        return fail(damaged);
    }

    // Decode on until `cursor` has gone past its place, by 1 to 32768 bytes.
    Result<void> step(Cursor& cursor) {
        State& s = cursor.state;
        for (;;) {
            uint64_t have = cursor.input_at + cursor.input.size();
            if (s.next >= have && have < entry.packed) {
                cursor.input.resize(static_cast<size_t>(std::min<uint64_t>(kInput, entry.packed - s.next)));
                cursor.input_at = s.next;
                if (!file(data + s.next, cursor.input)) {
                    cursor.input.clear();
                    return fail("the .zip can't be read (is the drive it is on still there?)");
                }
                have = cursor.input_at + cursor.input.size();
            }
            const uint8_t* in = cursor.input.data() + (s.next - cursor.input_at);
            size_t in_size = static_cast<size_t>(have - s.next);
            const size_t place = static_cast<size_t>(s.at % kWindow);
            size_t out_size = static_cast<size_t>(kWindow) - place;
            const tinfl_status status = tinfl_decompress(&s.decoder, in, &in_size, s.window.data(), s.window.data() + place, &out_size,
                                                         have < entry.packed ? TINFL_FLAG_HAS_MORE_INPUT : 0);
            s.next += in_size;
            if (s.at + out_size > entry.unpacked) return broken("unpacks to more than the archive's directory says");
            if (crc_at == s.at) {
                crc = mz_crc32(crc, s.window.data() + place, out_size);
                crc_at += out_size;
                if (crc_at == entry.unpacked && static_cast<uint32_t>(crc) != entry.crc) return broken("is damaged (its CRC-32 doesn't match)");
            }
            s.at += out_size;
            if (status < TINFL_STATUS_DONE) return broken("is damaged (its compressed data doesn't decode)");
            if (status == TINFL_STATUS_DONE && s.at != entry.unpacked) return broken("ends before the size the archive's directory gives it");
            if (out_size == 0) {
                if (status == TINFL_STATUS_NEEDS_MORE_INPUT && s.next < entry.packed) continue;
                return broken("is damaged (its compressed data is cut short)");
            }
            if (s.at >= states.size() * kStateEvery && s.at < entry.unpacked) states.push_back(std::make_unique<const State>(s));
            return {};
        }
    }

    Result<void> read(uint64_t offset, std::span<uint8_t> out) {
        if (offset > entry.unpacked || out.size() > entry.unpacked - offset) return fail("a read past the end of " + plain(entry.name) + " in the .zip");
        if (out.empty()) return {};
        if (entry.method == 0) {
            if (!file(data + offset, out)) return fail("the .zip can't be read (is the drive it is on still there?)");
            return {};
        }
        const std::lock_guard lock(mutex);
        if (!damaged.empty()) return fail(damaged);
        if (states.empty()) {
            auto start = std::make_unique<State>();
            tinfl_init(&start->decoder);
            states.push_back(std::move(start));
        }
        // The decoder nearest before the place: one still holding it or short of it, else the last noted state.
        const auto after = std::ranges::upper_bound(states, offset, {}, [](const auto& s) { return s->at; });
        const State& noted = **std::prev(after);
        Cursor* best = nullptr;
        for (Cursor& c : cursors)
            if (c.used && c.state.from() <= offset && c.state.at >= noted.at && (!best || c.state.at > best->state.at)) best = &c;
        if (!best) {
            best = &*std::ranges::min_element(cursors, {}, &Cursor::used);
            best->state = noted;
            best->input.clear();
            best->input_at = noted.next;
        }
        best->used = ++tick;
        State& s = best->state;
        while (!out.empty()) {
            while (s.at <= offset)
                if (auto r = step(*best); !r) {
                    best->used = 0;
                    return r;
                }
            const size_t place = static_cast<size_t>(offset % kWindow);
            const size_t n = static_cast<size_t>(std::min({uint64_t{out.size()}, s.at - offset, kWindow - place}));
            std::memcpy(out.data(), s.window.data() + place, n);
            offset += n;
            out = out.subspan(n);
        }
        return {};
    }
};

namespace {

// The archive's directory: where it is and how many entries, from the record at the archive's end.
struct Directory {
    uint64_t offset = 0, size = 0, count = 0;
};
Result<Directory> find_directory(const ReadFn& read, uint64_t file_size) {
    constexpr size_t kEndSize = 22;
    const std::string cut = "a .zip without its directory (cut short by an unfinished download or copy?)";
    if (file_size < kEndSize) return fail(cut);
    std::vector<uint8_t> tail(static_cast<size_t>(std::min<uint64_t>(file_size, kEndSize + 0xFFFF)));
    const uint64_t tail_at = file_size - tail.size();
    if (!read(tail_at, tail)) return fail("the .zip can't be read");
    for (size_t at = tail.size() - kEndSize + 1; at-- > 0;) {
        const uint8_t* e = tail.data() + at;
        if (le32(e) != kEnd || at + kEndSize + le16(e + 20) > tail.size()) continue;
        Directory d{le32(e + 16), le32(e + 12), le16(e + 10)};
        const uint16_t disk = le16(e + 4), directory_disk = le16(e + 6);
        uint64_t limit = tail_at + at;
        if (d.offset == 0xFFFFFFFFu || d.size == 0xFFFFFFFFu || d.count == 0xFFFF || disk == 0xFFFF) {  // ZIP64
            uint8_t locator[20], end64[56];
            if (limit < sizeof locator || !read(limit - sizeof locator, locator) || le32(locator) != kEnd64Locator) return fail(cut);
            const uint64_t where = le64(locator + 8);
            if (where > limit || limit - where < sizeof end64 || !read(where, end64) || le32(end64) != kEnd64) return fail(cut);
            if (le32(end64 + 16) != le32(end64 + 20)) return fail("a .zip in several parts: join and unpack it first");
            d = {le64(end64 + 48), le64(end64 + 40), le64(end64 + 32)};
            limit = where;
        } else if (disk != directory_disk || disk != 0) {
            return fail("a .zip in several parts: join and unpack it first");
        }
        if (d.offset > limit || d.size > limit - d.offset || d.size > kMaxDirectory) return fail(cut);
        return d;
    }
    return fail(cut);
}

}  // namespace

Result<ZipMember> ZipMember::open_disc(ReadFn read, uint64_t file_size) {
    const auto where = find_directory(read, file_size);
    if (!where) return fail(where.error());
    std::vector<uint8_t> directory(static_cast<size_t>(where->size));
    if (!directory.empty() && !read(where->offset, directory)) return fail("the .zip can't be read");
    std::vector<Found> found;
    size_t at = 0;
    for (uint64_t i = 0; i < where->count; ++i) {
        constexpr size_t kFixed = 46;
        const std::string damaged = "a .zip whose directory is damaged";
        if (directory.size() - at < kFixed || le32(directory.data() + at) != kCentralHeader) return fail(damaged);
        const uint8_t* e = directory.data() + at;
        const size_t name = le16(e + 28), extra = le16(e + 30), comment = le16(e + 32);
        if (directory.size() - at - kFixed < name + extra + comment) return fail(damaged);
        Found f;
        f.name.assign(reinterpret_cast<const char*>(e + kFixed), name);
        f.flags = le16(e + 8), f.method = le16(e + 10), f.crc = le32(e + 16);
        f.packed = le32(e + 20), f.unpacked = le32(e + 24), f.header = le32(e + 42);
        // ZIP64: the fields that don't fit, in this order, in the extra field of kind 1.
        for (size_t x = 0; x + 4 <= extra;) {
            const uint8_t* field = e + kFixed + name + x;
            const size_t size = le16(field + 2);
            if (size > extra - x - 4) break;
            if (le16(field) == 1) {
                size_t used = 0;
                for (uint64_t* value : {&f.unpacked, &f.packed, &f.header})
                    if (*value == 0xFFFFFFFFu) {
                        if (used + 8 > size) return fail(damaged);
                        *value = le64(field + 4 + used);
                        used += 8;
                    }
            }
            x += 4 + size;
        }
        at += kFixed + name + extra + comment;
        if (disc_name(f.name)) found.push_back(std::move(f));
    }
    if (found.empty()) return fail("a .zip with no disc image in it (.iso, .gcm, .ciso, .gcz, .wia or .rvz)");
    if (found.size() > 1)
        return fail("a .zip with " + std::to_string(found.size()) + " disc images in it (" + plain(found[0].name) + ", " + plain(found[1].name) +
                    (found.size() > 2 ? ", ..." : "") + "): unpack the one you want");
    Found& f = found.front();
    const std::string name = plain(f.name);
    if (f.flags & 1) return fail("a .zip whose " + name + " is encrypted with a password: unpack it first");
    if (f.method != 0 && f.method != MZ_DEFLATED)
        return fail("a .zip whose " + name + " is packed with a method not read here (" + std::to_string(f.method) + "): unpack it first");
    if (f.method == 0 && f.packed != f.unpacked) return fail("a .zip whose directory is damaged");
    uint8_t local[30];
    const std::string cut = "a .zip whose " + name + " lies outside the archive (is it cut short?)";
    if (f.header > file_size || file_size - f.header < sizeof local) return fail(cut);
    if (!read(f.header, local)) return fail("the .zip can't be read");
    if (le32(local) != kLocalHeader) return fail("a .zip whose directory is damaged");
    const uint64_t data = f.header + sizeof local + le16(local + 26) + le16(local + 28);
    if (data > file_size || f.packed > file_size - data) return fail(cut);

    auto impl = std::make_unique<Impl>();
    impl->file = std::move(read);
    impl->entry = std::move(f);
    impl->data = data;
    return ZipMember(std::move(impl));
}

ZipMember::ZipMember(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
ZipMember::ZipMember(ZipMember&&) noexcept = default;
ZipMember& ZipMember::operator=(ZipMember&&) noexcept = default;
ZipMember::~ZipMember() = default;
const std::string& ZipMember::name() const { return impl_->entry.name; }
uint64_t ZipMember::size() const { return impl_->entry.unpacked; }
uint32_t ZipMember::crc32() const { return impl_->entry.crc; }
Result<void> ZipMember::read(uint64_t offset, std::span<uint8_t> out) const { return impl_->read(offset, out); }

}  // namespace qilin::compressed
