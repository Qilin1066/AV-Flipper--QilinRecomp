// Whether the computer slept (or this program was held) between two looks, taken once a pass of the
// main loop. Windows' steady clock counts on through a sleep, Linux's and macOS' stands still: there the
// calendar's clock tells, having moved on by more than the steady one. (The calendar set forward by hand
// looks the same: the game is paused once for nothing.)
#pragma once

#include <chrono>

namespace avf {

class SleepWatch {
public:
    static constexpr std::chrono::seconds kGap{10};

    bool look(std::chrono::steady_clock::time_point steady, std::chrono::system_clock::time_point calendar) {
        const bool slept = looked_ && (steady - steady_ > kGap || (calendar - calendar_) - (steady - steady_) > kGap);
        looked_ = true, steady_ = steady, calendar_ = calendar;
        return slept;
    }

private:
    bool looked_ = false;
    std::chrono::steady_clock::time_point steady_{};
    std::chrono::system_clock::time_point calendar_{};
};

}  // namespace avf
