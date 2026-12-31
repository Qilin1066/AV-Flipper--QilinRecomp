// The settings menu (menu.hpp). Runtime code: no std::format.
#include "menu.hpp"
#include "builds.hpp"

#include <cmath>

#include <SDL3/SDL.h>
#include <imgui.h>
#include <imgui_impl_sdl3.h>
#include <imgui_impl_vulkan.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <iterator>
#include <memory>
#include <mutex>
#include <ctime>
#include <new>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "card.hpp"
#include "enhance.hpp"
#include "menu_text.hpp"
#include "menu_widgets.hpp"
#include "pad_words.hpp"
#include "../games/game.hpp"
#include "input.hpp"
#include "input_map.hpp"
#include "os.hpp"
#include "save_history.hpp"
#include "video.hpp"
#include "qilin/host/capture.hpp"
#include "qilin/host/file_worker.hpp"
#include "qilin/host/game_mode.hpp"
#include "qilin/host/image.hpp"
#include "qilin/host/phone_motor.hpp"
#include "qilin/host/linux_pads.hpp"
#include "qilin/host/pacing.hpp"
#include "qilin/host/pad.hpp"
#include "qilin/path.hpp"
#include "qilin/rt/report.hpp"
#include "qilin/rt/system.hpp"

#ifndef AVF_VERSION
#define AVF_VERSION "?"
#endif

