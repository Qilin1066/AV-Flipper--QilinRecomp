// The settings menu's words in five languages (menu_text.hpp): every phrase the code shows has a line in
// menu_phrases.inc, its places match, the menu's font has its letters, and what a phone's width leaves
// room for. A failure names the phrase. Run with the source folder (flipper/src) as its argument.
#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include <imgui.h>

#include "banner.hpp"
#include "menu_text.hpp"
#include "menu_widgets.hpp"
#if __has_include("../../tools/player-kit/launcher/launcher_text.hpp")
#include "../../tools/player-kit/launcher/launcher_text.hpp"
#define HAS_LAUNCHER_TEXT 1
#endif

namespace {
using avf::text::kLanguages;
using avf::text::kPhrases;
using avf::text::Language;
int g_failures = 0;
void fail(const std::string& what) {
    std::printf("FAIL %s\n", what.c_str());
    ++g_failures;
}
void check(bool ok, const char* what) {
    if (!ok) fail(what);
}

// A source's texts: each literal, those put together from pieces whole, with the line it begins on, the
// code before it, and whether only a desktop build has it.
struct Literal {
    std::string text, before;
    std::size_t line = 0;
    bool desktop = false;
};
std::vector<Literal> literals(const std::string& code) {
    std::vector<Literal> out;
    std::vector<std::pair<bool, bool>> conditions;  // of each #if around: its branch is the desktop's; its #else is
    std::string since;  // the code since the last literal, comments left out
    std::size_t line = 1;
    bool line_start = true;
    for (std::size_t i = 0; i < code.size();) {
        const char c = code[i];
        if (c == '\n') {
            ++line, line_start = true, ++i;
            since += ' ';
        } else if (line_start && c == '#') {
            const std::size_t end = std::min(code.find('\n', i), code.size());
            const std::string directive = code.substr(i, end - i);
            if (directive.starts_with("#if")) {
                const bool desktop = directive.find("!defined(QILIN_ANDROID)") != std::string::npos || directive.find("_WIN32") != std::string::npos;
                conditions.emplace_back(desktop, directive.find(" defined(QILIN_IOS) || defined(QILIN_ANDROID)") != std::string::npos);
            } else if (directive.starts_with("#else") && !conditions.empty()) {
                conditions.back().first = conditions.back().second;
            } else if (directive.starts_with("#endif") && !conditions.empty()) {
                conditions.pop_back();
            }
            i = end;
        } else if (code.compare(i, 2, "//") == 0) {
            i = std::min(code.find('\n', i), code.size());
        } else if (c == '\'' ) {
            i += code[i + 1] == '\\' ? 4 : 3;
            since += "' '", line_start = false;
        } else if (c == '"') {
            std::string text;
            for (++i; i < code.size() && code[i] != '"'; ++i) {
                if (code[i] != '\\') {
                    text += code[i];
                    continue;
                }
                ++i;
                text += code[i] == 'n' ? '\n' : code[i];
            }
            ++i, line_start = false;
            if (!out.empty() && since.find_first_not_of(' ') == std::string::npos) {
                out.back().text += text;
            } else {
                Literal found{std::move(text), since, line, false};
                for (const auto& [desktop, otherwise] : conditions) found.desktop = found.desktop || desktop;
                out.push_back(std::move(found));
            }
            since.clear();
        } else {
            if (c != ' ' && c != '\t') line_start = false;
            since += c, ++i;
        }
    }
    return out;
}
std::string source(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    std::string text((std::istreambuf_iterator<char>(in)), {});
    std::erase(text, '\r');
    if (text.empty()) fail("can't read " + path.string());
    return text;
}

// printf's places as the table has them: "Player %u" is "Player {0}", "100%%" is "100%".
std::string with_places(std::string_view format) {
    std::string out;
    int place = 0;
    for (std::size_t i = 0; i < format.size(); ++i) {
        if (format[i] != '%') {
            out += format[i];
        } else if (i + 1 < format.size() && format[i + 1] == '%') {
            out += '%', ++i;
        } else {
            const std::size_t end = format.find_first_of("cdfgsuxX", i);
            if (end == std::string_view::npos) return std::string(format);
            out += "{" + std::to_string(place++) + "}", i = end;
        }
    }
    return out;
}
std::multiset<std::string> places(std::string_view text) {
    std::multiset<std::string> out;
    for (std::size_t at = avf::text::next_place(text, 0); at != std::string_view::npos; at = avf::text::next_place(text, at + 3))
        out.insert(std::string(text.substr(at, 3)));
    return out;
}
// Whether every line and sentence of a message has a phrase.
bool covered(std::string_view text) {
    while (text.starts_with(' ') || text.starts_with('\n')) text.remove_prefix(1);
    if (text.empty() || avf::text::translate_one(Language::German, text, 0)) return true;
    for (const std::string_view end : {std::string_view("\n"), std::string_view(". ")})
        if (const std::size_t at = text.find(end); at != std::string_view::npos)
            return covered(text.substr(0, at + (end == "\n" ? 0 : 1))) && covered(text.substr(at + end.size()));
    return false;
}
// Whether a text has a word to translate, its places and a widget's name (##) left out.
bool has_words(std::string_view text) {
    int run = 0;
    text = text.substr(0, text.find("##"));
    for (std::size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        run = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ? run + 1 : 0;
        if (run == 2) return true;
    }
    return false;
}

void test_table() {
    std::set<std::string_view> seen;
    ImFont* font = ImGui::GetFont();
    for (const avf::text::Phrase& phrase : kPhrases) {
        if (!seen.insert(phrase.english).second) fail(std::string("twice in menu_phrases.inc: ") + phrase.english);
        for (std::size_t i = 0; i < phrase.other.size(); ++i) {
            const std::string where = std::string(kLanguages[i + 1].name) + ": " + phrase.english;
            const std::string_view words = phrase.other[i] ? phrase.other[i] : "";
            if (words.empty()) {
                fail("no translation, " + where);
                continue;
            }
            const auto kinds = [](std::string_view text) { return places(with_places(text)); };
            // (A slider's format keeps its %d, everything else has numbered places.)
            const bool format = std::string_view(phrase.english).find("%d") != std::string_view::npos;
            if (format ? kinds(words) != kinds(phrase.english) : places(words) != places(phrase.english)) fail("its places don't match, " + where);
            for (const char* at = words.data(); at < words.data() + words.size();) {
                unsigned letter = static_cast<unsigned char>(*at++);
                if (letter >= 0xC0) {
                    int more = letter >= 0xF0 ? 3 : letter >= 0xE0 ? 2 : 1;
                    letter &= 0x3Fu >> more;
                    for (; more && at < words.data() + words.size(); --more) letter = letter << 6 | (static_cast<unsigned char>(*at++) & 0x3Fu);
                }
                if (!font->IsGlyphInFont(static_cast<ImWchar>(letter))) fail("the menu's font has no U+" + std::to_string(letter) + " (decimal), " + where);
            }
        }
    }
    for (const auto& language : kLanguages)
        for (const char* at = language.name; *at; ++at)
            if (static_cast<unsigned char>(*at) > 0xC3) fail(std::string("a language's name beyond Latin-1: ") + language.name);
}

// The launcher's own words for the same thing (its table is another; "{N}" and "{T}" are its own places).
void test_as_the_launcher() {
#if defined(HAS_LAUNCHER_TEXT)
    std::size_t same = 0;
    for (const avf::text::Phrase& phrase : kPhrases)
        for (const qilin::launcher::LauncherPhrase& theirs : qilin::launcher::kLauncherPhrases) {
            if (std::string_view(phrase.english) != theirs.english) continue;
            ++same;
            for (std::size_t i = 0; i < phrase.other.size(); ++i)
                if (std::string_view(phrase.other[i]) != theirs.other[i])
                    fail(std::string("the launcher says \"") + theirs.other[i] + "\", " + kLanguages[i + 1].name + ": " + phrase.english);
        }
    check(same >= 4, "the launcher's phrases are compared");
#endif
}

void test_code(const std::filesystem::path& folder) {
    // What of menu.cpp's texts nobody reads on screen: a script's steps, files' names and endings, ImGui's
    // names of tables and columns without a heading, a report's text file.
    const std::set<std::string_view> unseen = {
        "sharing", "QILIN_EXPORT_NAME", "rb", "wb", "AVF_MENU", "open", "page", "press", "set", "expand", "scroll", "wait", "shot", "close",
        "import", "export", "unknown", "AV-Flipper QilinRecomp ", "graphics device: ", "render resolution: ", "game frames so far: ",
        " (the settings menu was open: the paused picture)\n", " (the game stopped drawing before capture completed)\n", "\n", "capture-", "captures",
        ".tar", "/frame_", ".png", ".log", "frames captured: ", "pictures left out for lack of memory: ", "/info.txt", "screenshots", "avf-",
        "pages", "ports", "Port", "Controller", "Now", "none", "bindings", "console", "Console", "Pressed by", "GCSAVE", ".gcs", "DATELGC_SAVE",
        ".sav", ".gci", "card", ".removed", "saves", "chosen-save", "%.1f fps  %.2f ms", "%d ms", "AMD FSR 3", "motion", "wheel", "cabinet", "fzero", "fzeroax", "display refresh: %.3f Hz\n",
        "frame times: %.1f fps (%.2f ms), 1%% low %.1f, 0.1%% low %.1f, worst %.1f ms over %u frames\n",
        // (the data folder's address, and the details copied for a report, which stay English)
        "file:", "file://", "file:///", "\nSystem: ", " threads, ", " MB\nGraphics: ", "\nDriver: ", "Window: ", ", full screen", ", render resolution ",
        "x\nSettings changed from the defaults: "};
    std::size_t shown = 0;
    std::string all;  // every text of the sources whose messages are in the table
    for (const char* name : {"menu.cpp", "main.cpp", "dvd.cpp", "card.cpp", "save_history.cpp", "settings.cpp", "boot.cpp"})
        for (const Literal& each : literals(source(folder / name))) all += with_places(each.text) + "\n";
    for (const char* name : {"restart.cpp", "../../host/src/ios.cpp", "../../host/src/display.cpp"})
        for (const Literal& each : literals(source(folder / name))) all += with_places(each.text) + "\n";

    for (const Literal& each : literals(source(folder / "menu.cpp"))) {
        if (each.before.ends_with("log(") || each.before.ends_with("#include ") || unseen.contains(each.text)) continue;
        if (!has_words(with_places(each.text)) || each.text.starts_with("%Y")) continue;
        ++shown;
        const std::string_view text = std::string_view(each.text).substr(0, each.text.find("##"));
        if (!covered(text) && !covered(with_places(text)))
            fail("no phrase in menu_phrases.inc for menu.cpp line " + std::to_string(each.line) + ": " + with_places(text));
    }
    check(shown > 250, "menu.cpp's texts are found");
    std::size_t notices = 0, pauses = 0;
    for (const Literal& each : literals(source(folder / "main.cpp"))) {
        if (!each.before.ends_with("notify(") && !each.before.ends_with("pause_note(") && !each.before.ends_with("say(")) continue;
        ++notices, pauses += each.before.ends_with("pause_note(");
        if (!covered(with_places(each.text))) fail("no phrase in menu_phrases.inc for main.cpp line " + std::to_string(each.line) + ": " + each.text);
    }
    check(notices >= 2 && pauses == 2, "main.cpp's notices are found, and what a pause says");
    {
        avf::Banner b;
        check(!b.any(0), "nothing said, nothing shown");
        b.say("the save wasn't written", 1000, 20'000), b.pause("paused");
        check(std::string(b.note(5000)) == "the save wasn't written" && std::string(b.paused()) == "paused", "a pause beside another word, which stays");
        b.pause("");
        check(std::string(b.note(5000)) == "the save wasn't written" && !*b.paused() && b.any(5000), "the game goes on: the word is still there");
        check(!b.any(21'000), "... for its time");
    }
    // Why a save couldn't be kept or restored: every reason, with the system's after it where it can follow.
    std::size_t reasons = 0;
    for (const Literal& each : literals(source(folder / "save_history.cpp"))) {
        if (!each.before.ends_with("fail(error, ")) continue;
        ++reasons;
        if (!covered(each.text) && !covered(each.text + ": 7")) fail("no phrase in menu_phrases.inc for save_history.cpp line " + std::to_string(each.line) + ": " + each.text);
    }
    check(reasons > 30, "save_history.cpp's reasons are found");
    // What the settings' own labels are called.
    for (const Literal& each : literals(source(folder / "settings.cpp")))
        for (const char* start : {"D-pad ", "Stick ", "C-stick ", "Left stick ", "Right stick ", "Pad ", "Mouse"})
            if (each.text.starts_with(start) && !covered(each.text) && each.text.size() > 6 && has_words(each.text.substr(4)) &&
                each.text != "Pad Start" && each.text != "Pad Back" && each.text != "Pad Guide" && each.text != "Pad Share" && !each.text.starts_with("Pad L") &&
                !each.text.starts_with("Pad R"))
                fail("no phrase in menu_phrases.inc for settings.cpp line " + std::to_string(each.line) + ": " + each.text);

    // (A setting's list of values is put together from its table: settings_test has a wrong value of each.)
    const auto choice = [](std::string_view text) { return text.starts_with("hud") || text.starts_with("fsr3 is ") || text.starts_with("output is "); };
    // A phrase the code no longer says: the longest piece between its places.
    for (const avf::text::Phrase& phrase : kPhrases) {
        const std::string_view english = phrase.english;
        std::string_view longest;
        for (std::size_t from = 0; from <= english.size();) {
            const std::size_t at = avf::text::next_place(english, from);
            const std::string_view piece = english.substr(from, at == std::string_view::npos ? at : at - from);
            if (piece.size() > longest.size()) longest = piece;
            if (at == std::string_view::npos) break;
            from = at + 3;
        }
        // (A message made from pieces has them apart in the source: 14 letters in a row are enough.)
        bool said = all.find(longest) != std::string::npos;
        for (std::size_t from = 0; !said && from + 14 <= longest.size(); ++from) said = all.find(longest.substr(from, 14)) != std::string::npos;
        if (!said && english != "%d%% of a frame" && !longest.starts_with(": 1 line") && !choice(english) && !longest.starts_with("Wheel hat "))
            fail(std::string("in menu_phrases.inc but no longer in the code: ") + phrase.english);
    }
}

// Whole messages as they are shown.
void test_messages() {
    const auto german = [](std::string_view text) { return avf::text::translate(Language::German, text); };
    const auto is = [](const std::string& got, const char* want) {
        if (got != want) fail("\"" + got + "\" should be \"" + want + "\"");
    };
    using avf::text::language_of;
    check(language_of("de_AT") == Language::German && language_of("es-419") == Language::Spanish && !language_of("ja") && !language_of("den"), "language_of");
    check(avf::text::translate(Language::English, "Close") == "Close", "English is left as it is");
    // (ImGui shows a label up to its first ##.)
    check(avf::widgets::named("#").starts_with("# ##"), "a key called # has its name on its button");
    is(german("Nobody translated this. The keyboard"), "Nobody translated this. Die Tastatur");
    is(german("Return moved here from Reset (console button) (player 2)."), "Return wurde von \"Reset (Knopf der Konsole)\" (Spieler 2) hierher verschoben.");
    is(german("Wheel hat 2 left moved here from Set level."), "Lenkrad-Steuerkreuz 2 links wurde von \"Als gerade festlegen\" hierher verschoben.");
    is(german("a.ini: 1 line didn't read and went back to the default:\n  line 7: [sound] has no 'bass' (volume output)"),
       "a.ini: 1 Zeile war nicht lesbar und steht wieder auf der Vorgabe:\n  Zeile 7: [sound] kennt kein 'bass' (volume output)");
    is(german("The save chosen to restore couldn't be restored (cannot restore save: Access is denied. (the request was set aside as r.txt; the next start plays the current save)): the saves are as they were."),
       "Der ausgew\xC3\xA4hlte Spielstand konnte nicht zur\xC3\xBC" "ckgeholt werden (der Spielstand l\xC3\xA4sst sich nicht zur\xC3\xBC" "ckholen: Access is denied. (die Anforderung liegt jetzt als r.txt beiseite; der n\xC3\xA4" "chste Start spielt mit dem jetzigen Spielstand)): Die Spielst\xC3\xA4nde sind, wie sie waren.");
    is(german("Super Monkey Ball stopped"), "Super Monkey Ball wurde beendet");
    is(german("Player 2: the stick would be at -5 across, 40 up"), "Spieler 2: Der Stick st\xC3\xBCnde bei -5 quer, 40 hoch");
    is(german("Not imported: a.sav wasn't imported: the card holds 127 files, all it can"),
       "Nicht importiert: a.sav wurde nicht importiert: die Karte enth\xC3\xA4lt 127 Dateien, mehr gehen nicht");
    is(german("Card A: 1 save, 250 of 251 blocks free"), "Karte A: 1 Spielstand, 250 von 251 Bl\xC3\xB6" "cken frei");
    is(german("Card A: x.y / Unknown date (no longer on the card) (1 of 2)"), "Karte A: x.y / Unbekanntes Datum (nicht mehr auf der Karte) (1 von 2)");
    is(german("The disc image a b.iso can't be read. It is damaged, or was removed, or the drive it is on stopped answering. To check it: qilin-disc verify \"a b.iso\" (5 bytes at 00000010: why)"),
       "Das Disc-Image a b.iso kann nicht gelesen werden. Es ist besch\xC3\xA4" "digt oder wurde entfernt, oder sein Laufwerk antwortet nicht mehr. Zum Pr\xC3\xBC" "fen: qilin-disc verify \"a b.iso\" (5 bytes at 00000010: why)");
    is(german("a.ini: 2 lines didn't read and went back to the default (the old file is a.ini.bad):\n  line 3: vsync is true or false"),
       "a.ini: 2 Zeilen waren nicht lesbar und stehen wieder auf der Vorgabe (die alte Datei ist a.ini.bad):\n  Zeile 3: vsync ist true oder false");
    // Card messages made from pieces in card.cpp: whole, none half in English.
    for (const char* text : {"The save a.gci isn't on the card: it is the same save as b.gci (a card holds one file of a name for each game). The file is left as it is.",
                             "The save a.gci isn't on the card: it doesn't fit on the card in slot A (251 blocks, 127 files). The file is left as it is.",
                             "Imported a.sav onto card B as a.gci (the save it replaced is in the previous saves).",
                             "Imported a.sav onto memory card B as a.gci (the original is kept as a.sav.imported).",
                             "The disk holding the memory card (C:/x) has only 1.0 MB free, so the game sees a fuller card than it is. Free some disk space to save.",
                             "The save wasn't written: its previous version couldn't be kept in save-backups (why). The save on the card is as it was."})
        for (std::size_t i = 1; i < kLanguages.size(); ++i) {
            const std::string got = avf::text::translate(static_cast<Language>(i), text);
            if (got.find("The ") != std::string::npos || got.find(" the ") != std::string::npos) fail("half in English: " + got);
        }
}

// The widgets' labels at a phone's width and at 1280x960, as the menu draws them: broken in lines
// (menu_widgets.hpp), so what can fail is a word wider than its place, or a label of too many lines.
void test_widths(const std::filesystem::path& folder) {
    const ImGuiStyle& st = ImGui::GetStyle();
    const std::vector<Literal> texts = literals(source(folder / "menu.cpp"));
    std::size_t measured = 0;
    for (const float width : {640.0f, 1280.0f}) {
        const float room = width - 2 * st.WindowPadding.x - st.ScrollbarSize;
        const float tick = ImGui::GetFrameHeight() + st.ItemInnerSpacing.x, button = 2 * st.FramePadding.x;
        for (std::size_t i = 0; i < kLanguages.size(); ++i) {
            avf::text::g_language = static_cast<Language>(i);
            const auto fits = [&](const std::string& label, float place, std::size_t most_lines) {
                const std::string whole = avf::widgets::named(label.c_str(), place);
                const std::string words = whole.substr(0, whole.find("###"));
                ++measured;
                if (std::size_t(std::count(words.begin(), words.end(), '\n')) >= most_lines || ImGui::CalcTextSize(words.c_str()).x > place)
                    fail("too wide at " + std::to_string(int(width)) + " (" + std::to_string(int(ImGui::CalcTextSize(words.c_str()).x)) + " of " +
                         std::to_string(int(place)) + ", in lines), " + kLanguages[i].name + ": " + words);
            };
            for (const Literal& each : texts) {
                if (width < 1000 && each.desktop) continue;
                const auto in = [&](const char* call) { return each.before.ends_with(std::string("ImGui::") + call + "("); };
                if (in("Checkbox") || in("RadioButton")) fits(each.text, room - tick, 2);
                else if (in("Button") || each.before.ends_with("if (button(")) fits(each.text, room - button, 2);
                else if (in("SliderInt") || in("SliderFloat") || in("BeginCombo") || in("Combo") || in("InputText"))
                    fits(each.text, room - room * 0.45f - st.ItemInnerSpacing.x, 3);
            }
            // The tabs and the two buttons at the top; the cards' table, whose names want at least a fifth of it.
            const auto w = [](const char* words) { return avf::widgets::CalcTextSize(words).x; };
            const float tabs = w("Controls") + w("Display") + w("Game") + 6 * st.FramePadding.x + 2 * st.ItemInnerSpacing.x;
            const float top = w("Close (Esc)") + w("Quit the game") + 4 * st.FramePadding.x + st.ItemSpacing.x;
            const float table = w("Blocks") + w("2004-01-01 12:00") + w("Export") + w("Delete") + 4 * st.FramePadding.x + st.ItemSpacing.x + 10 * st.CellPadding.x;
            const float ports = w("Player 4") + tick + w("Rumble") + 8 * st.CellPadding.x;
            for (const auto& [what, needs, of] : {std::tuple{"the tabs", tabs, room}, std::tuple{"Close and Quit", top, room},
                                                  std::tuple{"the saves' table", table, room * 0.8f}, std::tuple{"the ports' table", ports, room * 0.5f}})
                if (needs > of) fail(std::string("too wide at ") + std::to_string(int(width)) + " (" + std::to_string(int(needs)) + " of " + std::to_string(int(of)) + "), " + kLanguages[i].name + ": " + what);
        }
    }
    avf::text::g_language = Language::English;
    check(measured > 400, "menu.cpp's widgets are found");
}

// The names on the player's controller stand in for an Xbox 360 pad's (pad_words.hpp).
void test_button_names() {
    namespace say = avf::text;
    static constexpr say::ButtonWords kPad{"Create + Options"};
    const Language before = say::g_language.exchange(Language::English);
    say::g_buttons = &kPad;
    check(say::say("(controller: Back + Start)") == "(controller: Create + Options)", "a controller's own Back and Start");
    say::g_buttons = nullptr;
    check(say::say("Back + Start") == "Back + Start", "an Xbox 360 pad's names");
    say::g_language = before;
}

// A question's first answer takes the first press of a key or of a controller's button, though a mouse opened it.
void test_first_press() {
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad;
    io.BackendFlags |= ImGuiBackendFlags_HasGamepad;
    int kept = 0, gone = 0;
    const auto frames = [&](int count, bool ask = false) {
        for (; count; --count) {
            io.DeltaTime = 1.0f / 60;
            ImGui::NewFrame();
            ImGui::SetNextWindowPos(ImVec2(0, 0));
            ImGui::Begin("Asking", nullptr, ImGuiWindowFlags_NoDecoration);
            ImGui::Button("Beside");
            if (ask) avf::widgets::OpenPopup("Quit the game?");
            if (avf::widgets::BeginPopupModal("Quit the game?", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
                if (ImGui::Button("Keep")) ++kept, ImGui::CloseCurrentPopup();
                ImGui::SetItemDefaultFocus();
                ImGui::SameLine();
                if (ImGui::Button("Go")) ++gone, ImGui::CloseCurrentPopup();
                ImGui::EndPopup();
            }
            ImGui::End();
            ImGui::Render();
            for (ImTextureData* t : ImGui::GetPlatformIO().Textures)
                if (t->Status != ImTextureStatus_OK && t->Status != ImTextureStatus_Destroyed)
                    t->SetTexID(t->Status == ImTextureStatus_WantDestroy ? ImTextureID_Invalid : ImTextureID(1)), t->SetStatus(t->Status == ImTextureStatus_WantDestroy ? ImTextureStatus_Destroyed : ImTextureStatus_OK);
        }
    };
    for (const ImGuiKey press : {ImGuiKey_Enter, ImGuiKey_GamepadFaceDown})
        for (const bool beside : {false, true}) {
            const auto click = [&](float x, float y) {
                io.AddMousePosEvent(x, y), frames(2);
                io.AddMouseButtonEvent(0, true), frames(2), io.AddMouseButtonEvent(0, false), frames(2);
            };
            click(12, 12);  // (a mouse at work: no highlight)
            kept = gone = 0;
            frames(1, true), frames(3);
            if (beside) click(3, 350);
            io.AddKeyEvent(press, true), frames(2), io.AddKeyEvent(press, false), frames(2);
            check(kept == 1 && gone == 0, "a question's first answer takes the first press");
        }
}

}  // namespace

int main(int argc, char** argv) {
    if (argc != 2) {
        std::printf("usage: flipper_menu_text_test <flipper/src>\n");
        return 2;
    }
    // The menu's font and style as Menu's scale_style has them, with nothing drawn.
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr, io.LogFilename = nullptr;
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
    io.DisplaySize = ImVec2(640, 360);
    ImGuiStyle style;
    style.ScaleAllSizes(1.25f);
    style.FontScaleMain = 1.25f;
    ImGui::GetStyle() = style;
    ImGui::NewFrame();
    const std::filesystem::path folder = argv[1];
    test_table();
    test_as_the_launcher();
    test_code(folder);
    test_messages();
    test_button_names();
    test_widths(folder);
    ImGui::EndFrame();
    test_first_press();
    for (ImTextureData* t : ImGui::GetPlatformIO().Textures) t->SetTexID(ImTextureID_Invalid), t->SetStatus(ImTextureStatus_Destroyed);
    ImGui::DestroyContext();
    std::printf("%s: %zu phrases\n", g_failures ? "FAILED" : "ok", std::size(kPhrases));
    return g_failures ? 1 : 0;
}
