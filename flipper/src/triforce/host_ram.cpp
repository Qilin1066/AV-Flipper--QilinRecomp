#include "triforce/host_ram.hpp"

#include <chrono>
#include <cstdint>
#include <cstring>
#include <string_view>
#include <system_error>
#include <utility>

#include "qilin/rt/file.hpp"
#include "qilin/rt/system.hpp"
#include "qilin/rt/thread.hpp"

namespace avf::triforce {
namespace {
constexpr auto kPause = std::chrono::milliseconds(500);
}

HostRam::~HostRam() {
    {
        const std::scoped_lock lock(mutex_);
        stop_ = true;
    }
    changed_.notify_all();
    if (thread_.joinable()) thread_.join();
    if (opened()) flush();
}

std::string HostRam::open(const std::filesystem::path& file, std::size_t size, std::function<void()> before_first_write) {
    std::error_code ec;
    std::string found;
    const bool there = std::filesystem::exists(file, ec);
    if (ec) return "it can't be looked up: " + ec.message();
    const std::uintmax_t holds = there ? std::filesystem::file_size(file, ec) : size;
    if (!ec && holds != size)
        return "it holds " + std::to_string(holds) + " bytes, not " + std::to_string(size) + "; move it away to start afresh";
    if (there && (!qilin::rt::read_file(file, found, size) || found.size() != size)) return "it can't be read";
    file_ = file;
    before_first_write_ = std::move(before_first_write);
    bytes_.assign(size, 0);
    if (there) std::memcpy(bytes_.data(), found.data(), size);
    try {
        thread_ = qilin::rt::start_thread([this] { run(); });
    } catch (const std::system_error& e) {
        bytes_.clear();  // (not opened: nothing is written)
        return std::string("there is no thread to save it with: ") + e.what();
    }
    return {};
}

bool HostRam::read(std::size_t at, void* to, std::size_t n) {
    const std::scoped_lock lock(mutex_);
    if (at > bytes_.size() || n > bytes_.size() - at) return false;
    if (n) std::memcpy(to, bytes_.data() + at, n);
    return true;
}

bool HostRam::write(std::size_t at, const void* from, std::size_t n) {
    {
        const std::scoped_lock lock(mutex_);
        if (at > bytes_.size() || n > bytes_.size() - at) return false;
        if (n == 0 || std::memcmp(bytes_.data() + at, from, n) == 0) return true;
        std::memcpy(bytes_.data() + at, from, n);
        ++changes_;
    }
    changed_.notify_one();
    return true;
}

// With the lock held; it is let go while the file is written.
bool HostRam::save(std::unique_lock<std::mutex>& lock) {
    lock.unlock();
    const std::scoped_lock one_at_a_time(file_mutex_);
    lock.lock();
    if (saved_ == changes_) return true;
    const uint64_t now = changes_;
    const std::vector<uint8_t> copy = bytes_;
    lock.unlock();
    if (const auto before = std::exchange(before_first_write_, {})) before();
    std::error_code ec;
    const bool ok = qilin::rt::write_file_atomically(file_, {reinterpret_cast<const char*>(copy.data()), copy.size()}, &ec);
    if (!ok) qilin::rt::log("arcade memory: %s couldn't be saved (%s)", file_.filename().string().c_str(), ec.message().c_str());
    lock.lock();
    if (ok) saved_ = now, failing_ = false;
    else if (!std::exchange(failing_, true)) tell_ = true;
    return ok;
}

bool HostRam::flush() {
    std::unique_lock lock(mutex_);
    return save(lock) && saved_ == changes_;
}

bool HostRam::take_unsaved() {
    const std::scoped_lock lock(mutex_);
    return std::exchange(tell_, false);
}

void HostRam::run() {
    std::unique_lock lock(mutex_);
    uint64_t tried = 0;  // a save that failed waits for the next change
    for (;;) {
        changed_.wait(lock, [&] { return stop_ || (changes_ != saved_ && changes_ != tried); });
        if (stop_) return;
        for (uint64_t seen = changes_;; seen = changes_) {
            changed_.wait_for(lock, kPause, [&] { return stop_ || changes_ != seen; });
            if (stop_) return;
            if (changes_ == seen) break;
            // (Woken by another write: the pause starts again.)
        }
        tried = changes_;
        save(lock);
    }
}

}  // namespace avf::triforce
