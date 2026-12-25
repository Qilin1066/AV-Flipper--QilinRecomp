// Starting the program again, for the game's reset (OSRestart, os.cpp): a new
// process with the original command line replaces this one. The game's state,
// threads, window and sound go with the old process; saves are already on disk
// (card.cpp writes each change whole, and flushed, when the card's call ends).
#include <algorithm>
#include <cerrno>
#include <charconv>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <system_error>
#include <vector>

#if defined(_WIN32)
#ifndef NOMINMAX  // MinGW defines it already
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <unistd.h>
#endif

#include "os.hpp"
#include "qilin/path.hpp"
#include "qilin/rt/report.hpp"
#include "qilin/rt/system.hpp"
#if defined(QILIN_IOS)
#include "qilin/host/ios.hpp"
#endif
#if defined(QILIN_ANDROID)
#include <SDL3/SDL_system.h>
#endif

namespace avf {
namespace {
std::vector<std::string> g_args;  // argv, with argv[0] made absolute if it was a path
}

void set_command_line(int argc, char** argv) {
    g_args.assign(argv, argv + argc);
    // A relative path to the program would break if anything changed folder;
    // a bare name is found on PATH again.
    // (The error_code form: the throwing one ended the program before its first line, with no message,
    // where the working folder can't be told, one deleted while a shell stood in it. Then it's kept as given.)
    if (!g_args.empty() && g_args[0].find_first_of("/\\") != std::string::npos) {
        std::error_code ec;
        const std::filesystem::path absolute = std::filesystem::absolute(qilin::native_path(g_args[0]), ec);
        if (!ec) g_args[0] = qilin::utf8_path(absolute);
    }
}

// The hand-over goes by an environment variable, which the program started next inherits:
// "code" or "code:address:bytes", in hex.
constexpr const char* kHandoverName = "AVF_RESET_HANDOVER";

void hand_over_reset(const ResetHandover& h) {
#if defined(QILIN_ANDROID) || defined(QILIN_IOS)
    (void)h;
#else
    char head[32];
    std::snprintf(head, sizeof head, "%08X", h.code);
    std::string text = head;
    if (h.region_start && !h.region.empty()) {
        std::snprintf(head, sizeof head, ":%08X:", h.region_start);
        text += head;
        constexpr char kHex[] = "0123456789ABCDEF";
        for (const uint8_t b : h.region) text += kHex[b >> 4], text += kHex[b & 15];
    }
#if defined(_WIN32)
    _putenv_s(kHandoverName, text.c_str());
#else
    setenv(kHandoverName, text.c_str(), 1);
#endif
#endif
}

const ResetHandover& reset_handover() {
    static const ResetHandover handover = [] {
        ResetHandover h;
        const char* given = std::getenv(kHandoverName);
        if (!given || !*given) return h;
        const std::string text = given;
#if defined(_WIN32)
        _putenv_s(kHandoverName, "");
#else
        unsetenv(kHandoverName);  // (a later restart that isn't the game's: a cold boot)
#endif
        const auto hex = [&](size_t at, size_t digits, uint32_t& value) {
            if (at + digits > text.size()) return false;
            const char* end = text.data() + at + digits;
            const auto got = std::from_chars(text.data() + at, end, value, 16);
            return got.ec == std::errc{} && got.ptr == end;
        };
        ResetHandover read;
        bool good = hex(0, 8, read.code);
        if (good && text.size() > 8) {
            good = text.size() >= 18 && text[8] == ':' && text[17] == ':' && text.size() % 2 == 0 && hex(9, 8, read.region_start);
            for (size_t at = 18; good && at < text.size(); at += 2) {
                uint32_t b = 0;
                good = hex(at, 2, b);
                read.region.push_back(static_cast<uint8_t>(b));
            }
        }
        if (!good) {
            qilin::rt::log("%s=%s isn't what a restart hands on: ignored, this is a cold boot", kHandoverName, text.c_str());
            return h;
        }
        return read;
    }();
    return handover;
}

void restart_program() {
    before_exit();  // the pipeline cache, for the program started next
#if defined(QILIN_ANDROID)
    // Nor can an Android app start its process again: the game's process (the manifest's :game)
    // ends, and the launcher, in its own process, sees this file when it comes back in front and
    // opens the game again (LauncherActivity.restartMarker): the reset, or a save restore asked for
    // from the menu (written already, and done then), lands in the game, not on the launcher.
    if (const char* files = SDL_GetAndroidInternalStoragePath(); files && *files) {
        const std::string marker = std::string(files) + "/restart-game";
        if (std::FILE* f = std::fopen(marker.c_str(), "w")) {
            std::fputs("the game's reset\n", f);
            std::fclose(f);
        }
    }
    qilin::rt::log("reset: closing the game's Android process; the launcher opens it again");
    qilin::rt::flush_log();
    std::fflush(nullptr);
    std::_Exit(0);  // guest threads are parked on host threads: no static destructors
#elif defined(QILIN_IOS)
    // An app can't start itself again: the player opens it again (a save
    // restore asked for from the menu is written already, and done then).
    qilin::rt::log("reset: an iPad app can't start itself again: closing, to be opened again");
    qilin::host::ios::tell("AV-Flipper", "The game is starting again: it closes now. Open it again from the Home Screen.");
    qilin::rt::flush_log();
    std::fflush(nullptr);
    std::_Exit(0);  // guest threads are parked on host threads: no static destructors
#elif defined(_WIN32)
    // The command line exactly as this process got it: arguments with spaces
    // (game folders often have them) stay quoted as the user quoted them.
    std::wstring line = GetCommandLineW();
    // The program by its own file, not by the command line's first word, which can't be longer than
    // MAX_PATH: a game in a deep folder started, and its first reset failed.
    std::wstring self(32768, L'\0');
    const DWORD length = GetModuleFileNameW(nullptr, self.data(), static_cast<DWORD>(self.size()));
    self.resize(length < 32768 ? length : 0);
    if (self.size() >= MAX_PATH && !self.starts_with(L"\\\\?\\"))
        self = self.starts_with(L"\\\\") ? L"\\\\?\\UNC\\" + self.substr(2) : L"\\\\?\\" + self;  // (a network folder's own form)
    // With this program's output: the launcher keeps what the game writes in run.log, and all of it after
    // a reset, a last message too, was lost. Those handles alone are passed on.
    STARTUPINFOEXW si{};
    si.StartupInfo.cb = sizeof si;
    si.StartupInfo.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    si.StartupInfo.hStdOutput = GetStdHandle(STD_OUTPUT_HANDLE);
    si.StartupInfo.hStdError = GetStdHandle(STD_ERROR_HANDLE);
    std::vector<HANDLE> passed;
    for (const HANDLE h : {si.StartupInfo.hStdInput, si.StartupInfo.hStdOutput, si.StartupInfo.hStdError})
        if (h && h != INVALID_HANDLE_VALUE && std::find(passed.begin(), passed.end(), h) == passed.end() &&
            SetHandleInformation(h, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT))
            passed.push_back(h);
    std::vector<unsigned char> room;
    if (!passed.empty()) {
        SIZE_T bytes = 0;
        InitializeProcThreadAttributeList(nullptr, 1, 0, &bytes);
        room.resize(bytes);
        const auto list = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(room.data());
        if (InitializeProcThreadAttributeList(list, 1, 0, &bytes)) {
            if (UpdateProcThreadAttribute(list, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, passed.data(), passed.size() * sizeof(HANDLE), nullptr, nullptr))
                si.lpAttributeList = list;
            else
                DeleteProcThreadAttributeList(list);
        }
    }
    const bool with_output = si.lpAttributeList != nullptr;
    if (with_output) si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    PROCESS_INFORMATION pi{};
    // The data folder's lock goes first: the new process starts before this one ends, and
    // waits for the lock (main.cpp).
    if (g_before_restart) g_before_restart();
    qilin::rt::flush_log();  // (what this one wrote before what the next one does)
    std::fflush(nullptr);
    const auto start = [&](bool output) {
        STARTUPINFOW plain{};
        plain.cb = sizeof plain;
        std::wstring given = line;  // (CreateProcessW may write to it)
        return CreateProcessW(self.empty() ? nullptr : self.c_str(), given.data(), nullptr, nullptr, output,
                              output ? EXTENDED_STARTUPINFO_PRESENT : 0, nullptr, nullptr, output ? &si.StartupInfo : &plain, &pi) != 0;
    };
    // (Handles that can't be passed on, a console's on an old Windows: started without them.)
    if (!(with_output && start(true)) && !start(false))
        qilin::rt::fatal(nullptr, "reset: cannot start the program again (Windows error %lu): start the game again yourself",
                         GetLastError());
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    qilin::rt::flush_log();
    std::_Exit(0);
#else
    if (g_args.empty()) qilin::rt::fatal(nullptr, "reset: the command line wasn't recorded");
    std::vector<char*> argv;
    for (std::string& a : g_args) argv.push_back(a.data());
    argv.push_back(nullptr);
    qilin::rt::flush_log();  // (its thread ends with this program image)
    execvp(argv[0], argv.data());  // returns only on failure
    // Why, for the player: a program moved or deleted while it ran (ENOENT), one no longer
    // executable (EACCES), a name not on PATH any more.
    const int error = errno;
    qilin::rt::fatal(nullptr, "reset: cannot start %s again: %s: start the game again yourself", argv[0], std::strerror(error));
#endif
}

}  // namespace avf
