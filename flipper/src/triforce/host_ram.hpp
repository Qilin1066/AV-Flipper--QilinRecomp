// Memory of the arcade board that outlives its power, kept as a file of the host's: the battery
// backed settings and records, and the part of the media board's memory the rankings use.
//
// The game writes it a few bytes at a time; the file is written whole (a sibling first, then a
// rename) by a thread of its own, once the writes have paused for half a second.
#pragma once

#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace avf::triforce {

class HostRam {
public:
    HostRam() = default;
    ~HostRam();
    HostRam(const HostRam&) = delete;
    HostRam& operator=(const HostRam&) = delete;

    // The file's bytes, or zeros if there is no file. An empty string, or why it can't be used:
    // a file of another size is left alone, not replaced.
    // `before_first_write` is called once, on the thread that saves, before the file is first replaced.
    std::string open(const std::filesystem::path& file, std::size_t size, std::function<void()> before_first_write = {});
    bool opened() const { return !bytes_.empty(); }

    // False if the range isn't within the memory.
    bool read(std::size_t at, void* to, std::size_t n);
    bool write(std::size_t at, const void* from, std::size_t n);
    // The file is as the memory is when this returns true.
    bool flush();
    // Whether the file couldn't be written since this was last asked: told once, and again only for a
    // failure after it could be.
    bool take_unsaved();

private:
    void run();
    bool save(std::unique_lock<std::mutex>& lock);

    std::mutex mutex_, file_mutex_;
    std::condition_variable changed_;
    std::filesystem::path file_;
    std::function<void()> before_first_write_;  // under file_mutex_ once open
    std::vector<uint8_t> bytes_;
    uint64_t changes_ = 0, saved_ = 0;
    bool stop_ = false;
    bool failing_ = false, tell_ = false;  // the last write failed; and it hasn't been told (take_unsaved)
    std::thread thread_;
};

}  // namespace avf::triforce
