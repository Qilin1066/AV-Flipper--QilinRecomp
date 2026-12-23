// The crash handler (report.hpp): signals on POSIX, the unhandled-exception
// filter on Windows, and std::terminate. What it does isn't async-signal-safe
// (formatting, stdio), but the program is ending either way; SA_RESETHAND
// means a second fault inside the handler just ends it.
#include "qilin/rt/report.hpp"

#include <cstdio>
#include <cstdlib>
#include <exception>
#include <string>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <csignal>
#include <cstdint>
#include <cstring>
#else
#include <csignal>
#include <cstring>
#endif
#if defined(__APPLE__)
#include <TargetConditionals.h>
#endif

namespace qilin::rt {

namespace {
[[noreturn]] void on_terminate() {
    const char* what = "an error nothing caught (std::terminate)";
    std::string text;
    if (const std::exception_ptr e = std::current_exception()) {
        try {
            std::rethrow_exception(e);
        } catch (const std::exception& x) {
            text = std::string("an exception nothing caught: ") + x.what();
            what = text.c_str();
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
    std::snprintf(text, room, "an exception nothing caught: %s (%s) at %p", says, name, r.ExceptionAddress);
    return true;
}
#endif
LONG WINAPI on_exception(EXCEPTION_POINTERS* e) {
    const EXCEPTION_RECORD& r = *e->ExceptionRecord;
#if defined(_MSC_VER) && defined(_WIN64)
    char cpp[320];
    if (describe_cpp_exception(r, cpp, sizeof cpp)) {
        report_crash(cpp);
        std::_Exit(70);
    }
#endif
    const char* kind = r.ExceptionCode == EXCEPTION_ACCESS_VIOLATION        ? "an access violation"
                       : r.ExceptionCode == EXCEPTION_STACK_OVERFLOW        ? "a stack overflow"
                       : r.ExceptionCode == EXCEPTION_ILLEGAL_INSTRUCTION   ? "an illegal instruction"
                       : r.ExceptionCode == EXCEPTION_INT_DIVIDE_BY_ZERO    ? "an integer division by zero"
                       : r.ExceptionCode == EXCEPTION_IN_PAGE_ERROR         ? "a page that couldn't be read in"
                                                                            : "an exception";
    char what[160];
    if (r.ExceptionCode == EXCEPTION_ACCESS_VIOLATION && r.NumberParameters >= 2)
        std::snprintf(what, sizeof what, "%s (%s address %p) at %p", kind, r.ExceptionInformation[0] == 1 ? "writing" : "reading",
                      reinterpret_cast<void*>(r.ExceptionInformation[1]), r.ExceptionAddress);
    else
        std::snprintf(what, sizeof what, "%s (code %08lX) at %p", kind, static_cast<unsigned long>(r.ExceptionCode), r.ExceptionAddress);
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
    char what[128];
    std::snprintf(what, sizeof what, "%s (address %p)", kind, info ? info->si_addr : nullptr);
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
