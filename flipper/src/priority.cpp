// Host thread priorities (priority.hpp).
#include "priority.hpp"

#include <algorithm>
#include <bit>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dwmapi.h>  // the types only: the function is looked up at run time
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include "qilin/rt/system.hpp"
#elif defined(__APPLE__)
#include <pthread.h>
#include <pthread/qos.h>
#else
#if defined(__ANDROID__)
#include <sched.h>
#include <cstdio>
#include <vector>
#include "qilin/rt/system.hpp"
#endif
#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif

namespace avf {

#if defined(_WIN32)
namespace {
// Looked up when first needed, so the program needs neither avrt.dll nor
// dwmapi.dll to start (both are always there on Windows 10 and 11).
template <class F>
F from_dll(const wchar_t* dll, const char* name) {
    HMODULE m = LoadLibraryExW(dll, nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);  // (the system's, never one beside the game)
    return m ? reinterpret_cast<F>(reinterpret_cast<void*>(GetProcAddress(m, name))) : nullptr;
}
// The process runs above normal (tune_process): background threads then go to the lowest
// level, 8 there, level with other programs' ordinary threads rather than above them.
std::atomic<bool> g_above_normal{false};
}  // namespace
#endif

uint64_t background_cpus(std::span<const uint32_t> speeds) {
    if (speeds.size() > 64 || std::any_of(speeds.begin(), speeds.end(), [](uint32_t s) { return s == 0; })) return 0;
    constexpr size_t kFrames = 3, kLeast = 2;  // (the frame's threads; the cores left to the rest)
    uint64_t rest = 0;
    for (size_t i = 0; i < speeds.size(); ++i) rest |= uint64_t{1} << i;
    size_t kept = 0;
    while (kept < kFrames) {
        uint32_t fastest = 0;
        for (size_t i = 0; i < speeds.size(); ++i)
            if (rest >> i & 1) fastest = std::max(fastest, speeds[i]);
        uint64_t kind = 0;
        for (size_t i = 0; i < speeds.size(); ++i)
            if ((rest >> i & 1) && speeds[i] == fastest) kind |= uint64_t{1} << i;
        if (size_t(std::popcount(rest & ~kind)) < kLeast) break;
        rest &= ~kind, kept += size_t(std::popcount(kind));
    }
    return kept ? rest : 0;
}

#if defined(__ANDROID__)
namespace {
// Each core's speed as the kernel says it (Documentation/ABI/testing/sysfs-devices-system-cpu): its
// capacity, 1024 for the fastest, or else its highest clock. One of the two for all, or none.
uint32_t number_in(const char* format, unsigned cpu) {
    char path[96];
    std::snprintf(path, sizeof path, format, cpu);
    unsigned v = 0;
    if (std::FILE* f = std::fopen(path, "re")) {
        if (std::fscanf(f, "%u", &v) != 1) v = 0;
        std::fclose(f);
    }
    return v;
}
uint64_t slower_cpus() {
    static const uint64_t cpus = [] {
        const long n = sysconf(_SC_NPROCESSORS_CONF);
        if (n < 1 || n > 64) return uint64_t{0};
        for (const char* what : {"/sys/devices/system/cpu/cpu%u/cpu_capacity", "/sys/devices/system/cpu/cpu%u/cpufreq/cpuinfo_max_freq"}) {
            std::vector<uint32_t> speeds;
            for (unsigned i = 0; i < unsigned(n); ++i) speeds.push_back(number_in(what, i));
            if (std::find(speeds.begin(), speeds.end(), 0u) != speeds.end()) continue;
            const uint64_t slow = background_cpus(speeds);
            qilin::rt::log("priority: background work on %d of the %ld cores%s", slow ? std::popcount(slow) : int(n), n, slow ? ", the fastest kept for the frames" : "");
            return slow;
        }
        return uint64_t{0};
    }();
    return cpus;
}
// (Refused where the system allows this app none of them just now: then it stays as it was.)
void keep_to(uint64_t cpus) {
    cpu_set_t set;
    CPU_ZERO(&set);
    for (unsigned i = 0; i < 64; ++i)
        if (cpus >> i & 1) CPU_SET(i, &set);
    sched_setaffinity(0, sizeof set, &set);  // (0: this thread)
}
}  // namespace
unsigned background_cpu_count() { return unsigned(std::popcount(slower_cpus())); }
#else
unsigned background_cpu_count() { return 0; }
#endif

bool set_this_thread_priority(Priority p) {
#if defined(_WIN32)
    if (p == Priority::high) {
        using Av = HANDLE(WINAPI*)(LPCWSTR, LPDWORD);
        static const Av av = from_dll<Av>(L"avrt.dll", "AvSetMmThreadCharacteristicsW");
        DWORD task = 0;
        if (av) av(L"Games", &task);  // without the scheduler service: no change
    }
    const int below = g_above_normal.load(std::memory_order_relaxed) ? THREAD_PRIORITY_LOWEST : THREAD_PRIORITY_BELOW_NORMAL;
    return SetThreadPriority(GetCurrentThread(), p == Priority::high ? THREAD_PRIORITY_ABOVE_NORMAL : below) != 0;
#elif defined(__APPLE__)
    return pthread_set_qos_class_self_np(p == Priority::high ? QOS_CLASS_USER_INTERACTIVE : QOS_CLASS_UTILITY, 0) == 0;
#else
#if defined(__ANDROID__)
    if (p == Priority::background)
        if (const uint64_t cpus = slower_cpus()) keep_to(cpus);
#endif
    const id_t tid = static_cast<id_t>(syscall(SYS_gettid));  // per thread on Linux
    return setpriority(PRIO_PROCESS, tid, p == Priority::high ? -5 : 10) == 0;
#endif
}

void tune_process() {
#if defined(_WIN32)
    // Above normal unless AVF_PRIORITY=normal, and only from normal: a process started lower on
    // purpose (`start /low`, a script running it beside a build) stays where it was put. (Before
    // any background thread starts, which reads it.)
    const char* e = std::getenv("AVF_PRIORITY");
    if (!(e && std::strcmp(e, "normal") == 0) && GetPriorityClass(GetCurrentProcess()) == NORMAL_PRIORITY_CLASS) {
        if (SetPriorityClass(GetCurrentProcess(), ABOVE_NORMAL_PRIORITY_CLASS)) g_above_normal.store(true, std::memory_order_relaxed);
        else qilin::rt::log("priority: the process stays at normal priority (error %lu)", static_cast<unsigned long>(GetLastError()));
    }
#endif
#if defined(_WIN32) && defined(PROCESS_POWER_THROTTLING_CURRENT_VERSION)
    PROCESS_POWER_THROTTLING_STATE t{};
    t.Version = PROCESS_POWER_THROTTLING_CURRENT_VERSION;
#if defined(PROCESS_POWER_THROTTLING_IGNORE_TIMER_RESOLUTION)
    t.ControlMask = PROCESS_POWER_THROTTLING_EXECUTION_SPEED | PROCESS_POWER_THROTTLING_IGNORE_TIMER_RESOLUTION;
#else
    t.ControlMask = PROCESS_POWER_THROTTLING_EXECUTION_SPEED | 0x4;  // ..._IGNORE_TIMER_RESOLUTION
#endif
    t.StateMask = 0;  // neither: full speed, the timer as asked
    // Looked up at run time: the headers declare it only for Windows 8 and up.
    using Set = BOOL(WINAPI*)(HANDLE, PROCESS_INFORMATION_CLASS, LPVOID, DWORD);
    if (auto set = from_dll<Set>(L"kernel32.dll", "SetProcessInformation"))
        set(GetCurrentProcess(), ProcessPowerThrottling, &t, sizeof t);  // before Windows 10: refused, harmless
#endif
}

bool display_vblank(uint64_t& vblank_ns, uint64_t& period_ns) {
#if defined(_WIN32)
    using Get = HRESULT(WINAPI*)(HWND, DWM_TIMING_INFO*);
    static const Get get = from_dll<Get>(L"dwmapi.dll", "DwmGetCompositionTimingInfo");
    if (!get) return false;
    DWM_TIMING_INFO ti{};
    ti.cbSize = sizeof ti;
    if (FAILED(get(nullptr, &ti)) || ti.qpcRefreshPeriod == 0) return false;
    LARGE_INTEGER freq, now;
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&now);
    const auto steady = static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
    const double ns_per_tick = 1e9 / double(freq.QuadPart);
    const double ago = double(int64_t(now.QuadPart) - int64_t(ti.qpcVBlank)) * ns_per_tick;  // negative: a vblank ahead
    vblank_ns = uint64_t(int64_t(steady) - int64_t(ago));
    period_ns = uint64_t(double(ti.qpcRefreshPeriod) * ns_per_tick);
    return period_ns > 0;
#else
    (void)vblank_ns, (void)period_ns;
    return false;
#endif
}

}  // namespace avf
