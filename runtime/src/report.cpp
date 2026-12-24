// The crash handler (report.hpp): signals on POSIX, the unhandled-exception
// filter on Windows, and std::terminate. What it does isn't async-signal-safe
// (formatting, stdio), but the program is ending either way; SA_RESETHAND
// means a second fault inside the handler just ends it.
#include "qilin/rt/report.hpp"

#include <cstdint>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <new>
#include <string>
#include <thread>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <psapi.h>

#include <csignal>
#include <cstdint>
#include <cstring>
#else
#include <csignal>
#endif
#if defined(__APPLE__)
#include <TargetConditionals.h>
#endif

namespace qilin::rt {

bool guest_address_of(const void* host, uint32_t& guest);  // (system.cpp)

namespace {
// Memory the system refuses is asked for again for up to two seconds before `new` throws: a loaded
// PC often has some again within a moment (Windows refuses while it makes its page file larger, or
// until a compiler beside the game ends), and nearly nothing in the game can go on without.
// Once the two seconds have passed in vain, the next ten don't wait: whoever catches bad_alloc
// (a texture pack's picture, the settings menu) goes on without, and shouldn't stop the game each time.
// Nothing is logged here: the log needs memory of its own, and a lock its caller may hold.
constexpr int kMemoryTries = 40;
constexpr auto kMemoryPause = std::chrono::milliseconds(50);
std::atomic<int64_t> g_memory_refused{INT64_MIN};  // when the last wait ended in vain (steady clock, ms)
std::atomic<unsigned> g_memory_waits{0};
int64_t steady_ms() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
void wait_for_memory() {
    thread_local int tries = 0;
    thread_local int64_t last = 0;
    const int64_t now = steady_ms(), refused = g_memory_refused.load(std::memory_order_relaxed);
    if (refused != INT64_MIN && now - refused < 10'000) throw std::bad_alloc();
    if (now - last > 1000) tries = 0;  // (another request: this one's calls are 50 ms apart)
    if (++tries > kMemoryTries) {
        tries = 0;
        g_memory_refused.store(now, std::memory_order_relaxed);
        throw std::bad_alloc();
    }
    g_memory_waits.fetch_add(1, std::memory_order_relaxed);
    std::this_thread::sleep_for(kMemoryPause);
    last = steady_ms();
}
// What a crash for want of memory adds: how much the system has left, where that is known.
void describe_memory(char* text, size_t room) {
#if defined(_WIN32)
    MEMORYSTATUSEX m{};
    m.dwLength = sizeof m;
    if (GlobalMemoryStatusEx(&m)) {
        std::snprintf(text, room, "; the PC refused memory with %llu MB left of %llu, the page file's among them (asked again %u times)",
                      static_cast<unsigned long long>(m.ullAvailPageFile >> 20), static_cast<unsigned long long>(m.ullTotalPageFile >> 20),
                      g_memory_waits.load(std::memory_order_relaxed));
        return;
    }
#endif
    std::snprintf(text, room, "; the system refused memory (asked again %u times)", g_memory_waits.load(std::memory_order_relaxed));
}

// A fault's address as the guest's, where it is one: lifted code that follows a bad pointer of
// the game's faults inside the guest's reservation, and the host address alone (the reservation's
// base plus it, different every run) didn't say which guest address was touched.
void name_guest_address(char* what, size_t size, const void* address) {
    uint32_t guest = 0;
    if (!address || !guest_address_of(address, guest)) return;
    const size_t used = std::strlen(what);
    if (used + 1 < size) std::snprintf(what + used, size - used, ": guest address %08X, not mapped or not to be written", guest);
}

[[noreturn]] void on_terminate() {
    const char* what = "an error nothing caught (std::terminate)";
    char text[400];
    if (const std::exception_ptr e = std::current_exception()) {
        try {
            std::rethrow_exception(e);
        } catch (const std::bad_alloc& x) {
            char memory[160];
            describe_memory(memory, sizeof memory);
            std::snprintf(text, sizeof text, "an exception nothing caught: %s%s", x.what(), memory);
            what = text;
        } catch (const std::exception& x) {
            std::snprintf(text, sizeof text, "an exception nothing caught: %s", x.what());
            what = text;
        } catch (...) {
            what = "an exception nothing caught";
        }
    }
    report_crash(what);
    std::_Exit(70);
}

#if defined(_WIN32)
#if defined(_MSC_VER) && defined(_WIN64)
// A C++ exception nothing caught reaches the filter below before std::terminate, as a code
// (E06D7363) and pointers: its type's name (as the compiler writes it) and, where the type
// derives from std::exception, what it says. False if the record isn't one this can read.
bool describe_cpp_exception(const EXCEPTION_RECORD& r, char* text, size_t room) {
    constexpr DWORD kCppException = 0xE06D7363;
    if (r.ExceptionCode != kCppException || r.NumberParameters < 4 || (r.ExceptionInformation[0] & ~ULONG_PTR{15}) != 0x19930520) return false;
    // (all 32-bit places in the module that threw)
    struct Thrown { uint32_t attributes; int32_t unwind, forward, types; };
    struct Type { uint32_t properties; int32_t descriptor, displacement, vbtable, vdisplacement; };
    struct Descriptor { const void* vtable; void* spare; char name[1]; };
    const auto* const module = reinterpret_cast<const char*>(r.ExceptionInformation[3]);
    const auto* const thrown = reinterpret_cast<const Thrown*>(r.ExceptionInformation[2]);
    const auto* const object = reinterpret_cast<const char*>(r.ExceptionInformation[1]);
    if (!module || !thrown || !object || !thrown->types) return false;
    const auto* const types = reinterpret_cast<const int32_t*>(module + thrown->types);  // how many, then each
    const char *name = nullptr, *says = "";
    for (int32_t i = 0; i < types[0] && i < 32; ++i) {
        const auto* const type = reinterpret_cast<const Type*>(module + types[1 + i]);
        const char* const n = reinterpret_cast<const Descriptor*>(module + type->descriptor)->name;
        if (!name) name = n;  // (the type itself comes first, then its bases)
        if (type->vbtable < 0 && std::strcmp(n, ".?AVexception@std@@") == 0)
            says = reinterpret_cast<const std::exception*>(object + type->displacement)->what();
    }
    if (!name) return false;
    char memory[160] = "";
    if (std::strstr(name, "bad_alloc")) describe_memory(memory, sizeof memory);
    std::snprintf(text, room, "an exception nothing caught: %s (%s) at %p%s", says, name, r.ExceptionAddress, memory);
    return true;
}
#endif
// Where the fault is: the module's file name and the place in it. The addresses change with every
// start of the PC or the program, and a fault in one of the system's libraries (its heap, most of
// all) is another matter than one in ours. Asked of the kernel, which needs no lock of the loader's
// or the heap's, one of which the thread may hold. Empty if the address is in no module.
void describe_place(const void* address, char* text, size_t room) {
    if (room) text[0] = 0;
    MEMORY_BASIC_INFORMATION m{};
    if (!VirtualQuery(address, &m, sizeof m) || m.State != MEM_COMMIT || m.Type != MEM_IMAGE) return;
    char path[MAX_PATH] = "";  // (a device's path)
    const DWORD length = K32GetMappedFileNameA(GetCurrentProcess(), const_cast<void*>(address), path, sizeof path - 1);
    if (!length || length >= sizeof path) return;
    path[length] = 0;
    const char* const slash = std::strrchr(path, '\\');
    std::snprintf(text, room, " (%s+0x%llX)", slash ? slash + 1 : path,
                  static_cast<unsigned long long>(static_cast<const char*>(address) - static_cast<const char*>(m.AllocationBase)));
}
LONG WINAPI on_exception(EXCEPTION_POINTERS* e) {
    const EXCEPTION_RECORD& r = *e->ExceptionRecord;
#if defined(_MSC_VER) && defined(_WIN64)
    char cpp[480];
    if (describe_cpp_exception(r, cpp, sizeof cpp)) {
        report_crash(cpp);
        std::_Exit(70);
    }
#elif defined(__MINGW32__)
    // MinGW's C++ exception ("CCG "), raised so that it may be gone on from: then its library finds
    // that nothing catches it and calls std::terminate, and on_terminate can say what it is.
    constexpr DWORD kGnuException = 0x20474343;
    if (r.ExceptionCode == kGnuException && !(r.ExceptionFlags & EXCEPTION_NONCONTINUABLE)) return EXCEPTION_CONTINUE_EXECUTION;
#endif
    const char* kind = r.ExceptionCode == EXCEPTION_ACCESS_VIOLATION        ? "an access violation"
                       : r.ExceptionCode == EXCEPTION_STACK_OVERFLOW        ? "a stack overflow"
                       : r.ExceptionCode == EXCEPTION_ILLEGAL_INSTRUCTION   ? "an illegal instruction"
                       : r.ExceptionCode == EXCEPTION_INT_DIVIDE_BY_ZERO    ? "an integer division by zero"
                       : r.ExceptionCode == EXCEPTION_IN_PAGE_ERROR         ? "a page that couldn't be read in"
                                                                            : "an exception";
    char place[MAX_PATH + 32], what[MAX_PATH + 256];
    describe_place(r.ExceptionAddress, place, sizeof place);
    // (The first parameter: 0 a read, 1 a write, 8 code run from memory that may not run it, DEP's.)
    const ULONG_PTR access = r.NumberParameters >= 1 ? r.ExceptionInformation[0] : 0;
    if (r.ExceptionCode == EXCEPTION_ACCESS_VIOLATION && r.NumberParameters >= 2)
        std::snprintf(what, sizeof what, "%s (%s address %p) at %p%s", kind, access == 1 ? "writing" : access == 8 ? "running code at" : "reading",
                      reinterpret_cast<void*>(r.ExceptionInformation[1]), r.ExceptionAddress, place);
    else
        std::snprintf(what, sizeof what, "%s (code %08lX) at %p%s", kind, static_cast<unsigned long>(r.ExceptionCode), r.ExceptionAddress, place);
    if (r.ExceptionCode == EXCEPTION_ACCESS_VIOLATION && r.NumberParameters >= 2 && access != 8)
        name_guest_address(what, sizeof what, reinterpret_cast<void*>(r.ExceptionInformation[1]));
    report_crash(what);
    std::_Exit(70);
}
// abort() (a failed check in a library, a pure virtual call) and the C runtime's check of its
// arguments end the program without an exception the filter above sees: before these, such an end
// left no report and no line in the log.
void on_abort(int) {
    report_crash("an abort (abort() was called: a check that failed, or a pure virtual call)");
    std::_Exit(70);
}
#if defined(_MSC_VER) || defined(_UCRT)
void on_invalid_parameter(const wchar_t*, const wchar_t*, const wchar_t*, unsigned, uintptr_t) {
    report_crash("an invalid argument given to the C runtime");
    std::_Exit(70);
}
#endif
#else
void on_signal(int sig, siginfo_t* info, void*) {
    const char* kind = sig == SIGSEGV ? "a segmentation fault"
                       : sig == SIGBUS ? "a bus error"
                       : sig == SIGILL ? "an illegal instruction"
                       : sig == SIGFPE ? "an arithmetic fault"
                                       : "an abort";
    char what[192];
    std::snprintf(what, sizeof what, "%s (address %p)", kind, info ? info->si_addr : nullptr);
    if (info && (sig == SIGSEGV || sig == SIGBUS)) name_guest_address(what, sizeof what, info->si_addr);
    report_crash(what);
    std::_Exit(70);
}
#endif
}  // namespace

void install_crash_handler() {
    std::set_terminate(on_terminate);
#if defined(_WIN32)
    SetUnhandledExceptionFilter(on_exception);
    std::signal(SIGABRT, on_abort);
#if defined(_MSC_VER) || defined(_UCRT)
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);  // (no dialog, no Watson: the report is ours)
    _set_invalid_parameter_handler(on_invalid_parameter);
#endif
#else
    struct sigaction sa;
    std::memset(&sa, 0, sizeof sa);
    sa.sa_sigaction = on_signal;
    sa.sa_flags = SA_SIGINFO | SA_RESETHAND | SA_ONSTACK;  // (on prepare_crash_stack's stack where the thread has one)
    sigemptyset(&sa.sa_mask);
    for (int sig : {SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT}) sigaction(sig, &sa, nullptr);
#endif
    prepare_crash_stack();
    std::set_new_handler(wait_for_memory);
}

void prepare_crash_stack() {
    // Microsoft's runtime keeps the terminate handler per thread (the standard's is the
    // program's): each thread that asks gets it (found by Rhythm Heaven Fever's exception test).
    std::set_terminate(on_terminate);
#if defined(_WIN32)
    // What is left for the handler once the stack has overflowed: without it, a
    // report of the overflow would overflow again and end the program silently.
    ULONG reserve = 64u << 10;
    SetThreadStackGuarantee(&reserve);
#else
    struct AltStack {
        stack_t s{};
        AltStack() {
            s.ss_size = 64u << 10;
            s.ss_sp = std::malloc(s.ss_size);
            if (s.ss_sp && sigaltstack(&s, nullptr) != 0) std::free(s.ss_sp), s.ss_sp = nullptr;
        }
        ~AltStack() {  // the thread ends: the stack goes with it
            if (!s.ss_sp) return;
            stack_t off{};
            off.ss_flags = SS_DISABLE;
            sigaltstack(&off, nullptr);
            std::free(s.ss_sp);
        }
    };
    thread_local AltStack stack;
    (void)stack;
#endif
}

// (Compiled into each platform's kit, and once for each architecture of the macOS one: the
// player's own build of the game says what it runs on.)
const char* platform() {
#if defined(_WIN32)
#define QILIN_PLATFORM_OS "Windows"
#elif defined(__ANDROID__)
#define QILIN_PLATFORM_OS "Android"
#elif defined(__APPLE__) && TARGET_OS_IPHONE
#define QILIN_PLATFORM_OS "iOS"
#elif defined(__APPLE__)
#define QILIN_PLATFORM_OS "macOS"
#else
#define QILIN_PLATFORM_OS "Linux"
#endif
#if defined(__x86_64__) || defined(_M_X64)
#define QILIN_PLATFORM_ARCH "x86-64"
#elif defined(__aarch64__) || defined(_M_ARM64)
#define QILIN_PLATFORM_ARCH "ARM64"
#else
#define QILIN_PLATFORM_ARCH "(another CPU)"
#endif
    return QILIN_PLATFORM_OS " " QILIN_PLATFORM_ARCH;
#undef QILIN_PLATFORM_OS
#undef QILIN_PLATFORM_ARCH
}

}  // namespace qilin::rt
