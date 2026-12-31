// The settings menu over the game, as the other Qilin recomps have it: F1 or
// Escape (a controller: Back and Start together) open and close it. It has
// Controls, Display and Game pages; while it's open the game is paused
// (os.hpp), and closing it saves the settings. A hint says how to open it
// for the first seconds of a run.
//
// Controls are set by pressing them: Add on a control's row, then the key,
// the pad's button, stick or trigger, or a click. The picture's settings show
// at once (Look at the picture hides the menu until any key or button; the
// render resolution once the menu is closed); the graphics device and the
// sound's output wait for the next start. What needs the game itself patched (enhance.hpp) is shown
// disabled, with what it's waiting for.
//
// F3 switches the frame times, top left. F9 captures the next frames shown
// for a report: the pictures as PNG, the log and the settings, in one tar in
// the data folder's captures/. F12 saves the picture as shown, a PNG in the
// data folder's screenshots/ (unless F12 is bound to a control).
//
// Dear ImGui (MIT) with its SDL3 backend for input and its Vulkan backend
// drawing over the picture (display.hpp's overlay). Everything here runs on
// the main thread. Runtime code: no std::format.
#pragma once

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include "qilin/host/display.hpp"
#include "qilin/host/joystick.hpp"
#include "qilin/host/later.hpp"
#include "qilin/host/menu_shortcut.hpp"
#include "card.hpp"
#include "banner.hpp"
#include "settings.hpp"
#include "save_history.hpp"

namespace avf {

// The language of the menu, its notices and the message boxes (menu_text.hpp), from
// Settings::menu_language: 0 the system's, else the one chosen.
void choose_menu_language(unsigned setting);

// The window's size, place and whether it is maximised into the settings, for the next start: true if
// they changed. (Not in full screen or minimised, nor where the game always has the whole screen.)
bool remember_window(const qilin::host::Display& display, Settings& settings);

class Menu {
public:
    // Without a window there is no menu (ok() is false); the game runs as before.
    Menu(qilin::host::Display& display, Settings& settings, std::filesystem::path folder,
         VkPipelineCache pipeline_cache = VK_NULL_HANDLE);
    ~Menu();
    Menu(const Menu&) = delete;
    Menu& operator=(const Menu&) = delete;

