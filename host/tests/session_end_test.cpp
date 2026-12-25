// Signing out of Windows (host/src/session_end.cpp): the messages the system sends, sent to this
// program's own hidden window. A sign-out that is cancelled asks for nothing; one that goes ahead asks
// the program to end and holds the system until it has. Nothing to test on the other systems.
#include "qilin/host/session_end.hpp"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <thread>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace {
std::atomic<int> g_asked{0};
int g_failures = 0;
void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) ++g_failures;
}
}  // namespace

int main() {
    using namespace std::chrono_literals;
    qilin::host::watch_session_end([] { ++g_asked; }, 20s);
    for (int i = 0; i < 1000 && !qilin::host::session_window(); ++i) std::this_thread::sleep_for(10ms);
    const HWND window = static_cast<HWND>(qilin::host::session_window());
    DWORD process = 0;
    if (!window || !GetWindowThreadProcessId(window, &process) || process != GetCurrentProcessId()) {
        std::printf("FAIL no window of this program's\n");
        return 1;
    }
    check(!IsWindowVisible(window), "the window isn't shown");
    check(SendMessageW(window, WM_QUERYENDSESSION, 0, 0) == TRUE && g_asked == 0, "asked whether the session may end: yes, and nothing is done yet");
    SendMessageW(window, WM_ENDSESSION, FALSE, 0);
    check(g_asked == 0, "a sign-out that was cancelled changes nothing");
    std::atomic<bool> answered{false};
    std::thread system([&] {
        SendMessageW(window, WM_ENDSESSION, TRUE, 0);
        answered = true;
    });
    for (int i = 0; i < 1000 && g_asked == 0; ++i) std::this_thread::sleep_for(10ms);
    std::this_thread::sleep_for(100ms);
    check(g_asked == 1 && !answered, "the session ends: the program is asked to, and the system is held meanwhile");
    qilin::host::session_done();
    system.join();
    check(answered && !qilin::host::session_window(), "and let go once the program is done");
    return g_failures ? 1 : 0;
}
#else
int main() {
    qilin::host::watch_session_end([] {});
    qilin::host::session_done();
    return qilin::host::session_window() ? 1 : 0;
}
#endif
