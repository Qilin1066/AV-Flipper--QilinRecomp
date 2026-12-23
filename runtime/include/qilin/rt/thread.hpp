// Threads started while a game runs that it can do without. std::thread throws std::system_error
// where the system has no thread to give; the caller catches it and goes on another way. This starts
// one, or refuses as the system would where a test asks for that.
#pragma once

#include <atomic>
#include <system_error>
#include <thread>
#include <utility>

namespace qilin::rt {

inline std::atomic<int> g_refuse_threads{0};  // (tests) so many of the next starts are refused

template <class F, class... Args>
std::thread start_thread(F&& f, Args&&... args) {
    if (g_refuse_threads.load(std::memory_order_relaxed) > 0 && g_refuse_threads.fetch_sub(1, std::memory_order_relaxed) > 0)
        throw std::system_error(std::make_error_code(std::errc::resource_unavailable_try_again), "start_thread");
    return std::thread(std::forward<F>(f), std::forward<Args>(args)...);
}

}  // namespace qilin::rt