namespace avf {
namespace host = qilin::host;
namespace ImGui = avf::widgets;  // its words in the player's language (menu_text.hpp says how to add one)
using text::filled;

namespace {

constexpr uint64_t kHintMs = 10000;    // how long the hint shows at the start
constexpr uint64_t kRestAfterMs = 700, kRestingMs = 250;  // the open menu, untouched (tick)
constexpr uint64_t kReadoutMs = 125;                      // what lies over the running game
constexpr uint64_t kBannerMs = 6000;   // and a capture's file name
constexpr uint64_t kCaptureMs = 6000;  // how long a control waits to be pressed
constexpr uint64_t kRestartWaitMs = 5000;  // how long a restart waits for the game's save (as a quit)
constexpr unsigned kCaptureFrames = 4; // F9: this many pictures in a row
#if defined(QILIN_ANDROID)
constexpr const char* kHint = "The Settings button or Back (controller: Back + Start): settings";  // (GameActivity.java's)
#elif defined(QILIN_IOS)
constexpr const char* kHint = "Controller: Back + Start (keyboard: F1 or Esc): settings";
#else
constexpr const char* kHint = "F1 or Esc (controller: Back + Start): settings";
#endif
// A phone or a tablet has no keyboard to count on: no key is named beside a button there.
#if defined(QILIN_IOS) || defined(QILIN_ANDROID)
constexpr const char* kClose = "Close";
constexpr const char* kFrameTimes = "Frame times";
constexpr const char* kPress = "Press a pad's button, stick or trigger, or a key... (%u s)";
constexpr const char* kPressReset = "Press any pad's button, or a key... (%u s)";
constexpr const char* kRemove = "Pressed by (tap one to remove it)";
constexpr const char* kComeBack = "(a tap, or any button, comes back)";
#if defined(QILIN_ANDROID)
constexpr const char* kNoControllers = "None connected: the touch controls (if they are on) or a keyboard play the first controller port.";
#else
constexpr const char* kNoControllers = "None connected: a keyboard plays the first controller port.";
#endif
constexpr const char* kFill = "Fill the screen";
#if defined(QILIN_ANDROID)
constexpr const char* kAutoScale = "Auto (the console's own size: %ux)";
constexpr const char* kAutoScaleSays = "Auto is the console's own size. The GPU's work grows with the square.";
#else
constexpr const char* kAutoScale = "Auto (the screen's size: %ux now)";
constexpr const char* kAutoScaleSays = "Auto follows the screen's height. The GPU's work grows with the square.";
#endif
#else
constexpr const char* kClose = "Close (Esc)";
constexpr const char* kFrameTimes = "Frame times (F3)";
constexpr const char* kPress = "Press a key, a pad's button, stick or trigger, or click... (Esc: cancel, %u s)";
constexpr const char* kPressReset = "Press a key, any pad's button, or click... (Esc: cancel, %u s)";
constexpr const char* kRemove = "Pressed by (click one to remove it)";
constexpr const char* kComeBack = "(any key or button comes back)";
constexpr const char* kNoControllers = "None connected: the keyboard plays the first controller port.";
constexpr const char* kFill = "Fill the window";
constexpr const char* kAutoScale = "Auto (the window's size: %ux now)";
constexpr const char* kAutoScaleSays = "Auto follows the window's height. The GPU's work grows with the square.";
#endif
// What an option that needs the game patched says beside it (enhance.hpp).
constexpr const char* kNeedsAspect = "(not in this game yet: its cameras haven't been found; the picture is 4:3)";
constexpr const char* kNeedsFrameRate = "(not in this game yet: its camera hasn't been found, so no pictures can be drawn between its frames)";

// ImGui's Vulkan backend loads its functions through volk's loader.
VkInstance g_instance = VK_NULL_HANDLE;
PFN_vkVoidFunction load(const char* name, void*) { return vkGetInstanceProcAddr(g_instance, name); }
// Offscreen (a scripted menu): the instance has no surface or swapchain extension, whose functions
// ImGui's loader asks for all the same (for windows of its own, never made here) and without which
// it gave up. A missing one is a function that does nothing.
void missing_function() {}
PFN_vkVoidFunction load_offscreen(const char* name, void*) {
    if (const PFN_vkVoidFunction f = vkGetInstanceProcAddr(g_instance, name)) return f;
    return reinterpret_cast<PFN_vkVoidFunction>(&missing_function);
}
void check(VkResult r) {
    if (r < 0) qilin::rt::log("settings menu: Vulkan error %d", int(r));
}

// The next item, with this text and `more` beside it, on the last one's line, if the whole of it fits
// there: on a phone or in a narrow window it goes under it, where it was cut off or squeezed into a
// column a word wide.
void beside(const char* text, float more = 0.0f) {
    const float right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
    if (ImGui::GetItemRectMax().x + ImGui::GetStyle().ItemSpacing.x + ImGui::CalcTextSize(text).x + more <= right) ImGui::SameLine();
}
// (more: a box or a round button before the text; a button's own edges)
float tick_width() { return ImGui::GetFrameHeight() + ImGui::GetStyle().ItemInnerSpacing.x; }
float button_width() { return 2 * ImGui::GetStyle().FramePadding.x; }
// An explanation in grey, beside the last item or under it.
void explain(const char* text) {
    beside(text);
    ImGui::TextDisabled("%s", text);
}

// F-Zero AX's buttons on a wheel, in the settings' order (kWheelButtonNames).
constexpr const char* kCabinetLabels[kWheelButtonNames.size()] = {"Left paddle", "Right paddle", "Boost", "Start", "View 1 (up)", "View 2 (down)",
                                                                  "View 3 (left)", "View 4 (right)", "Coin", "Service credit", "Test menu", "Licence card"};

#if !defined(QILIN_IOS) && !defined(QILIN_ANDROID)
// A folder as SDL_OpenURL takes it.
std::string folder_url(const std::filesystem::path& folder) {
    const std::u8string generic = folder.generic_u8string();
    const std::string path(generic.begin(), generic.end());
    std::string url = path.starts_with("//") ? "file:" : path.starts_with('/') ? "file://" : "file:///";  // (a share: file://server/...)
    for (const unsigned char c : path) {
        if (std::isalnum(c) || c == '/' || c == ':' || c == '-' || c == '_' || c == '.' || c == '~') {
            url += char(c);
        } else {
            char hex[4];
            std::snprintf(hex, sizeof hex, "%%%02X", unsigned(c));
            url += hex;
        }
    }
    return url;
}
#endif

uint32_t lowest_bit(uint32_t v) { return v & (~v + 1); }

// Where the menu draws: the window less what the system covers (an iPad's
// rounded corners, the home indicator's strip: SDL's safe area; the whole
// window on a desktop), in ImGui's coordinates (the window's).
void usable_area(SDL_Window* window, ImVec2& pos, ImVec2& size) {
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    pos = vp->WorkPos, size = vp->WorkSize;
    SDL_Rect safe{};
    if (!window || !SDL_GetWindowSafeArea(window, &safe) || safe.w <= 0 || safe.h <= 0) return;
    const float x0 = std::max(pos.x, vp->Pos.x + float(safe.x)), y0 = std::max(pos.y, vp->Pos.y + float(safe.y));
    const float x1 = std::min(pos.x + size.x, vp->Pos.x + float(safe.x + safe.w));
    const float y1 = std::min(pos.y + size.y, vp->Pos.y + float(safe.y + safe.h));
    if (x1 > x0 && y1 > y0) pos = ImVec2(x0, y0), size = ImVec2(x1 - x0, y1 - y0);
}

// The menu's scale: 1.25x, as the other recomps have it, times the display's own (and the player's, Menu::follow_scale).
float menu_scale(SDL_Window* window) {
    float dpi = SDL_GetWindowDisplayScale(window);
#if defined(QILIN_IOS)
    // UIKit's window is in points already: the display's scale is mostly
    // its pixel density, which ImGui's framebuffer scale covers.
    if (const float density = SDL_GetWindowPixelDensity(window); density > 0.0f) dpi /= density;
    if (dpi < 1.0f) dpi = 1.0f;
#endif
    if (!(dpi > 0.0f)) dpi = 1.0f;
    return dpi;
}
// The style at that scale, made again from the start (ScaleAllSizes multiplies what is there).
void scale_style(float dpi) {
    ImGuiStyle style;
    ImGui::StyleColorsDark(&style);
    style.ScaleAllSizes(1.25f * dpi);
    style.FontScaleMain = 1.25f;
    style.FontScaleDpi = dpi;
    ImGui::GetStyle() = style;
}
// A binding as the menu shows it, a key as the keyboard's layout labels it: the settings keep SDL's
// name for the key's place, a US keyboard's label for it (the same place on any layout), so the
// key labelled A on a French keyboard is "Q" and Z on a German one "Y". The layout's label is
// shown where the menu's font has it (Latin-1), else SDL's name.
std::string input_label(const Binding& b) {
    if (b.kind != Binding::kKey) return binding_label(b);
    const SDL_Scancode place = SDL_GetScancodeFromName(b.key.c_str());
    const char* label = place == SDL_SCANCODE_UNKNOWN ? nullptr : SDL_GetKeyName(SDL_GetKeyFromScancode(place, SDL_KMOD_NONE, false));
    if (!label || !*label) return binding_label(b);
    for (const char* at = label; *at;)
        if (SDL_StepUTF8(&at, nullptr) > 0xFF) return binding_label(b);
    return label;
}

#if defined(QILIN_ANDROID)
// Android has no folder both the app and the player can name: a save goes out to, and comes in from,
// the place chosen in the system's file picker (SDL's dialogs; GameActivity.java gives the new file its
// name). The picker covers the game, so its answer comes later, on the app's own thread and perhaps to
// another Menu (one made again after a lost device): it is kept here for whichever ticks next.
struct Picker {
    std::mutex lock;
    enum class Asked { nothing, export_to, import_from, picture_to } asked = Asked::nothing;
    bool answered = false;
    std::string uri, error;      // (neither: the picker was closed)
    std::filesystem::path file;  // the copy to go out
    uint32_t slot = 0;           // the card it is for
    bool replace = false;
};
Picker g_picker;
bool picker_free() {
    const std::lock_guard lock(g_picker.lock);
    return g_picker.asked == Picker::Asked::nothing;
}
// Copies on their way out or in; an import's in a folder of its own, cleared after it.
std::filesystem::path sharing_folder(const std::filesystem::path& folder) { return folder / "sharing"; }
void SDLCALL picker_answered(void*, const char* const* files, int) {
    const std::lock_guard lock(g_picker.lock);
    if (!files) g_picker.error = SDL_GetError();
    else if (files[0]) g_picker.uri = files[0];
    g_picker.answered = true;
}
// Asks for a place, unless one is being chosen already.
bool ask_picker(Picker::Asked what, SDL_Window* window, uint32_t slot, bool replace, const std::filesystem::path& file) {
    {
        const std::lock_guard lock(g_picker.lock);
        if (g_picker.asked != Picker::Asked::nothing) return false;
        g_picker.asked = what, g_picker.answered = false;
        g_picker.uri.clear(), g_picker.error.clear();
        g_picker.file = file, g_picker.slot = slot, g_picker.replace = replace;
    }
    if (what != Picker::Asked::import_from) {
        SDL_SetHint("QILIN_EXPORT_NAME", qilin::utf8_path(file.filename()).c_str());
        SDL_ShowSaveFileDialog(picker_answered, nullptr, window, nullptr, 0, nullptr);
    } else {
        SDL_ShowOpenFileDialog(picker_answered, nullptr, window, nullptr, 0, nullptr, false);
    }
    return true;
}
// One file's bytes to another, either a path or what the picker gave; no more than `most` (0: any size).
bool copy_file(const std::string& from, const std::string& to, size_t most, std::string& error) {
    SDL_IOStream* in = SDL_IOFromFile(from.c_str(), "rb");
    if (!in) {
        error = filled("it can't be read: {0}", {SDL_GetError()});
        return false;
    }
    SDL_IOStream* out = SDL_IOFromFile(to.c_str(), "wb");
    if (!out) error = filled("it can't be written there: {0}", {SDL_GetError()});
    std::vector<uint8_t> bytes(size_t{256} << 10);
    size_t size = 0;
    while (error.empty()) {
        const size_t got = SDL_ReadIO(in, bytes.data(), bytes.size());
        size += got;
        if (got == 0) {
            if (SDL_GetIOStatus(in) != SDL_IO_STATUS_EOF) error = filled("it can't be read: {0}", {SDL_GetError()});
            break;
        }
        if (most && size > most) error = "it is larger than a whole card";
        else if (SDL_WriteIO(out, bytes.data(), got) != got) error = filled("it can't be written there: {0}", {SDL_GetError()});
    }
    SDL_CloseIO(in);
    // (Closed whatever happened; a full disk or a lost connection may only show there.)
    if (out && !SDL_CloseIO(out) && error.empty()) error = filled("it can't be written there: {0}", {SDL_GetError()});
    return error.empty();
}
#endif

}  // namespace

bool remember_window([[maybe_unused]] const host::Display& display, [[maybe_unused]] Settings& settings) {
#if defined(QILIN_IOS) || defined(QILIN_ANDROID)
    return false;  // (the whole screen, always)
#else
    int x = settings.window_x, y = settings.window_y;
    uint32_t w = settings.window_w, h = settings.window_h;
    bool maximized = settings.window_maximized;
    if (!display.window_geometry(x, y, w, h, maximized)) return false;
    // (What the settings file can't hold isn't kept.)
    if (w < 160 || h < 120 || w > 16384 || h > 16384) w = settings.window_w, h = settings.window_h;
    if (std::abs(x) > 32767 || std::abs(y) > 32767) x = settings.window_x, y = settings.window_y;
    if (x == settings.window_x && y == settings.window_y && w == settings.window_w && h == settings.window_h && maximized == settings.window_maximized)
        return false;
    settings.window_x = x, settings.window_y = y, settings.window_w = w, settings.window_h = h, settings.window_maximized = maximized;
    return true;
#endif
}

void choose_menu_language(unsigned setting) {
    std::optional<text::Language> language;
    if (setting >= 1 && setting <= text::kLanguages.size()) language = static_cast<text::Language>(setting - 1);
    int count = 0;
    SDL_Locale** wanted = language ? nullptr : SDL_GetPreferredLocales(&count);
    for (int i = 0; wanted && !language && i < count; ++i)
        if (wanted[i]->language) language = text::language_of(wanted[i]->language);
    SDL_free(wanted);
    text::g_language.store(language.value_or(text::Language::English), std::memory_order_relaxed);
}

Menu::Menu(host::Display& display, Settings& settings, std::filesystem::path folder, VkPipelineCache pipeline_cache)
    : display_(display), s_(settings), folder_(std::move(folder)) {
    auto* window = static_cast<SDL_Window*>(display.sdl_window());
    // Without a window, only for a script (AVF_MENU, --offscreen: menu.hpp), drawn into the offscreen picture.
    if (!window) {
        const char* text = std::getenv("AVF_MENU");
        for (std::string_view rest = text ? text : ""; !rest.empty();) {
            const size_t semi = rest.find(';');
            std::string item(rest.substr(0, semi));
            rest = semi == rest.npos ? std::string_view{} : rest.substr(semi + 1);
            while (!item.empty() && item.front() == ' ') item.erase(item.begin());
            if (item.empty()) continue;
            const size_t split = item.find_first_of(":@");
            ScriptStep step{item.substr(0, split), split == item.npos ? std::string{} : item.substr(split + 1)};
            static constexpr const char* kSteps[] = {"open", "page", "press", "set", "expand", "scroll", "wait", "shot", "close"};
            if (std::none_of(std::begin(kSteps), std::end(kSteps), [&](const char* k) { return step.what == k; })) {
                qilin::rt::log("AVF_MENU: \"%s\" isn't a step (menu.hpp has them): the script is left out", item.c_str());
                script_.clear();
                return;
            }
            script_.push_back(std::move(step));
        }
        if (script_.empty()) return;
    }
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;  // the settings file is the only file
    io.LogFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad;
    dpi_ = 0.0f;
    follow_scale();

    sdl_backend_ = window && ImGui_ImplSDL3_InitForVulkan(window);
    // Every controller works the menu, not only the first one SDL lists
    // (which can be a virtual pad, or a wheel's base).
    if (sdl_backend_) ImGui_ImplSDL3_SetGamepadMode(ImGui_ImplSDL3_GamepadMode_AutoAll);
    host::Gpu& gpu = display.gpu();
    g_instance = gpu.instance;
    if ((window && !sdl_backend_) || !ImGui_ImplVulkan_LoadFunctions(VK_API_VERSION_1_3, window ? load : load_offscreen)) {
        qilin::rt::log("the settings menu can't start (its SDL or Vulkan side)");
        return;
    }
    ImGui_ImplVulkan_InitInfo ii{};
    ii.ApiVersion = VK_API_VERSION_1_3;
    ii.Instance = gpu.instance;
    ii.PhysicalDevice = gpu.physical;
    ii.Device = gpu.device;
    ii.PipelineCache = pipeline_cache;
    ii.QueueFamily = gpu.family;
    ii.Queue = gpu.queue;
    ii.DescriptorPoolSize = IMGUI_IMPL_VULKAN_MINIMUM_SAMPLED_IMAGE_POOL_SIZE;
    ii.MinImageCount = std::max(2u, display.swap_image_count());
    ii.ImageCount = ii.MinImageCount;
    ii.UseDynamicRendering = true;
    static VkFormat format;  // the backend keeps a pointer to it
    format = window ? display.swap_format() : VK_FORMAT_R8G8B8A8_UNORM;  // (the offscreen picture's)
    VkPipelineRenderingCreateInfoKHR& pr = ii.PipelineInfoMain.PipelineRenderingCreateInfo;
    pr = {};
    pr.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO_KHR;
    pr.colorAttachmentCount = 1, pr.pColorAttachmentFormats = &format;
    ii.CheckVkResultFn = check;
    vulkan_backend_ = ImGui_ImplVulkan_Init(&ii);
    if (!vulkan_backend_) {
        qilin::rt::log("the settings menu can't start (its Vulkan side)");
        return;
    }
    display.set_overlay([this](VkCommandBuffer cb) {
        if (!drawn_) return;
        // Its pipeline for the window's format as it is now: a window minimised at the start had
        // none yet (no swapchain), and one made again (on another display) can have another.
        if (const VkFormat now = display_.swap_format(); now != format && now != VK_FORMAT_UNDEFINED) {
            format = now;
            vkDeviceWaitIdle(display_.gpu().device);  // (the old pipeline out of use)
            ImGui_ImplVulkan_PipelineInfo pi{};
            pi.PipelineRenderingCreateInfo = {};
            pi.PipelineRenderingCreateInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO_KHR;
            pi.PipelineRenderingCreateInfo.colorAttachmentCount = 1, pi.PipelineRenderingCreateInfo.pColorAttachmentFormats = &format;
            ImGui_ImplVulkan_CreateMainPipeline(&pi);
        }
        ImGui_ImplVulkan_RenderDrawData(ImGui::GetDrawData(), cb);
    });
    display.set_event_hook([this](const void* e) { return handle(e); });
    display.set_pad_filter([this](uint32_t id, uint32_t buttons) { return game_pad_buttons(id, buttons); });
#if defined(QILIN_ANDROID)
    if (picker_free()) {  // (what a program ended meanwhile left there)
        std::error_code ec;
        std::filesystem::remove_all(sharing_folder(folder_), ec);
    }
#endif
    ok_ = true;
    if (!window) {
        qilin::rt::log("the settings menu: %zu scripted steps (AVF_MENU), drawn into the offscreen picture", script_.size());
        return;
    }
    // (Shown at the first start alone: at every one it lay over the picture for its ten seconds.)
    first_start_ = std::exchange(s_.first_start, false);
    if (first_start_) hint_until_ = SDL_GetTicks() + kHintMs;
    qilin::rt::log("%s", kHint);
}

// One pass's ImGui frame: the window's input and size through SDL, or (scripted, offscreen) the picture's size at 60 a second.
void Menu::new_frame() {
    follow_scale();
    avf::text::name_buttons();
    ImGui_ImplVulkan_NewFrame();
    if (sdl_backend_) {
        // SDL's ImGui backend shows the cursor again at every NewFrame: not while it is hidden for resting.
        if (display_.cursor_hidden()) ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;
        else ImGui::GetIO().ConfigFlags &= ~ImGuiConfigFlags_NoMouseCursorChange;
        ImGui_ImplSDL3_NewFrame();
    } else {
        ImGuiIO& io = ImGui::GetIO();
        uint32_t w = 0, h = 0;
        display_.target_size(w, h);
        io.DisplaySize = ImVec2(float(std::max(1u, w)), float(std::max(1u, h)));
        io.DeltaTime = 1.0f / 60.0f;
    }
    ImGui::NewFrame();
}

// Again when the window has moved to a display with another scale (the menu's own Display
// choice, a drag), or its display's scale was changed: the menu was left at the first one's.
void Menu::follow_scale() {
    if (dpi_ > 0.0f && ImGui::IsAnyItemActive()) return;  // (the size's own slider would run away from the mouse)
    SDL_Window* window = static_cast<SDL_Window*>(display_.sdl_window());
    const float now = (window ? menu_scale(window) : 1.0f) * float(std::clamp(s_.menu_size, 50u, 200u)) / 100.0f;
    if (now != dpi_) dpi_ = now, scale_style(now);
}

bool Menu::trying_rumble() const { return SDL_GetTicks() < rumble_until_; }

bool Menu::asked(const char* label, const char* question, const char* what, const char* yes) {
    if (button(label)) ImGui::OpenPopup(question);
    bool answer = false;
    if (ImGui::BeginPopupModal(question, nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoMove)) {
        ImVec2 at, size;
        usable_area(static_cast<SDL_Window*>(display_.sdl_window()), at, size);
        ImGui::PushTextWrapPos(std::min(ImGui::GetFontSize() * 32.0f, size.x * 0.85f));
        ImGui::TextUnformatted(what);
        ImGui::PopTextWrapPos();
        if (ImGui::Button("Leave it") || ImGui::IsKeyPressed(ImGuiKey_Escape, false) ||
            ImGui::IsKeyPressed(ImGui::GetIO().ConfigNavSwapGamepadButtons ? ImGuiKey_GamepadFaceDown : ImGuiKey_GamepadFaceRight, false))
            ImGui::CloseCurrentPopup();
        ImGui::SetItemDefaultFocus();  // (a controller's first press changes nothing)
        ImGui::SameLine();
        if (ImGui::Button(yes)) answer = true, ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    return answer;
}

bool Menu::button(const char* label, bool small) {
    const bool clicked = small ? ImGui::SmallButton(label) : ImGui::Button(label);
    if (!press_.empty() && press_ == label) {
        press_.clear();
        qilin::rt::log("AVF_MENU: pressed \"%s\"", label);
        return true;
    }
    return clicked;
}

// AVF_MENU's next step, once the one before has shown for a few pictures (menu.hpp).
void Menu::run_script() {
    constexpr unsigned kStepPictures = 6;
    if (script_at_ >= script_.size()) return;
    if (script_wait_) {
        --script_wait_;
        return;
    }
    if (!press_.empty()) {  // (a press nothing drew: said, and the script goes on)
        qilin::rt::log("AVF_MENU: no button \"%s\" was drawn", press_.c_str());
        press_.clear();
    }
    const ScriptStep& step = script_[script_at_];
    if (step.what == "open") {
        if (open_ || opening_) {
            ++script_at_;
            return;
        }
        const double at = std::atof(step.arg.c_str());
        if (frame_count() / 60.0 >= at) {
            toggle();
        }
        return;  // (the next step once it is open: opening waits for the game to park)
    }
    if (!open_) return;  // the rest are the open menu's
    if (step.what == "page") page_ = step.arg;
    else if (step.what == "press") press_ = step.arg;
    else if (step.what == "expand") expand_ = true;
    else if (step.what == "scroll") scroll_ = std::clamp(float(std::atof(step.arg.c_str())), 0.0f, 1.0f);
    else if (step.what == "wait") script_wait_ = unsigned(std::max(0, std::atoi(step.arg.c_str())));
    else if (step.what == "shot") shot_ = step.arg.empty() ? "shot" : step.arg;
    else if (step.what == "close") close_asked_ = true;
    else if (step.what == "set") {
        const size_t eq = step.arg.find('=');
        const std::string field = step.arg.substr(0, eq), value = eq == std::string::npos ? std::string{} : step.arg.substr(eq + 1);
        char* to = field == "import" ? import_path_ : field == "export" ? export_folder_ : nullptr;
        if (!cards_loaded_ && field == "export") cards_section_defaults();
        if (to) std::snprintf(to, sizeof import_path_, "%s", value.c_str());
        else qilin::rt::log("AVF_MENU: set:%s: the fields are import and export", field.c_str());
    }
    ++script_at_;
    script_wait_ = step.what == "wait" ? script_wait_ : kStepPictures;
}

Menu::~Menu() {
    display_.set_overlay(nullptr);
    display_.set_event_hook(nullptr);
    display_.set_pad_filter(nullptr);
    if (vulkan_backend_) {
        vkDeviceWaitIdle(display_.gpu().device);
        ImGui_ImplVulkan_Shutdown();
    }
    if (sdl_backend_) ImGui_ImplSDL3_Shutdown();
    if (ImGui::GetCurrentContext()) ImGui::DestroyContext();
}

bool Menu::take_controls_changed() {
    const bool was = controls_changed_;
    controls_changed_ = false;
    return was;
}

bool Menu::take_reload_textures() {
    const bool was = reload_textures_;
    reload_textures_ = false;
    return was;
}

void Menu::notify(const std::string& text, uint64_t ms) {
    built_ms_ = 0;  // (shown at once)
    banner_.say(text, SDL_GetTicks(), ms);
}

void Menu::pause_note(const std::string& why, bool on) {
    banner_.pause(on ? why : std::string());
    built_ms_ = 0;
}

// Written on the file thread unless `wait`: this one reads input and presents the picture, and the
// write's sync (10-150 ms on a hard disk, more on a busy one) stopped the game each time.
bool Menu::save(bool wait) {
    if (!qilin::host::steam_game_mode()) s_.fullscreen = display_.fullscreen();
    remember_window(display_, s_);
    log_settings(s_);
    if (!wait) {
        save_settings_later(folder_, s_);
        return true;
    }
    if (!save_settings_after_others(folder_, s_)) {
        const std::string where = qilin::utf8_path(settings_file(folder_));
        qilin::rt::log("the settings can't be saved to %s", where.c_str());
        // On screen too: a full disk, or the file held by a sync client or a virus scanner, and the player thought the
        // changes kept (as Toy Commander's).
        notify(filled("The settings couldn't be saved to {0}: they last until the game closes. Change one again to retry.", {where}));
        return false;
    }
    return true;
}

bool Menu::handle(const void* event) {
    const SDL_Event& e = *static_cast<const SDL_Event*>(event);
    if (open_) active_ms_ = SDL_GetTicks();
    if (!ok_) return false;
    // The system's language changed while the game runs: the menu's too, unless it has one of its own.
    if (e.type == SDL_EVENT_LOCALE_CHANGED && s_.menu_language == 0) choose_menu_language(0);
    // Back and Start together open the menu (alone, each is the game's); with the menu open, Start
    // alone closes it too. Neither reaches the game on the way (game_pad_buttons).
    if (e.type == SDL_EVENT_WINDOW_FOCUS_LOST || e.type == SDL_EVENT_DID_ENTER_BACKGROUND) menu_shortcut_.clear();
    if (e.type == SDL_EVENT_GAMEPAD_REMOVED || e.type == SDL_EVENT_GAMEPAD_REMAPPED) menu_shortcut_.remove(e.gdevice.which);
    bool pad_shortcut = false;
    if ((e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN || e.type == SDL_EVENT_GAMEPAD_BUTTON_UP) &&
        (e.gbutton.button == SDL_GAMEPAD_BUTTON_BACK || e.gbutton.button == SDL_GAMEPAD_BUTTON_START))
        pad_shortcut = menu_shortcut_.button(e.gbutton.which, e.gbutton.button == SDL_GAMEPAD_BUTTON_START, e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN,
                                             open_, display_.focused() && !peek_ && capture_ < 0 && !testing_, SDL_GetTicks());
    if (!display_.focused() && (e.type == SDL_EVENT_KEY_DOWN || e.type == SDL_EVENT_KEY_UP ||
        e.type == SDL_EVENT_MOUSE_BUTTON_DOWN || e.type == SDL_EVENT_MOUSE_BUTTON_UP ||
        e.type == SDL_EVENT_MOUSE_MOTION || e.type == SDL_EVENT_MOUSE_WHEEL ||
        e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN || e.type == SDL_EVENT_GAMEPAD_BUTTON_UP ||
        e.type == SDL_EVENT_GAMEPAD_AXIS_MOTION || e.type == SDL_EVENT_TEXT_INPUT)) return false;
    // Looking at the picture: any key or button brings the menu back.
    if (peek_ && (e.type == SDL_EVENT_KEY_DOWN || e.type == SDL_EVENT_MOUSE_BUTTON_DOWN || e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN)) {
        peek_ = false;
        // The controller's press only brought it back: ImGui reads the buttons itself, and took it for the menu's too.
        ImGuiIO& io = ImGui::GetIO();
        io.ConfigFlags = (io.ConfigFlags & ~ImGuiConfigFlags_NavEnableGamepad) | ImGuiConfigFlags_NoMouse;
        wait_release_ = true;
        return true;
    }
    // Setting a control: the key pressed (pad inputs and clicks are read in tick).
    if (capture_ >= 0 && e.type == SDL_EVENT_KEY_DOWN) {
        if (!e.key.repeat) {
            const char* name = SDL_GetScancodeName(e.key.scancode);
            if (e.key.scancode == SDL_SCANCODE_ESCAPE) {
                capture_ = -1, wait_release_ = true, note_.clear();
            } else if (capture_ >= kCaptureAxis) {
                note_ = "That is a key: this one is set by the wheel or its pedals (Esc: cancel).";
            } else if (name && *name && !key_reserved(name)) {
                bind({Binding::kKey, 0, name});
            } else if (name && *name) {
                // (Said: the press was taken in silence, and the countdown went on as if nothing had happened.)
                note_ = filled("{0} is kept for the program (F1 and Esc: this menu, F3: frame times, F9: a capture, F11: full screen): press another key.", {name});
            }
        }
        return true;
    }
    const bool shown = open_ || opening_;
    switch (e.type) {
        case SDL_EVENT_KEY_DOWN:
            // Escape with a list open (or text being typed) closes that, not the whole menu (as
            // Mario Kart: Double Dash!! QilinRecomp's).
            if (e.key.key == SDLK_ESCAPE && open_ &&
                (ImGui::GetIO().WantTextInput || ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopup))) break;
            if (!e.key.repeat && (e.key.key == SDLK_F1 || e.key.key == SDLK_ESCAPE)) {
                toggle();
                return true;
            }
            if (!e.key.repeat && e.key.key == SDLK_F3) {  // the frame-time readout, kept in the settings
                s_.performance_overlay = !s_.performance_overlay;
                save();  // (with the window's full screen as it is now, not as last saved)
                return true;
            }
            if (!e.key.repeat && e.key.key == SDLK_F9) {  // a capture of the next frames, for a report
                start_capture();
                return true;
            }
            // F12: a screenshot, unless the player has made it a control (it isn't kept for the program).
            if (!e.key.repeat && e.key.scancode == SDL_SCANCODE_F12) {
                const auto f12 = [](const Binding& b) { return b.kind == Binding::kKey && SDL_GetScancodeFromName(b.key.c_str()) == SDL_SCANCODE_F12; };
                bool bound = std::any_of(s_.reset.begin(), s_.reset.end(), f12) || std::any_of(s_.mute.begin(), s_.mute.end(), f12) ||
                             std::any_of(s_.motion_set_level.begin(), s_.motion_set_level.end(), f12);
                for (const Player& pl : s_.players)
                    for (const auto& list : pl.controls) bound = bound || std::any_of(list.begin(), list.end(), f12);
                if (!bound) {
                    take_screenshot();
                    return true;
                }
            }
            break;
        case SDL_EVENT_GAMEPAD_BUTTON_DOWN: {
            SDL_Gamepad* pad = SDL_GetGamepadFromID(e.gbutton.which);
            // The menu's confirm and cancel by the controller's letters, as the game's buttons are
            // (pad.hpp's face_buttons): on a Switch controller A (east) confirms and B (south) goes
            // back. By position its B confirmed and its A went back.
            if (pad) ImGui::GetIO().ConfigNavSwapGamepadButtons = SDL_GetGamepadButtonLabel(pad, SDL_GAMEPAD_BUTTON_EAST) == SDL_GAMEPAD_BUTTON_LABEL_A;
            if (capture_ >= 0) break;
            if (pad_shortcut) {
                toggle();
                return true;
            }
            break;
        }
        default: break;
    }
    // ImGui's SDL side opens the controllers it reads at a controller's coming or going only: one
    // plugged in (or in again) while the menu was closed couldn't work it.
    // (A key held since before the menu or a question came up only repeats: ImGui would take that for a new press, and
    // answer. It makes its own repeats of the keys it has seen pressed.)
    const bool repeated = e.type == SDL_EVENT_KEY_DOWN && e.key.repeat;
    if (!repeated && (open_ || e.type == SDL_EVENT_GAMEPAD_ADDED || e.type == SDL_EVENT_GAMEPAD_REMOVED)) ImGui_ImplSDL3_ProcessEvent(&e);
    if (!shown) return false;
    switch (e.type) {  // the game doesn't see input while the menu is up
        case SDL_EVENT_KEY_DOWN:
        case SDL_EVENT_KEY_UP:
        case SDL_EVENT_TEXT_INPUT:
        case SDL_EVENT_MOUSE_MOTION:
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
        case SDL_EVENT_MOUSE_BUTTON_UP:
        case SDL_EVENT_MOUSE_WHEEL:
        case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
        case SDL_EVENT_GAMEPAD_BUTTON_UP:
        case SDL_EVENT_GAMEPAD_AXIS_MOTION: return true;
        default: return false;
    }
}

// Back and Start as the game may see them on this controller: the first of the two held back for a
// moment in case the other follows (menu_shortcut.hpp).
uint32_t Menu::game_pad_buttons(uint32_t controller, uint32_t buttons) {
    using qilin::MenuShortcut;
    constexpr uint32_t back = host::kPadBack, start = host::kPadStart;
    const unsigned physical = ((buttons & back) ? MenuShortcut::kBack : 0u) | ((buttons & start) ? MenuShortcut::kStart : 0u);
    const unsigned shown = menu_shortcut_.game_buttons(controller, physical, SDL_GetTicks());
    return (buttons & ~(back | start)) | ((shown & MenuShortcut::kBack) ? back : 0u) | ((shown & MenuShortcut::kStart) ? start : 0u);
}

void Menu::toggle() {
    if (restart_by_) return;  // (the game is about to start again)
    if (open_ || opening_) {
        close();
        return;
    }
    history_loaded_ = false;
    cards_loaded_ = false;  // (the game may have saved, or a file been dropped in, since)
    opening_ = true;
    request_pause(true);  // the game parks at its next retrace; tick() opens then
}

void Menu::close() {
    if (open_) save();
    open_ = opening_ = peek_ = false;
    if (std::exchange(testing_, false)) test_close_ = true;
    test_b_since_ = 0;
    capture_ = -1;
    drawn_ = false;
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags = (io.ConfigFlags | ImGuiConfigFlags_NavEnableGamepad) & ~ImGuiConfigFlags_NoMouse;
    // A number being typed (Ctrl+click on a slider) as the menu closes: ImGui, no longer run, never
    // stops the system's text input, so an input method went on taking the game's keys and a touch
    // screen's keyboard stayed up over the game. The field is left, and what ImGui thinks is held
    // forgotten (it no longer sees the keys let go: a key held as the menu closed stayed held in it).
    ImGui::SetWindowFocus(nullptr);  // (no window focused: the field being typed in is let go)
    io.ClearInputKeys();
    io.ClearInputMouse();
    if (auto* window = static_cast<SDL_Window*>(display_.sdl_window()); window && SDL_TextInputActive(window)) SDL_StopTextInput(window);
    wait_release_ = false;
    request_pause(false);
}

// An input presses one control: a key or the mouse one in all (the keyboard
// is everybody's), a pad's input one of its player's. The reset button's pad
// inputs are any controller's, so they leave every player's controls.
void Menu::bind(const Binding& b) {
    note_.clear();
    if (capture_ >= kCaptureCabinet) {  // F-Zero AX's buttons on a wheel, a table of their own
        for (auto& list : s_.wheel.buttons) std::erase(list, b);
        // (Left on the console's reset as well, it would reset the game at a press.)
        if (std::erase(s_.reset, b)) note_ = filled("{0} moved here from {1}.", {input_label(b), "Reset (console button)"});
        if (std::erase(s_.mute, b)) note_ = filled("{0} moved here from {1}.", {input_label(b), "Sound off and on"});
        s_.wheel.buttons[capture_ - kCaptureCabinet].push_back(b);
        controls_changed_ = true;
        capture_ = -1;
        wait_release_ = true;
        return;
    }
    const bool reset = capture_ == kCaptureReset || capture_ == kCaptureLevel || capture_ == kCaptureMute;  // everybody's
    for (unsigned p = 0; p < kPlayers; ++p) {
        if (b.kind == Binding::kPad && p != player_ && !reset) continue;
        for (unsigned c = 0; c < kControlCount; ++c) {
            auto& list = s_.players[p].controls[c];
            const auto it = std::find(list.begin(), list.end(), b);
            if (it == list.end()) continue;
            if (p != player_ || int(c) != capture_) {
                note_ = p == player_ ? filled("{0} moved here from {1}.", {input_label(b), control_label(Control(c))})
                                     : filled("{0} moved here from {1} (player {2}).", {input_label(b), control_label(Control(c)), std::to_string(p + 1)});
            }
            list.erase(it);
        }
    }
    for (size_t i = 0; i < kWheelButtonNames.size(); ++i)
        if (std::erase(s_.wheel.buttons[i], b)) note_ = filled("{0} moved here from {1}.", {input_label(b), kCabinetLabels[i]});
    if (const auto it = std::find(s_.reset.begin(), s_.reset.end(), b); it != s_.reset.end()) {
        if (capture_ != kCaptureReset) note_ = filled("{0} moved here from {1}.", {input_label(b), "Reset (console button)"});
        s_.reset.erase(it);
    }
    if (const auto it = std::find(s_.motion_set_level.begin(), s_.motion_set_level.end(), b); it != s_.motion_set_level.end()) {
        if (capture_ != kCaptureLevel) note_ = filled("{0} moved here from {1}.", {input_label(b), "Set level"});
        s_.motion_set_level.erase(it);
    }
    if (std::erase(s_.mute, b) && capture_ != kCaptureMute) note_ = filled("{0} moved here from {1}.", {input_label(b), "Sound off and on"});
    (capture_ == kCaptureLevel ? s_.motion_set_level : capture_ == kCaptureMute ? s_.mute : reset ? s_.reset : s_.players[player_].controls[capture_]).push_back(b);
    controls_changed_ = true;
    capture_ = -1;
    wait_release_ = true;
}

void Menu::tick() {
    if (!ok_) return;
    restart_when_saved();
    if (opening_ && !restart_by_ && game_parked()) {
        opening_ = false, open_ = true, hint_until_ = 0;
        focus_next_ = true;
        active_ms_ = SDL_GetTicks();
        ImGui::GetIO().ClearInputKeys();
    }
    run_script();
#if defined(QILIN_ANDROID)
    take_picked_file();
#endif
    say_pictures();
    for (const std::string& note : host::file_writes().take_notes()) {  // (settings that couldn't be written)
        if (note.starts_with(kSettingsNotSaved))
            notify(filled("The settings couldn't be saved to {0}: they last until the game closes. Change one again to retry.", {note.substr(sizeof kSettingsNotSaved - 1)}));
        else
            notify(note);
    }
    ImGuiIO& io = ImGui::GetIO();
    if (open_ && capture_ >= 0) capture_wheel();
    if (open_ && capture_ >= 0) {
        // A pad's button, stick or trigger, or a click, pressed since it began sets the control.
        const uint32_t held = display_.buttons_for_menu();
        const uint32_t fresh = capture_ >= kCaptureAxis ? 0 : held & ~capture_held_;
        capture_held_ &= held;  // let go, a button counts again
        if (fresh) {
            const uint32_t bit = lowest_bit(fresh);
            bind(bit == host::kPadClick ? Binding{Binding::kMouse, 0, {}} : Binding{Binding::kPad, bit, {}});
        } else if (SDL_GetTicks() >= capture_until_) {
            capture_ = -1, wait_release_ = true;
            note_ = "Nothing was pressed: unchanged.";
        }
    }
    // The mouse and the pad's navigation come back once the press that set a control is let go.
    if (wait_release_ && display_.buttons_for_menu() == 0) {
        io.ConfigFlags = (io.ConfigFlags | ImGuiConfigFlags_NavEnableGamepad) & ~ImGuiConfigFlags_NoMouse;
        wait_release_ = false;
    }
    if (testing_) io.ConfigFlags &= ~ImGuiConfigFlags_NavEnableGamepad;
    // A paused or stalled game may stop before all requested frames arrive.
    if (frames_wanted_ && (open_ || SDL_GetTicks() - capture_last_frame_ms_ >= 1000)) {
        capture_stuck_ = !open_;
        if (capture_stuck_) qilin::rt::log("F9: no new frame for a second: finishing the capture");
        if (!report_ || report_->asked == 0) take_capture_frame();
        finish_capture();
        capture_stuck_ = false;
    }
    built_ = false;
    if (open_) {
        // Untouched for a while the menu is built again four times a second only (a controller plugged
        // in, a note's end); its last drawing stays. Drawn at the display's rate all the time it was open,
        // it kept a phone or handheld as busy as the game does.
        const uint64_t now = SDL_GetTicks();
        const bool busy = !sdl_backend_ || capture_ >= 0 || wait_release_ || testing_ || quit_ || close_asked_ || frames_wanted_ || focus_next_ || !drawn_ ||
                          display_.buttons_for_menu() != 0 || SDL_GetMouseState(nullptr, nullptr) != 0;
        if (busy) active_ms_ = now;
        if (now - active_ms_ > kRestAfterMs && now - built_ms_ < kRestingMs) return;
        built_ = true, built_ms_ = now;
        new_frame();
        test_shown_ = false;
        if (!peek_) draw_menu();
        // (Its page left, or the test closed: the pads are the menu's again once let go, and it is closed the next time.)
        if (std::exchange(testing_, test_shown_) && !testing_) wait_release_ = test_close_ = true, test_b_since_ = 0;
        ImGui::Render();
        drawn_ = true;
        // Shown at once, under the menu; with Unlimited in effect, without vsync as the main loop
        // presents it (with the setting's own the swapchain was made again as the menu opened and
        // again as it closed: a hitch each time).
        host::Picture picture = picture_of(s_);
        if (interp::unlimited() && s_.frame_rate == FrameRate::unlimited) picture.vsync = false;
        display_.set_picture(picture);
        if (close_asked_ || quit_) {
            close_asked_ = false;
            if (quit_) save();
            else close();
        }
        return;
    }
    const bool hint = SDL_GetTicks() < hint_until_ || banner_.any(SDL_GetTicks());
    if ((hint || starting_ || s_.performance_overlay) && sdl_backend_) {  // (a scripted menu draws only itself)
        if (!overlay_due(hint)) return;  // (the last drawing is shown again)
        new_frame();
        if (starting_) draw_starting();
        if (hint) draw_hint();
        if (s_.performance_overlay) draw_frame_times();
        ImGui::Render();
        drawn_ = true;
        return;
    }
    drawn_ = false;
}

// Whether what lies over the running game is built anew: its lines change once a second and its graph is
// read by eye, so not for each picture (with the slowest frames of twenty seconds sorted out each time).
// At once when it comes, changes, or the window does.
bool Menu::overlay_due(bool hint) {
    const uint64_t now = SDL_GetTicks();
    const unsigned what = (hint ? 1u : 0u) | (starting_ ? 2u : 0u) | (s_.performance_overlay ? 4u : 0u);
    int w = 0, h = 0;
    if (auto* window = static_cast<SDL_Window*>(display_.sdl_window())) SDL_GetWindowSizeInPixels(window, &w, &h);
    if (drawn_ && what == built_what_ && w == built_w_ && h == built_h_ && now - built_ms_ < kReadoutMs) return false;
    built_ms_ = now, built_what_ = what, built_w_ = w, built_h_ = h;
    return true;
}

bool Menu::frame_times_shown() const { return s_.performance_overlay; }

void Menu::finish_pending_capture() {
    if (!ok_ || !frames_wanted_) return;
    if (!report_ || report_->asked == 0) take_capture_frame();
    finish_capture();
}

void Menu::frame_shown() {
    if (!ok_ || !frames_wanted_) return;
    capture_last_frame_ms_ = SDL_GetTicks();
    take_capture_frame();
    if (--frames_wanted_ == 0) finish_capture();
}

void Menu::start_capture() {
    if (frames_wanted_ || !may_save_picture()) return;
    frames_wanted_ = kCaptureFrames, report_ = std::make_shared<Report>();
    capture_last_frame_ms_ = SDL_GetTicks();
}

void Menu::take_capture_frame() {
    // A large window's pictures (8K: 130 MB each as RGBA, then the PNG) can be more than the memory
    // left: the capture goes on without that one and says so, rather than the allocation's
    // exception ending the game (it was thrown out of the main loop).
    if (!report_) report_ = std::make_shared<Report>();
    ++report_->asked;
    const auto lost = [](Report& to) {
        if (to.lost++ == 0) qilin::rt::log("F9: not enough memory for a picture of the capture: it goes on without");
    };
    try {
        uint32_t w = 0, h = 0;
        auto rgba = std::make_shared<std::vector<uint8_t>>(display_.capture(w, h));
        shot_writer_.post([report = report_, rgba, w, h, lost] {
            try {
                auto png = host::png_rgb(*rgba, w, h);
                if (!png.empty()) report->frames.push_back(std::move(png));
            } catch (const std::bad_alloc&) {
                lost(*report);
            }
        });
    } catch (const std::bad_alloc&) {
        lost(*report_);
    }
}

// captures/capture-<date>-<time>.tar in the data folder: the pictures, the
// log so far, the settings, and what the program knows of the machine. Written by the pictures'
// thread, after the last of them is encoded.
void Menu::finish_capture() {
    frames_wanted_ = 0;
    qilin::rt::flush_log();
    std::fflush(nullptr);  // the log, as far as it has got
    char stamp[32] = "unknown";
    const std::time_t now = std::time(nullptr);
    if (const std::tm* local = std::localtime(&now)) std::strftime(stamp, sizeof stamp, "%Y%m%d-%H%M%S", local);
    std::string info = std::string("AV-Flipper QilinRecomp ") + AVF_VERSION + " (" + qilin::rt::platform() + "): " + game().title + "\n";
    info += "graphics device: " + display_.device_name() + "\n";
    info += "render resolution: " + std::to_string(running_scale_) + "x\n";
    char line[160];
    std::snprintf(line, sizeof line, "display refresh: %.3f Hz\n", g_display_hz.load(std::memory_order_relaxed));
    info += line;
    const host::FrameTimes::Summary ft = display_.frame_times().summary();
    std::snprintf(line, sizeof line, "frame times: %.1f fps (%.2f ms), 1%% low %.1f, 0.1%% low %.1f, worst %.1f ms over %u frames\n", ft.fps,
                  ft.average_ms, ft.low1_fps, ft.low01_fps, ft.worst_ms, unsigned(ft.frames));
    info += line;
    for (const std::string& detail : frame_details_) info += detail + "\n";
    info += "game frames so far: " + std::to_string(frame_count()) + "\n";
    const char* state = open_            ? " (the settings menu was open: the paused picture)\n"
                        : capture_stuck_ ? " (the game stopped drawing before capture completed)\n"
                                         : "\n";
    ++pictures_writing_;
    shot_writer_.post([this, report = std::exchange(report_, nullptr), info = std::move(info), state, base = std::string("capture-") + stamp,
                       settings = settings_text(s_), dir = picture_folder("captures"), folder = folder_] {
        std::string said;
        std::filesystem::path written;
        try {
            std::error_code ec;
            std::filesystem::create_directories(dir, ec);
            // A second capture within the same second gets a name of its own instead of replacing the first.
            std::string name = base;
            for (int n = 2; n < 100 && std::filesystem::exists(dir / (name + ".tar"), ec); ++n) name = base + "-" + std::to_string(n);
            const std::filesystem::path file = dir / (name + ".tar");
            host::TarWriter tar(file);
            for (size_t i = 0; i < report->frames.size(); ++i)
                tar.add(name + "/frame_" + std::to_string(i + 1) + ".png", report->frames[i].data(), report->frames[i].size());
            tar.add_text(name + "/" + settings_name(), settings);
            const std::string log = std::string(game().exe) + ".log";
            tar.add_text_file(name + "/" + log, folder / log);  // (a run with AVF_SAVE_DIR elsewhere has none here: left out)
            std::string text = info + "frames captured: " + std::to_string(report->frames.size()) + state;
            if (report->lost) text += "pictures left out for lack of memory: " + std::to_string(report->lost) + "\n";
            tar.add_text(name + "/info.txt", text);
            if (tar.close()) said = filled("Captured for a report: {0}", {qilin::utf8_path(file)}), written = file;
            else said = filled("The capture couldn't be written to {0}", {qilin::utf8_path(file)});
        } catch (const std::exception& e) {  // (out of memory, above all: no reason to end the game)
            said = filled("The capture couldn't be saved: {0}", {e.what()});
        }
        picture_done(std::move(said), std::move(written));
    });
}

// What the pictures' thread has to say of one (and where it is), for the main loop's next pass.
void Menu::picture_done(std::string said, std::filesystem::path written) {
    qilin::rt::log("%s", said.c_str());
    const std::lock_guard lock(shot_lock_);
    shots_done_.push_back({std::move(said), std::move(written)});
}

// F12: the last picture as it is shown (the settings' passes and look; not the menu over it), as a PNG in
// screenshots/ in the data folder, named by the time.
void Menu::take_screenshot() {
    if (!may_save_picture()) return;
    uint32_t w = 0, h = 0;
    std::vector<uint8_t> rgba;
    try {
        rgba = display_.capture(w, h);
    } catch (const std::bad_alloc&) {
        rgba.clear();
    }
    if (rgba.empty() || size_t{w} * h * 4 != rgba.size()) {
        notify(picture_note_ = "No picture to save yet.", kBannerMs);
        return;
    }
    // Opaque whatever the window's format kept in its alpha: a viewer showed a picture with a
    // transparent alpha as a checkerboard.
    for (size_t i = 3; i < rgba.size(); i += 4) rgba[i] = 255;
    char stamp[32] = "unknown";
    const std::time_t now = std::time(nullptr);
    if (const std::tm* local = std::localtime(&now)) std::strftime(stamp, sizeof stamp, "%Y%m%d-%H%M%S", local);
    ++pictures_writing_;
    shot_writer_.post([this, w, h, rgba = std::move(rgba), dir = picture_folder("screenshots"), base = std::string("avf-") + stamp] {
        std::string said = "The screenshot couldn't be saved: too many in this second.", error;
        std::filesystem::path written;
        try {
            std::error_code ec;
            std::filesystem::create_directories(dir, ec);
            for (int n = 1; n < 100; ++n) {
                const std::filesystem::path file = dir / ((n == 1 ? base : base + "-" + std::to_string(n)) + ".png");
                const host::NewPng made = host::save_new_png(file, w, h, rgba.data(), error);
                if (made == host::NewPng::kept) continue;  // (one this second already: the next name)
                said = made == host::NewPng::written ? filled("Screenshot: {0}", {qilin::utf8_path(file)})
                                                     : filled("The screenshot couldn't be saved to {0}: {1}", {qilin::utf8_path(file), error});
                if (made == host::NewPng::written) written = file;
                break;
            }
        } catch (const std::exception& e) {  // (out of memory, above all: no reason to end the game)
            said = filled("The screenshot couldn't be saved: {0}", {e.what()});
        }
        picture_done(std::move(said), std::move(written));
    });
}

void Menu::say_pictures() {
    std::vector<PictureDone> done;
    {
        const std::lock_guard lock(shot_lock_);
        done.swap(shots_done_);
    }
    for (PictureDone& d : done) {
        if (pictures_writing_) --pictures_writing_;
        picture_note_ = std::move(d.said);
#if defined(QILIN_ANDROID)
        if (!d.file.empty()) {  // (written in the app's own folder, which no other app sees)
            picture_note_ = "Choose where to save it.";
            to_share_.push_back(std::move(d.file));
            continue;
        }
#endif
        banner_.say(picture_note_, SDL_GetTicks(), kBannerMs);
    }
#if defined(QILIN_ANDROID)
    share_next_picture();
#endif
}

// The game's picture (never the menu's) and a report for a bug, by buttons: a phone and a controller
// have no F12 or F9.
void Menu::pictures_section() {
    ImGui::SeparatorText("Pictures of the game");
    const bool busy = pictures_writing_ > 0 || frames_wanted_ > 0;
    ImGui::BeginDisabled(busy);
    if (button("Save a screenshot")) take_screenshot();
    beside("Save a bug report", button_width());
    if (button("Save a bug report")) start_capture();
    ImGui::EndDisabled();
    if (busy) picture_note_ = "Saving...";
    if (!picture_note_.empty()) ImGui::TextWrapped("%s", picture_note_.c_str());
    ImGui::TextDisabled("The paused picture, without this menu. A bug report holds the picture, the settings and the log: send it with what went wrong.");
#if !defined(QILIN_IOS) && !defined(QILIN_ANDROID)
    ImGui::TextDisabled("While playing, F12 saves a screenshot, and F9 a report with the next four pictures.");
#endif
}

// F3: how evenly frames reach the screen, top left. The lows are the frame
// rates of the slowest 1% and 0.1% of frames over the last 20 s.
void Menu::draw_frame_times() {
    const host::FrameTimes& t = display_.frame_times();
    const host::FrameTimes::Summary s = t.summary();
    ImVec2 at, size;
    usable_area(static_cast<SDL_Window*>(display_.sdl_window()), at, size);
    ImGui::SetNextWindowPos(ImVec2(at.x + 8.0f, at.y + 8.0f), ImGuiCond_Always);
    ImGui::SetNextWindowBgAlpha(0.55f);
    ImGui::Begin("##frame times", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoInputs |
                     ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoSavedSettings);
    if (s.frames == 0) {
        ImGui::TextUnformatted("frame times: waiting for frames");
    } else {
        ImGui::Text("%.1f fps  %.2f ms", s.fps, s.average_ms);
        ImGui::Text("1%% low %.1f  0.1%% low %.1f", s.low1_fps, s.low01_fps);
        ImGui::Text("worst %.1f ms", s.worst_ms);
        // The game draws 59.94 frames a second, as on the console; a faster
        // display shows each one more than once, with less wait before it's seen.
        const double hz = avf::g_display_hz.load(std::memory_order_relaxed);
        if (hz > 0) {
            const host::RetraceRate r = host::retrace_rate(uint32_t(std::lround(hz * 1000.0)), 1000, s_.vsync, s_.variable_refresh, at_50());
            // (With pictures between frames the refreshes between show those, not the frame again.)
            const bool between = interp::between_frames() && (interp::unlimited() || interp::custom() || faster_than_game(hz));
            if (between) ImGui::Text("display %.0f Hz: pictures between the game's frames", hz);
            else if (r.locked && r.every >= 2) ImGui::Text("display %.0f Hz: each frame shown %u times", hz, r.every);
            else if (!r.locked && s_.vsync && !s_.variable_refresh)
                ImGui::Text(at_50() ? "display %.1f Hz: not a multiple of 50 (uneven)" : "display %.1f Hz: not a multiple of 59.94 (uneven)", hz);
            else ImGui::Text("display %.0f Hz", hz);
        }
        const std::vector<float> recent = t.recent(240);
        ImGui::PlotLines("##ft", recent.data(), int(recent.size()), 0, nullptr, 0.0f, 50.0f, ImVec2(240.0f, 48.0f));
    }
    for (const std::string& line : frame_details_) ImGui::TextUnformatted(line.c_str());
    ImGui::End();
}

// Whether a controller's button marked B (or Circle) is held, which ends their test: by its letter, as the
// text names it. kPadB is a place: a Nintendo pad has its A there.
static bool end_button_held() {
    int count = 0;
    SDL_JoystickID* const ids = SDL_GetGamepads(&count);
    bool held = false;
    for (int i = 0; ids && i < count; ++i) {
        SDL_Gamepad* const pad = SDL_GetGamepadFromID(ids[i]);  // (null: one the display hasn't opened)
        if (!pad) continue;
        SDL_GamepadButton end = SDL_GAMEPAD_BUTTON_EAST;
        for (const SDL_GamepadButton b : {SDL_GAMEPAD_BUTTON_SOUTH, SDL_GAMEPAD_BUTTON_EAST, SDL_GAMEPAD_BUTTON_WEST, SDL_GAMEPAD_BUTTON_NORTH}) {
            const SDL_GamepadButtonLabel label = SDL_GetGamepadButtonLabel(pad, b);
            if (label == SDL_GAMEPAD_BUTTON_LABEL_B || label == SDL_GAMEPAD_BUTTON_LABEL_CIRCLE) end = b;
        }
        held = held || SDL_GetGamepadButton(pad, end);
    }
    SDL_free(ids);
    return held;
}

// What each player's controller does now: which of the game's controls it presses, its sticks and battery.
void Menu::live_input() {
    if (std::exchange(test_close_, false)) ImGui::SetNextItemOpen(false);
    if (!ImGui::TreeNode("Test the controllers")) return;
    test_shown_ = true;
    // (Opened with a controller's A, its next press closed it again: every button is only shown here, and B held ends it.)
    if (!display_.focused() || !end_button_held()) test_b_since_ = 0;
    else if (!test_b_since_) test_b_since_ = SDL_GetTicks();
    else if (SDL_GetTicks() - test_b_since_ >= 1000) test_shown_ = false;
    ImGui::TextDisabled("Hold B (Circle) for a second to end the test.");
    for (unsigned p = 0; p < kPlayers; ++p) {
        if (!display_.pad_connected(int(p))) continue;
        host::PadState pad = display_.pad_state(int(p));
        const uint32_t down = display_.pad_buttons_for_menu(int(p));
        int charge = -1;
        SDL_PowerState power = SDL_POWERSTATE_UNKNOWN;
        if (SDL_Gamepad* g = SDL_GetGamepadFromID(pad.id)) power = SDL_GetGamepadPowerInfo(g, &charge);
        ::ImGui::Text("%u: %s", p + 1, display_.player_controller_name(int(p)).c_str());
        if (charge >= 0 && power != SDL_POWERSTATE_NO_BATTERY) {
            ImGui::SameLine();
            ImGui::TextDisabled(power == SDL_POWERSTATE_CHARGING ? "battery %d%%, charging" : "battery %d%%", charge);
        }
        std::string pressed;
        for (unsigned c = 0; c < kControlCount; ++c)
            for (const Binding& b : s_.players[p].controls[c])
                if (b.kind == Binding::kPad && (down & b.pad)) {
                    pressed += std::string(pressed.empty() ? "" : ", ") + text::say(control_label(Control(c)));
                    break;
                }
        ImGui::TextUnformatted(pressed.empty() ? "-" : pressed.c_str());
        // The sticks with their dead zone, the triggers as bars.
        const float r = ImGui::GetFontSize() * 2.0f;
        const ImVec2 at = ImGui::GetCursorScreenPos();
        ImDrawList* list = ImGui::GetWindowDrawList();
        const ImU32 rim = ImGui::GetColorU32(ImGuiCol_TextDisabled), mark = ImGui::GetColorU32(ImGuiCol_CheckMark);
        const float xs[] = {pad.lx, pad.rx}, ys[] = {pad.ly, pad.ry}, ts[] = {pad.lt, pad.rt};
        for (int i = 0; i < 2; ++i) {
            const ImVec2 centre(at.x + r + float(i) * r * 2.5f, at.y + r);
            list->AddCircle(centre, r, rim);
            list->AddCircle(centre, r * float(s_.stick_deadzone) / 100.0f, rim);
            list->AddCircleFilled(ImVec2(centre.x + xs[i] * r, centre.y - ys[i] * r), r * 0.12f, mark);
            const ImVec2 low(at.x + r * 5.2f + float(i) * r * 0.7f, at.y + 2 * r);
            list->AddRectFilled(ImVec2(low.x, low.y - 2 * r * ts[i]), ImVec2(low.x + r * 0.45f, low.y), mark);
            list->AddRect(ImVec2(low.x, at.y), ImVec2(low.x + r * 0.45f, low.y), rim);
        }
        ImGui::Dummy(ImVec2(r * 7.0f, 2 * r));
        ImGui::TextDisabled("A stick resting outside the inner ring drifts: raise the dead zone.");
    }
    ImGui::TreePop();
}

void Menu::draw_hint() {
    ImVec2 at, size;
    usable_area(static_cast<SDL_Window*>(display_.sdl_window()), at, size);
    const float pad = 12.0f;
    ImGui::SetNextWindowPos(ImVec2(at.x + pad, at.y + size.y - pad), ImGuiCond_Always, ImVec2(0, 1));
    ImGui::SetNextWindowBgAlpha(0.6f);
    ImGui::Begin("##hint", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoInputs |
                     ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoSavedSettings);
    ImGui::PushTextWrapPos(size.x - 4 * pad);  // (a long path ran off a narrow screen)
    const char* const note = banner_.note(SDL_GetTicks());
    if (*note) ImGui::TextUnformatted(note);
    if (*banner_.paused()) ImGui::TextUnformatted(banner_.paused());
    else if (!*note) ImGui::TextUnformatted(kHint);
    ImGui::PopTextWrapPos();
    ImGui::End();
}

void Menu::set_starting(bool starting) {
    if (!ok_ || starting == starting_) return;
    starting_ = starting;
    if (starting) starting_since_ = SDL_GetTicks();
    else if (first_start_) hint_until_ = SDL_GetTicks() + kHintMs;  // (the hint's seconds from the first picture: before it, nobody saw them)
}

void Menu::draw_starting() {
    ImVec2 at, size;
    usable_area(static_cast<SDL_Window*>(display_.sdl_window()), at, size);
    ImGui::SetNextWindowPos(ImVec2(at.x + size.x * 0.5f, at.y + size.y * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowBgAlpha(0.6f);
    ImGui::Begin("##starting", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoInputs |
                     ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoSavedSettings);
    const unsigned seconds = static_cast<unsigned>((SDL_GetTicks() - starting_since_) / 1000);
    ImGui::PushTextWrapPos(size.x * 0.9f);
    ImGui::Text("Starting %s... %u s", game().title, seconds);
#if defined(QILIN_IOS) || defined(QILIN_ANDROID)
    if (seconds >= 10) ImGui::TextUnformatted("This takes longer while the device is busy with other work.");
#else
    if (seconds >= 10) ImGui::TextUnformatted("This takes longer while the PC is busy with other work.");
#endif
    ImGui::PopTextWrapPos();
    ImGui::End();
}

void Menu::draw_menu() {
    ImVec2 at, size;
    usable_area(static_cast<SDL_Window*>(display_.sdl_window()), at, size);
    ImGui::SetNextWindowPos(at);
    ImGui::SetNextWindowSize(size);
    ImGui::SetNextWindowBgAlpha(0.88f);
    // (Closing takes the focus from it, and nothing gave it back: from the second opening on a controller
    // or the arrow keys did nothing until the mouse had clicked in it.)
    if (std::exchange(focus_next_, false)) {
        ImGui::SetNextWindowFocus();
        ImGui::SetNavCursorVisible(true);  // (the first press of a controller's A or Enter counts: a hidden highlight takes none)
    }
    ImGui::Begin("Settings", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings);
    // Every line of text wraps at the window's edge: the explanations ran on past it in a window
    // narrower than they are (640 pixels cut most of them), out of sight with no way to scroll.
    ImGui::PushTextWrapPos(0.0f);
    ImGui::Text("%s - settings (the game is paused)", game().title);
    // Close and Quit, top right on every page, as in the other recomps.
    const ImGuiStyle& st = ImGui::GetStyle();
    const float buttons = ImGui::CalcTextSize(kClose).x + ImGui::CalcTextSize("Quit the game").x + 4 * st.FramePadding.x + st.ItemSpacing.x;
    // (Where the title leaves no room for them, on a line of their own: in a narrow window they were
    // drawn over the title, and in a very narrow one off the window's left edge, out of reach.)
    const float right = ImGui::GetContentRegionAvail().x - buttons + ImGui::GetCursorPosX();
    if (right >= ImGui::GetItemRectMax().x - ImGui::GetWindowPos().x + st.ItemSpacing.x) ImGui::SameLine(right);
    if (button(kClose)) close_asked_ = true;  // tick() closes it, once the frame is built
    ImGui::SameLine();
    // Asked first: the button sits beside Close, where a controller's press or a slip of the mouse lands, and
    // quitting loses what the game hasn't saved (as Captain Toad's).
    if (ImGui::Button("Quit the game")) ImGui::OpenPopup("Quit the game?");
    if (ImGui::BeginPopupModal("Quit the game?", nullptr,
                               ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoMove)) {
        ImGui::PushTextWrapPos(std::min(ImGui::GetFontSize() * 32.0f, size.x * 0.85f));
        ImGui::Text("Quit %s? Progress since the game last saved is lost.", game().title);
        ImGui::PopTextWrapPos();
        if (ImGui::Button("Keep playing") || ImGui::IsKeyPressed(ImGuiKey_Escape, false) ||
            ImGui::IsKeyPressed(ImGui::GetIO().ConfigNavSwapGamepadButtons ? ImGuiKey_GamepadFaceDown : ImGuiKey_GamepadFaceRight, false))
            ImGui::CloseCurrentPopup();
        ImGui::SetItemDefaultFocus();  // (the controller's first press keeps playing)
        ImGui::SameLine();
        if (ImGui::Button("Quit")) {
            quit_ = true;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    ImGui::Separator();
    ImGui::PushItemWidth(ImGui::GetContentRegionAvail().x * 0.45f);
    if (ImGui::BeginTabBar("pages")) {
        // (A script's page: selected once, then left to the tab bar.)
        const auto chosen = [&](const char* name) { return page_ == name ? ImGuiTabItemFlags_SetSelected : ImGuiTabItemFlags_None; };
        if (ImGui::BeginTabItem("Controls", nullptr, chosen("Controls"))) {
            controls_page();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Display", nullptr, chosen("Display"))) {
            display_page();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Game", nullptr, chosen("Game"))) {
            game_page();
            ImGui::EndTabItem();
        }
        page_.clear();
        ImGui::EndTabBar();
    }
    ImGui::PopItemWidth();
    if (scroll_ >= 0.0f) {  // (a script's scroll: the page's own, in the menu's window)
        ImGui::SetScrollY(scroll_ * ImGui::GetScrollMaxY());
        scroll_ = -1.0f;
    }
    if (const char* const note = banner_.note(SDL_GetTicks()); *note) ImGui::TextWrapped("%s", note);
    ImGui::PopTextWrapPos();
    ImGui::End();
}

void Menu::begin_capture(int capture) {
    capture_ = capture;
    capture_until_ = SDL_GetTicks() + kCaptureMs;
    capture_held_ = display_.buttons_for_menu();
    capture_axes_ = display_.joystick_axes();
    note_.clear();
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags = (io.ConfigFlags & ~ImGuiConfigFlags_NavEnableGamepad) | ImGuiConfigFlags_NoMouse;
}

// A wheel's button sets whatever is being set, an axis an axis.
void Menu::capture_wheel() {
    if (capture_ >= kCaptureAxis && capture_ < kCaptureCabinet) {
        const bool steering = capture_ == kCaptureAxis;
        WheelAxis moved;
        if (!moved_axis(capture_axes_, display_.joystick_axes(), steering, moved)) return;
        (steering ? s_.wheel.steering : capture_ == kCaptureAxis + 1 ? s_.wheel.accelerator : s_.wheel.brake) = moved;
        capture_ = -1;
        wait_release_ = true;
        note_.clear();
    } else if (const auto press = display_.joystick_press()) {
        bind({Binding::kWheel, press->input, press->device});
    }
}

void Menu::inputs_row(const char* label, std::vector<Binding>& list, int capture, const char* press) {
    ImGui::PushID(label);
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(label);
    ImGui::TableNextColumn();
    if (capture_ == capture) {
        const uint64_t left = capture_until_ > SDL_GetTicks() ? (capture_until_ - SDL_GetTicks() + 999) / 1000 : 0;
        ImGui::TextColored(ImVec4(1.0f, 0.85f, 0.3f, 1.0f), press, unsigned(left));
    } else {
        if (list.empty()) ImGui::TextDisabled("unused");
        for (size_t i = 0; i < list.size(); ++i) {
            const std::string text = input_label(list[i]);
            ImGui::PushID(int(i));
            if (i) beside(text.c_str(), button_width());
            const bool remove = ImGui::SmallButton(text.c_str());
            ImGui::PopID();
            if (!remove) continue;
            list.erase(list.begin() + std::ptrdiff_t(i));
            controls_changed_ = true;
            note_.clear();
            break;
        }
    }
    ImGui::TableNextColumn();
    ImGui::BeginDisabled(capture_ >= 0);
    if (ImGui::SmallButton("Add")) begin_capture(capture);
    ImGui::EndDisabled();
    ImGui::PopID();
}

void Menu::motion_section() {
    ImGui::SeparatorText("Motion control");
    ImGui::Checkbox("Tilt the stage by tilting the controller", &s_.motion);
    display_.set_motion(s_.motion);
    ImGui::TextWrapped("For controllers with motion sensors (DualSense, DualShock 4, Switch controllers and others), and for the phone itself. "
                       "The stick still works, and wins while it is pushed. The game's menus are worked by the stick or the D-pad.");
    if (!s_.motion) return;
    int strength = int(s_.motion_strength);
    if (ImGui::SliderInt("Tilt strength", &strength, 50, 400, "%d%%", ImGuiSliderFlags_AlwaysClamp)) s_.motion_strength = unsigned(strength);
    ImGui::Checkbox("Invert left and right", &s_.motion_invert_x);
    ImGui::Checkbox("Invert forward and back", &s_.motion_invert_y);
    for (unsigned p = 0; p < kPlayers; ++p) {
        if (!display_.has_motion(int(p))) {
            if (p == 0) ImGui::TextDisabled("Player 1: no motion sensors found.");
            continue;
        }
        ImGui::PushID(int(p));
        const auto up = display_.motion_up(int(p));
        ImGui::BeginDisabled(!up);
        if (ImGui::Button("Set level") && up) s_.players[p].motion_level = motion_level(*up);
        ImGui::EndDisabled();
        if (up) {
            GcPad pad{};
            bool stick_wins = false;
            apply_motion(pad, *up, s_.players[p].motion_level, s_, stick_wins);
            explain(filled("Player {0}: the stick would be at {1} across, {2} up",
                           {std::to_string(p + 1), std::to_string(int(pad.stick_x)), std::to_string(int(pad.stick_y))}).c_str());
        } else {
            explain("Waiting for the motion sensors.");
        }
        ImGui::PopID();
    }
    ImGui::TextWrapped("Set level: hold the controller as you like to play, then press it.");
    if (ImGui::BeginTable("motion", 3, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn("Control", ImGuiTableColumnFlags_WidthStretch, 0.28f);
        ImGui::TableSetupColumn("Pressed by", ImGuiTableColumnFlags_WidthStretch, 0.57f);
        ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed, ImGui::CalcTextSize("Add").x + button_width() + 2 * ImGui::GetStyle().CellPadding.x);
        inputs_row("Set level (while playing)", s_.motion_set_level, kCaptureLevel, "Press a key, or a pad's button... (%u s)");
        ImGui::EndTable();
    }
}

void Menu::wheel_section() {
    const bool cabinet = std::string_view(game().exe) == "fzeroax";
    ImGui::SeparatorText("Steering wheel and pedals");
    const auto devices = display_.joysticks();
    if (devices.empty()) ImGui::TextWrapped("None connected. One listed above as a controller is played as a controller.");
    for (const auto& device : devices) ImGui::TextWrapped("%s", device.name.c_str());
    Wheel& w = s_.wheel;
    if (devices.empty() && w.steering.device.empty() && w.accelerator.device.empty() && w.brake.device.empty()) return;
    const WheelState now = read_wheel(w, [&](const std::string& device, unsigned axis, int& value) { return display_.joystick_axis(device, axis, value); });
    if (ImGui::BeginTable("wheel", 3, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn("Axis", ImGuiTableColumnFlags_WidthStretch, 0.28f);
        ImGui::TableSetupColumn("Now", ImGuiTableColumnFlags_WidthStretch, 0.42f);
        ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthStretch, 0.30f);
        const struct {
            const char* name;
            const char* press;
            WheelAxis& axis;
            float at;
        } rows[] = {{"Steering", "Turn the wheel to the right... (%u s)", w.steering, now.steering},
                    {"Accelerator", "Press the accelerator... (%u s)", w.accelerator, now.accelerator},
                    {"Brake", "Press the brake... (%u s)", w.brake, now.brake}};
        for (int i = 0; i < 3; ++i) {
            const auto& row = rows[i];
            ImGui::PushID(i);
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(row.name);
            ImGui::TableNextColumn();
            if (capture_ == kCaptureAxis + i) {
                const uint64_t left = capture_until_ > SDL_GetTicks() ? (capture_until_ - SDL_GetTicks() + 999) / 1000 : 0;
                ImGui::TextColored(ImVec4(1.0f, 0.85f, 0.3f, 1.0f), row.press, unsigned(left));
            } else if (row.axis.device.empty()) {
                ImGui::TextDisabled("unused");
            } else {
                const auto whose = std::find_if(devices.begin(), devices.end(), [&](const auto& d) { return d.key == row.axis.device; });
                const bool there = whose != devices.end();
                if (there && devices.size() > 1) ImGui::TextWrapped("%s", whose->name.c_str());
                if (there) ImGui::Text("Axis %u: %d%%", row.axis.axis + 1, int(row.at * 100.0f));
                else ImGui::TextDisabled("Axis %u (disconnected)", row.axis.axis + 1);
            }
            ImGui::TableNextColumn();
            ImGui::BeginDisabled(capture_ >= 0);
            if (ImGui::SmallButton("Set")) begin_capture(kCaptureAxis + i);
            if (!row.axis.device.empty()) {
                beside("Remove", button_width());
                if (ImGui::SmallButton("Remove")) row.axis = {};
            }
            ImGui::EndDisabled();
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    const auto percent = [](const char* label, unsigned& value, int lo, int hi) {
        int v = int(value);
        if (ImGui::SliderInt(label, &v, lo, hi, "%d%%", ImGuiSliderFlags_AlwaysClamp)) value = unsigned(v);
    };
    percent("Steering range", w.range, 10, 100);
    ImGui::TextWrapped("How much of the wheel's travel is full lock. Less: the machine turns further for the same turn of the wheel.");
    percent("Steering dead zone", w.deadzone, 0, 50);
    if (!cabinet) {
        const auto presses = [](const char* label, Control& value) {
            if (!ImGui::BeginCombo(label, control_label(value))) return;
            for (unsigned c = 0; c < kControlCount; ++c)
                if (ImGui::Selectable(control_label(Control(c)), value == Control(c))) value = Control(c);
            ImGui::EndCombo();
        };
        presses("The accelerator is", w.accelerator_presses);
        presses("The brake is", w.brake_presses);
        ImGui::TextWrapped("The wheel's buttons are assigned below, like any controller's.");
        return;
    }
    if (!w.steering.device.empty()) {
        ImGui::Checkbox("Force feedback", &w.force_feedback);
        if (w.force_feedback) {
            percent("Force strength", w.force_strength, 5, 100);
            ImGui::Checkbox("Reverse the force", &w.force_reverse);
            const bool there = std::any_of(devices.begin(), devices.end(), [&](const auto& d) { return d.key == w.steering.device; });
            if (there && !display_.wheel_takes_force(w.steering.device))
                ImGui::TextWrapped("This wheel takes no force from the game.");
        }
        ImGui::TextWrapped("Force feedback is experimental, and which way it pushes your wheel isn't known. Start weak, with your hands "
                           "clear of the spokes, and use Reverse the force if the wheel is pushed the wrong way.");
    }
    if (ImGui::BeginTable("cabinet", 3, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn("The cabinet's", ImGuiTableColumnFlags_WidthStretch, 0.28f);
        ImGui::TableSetupColumn("The wheel's button", ImGuiTableColumnFlags_WidthStretch, 0.57f);
        ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed, ImGui::CalcTextSize("Add").x + button_width() + 2 * ImGui::GetStyle().CellPadding.x);
        ImGui::TableHeadersRow();
        for (size_t i = 0; i < kWheelButtonNames.size(); ++i) inputs_row(kCabinetLabels[i], w.buttons[i], kCaptureCabinet + int(i), "Press a button on the wheel... (%u s)");
        ImGui::EndTable();
    }
    ImGui::TextWrapped("The keyboard's and the controller's own controls work besides. After assigning a wheel, the game's adjustment of the wheel's "
                       "and pedals' ends can be done again from its test menu.");
}

void Menu::controls_page() {
    ImGui::SeparatorText("Controllers");
    auto devices = display_.controllers();
    // Two of a kind told apart: "Xbox Controller (2)" (both were "Xbox Controller", and which to
    // give a player could only be guessed).
    for (size_t i = 0; i < devices.size(); ++i) {
        size_t same = 0, before = 0;
        for (size_t j = 0; j < devices.size(); ++j)
            if (devices[j].name == devices[i].name) ++same, before += j < i;
        if (same > 1) devices[i].name += " (" + std::to_string(before + 1) + ")";
    }
    if (devices.empty()) ImGui::TextDisabled("%s", kNoControllers);
    for (const auto& device : devices) ImGui::BulletText("%s", device.name.c_str());
#if defined(__linux__) && !defined(__ANDROID__)
    for (const std::string& name : host::refused_pads())
        ImGui::TextWrapped("%s: connected, but this account may not read it. Install the steam-devices package (or its udev rules), then connect it again.",
                           name.c_str());
#endif
    ImGui::Checkbox("Pause when a playing controller is disconnected", &s_.pause_on_disconnect);
    // The four ports: who plays each.
    if (ImGui::BeginTable("ports", 4, ImGuiTableFlags_SizingStretchProp)) {
        // (The words' own width at the sides, whatever the language; the names share the rest.)
        const ImGuiStyle& st = ImGui::GetStyle();
        const float pad = 2 * st.CellPadding.x;
        ImGui::TableSetupColumn("Port", ImGuiTableColumnFlags_WidthFixed, ImGui::CalcTextSize("Player 4").x + pad);
        ImGui::TableSetupColumn("Controller", ImGuiTableColumnFlags_WidthStretch, 0.40f);
        ImGui::TableSetupColumn("Now", ImGuiTableColumnFlags_WidthStretch, 0.33f);
        ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed, tick_width() + ImGui::CalcTextSize("Rumble").x + pad);
        for (unsigned p = 0; p < kPlayers; ++p) {
            Player& pl = s_.players[p];
            ImGui::PushID(int(p));
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::AlignTextToFramePadding();
            ImGui::Text("Player %u", p + 1);
            ImGui::TableNextColumn();
            std::string preview = pl.controller.empty() ? "Automatic" : pl.controller == "none" ? "None" : "Saved controller (disconnected)";
            for (const auto& device : devices)
                if (device.key == pl.controller) preview = device.name;
            ImGui::SetNextItemWidth(-FLT_MIN);
            if (ImGui::BeginCombo("##controller", preview.c_str())) {
                if (ImGui::Selectable("Automatic", pl.controller.empty())) pl.controller.clear();
                if (ImGui::Selectable("None", pl.controller == "none")) pl.controller = "none";
                for (const auto& device : devices) {
                    bool taken = false;  // somebody else's by name
                    for (unsigned o = 0; o < kPlayers; ++o) taken = taken || (o != p && s_.players[o].controller == device.key);
                    ImGui::PushID(int(device.id));
                    ImGui::BeginDisabled(taken);
                    if (ImGui::Selectable(device.name.c_str(), pl.controller == device.key)) pl.controller = device.key;
                    ImGui::EndDisabled();
                    ImGui::PopID();
                }
                ImGui::EndCombo();
            }
            ImGui::TableNextColumn();
            bool keys = false;
            for (unsigned c = 0; c < kControlCount; ++c)
                for (const Binding& b : pl.controls[c]) keys = keys || b.kind == Binding::kKey || b.kind == Binding::kMouse;
            const bool connected = display_.pad_connected(int(p));
            ImGui::AlignTextToFramePadding();
            std::string now_name = display_.player_controller_name(int(p));
            for (const auto& device : devices)
                if (connected && device.key == display_.player_controller_key(int(p))) now_name = device.name;
            if (connected) ImGui::Text(keys ? "%s + keyboard" : "%s", now_name.c_str());
            else ImGui::TextDisabled("%s", keys ? "The keyboard" : "Not connected");
            ImGui::TableNextColumn();
            ImGui::Checkbox("Rumble", &pl.rumble);
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    {
        std::array<std::string, host::kPlayerPlaces> chosen;
        for (unsigned p = 0; p < kPlayers; ++p) chosen[p] = s_.players[p].controller;
        display_.set_player_controllers(chosen);  // "Now" follows the choice at once
    }
    if (ImGui::Button("Reset automatic player order")) display_.reset_player_order();
    ImGui::TextDisabled("Automatic: controllers take the ports in the order each first has a button pressed (%d have), and keep "
                        "them while unplugged. A port with keys is always connected.", display_.joined_pads());
    const auto percent = [](const char* label, unsigned& value, int lo, int hi) {
        int v = int(value);
        if (ImGui::SliderInt(label, &v, lo, hi, "%d%%", ImGuiSliderFlags_AlwaysClamp)) value = unsigned(v);
    };
    percent("Stick dead zone", s_.stick_deadzone, 0, 50);
    percent("Trigger click (L and R)", s_.trigger_threshold, 5, 95);
    percent("Stick press threshold", s_.stick_threshold, 5, 95);
    ImGui::TextDisabled("How far a stick set for a button goes before it presses it.");
    percent("Rumble strength", s_.rumble_strength, 0, 100);
    if (devices.size()) {
        ImGui::BeginDisabled(s_.rumble_strength == 0);
        if (button("Try the rumble")) rumble_until_ = SDL_GetTicks() + 600;
        ImGui::EndDisabled();
        explain("(every connected player whose Rumble is ticked)");
    }
#if defined(QILIN_ANDROID)
    if (host::phone_has_motor()) ImGui::Checkbox("The phone rumbles too (playing by touch)", &s_.phone_rumble);
#endif
    display_.set_input_thresholds(s_.stick_threshold, s_.trigger_threshold);

    if (game().motion_steers && build::hand_described()) motion_section();
    if (std::string_view(game().exe).starts_with("fzero")) wheel_section();

    live_input();
    ImGui::SeparatorText("The GameCube controller's controls");
    for (unsigned p = 0; p < kPlayers; ++p) {
        const std::string name = filled("Player {0}", {std::to_string(p + 1)});
        const char* label = name.c_str();
        if (p) beside(label, tick_width());
        ImGui::BeginDisabled(capture_ >= 0);
        if (ImGui::RadioButton(label, player_ == p)) player_ = p, note_.clear();
        ImGui::EndDisabled();
    }
    ImGuiIO& io = ImGui::GetIO();
    auto& controls = s_.players[player_].controls;
    if (ImGui::BeginTable("bindings", 3, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn("Control", ImGuiTableColumnFlags_WidthStretch, 0.28f);
        ImGui::TableSetupColumn(kRemove, ImGuiTableColumnFlags_WidthStretch, 0.57f);
        ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed, ImGui::CalcTextSize("Add").x + button_width() + 2 * ImGui::GetStyle().CellPadding.x);
        ImGui::TableHeadersRow();
        for (unsigned c = 0; c < kControlCount; ++c) {
            ImGui::PushID(int(c));
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(control_label(Control(c)));
            ImGui::TableNextColumn();
            if (capture_ == int(c)) {
                const uint64_t left = capture_until_ > SDL_GetTicks() ? (capture_until_ - SDL_GetTicks() + 999) / 1000 : 0;
                ImGui::TextColored(ImVec4(1.0f, 0.85f, 0.3f, 1.0f), kPress, unsigned(left));
            } else {
                auto& list = controls[c];
                if (list.empty()) ImGui::TextDisabled("unused");
                for (size_t i = 0; i < list.size(); ++i) {
                    ImGui::PushID(int(i));
                    if (i) beside(input_label(list[i]).c_str(), button_width());
                    if (ImGui::SmallButton(input_label(list[i]).c_str())) {
                        list.erase(list.begin() + std::ptrdiff_t(i));
                        controls_changed_ = true;
                        note_.clear();
                        ImGui::PopID();
                        break;
                    }
                    ImGui::PopID();
                }
            }
            ImGui::TableNextColumn();
            ImGui::BeginDisabled(capture_ >= 0);
            if (ImGui::SmallButton("Add")) {
                capture_ = int(c);
                capture_until_ = SDL_GetTicks() + kCaptureMs;
                capture_held_ = display_.buttons_for_menu();
                note_.clear();
                // The mouse and the pad's navigation are the control's to take until it's set.
                io.ConfigFlags = (io.ConfigFlags & ~ImGuiConfigFlags_NavEnableGamepad) | ImGuiConfigFlags_NoMouse;
            }
            ImGui::EndDisabled();
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    // The console's reset button, everybody's.
    if (ImGui::BeginTable("console", 3, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn("Console", ImGuiTableColumnFlags_WidthStretch, 0.28f);
        ImGui::TableSetupColumn("Pressed by", ImGuiTableColumnFlags_WidthStretch, 0.57f);
        ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed, ImGui::CalcTextSize("Add").x + button_width() + 2 * ImGui::GetStyle().CellPadding.x);
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted("Reset (console button)");
        ImGui::TableNextColumn();
        if (capture_ == kCaptureReset) {
            const uint64_t left = capture_until_ > SDL_GetTicks() ? (capture_until_ - SDL_GetTicks() + 999) / 1000 : 0;
            ImGui::TextColored(ImVec4(1.0f, 0.85f, 0.3f, 1.0f), kPressReset, unsigned(left));
        } else {
            if (s_.reset.empty()) ImGui::TextDisabled("unused");
            for (size_t i = 0; i < s_.reset.size(); ++i) {
                ImGui::PushID(int(i) + 1000);
                if (i) beside(input_label(s_.reset[i]).c_str(), button_width());
                if (ImGui::SmallButton(input_label(s_.reset[i]).c_str())) {
                    s_.reset.erase(s_.reset.begin() + std::ptrdiff_t(i));
                    controls_changed_ = true;
                    note_.clear();
                    ImGui::PopID();
                    break;
                }
                ImGui::PopID();
            }
        }
        ImGui::TableNextColumn();
        ImGui::BeginDisabled(capture_ >= 0);
        if (ImGui::SmallButton("Add##reset")) {
            capture_ = kCaptureReset;
            capture_until_ = SDL_GetTicks() + kCaptureMs;
            capture_held_ = display_.buttons_for_menu();
            note_.clear();
            io.ConfigFlags = (io.ConfigFlags & ~ImGuiConfigFlags_NavEnableGamepad) | ImGuiConfigFlags_NoMouse;
        }
        ImGui::EndDisabled();
        inputs_row("Sound off and on", s_.mute, kCaptureMute, kPressReset);
        ImGui::EndTable();
    }
    if (!note_.empty()) ImGui::TextUnformatted(note_.c_str());
    if (asked("Back to the defaults", "Controls back to the defaults?", "Every control of this player goes back to its default. What you set yourself is lost.", "Reset")) {
        // (Keys the first player's defaults name leave whoever had them: a key presses one control.)
        default_controls(s_, player_);
        // The reset button too: a default (Return is Start) left on it as well would reset the game at a press.
        for (auto* shared : {&s_.reset, &s_.motion_set_level, &s_.mute})
            std::erase_if(*shared, [&](const Binding& b) {
                for (unsigned k = 0; k < kControlCount; ++k)
                    if (std::find(controls[k].begin(), controls[k].end(), b) != controls[k].end()) return true;
                return false;
            });
        for (unsigned p = 0; p < kPlayers; ++p)
            for (unsigned c = 0; p != player_ && c < kControlCount; ++c)
                std::erase_if(s_.players[p].controls[c], [&](const Binding& b) {
                    if (b.kind == Binding::kPad) return false;
                    for (unsigned k = 0; k < kControlCount; ++k)
                        if (std::find(controls[k].begin(), controls[k].end(), b) != controls[k].end()) return true;
                    return false;
                });
        controls_changed_ = true;
        note_.clear();
    }
    ImGui::TextWrapped("Pad inputs are the player's own controller's, by an Xbox pad's names; by default its buttons are the GameCube's by "
                       "position (pad X is B, pad B is X); a Switch controller's lettered buttons are the GameCube's of the same letter. "
                       "A shoulder button is Z and the triggers are L and R. Back paddles, Share and a touchpad can be added too. A stick or trigger on the "
                       "sticks, L or R is analogue; a key or button there presses all the way. A key presses one control.");
    ImGui::TextWrapped("Reset is the console's button: held while pressed, and the game's own reset follows (back to its start; anything "
                       "not yet saved is lost). Unused by default for that reason.");
#if defined(QILIN_ANDROID)
    ImGui::TextDisabled("The Settings button or Back (controller: Back + Start): this menu.");
#elif defined(QILIN_IOS)
    ImGui::TextDisabled("Controller: Back + Start (keyboard: F1 or Esc): this menu. On a keyboard, F12: a screenshot.");
#else
    ImGui::TextDisabled("F1 or Esc (controller: Back + Start): this menu. F3: frame times. F9: capture frames for a report. F11 or Alt+Enter: full screen. F12: a screenshot.");
#endif
}

void Menu::display_page() {
    bool original = bool(s_.enhanced_display);
    if (ImGui::Checkbox("Original", &original)) set_original_display(s_, original);
    if (original) {
        ImGui::TextWrapped("Resume the game to compare. Untick Original to use your display settings.");
        return;
    }
    // Several settings at once, for who doesn't want to try each.
    if (button("For a slow device")) preset_picture(s_, true);
    beside("For a fast graphics card", button_width());
    if (button("For a fast graphics card")) preset_picture(s_, false);
    beside("Balanced", button_width());
    if (button("Balanced")) balanced_picture(s_);
    beside("Least delay", button_width());
    if (button("Least delay")) least_delay(s_);
    ImGui::TextDisabled("Slow: the console's resolution and frame rate, no smoothing. Fast: the window's resolution, 4x MSAA, 16x texture filtering and the display's frame rate.");
    ImGui::TextDisabled("Balanced: 2x the console's resolution, 2x MSAA, 4x texture filtering.");
    ImGui::TextDisabled("Least delay: no vsync (the picture may tear), and pictures between frames don't wait for the next frame.");
    if (asked("Picture back to the defaults", "Picture back to the defaults?",
              "Every picture setting on this page goes back to its default. The window, the display and the graphics device stay as they are.", "Reset"))
        default_picture(s_);
#if !defined(QILIN_IOS) && !defined(QILIN_ANDROID)  // iPadOS and Android: the whole screen, always
    ImGui::SeparatorText("Window");
    bool full = qilin::host::steam_game_mode() ? s_.fullscreen : display_.fullscreen();
    if (ImGui::Checkbox("Full screen (F11 or Alt+Enter)", &full)) {
        if (!qilin::host::steam_game_mode()) display_.set_fullscreen(full);  // (there for the desktop only: a window would be blurred)
        s_.fullscreen = full;
    }
    {
        const std::string current = s_.monitor.empty() ? "The main display" : s_.monitor;
        if (ImGui::BeginCombo("Display", current.c_str())) {
            if (ImGui::Selectable("The main display", s_.monitor.empty())) {
                s_.monitor.clear();
                display_.move_to("");
            }
            const std::vector<std::string> names = display_.monitors();
            for (size_t i = 0; i < names.size(); ++i) {
                ImGui::PushID(int(i));
                if (ImGui::Selectable(names[i].c_str(), names[i] == s_.monitor)) {
                    s_.monitor = names[i];
                    display_.move_to(names[i]);
                }
                ImGui::PopID();
            }
            ImGui::EndCombo();
        }
    }
    ImGui::Checkbox("Pause when another window has the focus", &s_.pause_unfocused);
    ImGui::Checkbox("Pause when the computer has slept", &s_.pause_asleep);
#elif defined(QILIN_ANDROID)  // (iPadOS holds an app out of the front by itself)
    ImGui::Checkbox("Pause when another app is in front", &s_.pause_unfocused);  // (split screen, the notifications, a call's screen)
#endif

    ImGui::SeparatorText("Picture");
    char label[96];
    {
        // The picture's shape: the game's cameras would widen to it (enhance.hpp).
        struct Shape {
            unsigned w, h;
            const char* name;
        };
        static constexpr Shape kShapes[] = {
            {0, 0, "Auto (the screen's shape)"}, {4, 3, "4:3 (the original)"}, {16, 10, "16:10"},
            {16, 9, "16:9"}, {64, 27, "21:9 ultrawide"}, {32, 9, "32:9 super ultrawide"},
        };
        const bool can = enhance::aspect_supported();
        std::string current = std::to_string(s_.aspect_w) + ":" + std::to_string(s_.aspect_h);
        for (const Shape& k : kShapes)
            if (k.w == s_.aspect_w && k.h == s_.aspect_h) current = k.name;
        ImGui::BeginDisabled(!can);
        if (ImGui::BeginCombo("Aspect ratio", current.c_str())) {
            for (const Shape& k : kShapes)
                if (ImGui::Selectable(k.name, k.w == s_.aspect_w && k.h == s_.aspect_h)) s_.aspect_w = k.w, s_.aspect_h = k.h;
            ImGui::EndCombo();
        }
        static constexpr const char* kHud[] = {"At the screen's edges", "In the middle 4:3 (as on a 4:3 TV)", "Stretched (as the game draws it)"};
        int hud = int(s_.hud);
        if (ImGui::Combo("HUD (wider than 4:3)", &hud, kHud, 3)) s_.hud = Hud(hud);
        ImGui::EndDisabled();
#if defined(QILIN_ANDROID)
        if (can) ImGui::TextDisabled("(wider: more at the sides)");  // (no other app sees the settings file)
#else
        if (can) ImGui::TextDisabled("(wider: more at the sides; any width:height in %s)", settings_name().c_str());
#endif
        else ImGui::TextDisabled("%s", kNeedsAspect);
        // The HUD moved in from the screen's edges (hud.hpp's insets), as in the other Qilin recomps.
        static constexpr const char* kPlacement[] = {"Original", "Custom"};
        int placement = int(s_.hud_placement);
        if (ImGui::Combo("HUD placement", &placement, kPlacement, 2)) s_.hud_placement = HudPlacement(placement);
        if (s_.hud_placement == HudPlacement::custom) {
            int x = int(s_.hud_inset_x), y = int(s_.hud_inset_y);
            if (ImGui::SliderInt("Horizontal inset", &x, 0, int(kHudInsetMost), "%d%%", ImGuiSliderFlags_AlwaysClamp)) s_.hud_inset_x = unsigned(x);
            if (ImGui::SliderInt("Vertical inset", &y, 0, int(kHudInsetMost), "%d%%", ImGuiSliderFlags_AlwaysClamp)) s_.hud_inset_y = unsigned(y);
        }
        if (ImGui::Button("Reset to original")) s_.hud_placement = HudPlacement::original, s_.hud_inset_x = s_.hud_inset_y = 0;
        ImGui::TextDisabled("Parts at the sides move in by the horizontal inset, and those also at the top or bottom by the vertical one; "
                            "the middle stays. In play only: menus and movies keep the game's own layout.");
    }
    {
        // The render resolution, with the size it gives.
        const auto name = [&](unsigned k) {
            if (k == 0) std::snprintf(label, sizeof label, kAutoScale, running_scale_);
            else std::snprintf(label, sizeof label, k == 1 ? "%ux, %ux%u (the original)" : "%ux, %ux%u", k, 640 * k, 480 * k);
            return label;
        };
        const std::string current = name(std::min(s_.scale, 8u));
        if (ImGui::BeginCombo("Render resolution", current.c_str())) {
            for (unsigned k = 0; k <= 8; ++k)
                if (ImGui::Selectable(name(k), s_.scale == k)) s_.scale = k;
            ImGui::EndCombo();
        }
        ImGui::TextDisabled("%s", s_.scale == 0 ? kAutoScaleSays
                                          : "The GPU's work grows with the square: 4x is 16 times the pixels of 1x.");
    }
    int mode = int(s_.scaling);
    ImGui::RadioButton("Whole multiples (sharpest)", &mode, int(host::Scaling::integer));
    beside("Fit (keeps its shape)", tick_width());
    ImGui::RadioButton("Fit (keeps its shape)", &mode, int(host::Scaling::fit));
    beside(kFill, tick_width());
    ImGui::RadioButton(kFill, &mode, int(host::Scaling::stretch));
    s_.scaling = host::Scaling(mode);
    ImGui::Checkbox("SMAA anti-aliasing", &s_.smaa);
    explain("(smooths jagged edges; with a higher render resolution, smoother still)");
    ImGui::BeginDisabled(!display_.fsr_available());
    ImGui::Checkbox("AMD FSR 1 upscaling", &s_.fsr);
    ImGui::EndDisabled();
    explain(!display_.fsr_available()                    ? "(this graphics device has no compute shaders)"
                        : s_.scaling == host::Scaling::integer ? "(not at whole multiples)"
                                                               : "(where the picture is shown larger than it's drawn)");
    // (FSR 3's sharpening is this one too: with FSR 3 on and FSR 1 off it couldn't be set here.)
    if (s_.fsr || s_.fsr3 != Fsr3::off) {
        int sharp = int(s_.sharpness);
        if (ImGui::SliderInt("FSR sharpness", &sharp, 0, 100, "%d%%", ImGuiSliderFlags_AlwaysClamp)) s_.sharpness = unsigned(sharp);
    }
    int look = int(s_.look);
    ImGui::RadioButton("Plain", &look, int(host::Look::plain));
    beside("CRT television", tick_width());
    ImGui::RadioButton("CRT television", &look, int(host::Look::crt));
    s_.look = host::Look(look);
    if (s_.look == host::Look::crt) {
        int scan = int(s_.scanlines), mask = int(s_.mask);
        if (ImGui::SliderInt("Scanlines", &scan, 0, 100, "%d%%", ImGuiSliderFlags_AlwaysClamp)) s_.scanlines = unsigned(scan);
        if (ImGui::SliderInt("Phosphor stripes", &mask, 0, 100, "%d%%", ImGuiSliderFlags_AlwaysClamp)) s_.mask = unsigned(mask);
        ImGui::TextDisabled("The raster is the console's own lines: it shows best at Whole multiples, or drawn large.");
    } else {
        ImGui::Checkbox("Smooth (bilinear; off: sharp pixels)", &s_.smooth);
    }
    if (ImGui::TreeNode("Colours")) {
        const auto percent = [](const char* name, unsigned& value, int least, int most) {
            int v = int(value);
            if (ImGui::SliderInt(name, &v, least, most, "%d%%", ImGuiSliderFlags_AlwaysClamp)) value = unsigned(v);
        };
        percent("Brightness", s_.brightness, 50, 150);
        percent("Contrast", s_.contrast, 50, 150);
        percent("Gamma (higher: lighter shadows)", s_.gamma, 50, 200);
        percent("Saturation", s_.saturation, 0, 200);
        static constexpr const char* kAids[] = {"Off", "Weak red (protan)", "Weak green (deutan)", "Weak blue (tritan)"};
        int aid = int(std::min(s_.colour_aid, 3u));
        if (ImGui::Combo("Colour blindness aid", &aid, kAids, 4)) s_.colour_aid = unsigned(aid);
        if (s_.colour_aid) percent("The aid's strength", s_.colour_aid_strength, 0, 100);
        if (ImGui::Button("The game's own colours")) {
            s_.brightness = s_.contrast = s_.gamma = s_.saturation = s_.colour_aid_strength = 100;
            s_.colour_aid = 0;
        }
        ImGui::TextDisabled("The aid moves what an eye misses of a colour into the colours it tells apart.");
        ImGui::TreePop();
    }
    if (ImGui::Checkbox("Vsync (off: the lowest latency, may tear)", &s_.vsync) && display_.fullscreen()) {
        display_.set_picture(picture_of(s_));
        display_.set_fullscreen(true);  // (which mode full screen takes depends on it)
    }
    // (Unlimited presents without waiting for the display whatever the box says: said, as ticking it
    // changed nothing to be seen.)
    if (s_.vsync && s_.frame_rate == FrameRate::unlimited && enhance::frame_rate_supported()) {
        explain("(off while the frame rate is Unlimited)");
    }
    {
        // (A European disc's 50 Hz: 60 is then a rate with pictures between, as main.cpp has it.)
        const char* const kRates[] = {at_50() ? "50 (original)" : "60 (original)", "60", "The display's refresh rate", "Unlimited", "A number of my own"};
        const bool can = enhance::frame_rate_supported();
        int rate = int(s_.frame_rate);
        ImGui::BeginDisabled(!can);
        if (ImGui::Combo("Frame rate", &rate, kRates, 5)) s_.frame_rate = FrameRate(rate);
        if (g_saves_power.load(std::memory_order_relaxed)) ImGui::TextDisabled("(60 at most while this device is hot or saves its battery)");
        if (s_.frame_rate == FrameRate::custom) {
            int hz = int(std::clamp(s_.frame_rate_hz, kFrameRateLeast, kFrameRateMost));
            if (ImGui::SliderInt("Pictures a second", &hz, int(kFrameRateLeast), int(kFrameRateMost), "%d", ImGuiSliderFlags_AlwaysClamp | ImGuiSliderFlags_Logarithmic))
                s_.frame_rate_hz = unsigned(hz);
            // Left at 60, it's the file's "60" (each frame as it comes), as it would read back at the next start
            if (ImGui::IsItemDeactivatedAfterEdit() && s_.frame_rate_hz == 60) s_.frame_rate = FrameRate::sixty;
#if defined(QILIN_IOS) || defined(QILIN_ANDROID)
            ImGui::TextDisabled("(with vsync, no more than the display's refresh)");
#else
            ImGui::TextDisabled("(Ctrl+click to type a number; with vsync, no more than the display's refresh)");
#endif
        }
        if (s_.frame_rate != FrameRate::original && s_.frame_rate != FrameRate::sixty) {
            int delay = int(std::min(s_.interpolation_delay, 100u));
            if (ImGui::SliderInt("Interpolation delay", &delay, 0, 100, "%d%% of a frame", ImGuiSliderFlags_AlwaysClamp))
                s_.interpolation_delay = unsigned(delay);
            ImGui::TextDisabled("(100%%: all between the game's two newest frames, the smoothest. Less: sooner, carried on past the "
                                "newest as things were moving, with a little overshoot where they stop or turn)");
        }
        ImGui::EndDisabled();
        // The game computes 59.94 frames a second whatever is chosen; more are pictures drawn between them.
        // (The display's rate on a display no faster than the game: nothing is put between, as main.cpp has
        // it, and the interpolation delay does nothing; said, rather than promising pictures between.)
        const double display_hz = g_display_hz.load(std::memory_order_relaxed);
        const bool display_slow = display_hz > 0 && !faster_than_game(display_hz);
        const bool sixty = s_.frame_rate == FrameRate::sixty && at_50();
        const unsigned own = game_rate(), late = tick_ms();
        char note[320];
        const auto with_rate = [&](const char* format) {
            std::snprintf(note, sizeof note, format, own, late);
            return static_cast<const char*>(note);
        };
        ImGui::TextDisabled("%s", !can ? kNeedsFrameRate
                                  : s_.frame_rate == FrameRate::display && display_slow
                                      ? "(this display refreshes no faster than the game draws: each of its frames as it comes, nothing between)"
                                  : s_.frame_rate == FrameRate::display
                                      ? with_rate("(pictures drawn between the game's %u frames, one for each refresh of a faster display; one frame, %u ms, later)")
                                  : s_.frame_rate == FrameRate::unlimited
                                      ? with_rate("(pictures between the game's %u frames as fast as they draw, without vsync; one frame, %u ms, later)")
                                  : s_.frame_rate == FrameRate::custom || sixty
                                      ? with_rate("(that many pictures a second drawn between the game's %u frames; one frame, %u ms, later)")
                                  : at_50() ? "(each of the game's frames as it comes)"
                                      : "(each of the game's frames as it comes; for this game original and 60 are the same)");
    }
    ImGui::BeginDisabled(!display_.gpu().present_wait);
    ImGui::Checkbox("Low latency (with vsync: at most one frame waiting)", &s_.low_latency);
    ImGui::EndDisabled();
    if (!display_.gpu().present_wait) {
        explain("(this graphics device can't wait for a frame to reach the screen)");
    }
    ImGui::Checkbox(kFrameTimes, &s_.performance_overlay);
#if !defined(QILIN_IOS) && !defined(QILIN_ANDROID)  // iPadOS and Android: the display's own refresh, no modes to choose
    ImGui::SeparatorText("Refresh rate");
    const bool was_match = s_.match_refresh, was_vrr = s_.variable_refresh;
    ImGui::Checkbox(at_50() ? "Fullscreen at a multiple of 50 Hz (100 Hz on a 144 Hz monitor)"
                            : "Fullscreen at a multiple of 60 Hz (120 Hz on a 144 Hz monitor)", &s_.match_refresh);
    ImGui::Checkbox("Variable refresh (G-Sync, FreeSync: on in the driver too)", &s_.variable_refresh);
    if ((was_match != s_.match_refresh || was_vrr != s_.variable_refresh) && display_.fullscreen()) {
        display_.set_picture(picture_of(s_));
        display_.set_fullscreen(true);  // the mode for the new choice
    }
    if (!display_.mode_note().empty()) ImGui::TextWrapped("%s", display_.mode_note().c_str());
#endif
    if (ImGui::Button("Look at the picture")) peek_ = true;
    explain(kComeBack);

    ImGui::SeparatorText("Enhancements");
    const float limit = display_.gpu().max_anisotropy;
    ImGui::BeginDisabled(limit <= 1.0f);
    static constexpr unsigned kAniso[] = {1, 2, 4, 8, 16};
    std::snprintf(label, sizeof label, s_.anisotropy <= 1 ? "Off (the console's)" : "%ux", s_.anisotropy);
    if (ImGui::BeginCombo("Anisotropic filtering", label)) {
        for (unsigned a : kAniso) {
            if (float(a) > limit && a > 1) continue;
            std::snprintf(label, sizeof label, a == 1 ? "Off (the console's)" : "%ux", a);
            if (ImGui::Selectable(label, s_.anisotropy == a)) s_.anisotropy = a;
        }
        ImGui::EndCombo();
    }
    ImGui::EndDisabled();
    if (limit <= 1.0f) ImGui::TextDisabled("Anisotropic filtering: this GPU doesn't have it.");
    {  // multisampling: the counts the device's colour and depth attachments both have (the renderer keeps to its formats')
        const VkPhysicalDeviceLimits& l = display_.gpu().properties.limits;
        const VkSampleCountFlags counts = l.framebufferColorSampleCounts & l.framebufferDepthSampleCounts;
        std::snprintf(label, sizeof label, s_.msaa <= 1 ? "Off (the console's)" : "%ux", s_.msaa);
        if (ImGui::BeginCombo("Anti-aliasing (MSAA)", label)) {
            for (unsigned n : {1u, 2u, 4u, 8u}) {
                if (n > 1 && !(counts & n)) continue;
                std::snprintf(label, sizeof label, n == 1 ? "Off (the console's)" : "%ux", n);
                if (ImGui::Selectable(label, s_.msaa == n)) s_.msaa = n;
            }
            ImGui::EndCombo();
        }
        if (s_.msaa > 1 && !(counts & s_.msaa)) ImGui::TextDisabled("This GPU hasn't %ux: the most below it is used.", s_.msaa);
        else ImGui::TextDisabled("Smooths polygons' and cut-outs' (leaves, grass) edges; costs GPU time and memory, more at a high resolution.");
    }
    {  // AMD FSR 3: each mode where the render resolution gives the scene it takes twice the console's lines
        static constexpr const char* kFsr3[] = {"Off", "Native (anti-aliasing)", "Quality (1.5x upscaling)", "Balanced (1.7x upscaling)",
                                                "Performance (2x upscaling)"};
        // The render resolution as set above (taken up as the menu closes), not only the one drawing
        // now: raised there, the modes it allows are offered at once.
        const unsigned scale = s_.scale ? std::min(s_.scale, 8u) : running_scale_;
        // Pictures between frames turn FSR 3 off: as main.cpp has it, at a display above 60 Hz, unlimited or a number.
        const bool between = enhance::frame_rate_supported() &&
                             (s_.frame_rate == FrameRate::unlimited || s_.frame_rate == FrameRate::custom || (s_.frame_rate == FrameRate::sixty && at_50()) ||
                              (s_.frame_rate == FrameRate::display && faster_than_game(g_display_hz.load(std::memory_order_relaxed))));
        if (ImGui::BeginCombo("AMD FSR 3", kFsr3[unsigned(s_.fsr3)])) {
            for (unsigned m = 0; m < 5; ++m) {
                const unsigned need = fsr3_min_scale(Fsr3(m));
                ImGui::BeginDisabled(scale < need);
                if (ImGui::Selectable(kFsr3[m], unsigned(s_.fsr3) == m)) s_.fsr3 = Fsr3(m);
                ImGui::EndDisabled();
                if (scale < need) {
                    ImGui::SameLine();
                    ImGui::TextDisabled("(raise Render resolution to %ux for FSR 3)", need);
                }
            }
            ImGui::EndCombo();
        }
        const unsigned need = fsr3_min_scale(s_.fsr3);
        if (s_.fsr3 == Fsr3::off)
            ImGui::TextDisabled("Temporal anti-aliasing and upscaling of the 3D scene, before the effects and the HUD.");
        else if (scale < need)
            ImGui::TextDisabled("Raise Render resolution to %ux for FSR 3: until then MSAA is used.", need);
        else if (between)
            ImGui::TextDisabled("FSR 3 works at the game's own frame rate (%u): with pictures between frames, MSAA is used.", game_rate());
        else
            ImGui::TextDisabled("Temporal anti-aliasing of the 3D scene, before the effects and the HUD, in MSAA's place.");
        if (s_.fsr3 != Fsr3::off) {
            ImGui::Checkbox("FSR 3 frame generation", &s_.fsr3_frame_generation);
            explain("(a frame made between each two; a display of 120 Hz or more)");
        }
    }
    char distance_label[24];
    std::snprintf(distance_label, sizeof distance_label, s_.draw_distance == 1 ? "Original (1x)" : "%ux", s_.draw_distance);
    const bool can_reach = enhance::distance_supported();
    ImGui::BeginDisabled(!can_reach);
    if (ImGui::BeginCombo("Draw distance", distance_label)) {
        for (const unsigned distance : {1u, 2u, 4u, 8u, 16u}) {
            std::snprintf(distance_label, sizeof distance_label, distance == 1 ? "Original (1x)" : "%ux", distance);
            if (ImGui::Selectable(distance_label, s_.draw_distance == distance)) s_.draw_distance = distance;
        }
        ImGui::EndCombo();
    }
    ImGui::EndDisabled();
    if (!can_reach) ImGui::TextDisabled("(not in this game yet: its cameras haven't been found)");
    float lod = float(s_.lod_bias) / 4.0f;
    if (ImGui::SliderFloat("Texture LOD bias", &lod, -2.0f, 2.0f, s_.lod_bias == 0 ? "0 (the game's)" : "%+.2f", ImGuiSliderFlags_AlwaysClamp))
        s_.lod_bias = int(std::lround(lod * 4.0f));
    ImGui::TextDisabled("Below 0: sharper textures in the distance (they may shimmer); above, blurrier.");

    ImGui::SeparatorText("Graphics device");
    const std::string chosen = s_.gpu.empty() ? "The best one" : s_.gpu;
    if (ImGui::BeginCombo("Device", chosen.c_str())) {
        if (ImGui::Selectable("The best one", s_.gpu.empty())) s_.gpu.clear();
        for (const std::string& name : display_.gpu().usable)
            if (ImGui::Selectable(name.c_str(), name == s_.gpu)) s_.gpu = name;
        ImGui::EndCombo();
    }
    ImGui::TextDisabled("In use: %s. A change takes effect the next time the game starts.", display_.device_name().c_str());
    if (!display_.gpu().not_preferred.empty()) ImGui::TextWrapped("The device chosen in the settings can't be used: %s", display_.gpu().not_preferred.c_str());

#if !defined(QILIN_ANDROID)  // (their folders are the app's own there: no other app can put a file in them, or take one out)
    ImGui::SeparatorText("Texture packs");
    ImGui::Checkbox("Load texture packs", &s_.texture_load);
    beside("Reload texture pack", button_width());
    ImGui::BeginDisabled(!s_.texture_load);
    if (ImGui::Button("Reload texture pack")) reload_textures_ = true;
    ImGui::EndDisabled();
    ImGui::TextDisabled("PNG files in textures/load in the data folder (or folders in it), drawn in place of the textures they are named after. Packs with Dolphin's file names (tex1_...) work too.");
    ImGui::Checkbox("Dump textures", &s_.texture_dump);
    ImGui::TextDisabled("Each texture the game draws saved once to textures/dump, named <hash>_<format>_<width>x<height>.png.");
    ImGui::TextDisabled("Both take effect when the menu closes (loading switched on reads the folder again; Reload reads it again for "
                        "files added, edited or removed while the game runs).");
#endif
}

void Menu::restart_game() {
    // In the middle of a save (several calls, the game parked between or in them): the menu closes
    // and the game runs on until it is done (tick), as for a quit; ended there, the save was half the
    // new one and half the old.
    if (card_saving(kCardQuietNs)) {
        restart_by_ = SDL_GetTicks() + kRestartWaitMs;
        close_asked_ = true;
        notify("The game finishes its save, then starts again.");
        return;
    }
    restart_now();
}

// The restart waiting for the game's save: once the card is quiet (or the time is up) the game is
// parked again, and then it goes.
void Menu::restart_when_saved() {
    if (!restart_by_ || open_) return;
    const uint64_t now = SDL_GetTicks();
    if (!opening_) {
        if (card_saving(kCardQuietNs) && now < restart_by_) return;
        opening_ = true;
        request_pause(true);
    } else if (game_parked() || now >= restart_by_ + 2000) {
        restart_now();
    }
}

void Menu::restart_now() {
    // A change still under way is made whole first: the restart went without it, and that save was
    // lost. (Only with the game parked: the cards are its thread's.)
    if (!game_parked()) qilin::rt::log("restart: the game didn't stop for it");
    else if (const unsigned made = card_finish_now()) qilin::rt::log("restart: %u memory card change%s under way made first", made, made == 1 ? "" : "s");
    shot_writer_.finish();  // (a report or a screenshot just asked for: cut short, it was a broken file)
    restart_program();
}

namespace {
// A card file's time (seconds since 2000-01-01 on the console's calendar) as the menu shows it.
std::string card_time_text(uint32_t seconds) {
    int64_t y = 0;
    unsigned m = 0, d = 0;
    civil_from_days(days_from_civil(2000, 1, 1) + seconds / 86400, y, m, d);
    const uint32_t in_day = seconds % 86400;
    char text[40];
    std::snprintf(text, sizeof text, "%04lld-%02u-%02u %02u:%02u", static_cast<long long>(y), m, d, unsigned(in_day / 3600), unsigned(in_day / 60 % 60));
    return text;
}
#if !defined(QILIN_ANDROID)
// A path typed or pasted in: without the quotes a file manager's "copy as path" puts round it.
std::filesystem::path typed_path(const char* text) {
    std::string t = text;
    while (!t.empty() && (t.back() == ' ' || t.back() == '\t')) t.pop_back();
    t.erase(0, t.find_first_not_of(" \t"));
    if (t.size() >= 2 && t.front() == '"' && t.back() == '"') t = t.substr(1, t.size() - 2);
    return qilin::native_path(t);
}
#endif
}  // namespace

#if defined(QILIN_ANDROID)
void Menu::take_picked_file() {
    Picker::Asked asked;
    std::string uri, error;
    std::filesystem::path file;
    uint32_t slot;
    bool replace;
    {
        const std::lock_guard lock(g_picker.lock);
        if (!g_picker.answered) return;
        asked = std::exchange(g_picker.asked, Picker::Asked::nothing);
        g_picker.answered = false;
        uri = g_picker.uri, error = g_picker.error, file = g_picker.file, slot = g_picker.slot, replace = g_picker.replace;
    }
    if (asked == Picker::Asked::picture_to) {
        if (uri.empty()) {
            picture_note_ = error.empty() ? "Not saved: no place was chosen." : filled("Not saved: {0}", {error});
            std::error_code gone;
            std::filesystem::remove(file, gone);
            return;
        }
        // (On the pictures' thread: a report is tens of megabytes, and the place may be another app's, over a network.)
        ++pictures_writing_;
        shot_writer_.post([this, uri, file] {
            std::string why, name = qilin::utf8_path(file.filename());
            const bool ok = copy_file(qilin::utf8_path(file), uri, 0, why);
            std::error_code gone;
            std::filesystem::remove(file, gone);
            picture_done(ok ? filled("Saved {0} to the place you chose.", {name}) : filled("{0} wasn't saved: {1}", {name, why}), {});
        });
        return;
    }
    constexpr size_t kMost = size_t{20} << 20;  // (a card's 16 MB and a card manager's header over it)
    const bool out = asked == Picker::Asked::export_to;
    const std::string name = qilin::utf8_path(file.filename());
    if (!uri.empty() && !out && !open_) {
        // (The menu made again after a lost device, closed: the game runs, and the cards are its thread's.)
        uri.clear(), error = "the settings menu had closed: open it and import again";
        notify(filled("Not imported: {0}", {error}));
    }
    if (!uri.empty() && out) {
        if (copy_file(qilin::utf8_path(file), uri, kMost, error)) card_note_ = filled("Exported {0} to the place you chose.", {name});
    } else if (!uri.empty()) {
        // (The card's reader goes by the name's ending, which the picker doesn't tell: by what each kind starts with.)
        std::error_code ec;
        std::filesystem::create_directories(file.parent_path(), ec);
        if (copy_file(uri, qilin::utf8_path(file), kMost, error)) {
            char start[13] = {};
            if (SDL_IOStream* in = SDL_IOFromFile(qilin::utf8_path(file).c_str(), "rb")) {
                SDL_ReadIO(in, start, 12);
                SDL_CloseIO(in);
            }
            const std::string_view head(start);
            const std::filesystem::path named =
                std::filesystem::path(file).replace_extension(head.starts_with("GCSAVE") ? ".gcs" : head.starts_with("DATELGC_SAVE") ? ".sav" : ".gci");
            std::string said;
            std::filesystem::rename(file, named, ec);
            if (ec) error = filled("its copy can't be named ({0})", {ec.message()});
            else if (card_import(slot, named, replace, said, error)) card_note_ = said, card_restart_offered_ = true, error.clear();
        }
        cards_loaded_ = false, history_loaded_ = false;
    }
    if (!error.empty()) card_note_ = filled(out ? "Not exported: {0}" : "Not imported: {0}", {error});
    if (!error.empty() || !uri.empty()) qilin::rt::log("saves: %s", card_note_.c_str());
    std::error_code ec;
    if (out) std::filesystem::remove(file, ec);
    else std::filesystem::remove_all(file.parent_path(), ec);
}

// The next picture or report written, offered to the file picker once it is free.
void Menu::share_next_picture() {
    if (to_share_.empty() || !picker_free()) return;
    if (ask_picker(Picker::Asked::picture_to, static_cast<SDL_Window*>(display_.sdl_window()), 0, false, to_share_.front()))
        to_share_.erase(to_share_.begin());
}
#endif

// Where a picture or a report is written: on Android the app's own folder, from where the picker's place gets it.
std::filesystem::path Menu::picture_folder(const char* name) const {
#if defined(QILIN_ANDROID)
    (void)name;
    return sharing_folder(folder_);
#else
    return folder_ / name;
#endif
}

// Whether another can be saved now: on Android one at a time, as each asks where it goes.
bool Menu::may_save_picture() {
#if defined(QILIN_ANDROID)
    if (pictures_writing_ || !to_share_.empty() || !picker_free()) {
        notify("The last picture is still being saved.", kBannerMs);
        return false;
    }
#endif
    return true;
}

// The memory cards (card.hpp's manager: the game is parked while the menu is open): each slot's
// saves with their size, time and game; a save exported as a .gci, imported (a .gci, .gcs or .sav),
// or deleted (kept in the save history first); card B put in or taken out.
void Menu::cards_section_defaults() {
    for (uint32_t slot = 0; slot < 2; ++slot) {
        card_problems_[slot].clear();
        card_saves_[slot] = card_saves(slot, &card_problems_[slot]);
    }
#if !defined(QILIN_ANDROID)
    if (!export_folder_[0]) std::snprintf(export_folder_, sizeof export_folder_, "%s", qilin::utf8_path(card_export_folder()).c_str());
#endif
    cards_loaded_ = true;
}

void Menu::cards_section() {
    ImGui::SeparatorText("Memory cards");
    if (!cards_loaded_) cards_section_defaults();
    const auto changed = [&] { cards_loaded_ = false, history_loaded_ = false; };
    const bool busy = card_in_use();
    if (busy) ImGui::TextColored(ImVec4(1.0f, 0.85f, 0.3f, 1.0f), "The game is using the memory card: close the menu a moment to let it finish, then come back.");
    ImGui::BeginDisabled(busy);
    for (uint32_t slot = 0; slot < 2; ++slot) {
        ImGui::PushID(int(slot));
        const char letter = char('A' + slot);
        if (!card_present(slot)) {
            ImGui::AlignTextToFramePadding();
            ImGui::Text(slot == 0 ? "Card %c: not in (its folder is missing)." : "Card %c: not in.", letter);
            if (slot == 1) beside("Put card B in", button_width());
            if (slot == 1 && button("Put card B in", true)) {
                std::string error;
                card_note_ = set_card_inserted(slot, true, error) ? "Card B is in (the game sees it the next time it looks at the slot)." : filled("Card B: {0}", {error});
                changed();
            }
            ImGui::PopID();
            continue;
        }
        const auto& saves = card_saves_[slot];
        uint32_t used = 0;
        for (const CardSave& entry : saves) used += entry.blocks;
        if (expand_) ImGui::SetNextItemOpen(true);
        const unsigned free = used < kCardBlocks ? kCardBlocks - used : 0u;
        const bool open = saves.size() == 1 ? ImGui::TreeNode("card", "Card %c: 1 save, %u of 251 blocks free", letter, free)
                                            : ImGui::TreeNode("card", "Card %c: %u saves, %u of 251 blocks free", letter, unsigned(saves.size()), free);
        if (slot == 1) {
            beside("Take card B out", button_width());
            if (button("Take card B out", true)) {
                std::string error;
                card_note_ = set_card_inserted(slot, false, error)
#if defined(QILIN_ANDROID)
                                 ? std::string("Card B is out. Its saves are kept until it goes back in.")
#else
                                 ? filled("Card B is out: its folder is now {0}, kept as it is until it goes back in.", {qilin::utf8_path(card_folder(slot)) + ".removed"})
#endif
                                 : filled("Card B: {0}", {error});
                changed();
            }
        }
        if (open) {
#if !defined(QILIN_ANDROID)
            ImGui::TextDisabled("%s", qilin::utf8_path(card_folder(slot)).c_str());
#endif
            if (saves.empty()) ImGui::TextDisabled("No saves.");
            if (!saves.empty() && ImGui::BeginTable("saves", 5, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) {
                // The numbers, the time and the buttons as wide as they are, the names sharing the rest: as
                // shares of the width, a narrow window cut the Delete button off (out of reach), the
                // header "Blocks" and the time saved.
                const ImGuiStyle& st = ImGui::GetStyle();
                const float pad = 2 * st.CellPadding.x;
                ImGui::TableSetupColumn("Save", ImGuiTableColumnFlags_WidthStretch, 0.6f);
                ImGui::TableSetupColumn("Blocks", ImGuiTableColumnFlags_WidthFixed, ImGui::CalcTextSize("Blocks").x + pad);
                ImGui::TableSetupColumn("Last saved", ImGuiTableColumnFlags_WidthFixed, ImGui::CalcTextSize("2004-01-01 12:00").x + pad);
                ImGui::TableSetupColumn("Game", ImGuiTableColumnFlags_WidthStretch, 0.4f);
                ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed,
                                        ImGui::CalcTextSize("Export").x + ImGui::CalcTextSize("Delete").x + 4 * st.FramePadding.x + st.ItemSpacing.x + pad);
                ImGui::TableHeadersRow();
                for (size_t i = 0; i < saves.size(); ++i) {
                    const CardSave& entry = saves[i];
                    ImGui::PushID(int(i));
                    ImGui::TableNextRow();
                    ImGui::TableNextColumn();
                    ImGui::TextUnformatted(entry.name.empty() ? "(no name)" : entry.name.c_str());
                    if (!entry.comment.empty()) ImGui::TextDisabled("%s", entry.comment.c_str());
                    if (entry.copy != CardSave::Copy::only) {  // (several files of one save: which is which)
                        ImGui::TextWrapped("%s", qilin::utf8_path(entry.file.filename()).c_str());
                        if (entry.copy == CardSave::Copy::used) ImGui::TextWrapped("The copy the game uses");
                        else ImGui::TextWrapped("Another copy of the save, not used");
                    }
                    ImGui::TableNextColumn();
                    ImGui::Text("%u", entry.blocks);
                    ImGui::TableNextColumn();
                    ImGui::TextUnformatted(card_time_text(entry.time).c_str());
                    ImGui::TableNextColumn();
                    if (entry.this_game) ImGui::TextUnformatted("This game");
                    else ImGui::TextDisabled("%s", entry.game.c_str());
                    ImGui::TableNextColumn();
                    if (button("Export", true)) {
                        std::filesystem::path written;
                        std::string error;
#if defined(QILIN_ANDROID)
                        // (A copy first: the game may write the save while its place is chosen.)
                        std::error_code ec;
                        if (!card_export(entry.file, sharing_folder(folder_), written, error)) card_note_ = filled("Not exported: {0}", {error});
                        else if (ask_picker(Picker::Asked::export_to, static_cast<SDL_Window*>(display_.sdl_window()), slot, false, written)) card_note_.clear();
                        else std::filesystem::remove(written, ec);  // (a place is being chosen already)
#else
                        card_note_ = card_export(entry.file, typed_path(export_folder_), written, error) ? filled("Exported to {0}.", {qilin::utf8_path(written)})
                                                                                                         : filled("Not exported: {0}", {error});
#endif
                    }
                    ImGui::SameLine();
                    if (button("Delete", true)) ImGui::OpenPopup("Delete this save?");
                    if (ImGui::BeginPopupModal("Delete this save?", nullptr,
                                               ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoMove)) {
                        // (Wrapped within the screen: the window sizes itself to its text, which ran past a narrow one's edge.)
                        ImGui::PushTextWrapPos(std::min(ImGui::GetFontSize() * 32.0f, ImGui::GetIO().DisplaySize.x * 0.85f));
                        if (entry.this_game) ImGui::Text("Delete this game's save %s from card %c?", entry.name.c_str(), letter);
                        else ImGui::Text("Delete %s (%s) from card %c?", entry.name.c_str(), entry.game.c_str(), letter);
                        ImGui::TextUnformatted("A copy is kept in the previous saves (Save recovery, below), to restore it from.");
                        if (entry.copy == CardSave::Copy::used)
                            ImGui::TextUnformatted("The game then uses the other copy of this save on the card.");
                        ImGui::PopTextWrapPos();
                        // (A controller's back button keeps it too, as in the quit question: only the keyboard's Esc did.)
                        if (button("Keep it") || ImGui::IsKeyPressed(ImGuiKey_Escape, false) ||
                            ImGui::IsKeyPressed(ImGui::GetIO().ConfigNavSwapGamepadButtons ? ImGuiKey_GamepadFaceDown : ImGuiKey_GamepadFaceRight, false))
                            ImGui::CloseCurrentPopup();
                        ImGui::SetItemDefaultFocus();
                        ImGui::SameLine();
                        if (button("Delete")) {
                            std::string error;
                            if (card_delete(slot, entry.file, error)) {
                                card_note_ = filled("Deleted {0} from card {1}.", {entry.name, std::string(1, letter)});
                                if (entry.this_game) card_restart_offered_ = true;
                            } else {
                                card_note_ = filled("Not deleted: {0}", {error});
                            }
                            changed();
                            ImGui::CloseCurrentPopup();
                        }
                        ImGui::EndPopup();
                    }
                    ImGui::PopID();
                }
                ImGui::EndTable();
            }
            for (const std::string& problem : card_problems_[slot]) ImGui::TextDisabled("Not read: %s", problem.c_str());
            ImGui::TreePop();
        }
        ImGui::PopID();
    }
#if defined(QILIN_ANDROID)
    ImGui::TextDisabled("Export and Import ask where: any folder, or an app that offers its files. A .gci, .gcs or .sav save can be imported.");
#else
    ImGui::InputText("Export to (a folder)", export_folder_, sizeof export_folder_);
    ImGui::InputText("Import from (a .gci, .gcs or .sav file)", import_path_, sizeof import_path_);
#endif
    ImGui::Checkbox("Import over a save of the same name", &import_replace_);
    explain("(the one it replaces is kept in the previous saves)");
    for (uint32_t slot = 0; slot < 2; ++slot) {
        if (!card_present(slot)) continue;
        const char* label = slot == 0 ? "Import onto card A" : "Import onto card B";
        if (slot) beside(label, button_width());
#if defined(QILIN_ANDROID)
        if (button(label) && ask_picker(Picker::Asked::import_from, static_cast<SDL_Window*>(display_.sdl_window()), slot, import_replace_,
                                        sharing_folder(folder_) / "import" / "chosen-save"))
            card_note_.clear();
#else
        ImGui::BeginDisabled(!import_path_[0]);
        if (button(label)) {
            std::string said, error;
            if (card_import(slot, typed_path(import_path_), import_replace_, said, error)) {
                card_note_ = said;
                card_restart_offered_ = true;
            } else {
                card_note_ = filled("Not imported: {0}", {error});
            }
            changed();
        }
        ImGui::EndDisabled();
#endif
    }
    ImGui::EndDisabled();
    if (!card_note_.empty()) ImGui::TextWrapped("%s", card_note_.c_str());
    if (card_restart_offered_) {
        // (The game reads its save at its start; until then it plays on with the one it read, and its
        // next save writes that over the change made here: the one written over is in the history.)
        ImGui::TextWrapped("The game reads its save when it starts: restart it to play the changed save, before the game saves again.");
        if (ImGui::Button("Restart the game")) {
            if (save(true)) restart_game();
        }
    }
#if !defined(QILIN_ANDROID)  // (the app's own folder, which no other app shows)
    ImGui::TextDisabled("Each save is a .gci file in its card's folder, as emulators and card managers keep them. A .gcs or .sav "
                        "put in the folder is made a .gci the next time the game looks at the card (the original kept).");
#endif
}

void Menu::game_page() {
    pictures_section();

    ImGui::SeparatorText("Sound and language");
    {
        // The menu's own words, at once. Each language by its own name: who can't read the menu finds theirs
        // (so not through the menu's words, which have "English" as a game's language: "Englisch").
        const unsigned now = s_.menu_language < text::kLanguages.size() + 1 ? s_.menu_language : 0;
        const std::string shown = now ? std::string(text::kLanguages[now - 1].name) : text::say("As the system");
        if (::ImGui::BeginCombo(ImGui::named("Language", ImGui::beside_room()).c_str(), shown.c_str())) {
            if (ImGui::Selectable("As the system", now == 0)) s_.menu_language = 0;
            for (unsigned i = 0; i < text::kLanguages.size(); ++i)
                if (::ImGui::Selectable(text::kLanguages[i].name, now == i + 1)) s_.menu_language = i + 1;
            ImGui::EndCombo();
            if (s_.menu_language != now) choose_menu_language(s_.menu_language);
        }
    }
    int menu_size = int(s_.menu_size);
    if (ImGui::SliderInt("Menu size", &menu_size, 50, 200, "%d%%", ImGuiSliderFlags_AlwaysClamp)) s_.menu_size = unsigned(menu_size);
    int volume = int(s_.volume);
    if (ImGui::SliderInt("Volume", &volume, 0, 100, "%d%%", ImGuiSliderFlags_AlwaysClamp)) s_.volume = unsigned(volume), s_.muted = false;
    ImGui::Checkbox("Sound off", &s_.muted);
    ImGui::Checkbox("The same sound on both sides (mono)", &s_.mono);
    ImGui::SliderInt("Balance (left, right)", &s_.balance, -100, 100, "%d", ImGuiSliderFlags_AlwaysClamp);
    ImGui::Checkbox("Night mode", &s_.night);
    ImGui::TextDisabled("Night mode: loud moments quieter, quiet ones louder. A key or button for the sound: Controls page.");
#if !defined(QILIN_IOS) && !defined(QILIN_ANDROID)  // (there the game is paused when another app is in front)
    ImGui::Checkbox("Mute when unfocused", &s_.mute_unfocused);
#endif
    static constexpr const char* kOutputs[] = {"Stereo", "Surround (5.1 decoded from Dolby Surround)", "The device's own (surround where it has six speakers)"};
    int output = int(s_.sound_output);
    if (ImGui::Combo("Sound output (from the next start)", &output, kOutputs, 3)) s_.sound_output = host::SoundOutput(output);
    if (s_.sound_output != host::SoundOutput::stereo)
        ImGui::TextDisabled("Surround is decoded only where this game's own sound carries Dolby Surround.");
    // The playback device: the system's default (followed when it changes: a
    // controller with a headset socket, a streaming app or a monitor can take
    // the default over while the game runs), or one by name.
    if (!sound_devices_loaded_) sound_devices_ = host::AudioOut::playback_devices(), sound_devices_loaded_ = true;
    if (ImGui::BeginCombo("Sound device (from the next start)", s_.sound_device.empty() ? "The system's default" : s_.sound_device.c_str())) {
        if (ImGui::Selectable("The system's default", s_.sound_device.empty())) s_.sound_device.clear();
        for (const std::string& name : sound_devices_)
            if (ImGui::Selectable(name.c_str(), s_.sound_device == name)) s_.sound_device = name;
        ImGui::EndCombo();
    }
    int latency = int(s_.sound_latency_ms);
    if (ImGui::SliderInt("Sound latency (from the next start)", &latency, int(host::AudioOut::kLeastLatencyMs), int(host::AudioOut::kMostLatencyMs),
                         "%d ms", ImGuiSliderFlags_AlwaysClamp))
        s_.sound_latency_ms = unsigned(latency);
    ImGui::TextDisabled("Sound queued ahead of the device: less is closer to the picture; too little, and the sound has gaps.");
#if defined(_WIN32)
    ImGui::Checkbox("Exclusive sound: the device for the game alone, less lag (from the next start)", &s_.sound_exclusive);
#endif
    {
        // The disc's languages (builds.hpp).
        static constexpr const char* kShown[] = {"English", "German", "French", "Spanish", "Italian", "Dutch"};
        const qilin::Build* disc = qilin::running_build();
        const auto offered = [&](unsigned code) { return disc ? disc->offers_language(code) : code == 0; };
        const unsigned now = s_.language < std::size(kShown) && offered(s_.language) ? s_.language : disc ? disc->default_language % unsigned(std::size(kShown)) : 0u;
        if (ImGui::BeginCombo("The game's language (from the next start)", kShown[now])) {
            for (unsigned code = 0; code < std::size(kShown); ++code)
                if (offered(code) && ImGui::Selectable(kShown[code], code == now)) s_.language = code;
            ImGui::EndCombo();
        }
    }

    ImGui::SeparatorText("The console's own settings (from the next start)");
    static constexpr const char* kSound[] = {"Mono", "Stereo"};
    int sound = std::clamp(int(s_.sound), 0, 1);
    if (ImGui::Combo("Sound", &sound, kSound, 2)) s_.sound = unsigned(sound);
    if (const qilin::Build* disc = qilin::running_build(); disc && disc->video == qilin::Video::Pal)
        ImGui::Checkbox("60 Hz (EuRGB60) rather than 50 Hz", &s_.eu_rgb60);
    else if (!disc || !disc->triforce())
        ImGui::TextDisabled("The console reports a component cable: a game that offers progressive scan (480p) can use it.");
    {  // The disc drive (os.hpp's g_disc_speed: at once, unlike the others here).
        static constexpr const char* kSpeeds[] = {"The console's own", "2x", "4x", "8x", "As fast as this device reads"};
        static constexpr unsigned kSpeed[] = {1, 2, 4, 8, 0};
        int at = 0;
        for (int i = 0; i < 5; ++i)
            if (s_.disc_speed == kSpeed[i]) at = i;
        if (ImGui::Combo("Disc speed (at once)", &at, kSpeeds, 5)) s_.disc_speed = kSpeed[at];
        ImGui::TextDisabled("Faster than the console's: shorter loading. How the game plays stays the same.");
    }

    cards_section();

    ImGui::SeparatorText("Save recovery");
    ImGui::TextWrapped("The five latest previous copies of each save are kept. Restore restarts the game; the current save is backed up first.");
    if (expand_) ImGui::SetNextItemOpen(true);
    if (ImGui::TreeNode("Previous saves")) {
        if (!history_loaded_ || ImGui::Button("Refresh previous saves")) { save_history_ = save_backups(folder_); history_loaded_ = true; }
        const auto& backups = save_history_;
        if (backups.empty()) ImGui::TextDisabled("No previous saves yet.");
        for (size_t i = 0; i < backups.size(); ++i) {
            ImGui::PushID(int(i));
            ImGui::TextWrapped("%s", backups[i].label.c_str());
            if (ImGui::Button("Restore and restart")) {
                // (Saved as closing the menu saves them, the window's size too: only its full screen was.)
                if (!save(true)) restore_note_ = "Settings could not be saved; restore was not queued.";
                else if (request_save_restore(folder_, backups[i].file, restore_note_)) restart_game();
            }
            ImGui::PopID();
        }
        ImGui::TreePop();
    }
    if (!restore_note_.empty()) ImGui::TextWrapped("%s", restore_note_.c_str());

    ImGui::SeparatorText("About");
    ImGui::TextWrapped("%s, AV-Flipper QilinRecomp %s: a static recompilation, the game's own code compiled for this device.",
                       game().title, AVF_VERSION);
    ImGui::TextWrapped("Graphics: Vulkan. Window, sound and input: SDL3 (zlib). Menu: Dear ImGui (MIT). SMAA (MIT, Jimenez et al.). "
                       "AMD FidelityFX FSR 1 and FidelityFX Super Resolution 3 (MIT).");
#if !defined(QILIN_ANDROID)  // (the app's own folder, which no other app shows)
    ImGui::TextWrapped("Settings file: %s", qilin::utf8_path(settings_file(folder_)).c_str());
    ImGui::TextWrapped("Saves, screenshots, captures and the pipeline cache: %s", qilin::utf8_path(folder_).c_str());
#endif
#if !defined(QILIN_IOS) && !defined(QILIN_ANDROID)
    if (button("Open the data folder"))
        about_note_ = SDL_OpenURL(folder_url(folder_).c_str()) ? std::string() : filled("The folder couldn't be opened: {0}", {SDL_GetError()});
    beside("Copy details for a report", button_width());
#endif
    if (button("Copy details for a report")) copy_details();
    if (!about_note_.empty()) ImGui::TextWrapped("%s", about_note_.c_str());
}

// The program, the computer and the settings that aren't the defaults, for a report. No folder's name
// (it holds the player's), nor a device's of the player's own (changed_settings).
void Menu::copy_details() {
    std::string text = std::string("AV-Flipper QilinRecomp ") + AVF_VERSION + ": " + game().title + "\nSystem: " + SDL_GetPlatform() + " (" +
                       qilin::rt::platform() + "), " + std::to_string(SDL_GetNumLogicalCPUCores()) + " threads, " + std::to_string(SDL_GetSystemRAM()) +
                       " MB\nGraphics: " + display_.device_name() + "\nDriver: " + display_.gpu().driver + "\n";
    uint32_t w = 0, h = 0;
    display_.target_size(w, h);
    text += "Window: " + std::to_string(w) + "x" + std::to_string(h) + (display_.fullscreen() ? ", full screen" : "") + ", render resolution " +
            std::to_string(running_scale_) + "x\nSettings changed from the defaults: " + changed_settings(s_) + "\n";
    about_note_ = SDL_SetClipboardText(text.c_str()) ? "Copied: paste it into your report." : "The system refused the copy.";
}

}  // namespace avf