    bool ok() const { return ok_; }
    // Open and showing: the main loop shows the paused picture under it
    // (present_again) and gives the game no input.
    bool is_open() const { return open_; }
    // Open, and untouched for a while: its last drawing is on the screen, and nothing is to be shown anew.
    bool resting() const { return open_ && !built_; }
    // Open, or opening (waiting for the game to park).
    bool is_active() const { return open_ || opening_; }
    // Opens or closes it as F1 does (Android's Settings button).
    void request_toggle() {
        if (ok_) toggle();
    }
    // Once per pass of the main loop, after the display's poll: opens once
    // the game has parked, builds the menu's (or the hint's) drawing.
    void tick();
    void finish_screenshots() { shot_writer_.finish(); }  // before the program ends
    // After each new picture the main loop presents: a capture takes it.
    void frame_shown();
    // An F9 capture still waiting for its pictures is written with those it has (the game is being closed).
    void finish_pending_capture();
    bool quit_requested() const { return quit_; }
    // Something the player should know (the settings file had mistakes, say): shown at the bottom for a while.
    void notify(const std::string& text, uint64_t ms = 20000);
    // Why the game stands still, on the picture beside that, from `on` until it isn't.
    void pause_note(const std::string& why, bool on);
    // Whether the controls changed since the last call (the main loop's
    // table of them is rebuilt).
    bool take_controls_changed();
    // Whether Reload was pressed under texture packs since the last call (the load folder read again).
    bool take_reload_textures();
    // Whether the Controls page's "Try it" has the controllers rumble just now.
    bool trying_rumble() const;
    // The render resolution the game is drawn at now (the main loop changes it to follow the settings).
    void set_running_scale(unsigned scale) { running_scale_ = scale; }
    // Lines under the frame-time graph (where the time goes), from the main loop.
    void set_frame_details(std::vector<std::string> lines) { frame_details_ = std::move(lines); }
    bool frame_times_shown() const;
    // Closes the menu, its settings saved, and lets the game run on (a quit waiting for a save to end).
    void close_now() { close(); }
    // The restart that waits for the game's save, made now if there is one (with the game parked): the
    // menu is about to go, and the restart was forgotten with it.
    void restart_if_waiting() {
        if (restart_by_) restart_now();
    }
    // Whether one waits (the game must run on for it), and it given up: the player quits instead.
    bool restart_waits() const { return restart_by_ != 0; }
    void drop_restart() { restart_by_ = 0; }
    // The settings as the menu has them saved now, the menu left as it is (the app sent to the
    // background, where the system may end it without another word).
    void save_now() { save(true); }
    // Until the game's first picture: "Starting..." in the middle of the black window, with the
    // seconds so far (the main loop presents it a few times a second). The first start can take
    // a minute or more on a busy PC, and a window with nothing in it looked like a hang. The
    // settings hint's seconds count from the first picture (the hint: at the first start alone).
    void set_starting(bool starting);
    // Scripted menus (tests: AVF_MENU, with --offscreen, where the menu has no window and is drawn
    // into the offscreen picture): steps separated by ';', each run once the one before has shown
    // for a few pictures:
    //   open@<seconds>     open it once the game reaches that time (frames shown over 60)
    //   page:<name>        turn to the Controls, Display or Game page
    //   press:<label>      press the button so labelled (the first drawn, a confirmation's too)
    //   set:import=<path>  set:export=<folder>   the Game page's import and export fields
    //   expand             open every card's list of saves and the previous saves
    //   scroll:<0 to 1>    the page scrolled that far down
    //   wait:<n>           n pictures more
    //   shot:<name>        the picture as shown, menu_<name>.ppm in AVF_DUMP's folder (take_shot)
    //   close              close it, as Close does
    // Whether a script runs (offscreen menus only start with one).
    bool scripted() const { return !script_.empty(); }
    // Whether a script has run all its steps and the menu is closed again (a run that has dumped
    // all it was asked for waits for this: main.cpp).
    bool script_finished() const { return script_at_ >= script_.size() && !open_ && !opening_; }
    // The name of a picture the script wants saved, once this pass's picture is presented ("": none).
    std::string take_shot() { return std::exchange(shot_, std::string{}); }

private:
    bool handle(const void* sdl_event);
    uint32_t game_pad_buttons(uint32_t controller, uint32_t buttons);  // Display::set_pad_filter: without the shortcut's
    void copy_details();
    void toggle();
    void close();
    bool save(bool wait = false);  // on the file thread, or here and at once; then false (and said) if the settings file couldn't be written
    void draw_menu();
    void controls_page();
    void motion_section();   // the Controls page's: Super Monkey Ball's motion control
    void wheel_section();    // the F-Zero games' steering wheel and pedals
    // A list of inputs that a press adds to, as a table's row: what it is, the inputs (a click
    // removes one) and Add. `press`: what to press, with the seconds left as %u.
    void inputs_row(const char* label, std::vector<Binding>& list, int capture, const char* press);
    void begin_capture(int capture);
    void capture_wheel();    // the wheel's part of setting a control, once a tick
    void display_page();
    void game_page();
    void cards_section();
    void cards_section_defaults();  // the cards' saves read again, the export folder's default
    void take_picked_file();        // Android: what the file picker gave an export or an import (menu.cpp's Picker)
    // The game started again (the settings saved, a card change under way made first): a restore, an import.
    void restart_game();
    void restart_when_saved();
    [[noreturn]] void restart_now();
    uint64_t restart_by_ = 0;  // a restart waiting for the game's save to end, until this time (SDL's ms; 0: none)
    void draw_hint();
    void draw_starting();
    void draw_frame_times();
    void bind(const Binding& b);
    void take_capture_frame();
    void start_capture();
    void finish_capture();
    void take_screenshot();
    void pictures_section();    // the Game page's buttons for both
    void say_pictures();        // what became of a screenshot or a capture, once it is written
    void picture_done(std::string said, std::filesystem::path written);  // (from the thread that wrote it)
    bool may_save_picture();
    std::filesystem::path picture_folder(const char* name) const;
#if defined(QILIN_ANDROID)
    void share_next_picture();
#endif

