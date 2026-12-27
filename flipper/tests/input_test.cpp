// The controller ports (flipper/src/input.cpp): a player's bindings applied to
// a controller and the keyboard give the GameCube controller expected, the
// ports hold what is put in them, and scripts read and play back.
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <map>
#include <set>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "cabinet_pad.hpp"
#include "input.hpp"
#include "input_map.hpp"
#include "settings.hpp"

namespace {

int g_failures = 0;
void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) ++g_failures;
}

// A player's bindings with each key given a code: its place in `keys`.
avf::BoundControls bind_player(const avf::Player& p, std::vector<std::string>& keys) {
    avf::BoundControls b;
    for (unsigned c = 0; c < avf::kControlCount; ++c)
        for (const avf::Binding& in : p.controls[c]) {
            int code = -1;
            if (in.kind == avf::Binding::kKey) {
                code = int(keys.size());
                keys.push_back(in.key);
            }
            if (in.kind != avf::Binding::kPad) b.has_keys = true;
            b.controls[c].push_back({in.kind, in.pad, code});
        }
    return b;
}

}  // namespace

int main() {
    namespace host = qilin::host;
    using avf::GcPad;
    const avf::Settings d = avf::default_settings();
    std::vector<std::string> names;
    const avf::BoundControls one = bind_player(d.players[0], names);
    std::vector<std::string> none;
    const avf::BoundControls two = bind_player(d.players[1], none);
    check(one.has_keys && !two.has_keys && none.empty(), "by default the keyboard plays the first port alone");

    {  // a controller without a stick or triggers
        const auto play = [&](avf::PadShape shape, uint32_t buttons) {
            std::vector<std::string> unnamed;
            avf::BoundControls b = bind_player(d.players[1], unnamed);
            avf::fit_controls(b, shape);
            host::PadState p;
            p.connected = true, p.buttons = buttons;
            uint8_t clicks = 0;
            return avf::map_gc_pad(b, p, {}, 15, 50, clicks);
        };
        const GcPad stickless = play({false, true}, host::kPadLeft), whole = play({}, host::kPadLeft);
        check(stickless.stick_x < -50 && stickless.buttons == 0 && whole.buttons == avf::kGcLeft && whole.stick_x == 0, "an arcade stick's lever is the stick");
        const GcPad right = play({true, false}, host::kPadRB), left = play({true, false}, host::kPadLB);
        check((right.buttons & avf::kGcR) && right.r > 100 && left.buttons == avf::kGcZ, "a single Joy-Con's right shoulder button is R, its left one Z");
    }

    std::set<std::string> down;
    avf::KeySource keys;
    keys.key_down = [&](int code) { return code >= 0 && down.count(names[size_t(code)]) != 0; };
    const auto map = [&](const avf::BoundControls& b, const host::PadState& pad, uint8_t* clicks = nullptr) {
        uint8_t local = 0;
        return avf::map_gc_pad(b, pad, keys, d.stick_deadzone, d.trigger_threshold, clicks ? *clicks : local);
    };

    host::PadState rest;
    rest.connected = true;
    {
        const GcPad g = map(one, rest);
        check(g.buttons == 0 && g.stick_x == 0 && g.stick_y == 0 && g.c_x == 0 && g.c_y == 0 && g.l == 0 && g.r == 0,
              "a controller at rest: nothing held, both sticks at the centre");
    }
    {
        // The pad by position: an Xbox pad's A, X, B, Y are the GameCube's A, B, X, Y.
        host::PadState p = rest;
        p.buttons = host::kPadA;
        check(map(one, p).buttons == avf::kGcA, "pad A (bottom) is A");
        p.buttons = host::kPadX;
        check(map(one, p).buttons == avf::kGcB, "pad X (left) is B, as the GameCube's B is beside its A");
        p.buttons = host::kPadB;
        check(map(one, p).buttons == avf::kGcX, "pad B (right) is X");
        p.buttons = host::kPadY | host::kPadRB | host::kPadStart | host::kPadUp | host::kPadLeft;
        check(map(one, p).buttons == (avf::kGcY | avf::kGcZ | avf::kGcStart | avf::kGcUp | avf::kGcLeft),
              "Y, a shoulder button as Z, Start and the D-pad");
        p.buttons = host::kPadLB;
        check(map(one, p).buttons == avf::kGcZ, "the other shoulder button is Z too");
    }
    {
        // Sticks: nothing inside the dead zone; from its edge the console's own dead zone is already behind.
        host::PadState p = rest;
        p.lx = 0.10f;
        check(map(one, p).stick_x == 0, "inside the dead zone the stick is at the centre");
        p.lx = 0.16f;
        const GcPad just = map(one, p);
        check(just.stick_x > avf::kGcStickDead && just.stick_x <= avf::kGcStickDead + 2 && just.stick_y == 0,
              "just past it, just past the console's dead zone");
        p.lx = 1.0f;
        check(map(one, p).stick_x == avf::kGcStickFull && map(one, p).stick_y == 0, "the edge is full lock");
        p.lx = -1.0f, p.ly = 0;
        check(map(one, p).stick_x == -avf::kGcStickFull, "and the other way");
        p.lx = 0, p.ly = 0.575f;  // half way between the dead zone and the edge
        const GcPad half = map(one, p);
        check(half.stick_x == 0 && half.stick_y >= 56 && half.stick_y <= 59, "half the travel is half the range, up is positive");
        p.lx = 0.7071f, p.ly = -0.7071f;
        const GcPad diag = map(one, p);
        check(diag.stick_x == 71 && diag.stick_y == -71, "a diagonal at the edge keeps its direction");
        p = rest;
        p.rx = -1.0f;
        check(map(one, p).c_x == -avf::kGcCStickFull && map(one, p).stick_x == 0,
              "the right stick is the C-stick, to its own full lock (past the SDK's 59 + 15, not the main stick's 100)");
        p.rx = -0.5f;
        check(map(one, p).c_x < -(15 + 59) / 2 && map(one, p).c_x > -(15 + 59),
              "half way, the C-stick is short of the SDK's limit: the camera's speed still follows it");
    }
    {
        // Triggers: analogue, with the click past the threshold and its release 5 points lower.
        host::PadState p = rest;
        uint8_t clicks = 0;
        p.rt = 0.25f;
        GcPad g = map(one, p, &clicks);
        check(g.r > avf::kGcTriggerDead && g.r < 100 && !(g.buttons & avf::kGcR), "a trigger part way: analogue, no click");
        p.rt = 0.52f;
        g = map(one, p, &clicks);
        check((g.buttons & avf::kGcR) && clicks == 2, "past the threshold it clicks");
        p.rt = 0.47f;
        check((map(one, p, &clicks).buttons & avf::kGcR) != 0, "jitter under the threshold doesn't let go");
        p.rt = 0.40f;
        check(!(map(one, p, &clicks).buttons & avf::kGcR) && clicks == 0, "released below the hysteresis");
        p.rt = 0.47f;
        check(!(map(one, p, &clicks).buttons & avf::kGcR), "and jitter can't press it again");
        p.rt = 1.0f, p.lt = 1.0f;
        g = map(one, p, &clicks);
        check(g.r == avf::kGcTriggerFull && g.l == avf::kGcTriggerFull && (g.buttons & avf::kGcL) && (g.buttons & avf::kGcR),
              "both all the way: full, with their clicks");
        // The lowest threshold, 5%: let go at half of it, not at 0, so a worn trigger resting a point in lets go.
        uint8_t low = 0;
        p.rt = 1.0f, p.lt = 0.0f;
        check((avf::map_gc_pad(one, p, keys, d.stick_deadzone, 5, low).buttons & avf::kGcR) != 0, "a 5% threshold: clicked");
        p.rt = 0.03f;
        check((avf::map_gc_pad(one, p, keys, d.stick_deadzone, 5, low).buttons & avf::kGcR) != 0, "held above half the threshold");
        p.rt = 0.01f;
        check(!(avf::map_gc_pad(one, p, keys, d.stick_deadzone, 5, low).buttons & avf::kGcR) && low == 0,
              "a trigger resting a point in lets go of its click");
    }
    {
        // The keyboard: all or nothing.
        down = {"Left", "Up", "X", "Space"};
        const GcPad g = map(one, host::PadState{});
        check(g.buttons == (avf::kGcA | avf::kGcR) && g.r == avf::kGcTriggerFull, "keys: A, and R all the way with its click");
        check(g.stick_x == -71 && g.stick_y == 71, "two arrow keys: the stick's corner, at the edge's distance");
        down = {"Right"};
        check(map(one, host::PadState{}).stick_x == avf::kGcStickFull, "one arrow key: full lock");
        down = {"Left", "Right"};
        check(map(one, host::PadState{}).stick_x == 0, "opposite keys cancel");
        down = {"X"};
        check(map(two, host::PadState{}).buttons == 0, "the second port has no keys");
        host::PadState gone;  // not connected, with stale state
        gone.buttons = host::kPadA, gone.lx = 1.0f;
        down.clear();
        const GcPad off = map(one, gone);
        check(off.buttons == 0 && off.stick_x == 0, "a controller that isn't connected presses nothing");
    }
    {
        // A stick's direction or a trigger bound to a button, and a button bound to a stick.
        avf::Settings s = d;
        s.players[0].controls[avf::kCtlA] = {{avf::Binding::kPad, host::kPadRT, {}}};
        s.players[0].controls[avf::kCtlB] = {{avf::Binding::kPad, host::kPadRSUp, {}}};
        s.players[0].controls[avf::kCtlStickLeft] = {{avf::Binding::kPad, host::kPadLeft, {}}};
        s.players[0].controls[avf::kCtlX] = {{avf::Binding::kMouse, 0, {}}};
        std::vector<std::string> k;
        const avf::BoundControls b = bind_player(s.players[0], k);
        host::PadState p = rest;
        p.buttons = host::kPadRT | host::kPadRSUp | host::kPadLeft;  // as the display reports them past their thresholds
        keys.mouse = true;
        const GcPad g = map(b, p);
        keys.mouse = false;
        check((g.buttons & (avf::kGcA | avf::kGcB | avf::kGcX)) == (avf::kGcA | avf::kGcB | avf::kGcX),
              "a trigger, a stick's direction and the mouse each press a button");
        check(g.stick_x == -avf::kGcStickFull, "a D-pad button on the stick is full lock");
    }
    {
        // The ports.
        check(!avf::gc_pad(0).connected && !avf::gc_pad(3).connected, "before anything is set every port is empty");
        GcPad g{};
        g.connected = true, g.buttons = avf::kGcStart | avf::kGcLeft, g.stick_x = -128, g.stick_y = 127, g.c_x = -1, g.c_y = 5, g.l = 255, g.r = 1;
        avf::set_gc_pad(2, g);
        const GcPad r = avf::gc_pad(2);
        check(r.connected && r.buttons == g.buttons && r.stick_x == -128 && r.stick_y == 127 && r.c_x == -1 && r.c_y == 5 && r.l == 255 && r.r == 1,
              "a port reads back what was put in it, to the last bit");
        check(!avf::gc_pad(1).connected && !avf::gc_pad(-1).connected && !avf::gc_pad(4).connected, "the others, and ports there aren't, are empty");
        avf::gc_rumble(2, true);
        avf::gc_rumble(7, true);
        check(avf::gc_rumble_wanted(2) && !avf::gc_rumble_wanted(0) && !avf::gc_rumble_wanted(7), "rumble is per port");
        avf::gc_rumble(2, false);
        check(!avf::gc_rumble_wanted(2), "and stops");
        avf::gc_rumble(2, true), avf::gc_rumble(2, false);
        const bool knock = avf::gc_rumble_wanted(2);
        std::this_thread::sleep_for(std::chrono::milliseconds(40));
        check(knock && !avf::gc_rumble_wanted(2), "a knock begun and ended between two looks is felt, and ends");
        avf::LetGo l;
        check(!l.look(true, 5), "nothing to let go: the game has all");
        l.ask();
        const bool held = l.look(true, 100) && l.look(true, 900), last = l.look(false, 950);
        check(held && last && !l.look(true, 960), "the press that closed the menu isn't the game's");
        l.ask();
        check(l.look(true, 1000) && l.look(true, 2400) && l.look(true, 2500) && !l.look(true, 2510), "a key that hangs is taken as it is after a moment");
        l.ask(), (void)l.look(true, 3000), l.ask();
        check(l.look(true, 9000) && l.waiting(), "the moment begins when the menu has closed");

        // Presses between two reads (consume_gc_pad, PADRead's): a quick tap seen by the main thread
        // and let go before the game's next read still reaches that read, once.
        GcPad q{};
        q.connected = true;
        avf::set_gc_pad(1, q);
        check(avf::consume_gc_pad(1).buttons == 0, "nothing pressed: nothing read");
        q.buttons = avf::kGcA | avf::kGcR, q.r = 200;
        avf::set_gc_pad(1, q);
        q.buttons = 0, q.r = 0;
        avf::set_gc_pad(1, q);
        const GcPad tap = avf::consume_gc_pad(1);
        check(tap.buttons == (avf::kGcA | avf::kGcR) && tap.r == 200 && avf::gc_pad(1).buttons == 0,
              "a tap let go between two reads reaches the next read, a trigger's click with how far it went");
        check(avf::consume_gc_pad(1).buttons == 0, "and that read alone");
        q.buttons = avf::kGcB;
        avf::set_gc_pad(1, q);
        avf::set_gc_pad(1, q);
        check(avf::consume_gc_pad(1).buttons == avf::kGcB && avf::consume_gc_pad(1).buttons == avf::kGcB,
              "a button held reads held at every read");
        q.buttons = avf::kGcX;
        avf::set_gc_pad(1, q);
        q.connected = false, q.buttons = 0;
        avf::set_gc_pad(1, q);
        q.connected = true;
        avf::set_gc_pad(1, q);
        check(avf::consume_gc_pad(1).buttons == 0, "a press before the controller went isn't kept for after it");
        q.buttons = avf::kGcY;
        avf::set_gc_pad(1, q);
        q.buttons = 0;
        avf::set_gc_pad(1, q);
        std::this_thread::sleep_for(std::chrono::milliseconds(120));
        avf::set_gc_pad(1, q);
        check(avf::consume_gc_pad(1).buttons == 0, "a press no read took within 100 ms (the game parked) is dropped, not given late");
        check(avf::consume_gc_pad(-1).buttons == 0 && !avf::consume_gc_pad(4).connected, "ports there aren't read as empty");
    }
    {
        // Scripts.
        std::vector<avf::ScriptStep> script;
        std::string e;
        check(avf::parse_input_script("Start@12,A@14.5,Stick:-100:50@20+3,R@20+3,C:0:-128@1,LT:200@2+0.5", script, e) && script.size() == 6,
              "a script reads");
        const auto at = [&](double now) {
            GcPad g{};
            avf::apply_input_script(script, now, g);
            return g;
        };
        check(at(11.9).buttons == 0 && at(12.0).buttons == avf::kGcStart && at(12.19).buttons == avf::kGcStart && at(12.2).buttons == 0,
              "a press lasts a fifth of a second from its time");
        const GcPad drift = at(21.0);
        check(drift.stick_x == -100 && drift.stick_y == 50 && (drift.buttons & avf::kGcR) && drift.r == 255 && at(23.0).stick_x == 0,
              "a stick and a trigger held for a duration");
        check(at(1.1).c_y == -128 && at(2.2).l == 200 && !(at(2.2).buttons & avf::kGcL), "the C-stick, and a trigger without its click");
        check(avf::parse_input_script("L@2+1,LT:70@2+2,RT:90@2+2,R@2+1", script, e),
              "overlapping analogue pulls and clicks parse");
        const GcPad overlap = at(2.5);
        check(overlap.l == 255 && overlap.r == 255 &&
                  (overlap.buttons & (avf::kGcL | avf::kGcR)) == (avf::kGcL | avf::kGcR),
              "scripted trigger clicks take priority over overlapping pulls in either order");
        const GcPad partial = at(3.5);
        check(partial.l == 70 && partial.r == 90 && partial.buttons == 0,
              "the partial pull resumes when the overlapping click ends");
        GcPad live{};
        live.buttons = avf::kGcL;
        live.l = 180;
        avf::apply_input_script(script, 3.5, live);
        check(live.l == 70 && live.buttons == avf::kGcL,
              "an analogue-only script can still override live trigger travel");
        const GcPad invalid_clock = at(std::numeric_limits<double>::quiet_NaN());
        check(invalid_clock.buttons == 0 && invalid_clock.l == 0 && invalid_clock.r == 0,
              "an invalid clock sample cannot activate scripted input");

        check(!avf::parse_input_script("A@1e20+0.01", script, e),
              "a press whose end rounds to its start is rejected");
        check(avf::parse_input_script("A@1e16+4", script, e) && script.size() == 1,
              "a large start time still accepts a representable press");

        check(!avf::parse_input_script("A@nan", script, e) &&
              !avf::parse_input_script("A@1+inf", script, e) &&
              !avf::parse_input_script("A@1+0.2*2/inf", script, e),
              "nonfinite input times, durations and repeat gaps are rejected");
        check(!avf::parse_input_script(std::string("A@1\0extra", 9), script, e),
              "an embedded NUL cannot hide trailing input script text");
        check(avf::parse_input_script("B@2", script, e) &&
              !avf::parse_input_script("A@1,Unknown@2", script, e) &&
              script.size() == 1 && script[0].buttons == avf::kGcB,
              "an invalid tail preserves the previous input script");
        check(avf::parse_input_script("B@1+0.05*10000/0.1", script, e) &&
              script.size() == 10000 && script.back().at > 1000.9 - 1e-12 && script.back().at < 1000.9 + 1e-12,
              "long repeats keep their schedule without cumulative rounding");
        check(!avf::parse_input_script("A@1e308+1e307*3/5e307", script, e),
              "a repeat whose later times overflow is rejected");
        check(!avf::parse_input_script("A@1e16+4*2/0.01", script, e),
              "a repeat whose consecutive start times collapse is rejected");

        check(avf::parse_input_script("A@5", script, e), "install an existing script");
        check(!avf::parse_input_script("B@2,invalid", script, e) && script.size() == 1 &&
              at(5).buttons == avf::kGcA && at(2).buttons == 0,
              "a malformed replacement keeps the installed script");
        const std::string embedded_nul("B@2\0garbage", 11);
        check(!avf::parse_input_script(embedded_nul, script, e) && at(5).buttons == avf::kGcA,
              "numeric fields cannot hide trailing bytes after a NUL");
        check(at(std::numeric_limits<double>::quiet_NaN()).buttons == 0,
              "an invalid clock sample cannot activate scripted input");
        check(avf::parse_input_script("", script, e) && script.empty(), "an empty script is no presses");
        check(avf::parse_input_script("Start@12, A@14.5 ,\tB@1+2 ", script, e) && script.size() == 3 &&
                  script[1].buttons == avf::kGcA && script[2].buttons == avf::kGcB && script[2].duration == 2.0,
              "spaces around a script's items are allowed");
        check(!avf::parse_input_script("Jump@3", script, e) && e.find("isn't a button") != std::string::npos, "an unknown button is named");
        check(!avf::parse_input_script("A", script, e) && e.find("what@seconds") != std::string::npos, "a press needs a time");
        check(!avf::parse_input_script("A@nan", script, e) && !avf::parse_input_script("A@1+inf", script, e) &&
                  !avf::parse_input_script("A@1e308+1e308", script, e) &&
                  !avf::parse_input_script("A@1*3/nan", script, e) && !avf::parse_input_script("A@1*3/1e308", script, e),
              "scripted input times and their end points must be finite");
        check(!avf::parse_input_script("A@soon", script, e) && !avf::parse_input_script("A@3+", script, e) &&
                  !avf::parse_input_script("A@3x", script, e) && !avf::parse_input_script("A@-1", script, e),
              "times and durations must be numbers");
        check(!avf::parse_input_script("Stick:200:0@1", script, e) && !avf::parse_input_script("Stick:1@1", script, e) &&
                  !avf::parse_input_script("LT:256@1", script, e) && !avf::parse_input_script("Stick:1:2:3@1", script, e),
              "sticks and triggers out of range or misshapen are refused");
        check(avf::parse_input_script("B@10+0.5*3/2", script, e) && script.size() == 3 && at(10.2).buttons == avf::kGcB &&
                  at(11).buttons == 0 && at(12.4).buttons == avf::kGcB && at(14.1).buttons == avf::kGcB && at(16.1).buttons == 0,
              "a repeat is that many presses, a gap apart");
        check(!avf::parse_input_script("B@1*0/2", script, e) && !avf::parse_input_script("B@1*3", script, e) &&
                  !avf::parse_input_script("B@1*3/0", script, e) && !avf::parse_input_script("B@1*3/x", script, e),
              "a repeat needs a count and a gap");
        check(avf::parse_input_script("Walk:90@1+1,Walk:180:50@3+1,Walk:-45@5+1", script, e) && script.size() == 3, "walks read");
        {
            avf::ScriptWorld into_screen;  // the camera looking toward -z: +x is to its right
            into_screen.camera = true, into_screen.heading[1] = -1;
            const auto walk = [&](double now, const avf::ScriptWorld* world) {
                GcPad g{};
                avf::apply_input_script(script, now, g, world);
                return g;
            };
            const GcPad east = walk(1.5, &into_screen), south = walk(3.5, &into_screen), blind = walk(1.5, nullptr);
            check(east.stick_x == 100 && east.stick_y == 0 && south.stick_x == 0 && south.stick_y == 50 && blind.stick_x == 0 && blind.stick_y == 0,
                  "a walk turns a world direction into the camera's");
            avf::ScriptWorld east_cam;  // looking toward +x (+z to its right): -45 (toward +z and -x) is back and right
            east_cam.camera = true, east_cam.heading[0] = 1;
            const GcPad back_right = walk(5.5, &east_cam);
            check(back_right.stick_x == 71 && back_right.stick_y == -71, "a walk at an angle to the camera");
        }
        check(avf::parse_input_script("Goto:100:-50@1+5,Goto:0:0:40@7+1", script, e) && script.size() == 2, "gotos read");
        {
            avf::ScriptWorld w;
            w.camera = true, w.heading[1] = -1;  // looking toward -z
            w.player = true, w.at[0] = 100, w.at[1] = 50;
            const auto go = [&](double now) {
                GcPad g{};
                avf::apply_input_script(script, now, g, &w);
                return g;
            };
            check(go(2).stick_x == 0 && go(2).stick_y == 100, "a goto heads for the place: ahead of a camera looking that way");
            w.at[1] = -40;
            check(go(2).stick_x == 0 && go(2).stick_y == 0, "a goto lets go within 15 of the place");
            w.at[0] = 30, w.at[1] = 0;
            check(go(7.5).stick_x == 0 && go(7.5).stick_y == 0, "a goto's own nearness");
            w.player = false, w.at[1] = 300;
            check(go(2).stick_y == 0, "a goto without the player does nothing");
        }
        check(avf::parse_input_script("A@1,Mark:80001000!=0@5,B@2,Mark:80001004=7@0,Reset@1+1", script, e) && script.size() == 5, "marks read");
        {
            static uint32_t words[2];
            const auto peek = [](uint32_t a) { return words[(a - 0x80001000u) / 4]; };
            words[0] = 0, words[1] = 7;
            const auto tick = [&](double now) {
                GcPad g{};
                avf::update_script_marks(script, now, peek);
                avf::apply_input_script(script, now, g);
                return g;
            };
            check(tick(1.1).buttons == avf::kGcA && tick(6).buttons == 0 && tick(8).buttons == 0, "a step after a mark waits for it");
            words[0] = 3;
            check(tick(9).buttons == 0 && tick(11.1).buttons == avf::kGcB && tick(12).buttons == 0, "and counts from when it came");
            check(!avf::script_reset(script, 9.5) && avf::script_reset(script, 10.5) && !avf::script_reset(script, 11.0),
                  "a mark after a mark is due from the one before (here at once)");
        }
        check(avf::parse_input_script("Mark:80001000>4>8=7@1,A@1", script, e) && script.size() == 2 && script[0].mark_depth == 2, "a mark through pointers reads");
        {
            static uint32_t words[8];
            const auto peek = [](uint32_t a) { return a >= 0x80001000u && a < 0x80001020u ? words[(a - 0x80001000u) / 4] : 0u; };
            words[0] = 0x80001008u, words[3] = 0x80001010u, words[6] = 0;  // [80001000]+4 = 8000100C -> 80001010; +8 = 80001018
            const auto tick = [&](double now) {
                GcPad g{};
                avf::update_script_marks(script, now, peek);
                avf::apply_input_script(script, now, g);
                return g;
            };
            check(tick(1.5).buttons == 0, "a mark through pointers waits");
            words[6] = 7;
            check(tick(2).buttons == 0 && tick(3.1).buttons == avf::kGcA, "and comes when the word it reaches is the value");
        }
        check(avf::parse_input_script("Mark:80001000>z=1@1", script, e) == false, "a mark's offset is hexadecimal");
        check(avf::parse_input_script("Mark:0x80001000>-0x4>FFFFFFF8=-1@0", script, e) && script.size() == 1 &&
                  script[0].mark_address == 0x80001000u && script[0].mark_offsets[0] == 0xFFFFFFFCu &&
                  script[0].mark_offsets[1] == 0xFFFFFFF8u && script[0].mark_value == 0xFFFFFFFFu,
              "addresses, offsets and values retain their word encoding");
        check(!avf::parse_input_script("Mark:100000000=1@0", script, e) &&
                  !avf::parse_input_script("Mark:80001000>100000000=1@0", script, e) &&
                  !avf::parse_input_script("Poke:80001000=100000000@0", script, e) &&
                  !avf::parse_input_script("Mark:80001000>=1@0", script, e),
              "oversized or incomplete hexadecimal script fields are refused");
        check(avf::parse_input_script("Poke:80001004=2A@3,Poke:80001000!=1@1", script, e) == false, "a poke is never unequal");
        check(avf::parse_input_script("Mark:80001000=5@1,Poke:80001004=2A@3", script, e) && script.size() == 2, "pokes read");
        {
            static uint32_t words[2];
            words[0] = 0, words[1] = 0;
            const auto peek = [](uint32_t a) { return words[(a - 0x80001000u) / 4]; };
            const auto poke = [](uint32_t a, uint32_t v) { words[(a - 0x80001000u) / 4] = v; };
            avf::update_script_marks(script, 2, peek, poke);
            words[0] = 5;
            avf::update_script_marks(script, 4, peek, poke);
            check(words[1] == 0, "a poke waits for its time after its mark");
            avf::update_script_marks(script, 7, peek, poke);
            check(words[1] == 0x2A, "and writes then");
            words[1] = 0;
            avf::update_script_marks(script, 8, peek, poke);
            check(words[1] == 0, "once");
        }
        check(!avf::parse_input_script("Mark:80001000@1", script, e) && !avf::parse_input_script("Mark:xyz=1@1", script, e) &&
                  !avf::parse_input_script("Mark:80001000=1*2/1@1", script, e) && !avf::parse_input_script("Mark:=1@1", script, e),
              "marks misshapen are refused");
        check(!avf::parse_input_script("Goto:1@1", script, e) && !avf::parse_input_script("Goto:1:2:0@1", script, e) &&
                  !avf::parse_input_script("Goto:1:x@1", script, e),
              "gotos misshapen are refused");
        check(!avf::parse_input_script("Walk:400@1", script, e) && !avf::parse_input_script("Walk:90:200@1", script, e) &&
                  !avf::parse_input_script("Walk:90:@1", script, e) && !avf::parse_input_script("Walk@1", script, e),
              "walks out of range or misshapen are refused");
        check(avf::parse_input_script("A@0*101/0.1", script, e) && script.size() == 101 &&
              script[10].at == 1 && script[100].at == 10,
              "decimal repeats stay tied to the first press without cumulative drift");
        check(avf::parse_input_script("Mark:80001000=0@1,A@0", script, e), "load a dependent script");
        check(!avf::update_script_marks(script, 2, nullptr) && at(2).buttons == 0,
              "a mark waits when guest memory is unavailable");
        check(!avf::update_script_marks(script, std::numeric_limits<double>::quiet_NaN(),
                                         [](uint32_t) { return 0u; }) && script.front().came < 0,
              "invalid time cannot complete a script mark");
        script.back().after = 100;
        check(at(2).buttons == 0, "a reference outside the script does not activate input");

        check(avf::parse_input_script("Stick:15:25@0,Walk:90@0,Goto:0:0@0", script, e),
              "load camera-relative movement");
        avf::ScriptWorld invalid_camera;
        invalid_camera.camera = invalid_camera.player = true;
        invalid_camera.heading[0] = std::numeric_limits<float>::quiet_NaN();
        GcPad walking{};
        avf::apply_input_script(script, 0, walking, &invalid_camera);
        check(walking.stick_x == 15 && walking.stick_y == 25,
              "an invalid camera leaves the earlier scripted direction intact");
        check(avf::parse_input_script("Goto:0:0@0", script, e), "load a distant destination");
        invalid_camera.heading[0] = 1;
        invalid_camera.heading[1] = 0;
        invalid_camera.at[0] = invalid_camera.at[1] = std::numeric_limits<float>::max();
        avf::apply_input_script(script, 0, walking, &invalid_camera);
        check(walking.stick_x == -71 && walking.stick_y == -71,
              "large coordinates keep a usable normalized heading");
        check(avf::parse_input_script("Reset@5+1,A@5", script, e) && !avf::script_reset(script, 4.9) && avf::script_reset(script, 5.5) &&
                  !avf::script_reset(script, 6.0) && at(5.1).buttons == avf::kGcA && at(5.5).buttons == 0,
              "a script holds the reset button for its duration, apart from the controller");
    }
    {
        // The console's reset button: its inputs looked up as a player's are.
        avf::Settings s = d;
        std::string e;
        check(avf::parse_settings("[controls]\nreset = key:Backspace, pad:Back\n", s, e), "a reset binding reads");
        std::vector<std::string> reset_keys;
        avf::Player holder;
        holder.controls[0] = s.reset;
        const avf::BoundControls bound = bind_player(holder, reset_keys);
        std::set<std::string> held;
        avf::KeySource k;
        k.key_down = [&](int code) { return code >= 0 && held.count(reset_keys[size_t(code)]) != 0; };
        host::PadState pads[2];
        pads[0].connected = pads[1].connected = true;
        check(!avf::reset_held(bound.controls[0], pads, 2, k), "nothing pressed: not held");
        held.insert("Backspace");
        check(avf::reset_held(bound.controls[0], pads, 2, k), "its key holds it");
        held.clear();
        pads[1].buttons = host::kPadBack;
        check(avf::reset_held(bound.controls[0], pads, 2, k), "its pad button on any controller holds it");
        pads[1].connected = false;
        check(!avf::reset_held(bound.controls[0], pads, 2, k), "but not on one that isn't connected");
        pads[0].buttons = host::kPadStart;
        k.mouse = true;
        check(!avf::reset_held(bound.controls[0], pads, 2, k), "other inputs don't");
        check(!avf::reset_held(avf::BoundControls{}.controls[0], pads, 2, k), "unbound, nothing holds it");
    }
    // ---- motion control
    {
        avf::Settings s = d;
        const auto stick = [&](const host::Vec3& up, const std::array<int, 3>& level = {0, 100, 0}) {
            GcPad p{};
            bool wins = false;
            avf::apply_motion(p, up, level, s, wins);
            return p;
        };
        const auto lean = [](float right, float forward) {  // degrees, one at a time
            const float r = right * 0.0174533f, f = forward * 0.0174533f;
            return host::Vec3{-std::sin(r), std::cos(r) * std::cos(f), std::sin(f)};
        };
        check(stick(lean(0, 0)).stick_x == 0 && stick(lean(0.8f, 0)).stick_x == 0, "held level, or nearly, the stick is at rest");
        const GcPad right = stick(lean(15, 0)), left = stick(lean(-15, 0)), ahead = stick(lean(0, 15)), all = stick(lean(80, 0));
        check(right.stick_x > 50 && right.stick_x < 65 && right.stick_y == 0 && left.stick_x == -right.stick_x && ahead.stick_y == right.stick_x && ahead.stick_x == 0,
              "half the tilt is about half the stick, to the side it leans to, and forward is up");
        check(all.stick_x == avf::kGcStickFull && all.stick_y == 0, "tilted right over it is a stick at its edge, no more");
        const host::Vec3 held = lean(0, -40);  // the near side down, as many hold it
        check(stick(held).stick_y == -100 && stick(held, avf::motion_level(held)).stick_y == 0 && stick(lean(0, -25), avf::motion_level(held)).stick_y > 50,
              "set level makes the position it is held in the middle");
        const host::Vec3 upright{0, 0, -1};
        check(stick(upright, avf::motion_level(upright)).stick_x == 0 && stick({-0.26f, 0, -0.966f}, avf::motion_level(upright)).stick_x > 50, "even held upright");
        s.motion_strength = 200;
        check(stick(lean(15, 0)).stick_x == 100, "twice the strength, half the tilt");
        s.motion_strength = 100, s.motion_invert_x = true;
        check(stick(lean(15, 0)).stick_x == -right.stick_x && stick(lean(0, 15)).stick_y == ahead.stick_y, "either way can be turned over by itself");
        // The stick against the tilt, 80 to the right by itself: 36 is a quarter of its travel past the dead zone, 28 is 15 %.
        bool wins = false;
        const auto both = [&](int x, int y, float right) {
            GcPad p{};
            p.stick_x = int8_t(x), p.stick_y = int8_t(y);
            avf::apply_motion(p, lean(right, 0), {0, 100, 0}, d, wins);
            return p;
        };
        const auto tilted = [&](int x, int y) { return both(x, y, 15).stick_x == right.stick_x && both(x, y, 15).stick_y == 0; };
        const auto left_alone = [&](int x, int y) { return both(x, y, 15).stick_x == x && both(x, y, 15).stick_y == y; };
        check(tilted(0, 0) && tilted(16, 0) && tilted(-20, 0) && tilted(0, -30) && tilted(0, 36) && tilted(25, 25),
              "a worn stick's rest neither stops the tilt nor is added to it");
        check(both(-20, 16, 0).stick_x == 0 && both(-20, 16, 0).stick_y == 0, "nor moves anything, held level");
        check(left_alone(0, -37) && left_alone(0, -36) && left_alone(20, 25) && left_alone(-29, 0), "pushed past a quarter it wins, and keeps winning on the way back");
        check(tilted(27, 0) && tilted(36, 0) && left_alone(-100, 0), "until it is nearly at rest, and then has to be pushed that far again");
        // A phone on its left side, its screen level towards the player: the same as a controller.
        const host::Vec3 phone = host::phone_axes({0.5f, 0.1f, 0.8f}, 1);
        check(phone == host::Vec3{-0.1f, 0.8f, -0.5f} && host::phone_axes({0.5f, 0.1f, 0.8f}, 3) == host::Vec3{0.1f, 0.8f, 0.5f} &&
                  host::phone_axes({0.5f, 0.1f, 0.8f}, 0) == host::Vec3{0.5f, 0.8f, -0.1f},
              "a phone's axes follow the way its picture is turned");
        // The gyroscope is followed at once; the accelerometer alone settles, and takes the drift out.
        host::UpFilter filter;
        filter.accelerometer({0, 9.8f, 0}, 1);
        filter.gyro({0, 0, 0}, 1);
        for (int i = 1; i <= 100; ++i) filter.gyro({0, 0, -0.5f}, 1 + uint64_t(i) * 4000000);  // 0.2 rad clockwise in 0.4 s
        check(std::fabs(host::tilt_between({0, 1, 0}, filter.up()).right - 11.46f) < 0.1f, "turned clockwise by the gyroscope: the right side is down");
        for (int i = 1; i <= 1000; ++i) filter.accelerometer({0, 9.8f, 0}, 1 + uint64_t(i) * 4000000);
        check(host::tilt_between({0, 1, 0}, filter.up()).right < 0.1f, "the accelerometer takes its drift out");
        const host::Vec3 before = filter.up();
        filter.accelerometer({40, 0, 0}, 5000000000u);
        check(filter.up() == before, "a shake isn't which way is up");
    }
    // ---- a steering wheel and pedals
    {
        avf::Wheel w;
        const auto axis = [](const std::string& device, unsigned a, int& value) {
            static const std::map<std::pair<std::string, unsigned>, int> at = {{{"w", 0}, 16384}, {{"w", 1}, 32767}, {{"w", 2}, 0}, {{"p", 0}, 32767}};
            const auto it = at.find({device, a});
            if (it != at.end()) value = it->second;
            return it != at.end();
        };
        check(avf::read_wheel(w, axis).steering == 0.0f && avf::read_wheel(w, axis).accelerator == 0.0f, "no wheel, nothing");
        w.steering = {"w", 0, 0, 32767}, w.accelerator = {"w", 1, 32767, -32768}, w.brake = {"w", 2, 32767, -32768};
        auto at = avf::read_wheel(w, axis);
        check(std::fabs(at.steering - 0.5f) < 0.001f && at.accelerator == 0.0f && std::fabs(at.brake - 0.5f) < 0.001f, "straight in proportion, no dead zone; a pedal that rests at the far end");
        w.range = 50;
        check(avf::read_wheel(w, axis).steering == 1.0f, "half the range, twice the steering");
        w.range = 100, w.deadzone = 50, w.steering.to = -32768;
        check(avf::read_wheel(w, axis).steering == 0.0f, "a dead zone");
        w.deadzone = 0;
        check(avf::read_wheel(w, axis).steering < -0.49f, "turned over");
        w.steering = {"gone", 0, 0, 32767}, w.accelerator = {"w", 9, 32767, -32768};
        at = avf::read_wheel(w, axis);
        check(at.steering == 0.0f && at.accelerator == 0.0f, "disconnected, or not heard of yet: at rest");
        uint8_t pedals = 0;
        const auto pad_of = [&](avf::WheelState state) {
            GcPad p{};
            avf::apply_wheel(p, state, w, d.trigger_threshold, pedals);
            return p;
        };
        check(pad_of({}).stick_x == 0 && pad_of({0.02f, 0, 0}).stick_x == 16 && pad_of({0.5f, 0, 0}).stick_x == 51 && pad_of({1, 0, 0}).stick_x == 87 && pad_of({-1, 0, 0}).stick_x == -87,
              "on a GameCube controller: from the SDK's dead zone to its limit, straight");
        const bool pressed = (pad_of({0, 0.4f, 0}).buttons & avf::kGcA) != 0, kept = (pad_of({0, 0.3f, 0}).buttons & avf::kGcA) != 0;
        check(pressed && kept && !(pad_of({0, 0.2f, 0}).buttons & avf::kGcA) && pad_of({0, 0, 1}).buttons == avf::kGcB, "the pedals press A and B, without a flutter");
        w.accelerator_presses = avf::kCtlR;
        pedals = 0;
        const GcPad half = pad_of({0, 0.45f, 0}), whole = pad_of({0, 1, 0});
        check(half.r > 100 && half.r < 130 && !half.buttons && whole.r == avf::kGcTriggerFull && whole.buttons == avf::kGcR, "as a trigger, by degrees");
        const auto cabinet = avf::cabinet_from_wheel({-0.25f, 0.5f, 1});
        check(cabinet.steering == -0.25f && cabinet.accelerator == 0.5f && cabinet.brake == 1.0f, "F-Zero AX has them as they are");
        // Assigning.
        using Axes = std::vector<host::JoystickAxis>;
        const Axes before = {{"w", 0, 300, 0, true}, {"w", 1, 0, 0, false}, {"p", 0, 32767, 32767, true}};
        avf::WheelAxis found;
        check(!avf::moved_axis(before, before, true, found) && avf::moved_axis(before, {{"w", 0, -9000, 0, true}, {"p", 0, 32000, 32767, true}}, true, found) &&
                  found == avf::WheelAxis{"w", 0, 0, -32768},
              "the wheel turned to the right is found, whichever way its axis runs");
        check(avf::moved_axis(before, {{"w", 0, 2000, 0, true}, {"w", 1, 5000, 32767, true}, {"p", 0, 30000, 32767, true}}, false, found) &&
                  found == avf::WheelAxis{"w", 1, 32767, -32768},
              "and a pedal that hadn't said anything, with where it rests");
    }
    // ---- F-Zero AX's cabinet
    {
        std::vector<std::string> cab_names;
        const avf::CabinetControls bound = avf::cabinet_controls([&](const char* key) {
            if (std::string(key) == "9") return -1;  // (a keyboard without one)
            cab_names.push_back(key);
            return int(cab_names.size()) - 1;
        });
        std::set<std::string> held;
        avf::KeySource k;
        k.key_down = [&](int code) { return held.count(cab_names[size_t(code)]) != 0; };
        avf::CabinetRamp ramp;
        const auto cab = [&](const host::PadState& pad, double seconds) { return avf::map_cabinet(bound, pad, k, d.stick_deadzone, seconds, ramp); };
        host::PadState pad;
        pad.connected = true;
        pad.lx = -1.0f, pad.rt = 0.5f, pad.lt = 0.25f;
        pad.buttons = host::kPadLB | host::kPadA | host::kPadUp | host::kPadBack;
        auto in = cab(pad, 0.016);
        check(in.steering == -1.0f && in.accelerator == 0.5f && in.brake == 0.25f && in.paddle_left && !in.paddle_right && in.boost && in.view[0] &&
                  !in.view[1] && in.coin && !in.start && !in.test && !in.card,
              "a controller drives the cabinet: the stick, the pedals by degrees, the paddles and buttons");
        const host::PadState away;
        held = {"Right", "X"};
        in = cab(away, 0.075);
        check(in.steering > 0.45f && in.steering < 0.55f && in.accelerator == 1.0f, "a key turns the wheel over 0.15 s, and floors a pedal at once");
        check(cab(away, 0.1).steering == 1.0f, "to its end");
        held = {"F2", "9"};
        in = cab(away, 0.075);
        check(in.steering > 0.45f && in.steering < 0.55f && in.test && !in.service, "let go, it comes back as it went; a key the keyboard hasn't does nothing");
        avf::triforce::Inputs coin;
        coin.coin = true, coin.steering = 0.5f;
        avf::set_cabinet(coin);
        avf::set_cabinet({});
        const auto first = avf::cabinet_inputs(), second = avf::cabinet_inputs();
        check(first.coin && first.steering == 0.0f && !second.coin, "a press between two of the game's looks is seen by the next, once");
        const auto from_pad = avf::cabinet_from_pad({true, avf::kGcA | avf::kGcZ, 100, 15, 0, 0, 0, 220});
        check(from_pad.steering == 1.0f && from_pad.pitch == 0.0f && from_pad.accelerator == 1.0f && from_pad.boost && from_pad.coin && !from_pad.test,
              "a script's or the touch controls' GameCube pad drives it too");
        const auto test = avf::cabinet_from_pad({true, avf::kGcZ, 0, 0, 0, 100, 0, 0}), service = avf::cabinet_from_pad({true, avf::kGcZ, 0, 0, 0, -100, 0, 0});
        check(test.test && !test.service && !test.coin && service.service && !service.test && !service.coin,
              "Z with the C stick up is the test button, with it down the service button");
        const auto leave = avf::cabinet_from_pad({true, avf::kGcZ | avf::kGcB, 0, 0, 0, 100, 0, 0}), b_alone = avf::cabinet_from_pad({true, avf::kGcB, 0, 0, 0, 100, 0, 0});
        check(leave.test && leave.service && !leave.coin && !b_alone.test && !b_alone.service, "Z and B with it up are both at once, and B without Z neither");
        const auto both = avf::merge_cabinet(coin, from_pad);
        check(both.steering == 1.0f && both.coin && both.boost, "with a controller, the further of the two");
        const auto turned = avf::wire_cabinet(from_pad, {true, true, true});
        check(turned.steering == -1.0f && turned.brake == 1.0f && turned.accelerator == 0.0f, "each inferred direction can be turned over");
    }
    std::printf("%s\n", g_failures ? "FAILED" : "all passed");
    return g_failures ? 1 : 0;
}
