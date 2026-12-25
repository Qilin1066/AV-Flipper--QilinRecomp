// Windows: signing out, restarting and shutting down, which the system tells a program that has windows
// by a message to them, and not through its console (SetConsoleCtrlHandler's documentation); SDL doesn't
// take that message, so a save under way was lost with it. Nothing on the other systems.
#pragma once

#include <chrono>

namespace qilin::host {

// A window that is never shown takes it, on a thread of its own: `ask` is called there (an atomic to set,
// no more: the program's loop does the quitting), and the system is held until session_done(), at most
// `limit` (it ends a program that hasn't answered after five seconds). A sign-out that the player or
// another program cancels changes nothing.
//
// Once, AFTER the program's own window is made: SDL sets the program's DPI awareness as its video starts,
// and Windows doesn't take that once the program has a window.
void watch_session_end(void (*ask)(), std::chrono::milliseconds limit = std::chrono::milliseconds(4800));
// The program is ending and its saves and settings are on the disk: the system is let go, and the window
// ends. A program that ends without it (std::_Exit) is fine too.
void session_done();
// That window (an HWND), or null (tests).
void* session_window();

}  // namespace qilin::host
