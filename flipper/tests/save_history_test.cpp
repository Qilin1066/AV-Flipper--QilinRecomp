#include "save_history.hpp"
#include <algorithm>
#include <chrono>
#include <fstream>
#include <iterator>
#include <cstdio>
#include <random>
#include <string>

namespace fs = std::filesystem;
int main() {
    fs::path folder = fs::temp_directory_path() / u8"avf-history-セーブ-é-";  // a name outside the code page
    folder += std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + "-" + std::to_string(std::random_device{}());
    const fs::path save = folder / "card-a" / "GEZE8P-save.gci";
    fs::create_directories(save.parent_path());
    int failures = 0;
    const auto check = [&](bool ok, const char* what) { std::printf("%s %s\n", ok ? "ok" : "FAIL", what); if (!ok) ++failures; };
    const auto write = [&](const std::string& text) { std::ofstream out(save, std::ios::binary); out << text; };
    const auto read = [&](const fs::path& path) { std::ifstream in(path, std::ios::binary); return std::string(std::istreambuf_iterator<char>(in), {}); };
    std::string error;
    for (int i = 0; i < 8; ++i) {
        write("version " + std::to_string(i));
        check(avf::backup_save(folder, save, error), "backup succeeds");
    }
#if defined(_WIN32)
    {
        // An old copy that can't be removed (held open by another program: an editor, a virus
        // scanner) doesn't refuse the save: the new copy is kept, and the old one goes at a later save.
        const fs::path history = folder / "save-backups/card-a/GEZE8P-save.gci.history";
        std::vector<fs::path> kept;
        for (const auto& e : fs::directory_iterator(history)) kept.push_back(e.path());
        std::sort(kept.begin(), kept.end());
        {
            std::ifstream held(kept.front(), std::ios::binary);  // (shared for reading and writing, not for deleting)
            write("while the oldest is held");
            check(held && avf::backup_save(folder, save, error), "a backup is made while the oldest copy can't be removed");
            check(fs::exists(kept.front()), "the held copy stays meanwhile");
        }
        write("after it is let go");
        check(avf::backup_save(folder, save, error) && !fs::exists(kept.front()) &&
                  std::distance(fs::directory_iterator(history), fs::directory_iterator()) == 5,
              "and goes at the next save");
    }
#endif
    {
        // A read-only save is kept (its copy made writable to flush it), not refused, so the game can
        // still delete it and a backup of it can be restored.
        write("read-only save");
        fs::permissions(save, fs::perms::owner_write | fs::perms::group_write | fs::perms::others_write, fs::perm_options::remove);
        check(avf::backup_save(folder, save, error), "a read-only save is kept");
        fs::permissions(save, fs::perms::owner_write, fs::perm_options::add);
    }
    auto backups = avf::save_backups(folder);
    check(backups.size() == 5, "history bounded to five per save");
    const auto selected = backups.back().file; // oldest retained: exercises pruning during restore
    const std::string selected_data = read(selected);
    write("current save");
    const fs::path old_temporary = folder / "restore-save.txt.tmp";
    fs::create_directory(old_temporary);
    check(avf::request_save_restore(folder, selected, error), "restore request queued");
    check(read(save) == "current save", "queued restore leaves running game's save untouched");
    fs::path neighboring_save = save;
    neighboring_save += ".restore.tmp";
    std::ofstream(neighboring_save, std::ios::binary) << "another save";
    fs::path occupied_stage = save;
    occupied_stage += ".stage0";
    fs::create_directory(occupied_stage);
    std::ofstream(occupied_stage / "save", std::ios::binary) << "already there";
    fs::path occupied_file = save;
    occupied_file += ".stage1";
    std::ofstream(occupied_file, std::ios::binary) << "also there";
    fs::last_write_time(selected, fs::file_time_type::clock::now() - std::chrono::hours(48));
    check(avf::apply_save_restore(folder, error) && read(save) == selected_data, "restore applied before next boot");
    check(fs::file_time_type::clock::now() - fs::last_write_time(save) < std::chrono::hours(1),
          "a restored save is the one written last (of two copies on a card, the game uses that)");
    fs::path owned_stage = save;
    owned_stage += ".stage2";
    check(read(neighboring_save) == "another save" && read(occupied_stage / "save") == "already there" &&
              read(occupied_file) == "also there" && !fs::exists(owned_stage),
          "restore preserves neighboring files and removes only its own stage");
    bool current_preserved = false;
    for (const auto& item : avf::save_backups(folder)) current_preserved |= read(item.file) == "current save";
    check(current_preserved, "pre-restore save can be recovered");
    check(!fs::exists(folder / "restore-save.txt"), "completed restore request removed");
    check(fs::is_directory(old_temporary), "queueing a restore leaves a pre-existing staging path alone");
    check(!avf::request_save_restore(folder, folder / "../outside.bak", error), "outside path rejected");
    { std::ofstream invalid(folder / "restore-save.txt"); invalid << "../../outside.bak\n"; }
    check(!avf::apply_save_restore(folder, error) && read(save) == selected_data, "bad request cannot modify current save");
    check(!fs::exists(folder / "restore-save.txt") && fs::exists(folder / "restore-save.failed.txt") &&
              avf::apply_save_restore(folder, error),
          "a failed request is set aside: the next start isn't stopped by it again");
    // A request edited on Windows: a byte-order mark and CR LF.
    write("current again");
    const auto second = avf::save_backups(folder).front().file;
    const std::string second_data = read(second);
    check(avf::request_save_restore(folder, second, error), "second restore request queued");
    {
        const std::string line = read(folder / "restore-save.txt");
        std::ofstream edited(folder / "restore-save.txt", std::ios::binary);
        edited << "\xEF\xBB\xBF" << line.substr(0, line.size() - 1) << "\r\n";
    }
    check(avf::apply_save_restore(folder, error) && read(save) == second_data, "request with a byte-order mark and CR LF applied");
    { std::ofstream huge(folder / "restore-save.txt", std::ios::binary); huge << std::string(2000, 'a') << '\n'; }
    check(!avf::apply_save_restore(folder, error), "oversized request refused");
#if defined(_WIN32)
    { std::ofstream malformed(folder / "restore-save.txt", std::ios::binary); malformed << "\xC3\x28\n"; }
    check(!avf::apply_save_restore(folder, error) && !fs::exists(folder / "restore-save.txt"),
          "a restore request with an invalid UTF-8 path is set aside");
#endif
    fs::remove(folder / "restore-save.txt");
    // A stale staging file from an interrupted operation is never offered as a backup.
    { fs::path tmp = backups.front().file; tmp += ".tmp"; std::ofstream partial(tmp); partial << "partial"; }
    check(avf::save_backups(folder).size() == 5, "incomplete backups ignored");
    fs::create_directories(folder / "save-backups/card-a/blocked.gci.history");
    const fs::path blocked = folder / "card-a" / "blocked.gci";
    fs::create_directory(blocked);
    check(!avf::backup_save(folder, blocked, error), "non-file destination reports failure");
    // Only the memory cards' files have a history, and only they can be restored over.
    { std::ofstream settings(folder / "settings.ini"); settings << "x"; }
    check(!avf::backup_save(folder, folder / "settings.ini", error), "a file outside the cards is refused");
    fs::create_directories(folder / "save-backups/elsewhere/file.history");
    { std::ofstream stray(folder / "save-backups/elsewhere/file.history/00000000000000000001-000000.bak"); stray << "x"; }
    check(avf::save_backups(folder).size() == 5, "a backup that would restore outside the cards is not offered");
    check(!avf::request_save_restore(folder, folder / "save-backups/elsewhere/file.history/00000000000000000001-000000.bak", error),
          "nor accepted");
    check(avf::save_backups(folder).front().label.starts_with("Card A: GEZE8P-save / "), "labels name the card and the file");
    {
        // The clock set back: a new copy is named after the newest kept, so the pruning doesn't take it at once.
        for (int i = 0; i < 5; ++i)
            std::ofstream(folder / "save-backups" / "card-a/GEZE8P-save.gci.history" /
                          ("00007258118400000000-00000" + std::to_string(i) + ".bak"), std::ios::binary) << "from 2200";
        write("after the clock went back");
        check(avf::backup_save(folder, save, error), "a backup with the clock set back");
        bool kept = false;
        for (const auto& item : avf::save_backups(folder)) kept |= read(item.file) == "after the clock went back";
        check(kept, "is kept, not pruned at once as the oldest");
        const auto by_clock = avf::save_backups(folder);
        check(!by_clock.empty() && read(by_clock.front().file) == "after the clock went back" && by_clock.front().label.find("2200-") == std::string::npos,
              "is offered first, under the date it was made at and not the one it is named by");
        // A copy cut short by a crash left its .tmp under the name the set-back clock gives next.
        std::ofstream(folder / "save-backups" / "card-a/GEZE8P-save.gci.history" / "00007258118400000002-000000.bak.tmp", std::ios::binary) << "cut short";
        write("after a copy was cut short");
        check(avf::backup_save(folder, save, error), "a backup where a crash left a copy under its name");
        check(!fs::exists(folder / "save-backups" / "card-a/GEZE8P-save.gci.history" / "00007258118400000002-000000.bak.tmp"), "the leftover is gone");
    }
    {
        // Copies cut short under names that never come round again go at the next start, unless recent.
        const fs::path history = folder / "save-backups" / "card-a/GEZE8P-save.gci.history";
        const fs::path stale = history / "00000000000000000001-000000.bak.tmp", recent = history / "00000000000000000002-000000.bak.tmp";
        const fs::path other = history / "notes.tmp";
        for (const fs::path& path : {stale, recent, other}) std::ofstream(path, std::ios::binary) << "cut short";
        fs::last_write_time(stale, fs::file_time_type::clock::now() - std::chrono::hours(1));
        fs::last_write_time(other, fs::file_time_type::clock::now() - std::chrono::hours(1));
        const size_t before = avf::save_backups(folder).size();
        check(avf::apply_save_restore(folder, error), "a start with no restore request");
        check(!fs::exists(stale), "an old copy cut short is removed at the start");
        check(fs::exists(recent), "a recent one stays (it may be being written)");
        check(fs::exists(other), "a file that isn't a backup copy stays");
        check(avf::save_backups(folder).size() == before, "the backups themselves stay");
    }
    {
        const fs::path request = folder / "restore-save.txt";
        const fs::path failed = folder / "restore-save.failed.txt";
        const std::string earlier_failure = "previous failure";
        std::ofstream(failed, std::ios::binary) << earlier_failure;
        fs::create_directory(request);
        std::ofstream(request / "notes", std::ios::binary) << "keep";
        check(!avf::apply_save_restore(folder, error) && error == "restore request is not a regular file" &&
                  read(request / "notes") == "keep" && read(failed) == earlier_failure,
              "a directory at the request path stays in place");
        fs::remove(request / "notes");
        fs::remove(request);
        fs::remove(failed);

        fs::create_directory(failed);
        std::ofstream(request, std::ios::binary) << "invalid request";
        bool set_aside = false;
        check(!avf::apply_save_restore(folder, error) && fs::is_directory(failed) && !fs::exists(request),
              "a quarantine name already taken (here by a folder) stays as it is");
        for (const auto& e : fs::directory_iterator(folder))
            set_aside |= e.path().filename().string().starts_with("restore-save.failed.") && e.is_regular_file() &&
                         read(e.path()) == "invalid request";
        check(set_aside, "and the request is set aside under a name of its own, not over an earlier failure's record");
        fs::remove(failed);

        check(avf::apply_save_restore(folder, error) && error.empty(),
              "a start with no request clears earlier restore errors");
    }
    {
        const fs::path test_folder = avf::card_data_folder(folder / "ordering");
        const fs::path history = test_folder / "save-backups" / "card-a";
        const fs::path a = history / "a.history" / "00000000000000000001-000000.bak";
        const fs::path z = history / "z.history" / a.filename();
        fs::create_directories(a.parent_path());
        fs::create_directories(z.parent_path());
        std::ofstream(a, std::ios::binary) << "first";
        std::ofstream(z, std::ios::binary) << "second";
        const auto sorted = avf::save_backups(test_folder);
        check(sorted.size() == 2 && sorted[0].file == z && sorted[1].file == a,
              "backups with matching timestamps have a stable path order");
    }
    {
        // A save written again unchanged (each session that writes the card keeps a copy) doesn't
        // push the history out with copies of the same bytes.
        const fs::path test_folder = folder / "unchanged";
        const fs::path file = test_folder / "card-a" / "GEZE8P-save.gci";
        fs::create_directories(file.parent_path());
        for (int i = 0; i < 5; ++i) {
            std::ofstream(file, std::ios::binary) << "version " << i;
            avf::backup_save(test_folder, file, error);
        }
        const auto before = avf::save_backups(test_folder);
        for (int i = 0; i < 3; ++i) check(avf::backup_save(test_folder, file, error), "a backup of an unchanged save succeeds");
        const auto after = avf::save_backups(test_folder);
        check(before.size() == 5 && after.size() == 5 && after.back().file == before.back().file,
              "an unchanged save makes no new copy, and the oldest is kept");
#if defined(_WIN32)
        // A restore that fails (the save held open by another program) takes its copy of the present
        // save back out and prunes nothing: the history is as it was.
        std::ofstream(file, std::ios::binary) << "the present save";
        check(avf::request_save_restore(test_folder, after[2].file, error), "a restore is queued");
        {
            std::ifstream held(file, std::ios::binary);  // (shared for reading and writing, not for deleting)
            check(held && !avf::apply_save_restore(test_folder, error), "a restore over a save held open fails");
        }
        const auto later = avf::save_backups(test_folder);
        bool same = later.size() == after.size();
        for (size_t i = 0; same && i < later.size(); ++i) same = later[i].file == after[i].file;
        check(same, "a failed restore leaves the history as it was");
#endif
    }
    {
        // A renamed save takes its history with it, beside what the new name has of its own.
        const fs::path root = folder / "renamed", from = root / "card-a" / "GMBE8P-old.gci", to = root / "card-a" / "GMBE8P-new.gci";
        fs::create_directories(from.parent_path());
        for (int i = 0; i < 3; ++i) {
            std::ofstream(from, std::ios::binary) << "old " << i;
            avf::backup_save(root, from, error);
        }
        const fs::path old_history = root / "save-backups/card-a/GMBE8P-old.gci.history", new_history = root / "save-backups/card-a/GMBE8P-new.gci.history";
        const fs::path same_name = fs::directory_iterator(old_history)->path().filename();
        fs::create_directories(new_history);
        std::ofstream(new_history / same_name, std::ios::binary) << "deleted before";
        check(avf::move_save_history(root, from, to, error) && !fs::exists(old_history), "a renamed save's history moves");
        check(std::distance(fs::directory_iterator(new_history), fs::directory_iterator()) == 4 && read(new_history / same_name) == "deleted before",
              "beside the new name's own, neither written over");
        check(avf::move_save_history(root, from, to, error), "a save without a history has none to move");
        check(!avf::move_save_history(root, root / "elsewhere" / "x.gci", to, error), "and only a card's files have one");
    }
    {
        // F-Zero AX's licence cards lie in the user folder itself.
        const fs::path root = folder / "arcade", card = root / "licence-card.bin", aside = root / "licence-card-1.bin";
        fs::create_directories(root);
        std::ofstream(card, std::ios::binary) << "forty plays";
        check(avf::backup_save(root, card, error), "a licence card has a history");
        std::ofstream(card, std::ios::binary) << "thirty-nine";
        auto kept = avf::save_backups(root);
        check(kept.size() == 1 && kept[0].label.starts_with("Arcade: licence-card / "), "which says that it is one");
        check(!kept.empty() && avf::request_save_restore(root, kept[0].file, error) && avf::apply_save_restore(root, error) && read(card) == "forty plays",
              "and can be put back");
        fs::rename(card, aside);
        check(avf::move_save_history(root, card, aside, error), "one moved aside takes it along");
        kept = avf::save_backups(root);
        check(kept.size() == 2 && kept[0].label.starts_with("Arcade: licence-card-1 / ") && !kept[0].label.contains("no longer"), "under its new name");
        bool refused = true;
        for (const char* other : {"licence-card-.bin", "licence-card-x.bin", "licence-cards.bin", "arcade-rankings.bin.tmp", "arcade.bin", "settings.ini"}) {
            std::ofstream(root / other, std::ios::binary) << "x";
            refused = refused && !avf::backup_save(root, root / other, error);
        }
        check(refused, "no other file of the folder has");
        for (const char* memory : {"arcade-rankings.bin", "arcade-backup.bin"}) {
            const fs::path file = root / memory;
            fs::path stage = file;
            stage += ".stage0";
            std::ofstream(file, std::ios::binary) << "last week";
            check(avf::backup_save(root, file, error), "the cabinet's memories have one");
            std::ofstream(file, std::ios::binary) << "today";
            fs::create_directories(stage);
            fs::last_write_time(stage, fs::file_time_type::clock::now() - std::chrono::hours(1));
            kept = avf::save_backups(root);
            check(!kept.empty() && kept[0].label.starts_with("Arcade: arcade-") && avf::request_save_restore(root, kept[0].file, error) &&
                      avf::apply_save_restore(root, error) && read(file) == "last week" && !fs::exists(stage),
                  "are put back from it, and an old staging folder goes");
            fs::remove(file);
            kept = avf::save_backups(root);
            check(!kept.empty() && kept[0].label.contains("(no longer there)"), "one deleted is said to be");
        }
    }
    {
        // A restore chosen, then a save made before the restart (the reset lets a write finish): the
        // chosen copy, the oldest, isn't pruned by that save's backup, and the restore finds it.
        const fs::path test_folder = folder / "pending";
        const fs::path file = test_folder / "card-a" / "GMBE8P-save.gci";
        fs::create_directories(file.parent_path());
        for (int i = 0; i < 5; ++i) {
            std::ofstream(file, std::ios::binary) << "pending " << i;
            avf::backup_save(test_folder, file, error);
        }
        const fs::path chosen = avf::save_backups(test_folder).back().file;
        const std::string chosen_data = read(chosen);
        check(avf::request_save_restore(test_folder, chosen, error), "the oldest copy is chosen");
        std::ofstream(file, std::ios::binary) << "saved before the restart";
        check(avf::backup_save(test_folder, file, error) && fs::exists(chosen), "a save meanwhile keeps the chosen copy");
        check(avf::apply_save_restore(test_folder, error) && read(file) == chosen_data, "and the restore puts it back");
        check(avf::save_backups(test_folder).size() == 5, "the history is five copies again once it's done");
    }
    {
        // A restore's staging folder that a crash left beside the save goes at a later start, once old.
        const fs::path test_folder = folder / "stages";
        const fs::path file = test_folder / "card-a" / "GMBE8P-save.gci";
        fs::create_directories(file.parent_path());
        std::ofstream(file, std::ios::binary) << "the save";
        fs::path stale = file, recent = file, other = test_folder / "card-a" / "keep.stagehand";
        stale += ".stage3";
        recent += ".stage4";
        for (const fs::path& stage : {stale, recent, other}) {
            fs::create_directories(stage);
            std::ofstream(stage / "save", std::ios::binary) << "staged";
        }
        fs::last_write_time(stale, fs::file_time_type::clock::now() - std::chrono::hours(1));
        fs::last_write_time(other, fs::file_time_type::clock::now() - std::chrono::hours(1));
        check(avf::apply_save_restore(test_folder, error), "a start with no request");
        check(!fs::exists(stale) && fs::exists(recent / "save") && fs::exists(other / "save") && read(file) == "the save",
              "an old staging folder is removed; a recent one, another folder and the save stay");
    }
    {
        // A start cut short in the middle of a restore, at each place it can be: what is done isn't
        // done again over a save played since, and what isn't is finished.
        const auto put = [](const fs::path& path, const std::string& text) { std::ofstream(path, std::ios::binary) << text; };
        for (const char* place : {"renamed", "staged", "played on", "unprepared", "stage gone", "both files missing"}) {
            const std::string where = place;
            const fs::path root = folder / ("interrupted " + where), file = root / "card-a" / "GMBE8P-save.gci";
            const fs::path applying = root / "restore-save.applying.txt";
            fs::path stage = file;
            stage += ".stage0";
            fs::create_directories(file.parent_path());
            put(file, "older");
            check(avf::backup_save(root, file, error), "a copy to restore");
            const fs::path backup = avf::save_backups(root)[0].file;
            const std::string line = backup.lexically_relative(avf::card_data_folder(root) / "save-backups").generic_string();
            put(file, "the present save");
            const std::string before = std::to_string(fs::file_size(file)) + "/" +
                                       std::to_string(static_cast<long long>(fs::last_write_time(file).time_since_epoch().count()));
            if (where == "unprepared") {
                put(applying, line + "\n");
            } else {
                put(applying, line + "\nstage 0 " + before + "\n");
                if (where != "stage gone") fs::create_directories(stage);
                if (where == "staged" || where == "played on") put(stage / "save", "older");
                if (where == "played on" || where == "renamed") put(file, "played since then");
                if (where == "both files missing") fs::remove(file);
                if (where != "stage gone") fs::last_write_time(stage, fs::file_time_type::clock::now() - std::chrono::hours(1));
            }
            const std::string now = read(file);
            const bool finished = where == "renamed" || where == "staged";
            const bool restored = avf::apply_save_restore(root, error);
            check(restored == finished, ("a restore cut short is told right: " + where + " " + error).c_str());
            check(read(file) == (where == "staged" ? "older" : now), "and the save is the right one");
            if (where == "both files missing") check(!fs::exists(file) && error.find("live save") != std::string::npos,
                "a missing staging file and missing live save cannot be mistaken for a completed restore");
            check(!fs::exists(applying) && !fs::exists(stage), "nothing of it is left to be done again");
            put(file, "played on further");
            check(avf::apply_save_restore(root, error) && read(file) == "played on further", "the start after it leaves the save alone");
        }
    }
    {
        // A request left over by a start that couldn't remove it gives way to the next choice.
        const fs::path root = folder / "next choice", file = root / "card-a" / "GMBE8P-save.gci";
        fs::create_directories(file.parent_path());
        std::ofstream(file, std::ios::binary) << "one";
        check(avf::backup_save(root, file, error), "a copy to restore");
        std::ofstream(root / "restore-save.applying.txt", std::ios::binary) << "left over";
        std::ofstream(file, std::ios::binary) << "two";
        check(avf::request_save_restore(root, avf::save_backups(root)[0].file, error) && !fs::exists(root / "restore-save.applying.txt") &&
                  avf::apply_save_restore(root, error) && read(file) == "one",
              "a new choice replaces what a start left over");
    }
    fs::remove_all(folder);
    return failures ? 1 : 0;
}
