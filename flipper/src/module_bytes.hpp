// The game's relocatable modules, kept from the game's own reads of them. The runtime needs each
// module's file as the game links it (rel_module.cpp), on the game's thread: read from the disc image
// there, a slow drive held the whole game for as long. The game has just read the same bytes, which
// came in on the reader thread (dvd.cpp): they are kept here as they pass.
#pragma once

#include <algorithm>
#include <cstdint>
#include <mutex>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace avf {

class ModuleBytes {
public:
    // A module's file: its place on the disc. The order gives its number. A size of 0 keeps nothing.
    void add(uint64_t offset, uint32_t size) {
        const std::lock_guard lock(mutex_);
        files_.push_back({offset, size, {}, false});
    }
    // Bytes of the disc just read (the reader thread). A file read in pieces is kept as they come in
    // order; a piece past what is there yet is left out, and take() then has nothing.
    void read(uint64_t offset, std::span<const uint8_t> bytes) {
        const std::lock_guard lock(mutex_);
        for (File& f : files_) {
            const uint64_t have = f.offset + f.bytes.size(), end = std::min(offset + bytes.size(), f.offset + f.size);
            if (f.taken || offset > have || end <= have) continue;
            const auto more = bytes.subspan(static_cast<size_t>(have - offset), static_cast<size_t>(end - have));
            f.bytes.insert(f.bytes.end(), more.begin(), more.end());
        }
    }
    // The whole file, once: nothing if the game hasn't read all of it.
    std::optional<std::vector<uint8_t>> take(size_t n) {
        const std::lock_guard lock(mutex_);
        if (n >= files_.size() || !files_[n].size || files_[n].taken || files_[n].bytes.size() != files_[n].size) return std::nullopt;
        files_[n].taken = true;
        return std::exchange(files_[n].bytes, {});
    }

private:
    struct File {
        uint64_t offset;
        uint32_t size;
        std::vector<uint8_t> bytes;  // from its start
        bool taken;
    };
    std::mutex mutex_;
    std::vector<File> files_;
};

}  // namespace avf
