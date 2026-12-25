// window_watch.hpp: the log's word on pictures that don't arrive, and when the window's images are made again.
#include "qilin/host/window_watch.hpp"

#include <cstdio>

namespace {
int failures = 0;
void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "ok" : "FAIL", what);
    if (!ok) ++failures;
}
}  // namespace

int main() {
    using namespace qilin::host;
    using namespace std::chrono_literals;
    const auto t0 = std::chrono::steady_clock::now();
    {
        ShowWatch w;
        check(w.missed(t0, "a").empty() && w.missed(t0 + 2s, "a").empty(), "a short gap says nothing");
        check(w.shown(t0 + 2500ms).empty(), "nor its end");
        w.missed(t0 + 10s, "why");
        check(w.missed(t0 + 13s, "why") == "no picture has reached the window for 3 s: why", "three seconds are said, with why");
        check(w.missed(t0 + 14s, "why").empty(), "once");
        check(w.shown(t0 + 15s) == "pictures reach the window again, after 5.0 s", "and the end");
        w.idle();
        check(!w.remake(t0 + 60s), "nothing missing: the images aren't made again");
        w.missed(t0 + 100s, "b");
        check(!w.remake(t0 + 101s) && w.remake(t0 + 102s) && !w.remake(t0 + 105s) && w.remake(t0 + 106s), "made again after 2 s, then 4 s");
        std::string said;
        for (int i = 0; i < 25; ++i) said += w.made_again(t0 + 200s + i * 100ms, "c");
        check(said.find("20 times in 5 s") != std::string::npos && said.find("20 times", said.find("20 times") + 1) == std::string::npos,
              "images refused as soon as they are made: said once");
    }
    return failures ? 1 : 0;
}