    qilin::host::Display& display_;
    Settings& s_;
    std::filesystem::path folder_;
    bool ok_ = false, opening_ = false, open_ = false, quit_ = false, close_asked_ = false;
    bool sdl_backend_ = false, vulkan_backend_ = false;
    float dpi_ = 1.0f;  // the scale the menu is drawn at: the display's, times Settings::menu_size
    uint64_t rumble_until_ = 0;  // SDL ticks (ms), trying_rumble
    bool first_start_ = false;  // the program's first: the hint is shown
    bool focus_next_ = false;   // opened: the settings take ImGui's focus, for a controller or the keyboard
    qilin::MenuShortcut menu_shortcut_;  // Back + Start
    std::string about_note_;
    bool drawn_ = false, peek_ = false, controls_changed_ = false, reload_textures_ = false;
    std::vector<std::string> frame_details_;
    uint64_t active_ms_ = 0;   // the last input or window event, in SDL ticks (the open menu is built anew after one)
    uint64_t built_ms_ = 0;    // the menu or what lies over the game last built
    bool built_ = false;       // and whether that was in this tick
    unsigned built_what_ = 0;  // which of the things over the game it showed, and the window's size then
    int built_w_ = 0, built_h_ = 0;
    bool overlay_due(bool hint);
    void live_input();
    // The controllers' test: open, the pads' buttons are only shown, not the menu's (navigation, Start).
    bool testing_ = false, test_shown_ = false, test_close_ = false;
    uint64_t test_b_since_ = 0;  // since when B is held on it (SDL's ms; 0: it isn't)
    uint64_t hint_until_ = 0;    // SDL ticks (ms)
    bool starting_ = false;      // no picture from the game yet (set_starting)
    uint64_t starting_since_ = 0;
    Banner banner_;              // said in the hint's place (notify, pause_note)
    // Setting a control by pressing it.
    unsigned player_ = 0;        // whose controls the page shows
    int capture_ = -1;           // the Control being set (kCaptureReset: the reset button), or -1
    static constexpr int kCaptureReset = int(kControlCount), kCaptureLevel = kCaptureReset + 1, kCaptureMute = kCaptureLevel + 1;
    // The wheel's axes (steering, accelerator, brake), then F-Zero AX's buttons on it: only a wheel's inputs set these.
    static constexpr int kCaptureAxis = kCaptureMute + 1, kCaptureCabinet = kCaptureAxis + 3;
    std::vector<qilin::host::JoystickAxis> capture_axes_;  // where every axis was as it began
    uint64_t capture_until_ = 0;
    uint32_t capture_held_ = 0;  // the pad's buttons held when it began (they don't count)
    bool wait_release_ = false;  // after a pad button was taken: gamepad navigation back once it's let go
    std::string note_;           // said under the table (what moved where)
    std::string restore_note_;   // why a save couldn't be restored (the Game page's own)
    bool history_loaded_ = false;
    std::vector<SaveBackup> save_history_;
    // The Game page's memory cards: each slot's saves and the files its folder has that it doesn't read.
    bool cards_loaded_ = false;
    std::vector<CardSave> card_saves_[2];
    std::vector<std::string> card_problems_[2];
    std::string card_note_;          // what the last export, import or delete did, or why it couldn't
    bool card_restart_offered_ = false;  // this game's save changed: Restart is offered, as the game reads it at its start
    char export_folder_[1024] = {};
    char import_path_[1024] = {};
    bool import_replace_ = false;
    std::vector<std::string> sound_devices_;
    bool sound_devices_loaded_ = false;
    unsigned running_scale_ = 1;
    // F9: the frames still to take, and the capture under way.
    unsigned frames_wanted_ = 0;
    struct Report {
        unsigned asked = 0;                        // (the main loop's)
        std::vector<std::vector<uint8_t>> frames;  // as PNG (the writer's thread's)
        std::atomic<unsigned> lost{0};             // that couldn't be kept (out of memory)
    };
    std::shared_ptr<Report> report_;
    // When F9 was pressed or the most recent frame arrived.
    uint64_t capture_last_frame_ms_ = 0;
    bool capture_stuck_ = false;
    // F12's and F9's pictures are encoded and written beside the game: a busy disk held it for seconds.
    struct PictureDone {
        std::string said;                // for the player
        std::filesystem::path file;      // where it is, if it was written
    };
    unsigned pictures_writing_ = 0;      // posted and not yet said (the main loop's)
    std::string picture_note_;           // what became of the last one, on the Game page
    std::vector<std::filesystem::path> to_share_;  // Android: written, to go where the player says
    std::mutex shot_lock_;
    std::vector<PictureDone> shots_done_;  // (shot_lock_) from the writer
    qilin::host::Later shot_writer_{2};  // (after what it writes to: it ends first)
    // AVF_MENU (scripted()): the steps, the next one, and the pictures left before it.
    struct ScriptStep {
        std::string what, arg;
    };
    std::vector<ScriptStep> script_;
    size_t script_at_ = 0;
    unsigned script_wait_ = 0;
    std::string press_;          // a button's label to press in this pass's drawing
    std::string page_;           // a page to turn to in it
    float scroll_ = -1.0f;       // how far down to scroll in it (-1: as it is)
    bool expand_ = false;        // the tree nodes opened
    std::string shot_;
    void run_script();
    void new_frame();
    // A button that asks first (`question` the box's title, `what` in it): true once the answer is yes.
    bool asked(const char* label, const char* question, const char* what, const char* yes);
    void follow_scale();
    bool button(const char* label, bool small = false);  // ImGui's (Small)Button, or pressed by the script
};

}  // namespace avf
