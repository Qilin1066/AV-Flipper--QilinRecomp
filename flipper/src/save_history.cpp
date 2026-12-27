#include "save_history.hpp"
#include "file_time.hpp"
#include "qilin/path.hpp"
#include "qilin/rt/file.hpp"
#include <utility>
#include <locale>
#include <cstdint>
#include <algorithm>
#include <array>
#include <map>
#include <charconv>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iomanip>
#include <iterator>
#include <limits>
#include <sstream>
#include <string_view>
#include <stdexcept>
#include <system_error>
#include <ctime>

namespace avf {
namespace fs = std::filesystem;
namespace {
constexpr size_t kRestoreRequestBytes = 1024;
constexpr const char* kPending = "restore-save.txt";            // chosen in the menu
constexpr const char* kApplying = "restore-save.applying.txt";  // taken up by a start, not finished

bool is_backup_entry(const fs::directory_entry& entry) {
    std::error_code ec;
    return entry.path().extension() == ".bak" && fs::is_regular_file(entry.symlink_status(ec));
}

constexpr size_t kKeep = 5;
constexpr const char* kSuffix = ".history";
bool fail(std::string& error, const std::string& text, const std::error_code& ec = {}) {
    error = text + (ec ? ": " + ec.message() : ""); return false;
}
bool relative_safe(const fs::path& path) {
    if (path.empty() || path.is_absolute() || path.has_root_name()) return false;
    for (const auto& part : path)
        if (part == "." || part == ".." || qilin::utf8_path(part).find_first_of("\\:") != std::string::npos) return false;
    return true;
}
// Reject symlinks in either the history or the destination, not just '..'.
bool plain_path(const fs::path& root, const fs::path& relative) {
    if (!relative_safe(relative)) return false;
    std::error_code ec;
    fs::path at = root;
    if (fs::is_symlink(fs::symlink_status(root, ec))) return false;
    for (const auto& part : relative) {
        at /= part;
        ec.clear();
        const auto status = fs::symlink_status(at, ec);
        if (fs::is_symlink(status)) return false;
        if (ec && ec != std::errc::no_such_file_or_directory) return false;
    }
    return true;
}
bool copy_flushed(const fs::path& from, const fs::path& to, std::string& error) {
    std::error_code ec;
    // Held by another program for a moment: waited for, and kept open so that it isn't held again before the
    // copy. (copy_file's own error can't be told by: the libraries name it differently.) The save that needed
    // this copy first was refused.
    FILE* const source = qilin::rt::open_file_waiting(from, "rb");
    fs::copy_file(from, to, fs::copy_options::none, ec);
    if (source) std::fclose(source);
    if (ec) { const auto reason = ec; fs::remove(to, ec); return fail(error, "cannot copy save", reason); }
    // The copy is this program's to flush, whatever the save's own permissions: a read-only save (or
    // backup) was copied read-only and couldn't be opened to flush, so it could be neither kept (nor
    // then deleted by the game) nor restored.
    fs::permissions(to, fs::perms::owner_write, fs::perm_options::add, ec);
    FILE* f = qilin::rt::open_file_waiting(to, "r+b");
    if (!f) { fs::remove(to, ec); return fail(error, "cannot flush save copy"); }
    bool ok = qilin::rt::sync_file(f);
    ok = std::fclose(f) == 0 && ok;
    if (!ok) { fs::remove(to, ec); return fail(error, "save copy flush/close failed"); }
    return true;
}
// F-Zero AX's licence cards (triforce.cpp): licence-card.bin, and licence-card-<n>.bin for those moved aside.
bool licence_card(const fs::path& relative) {
    if (relative.has_parent_path()) return false;
    const std::string text = qilin::utf8_path(relative);
    std::string_view name = text;
    if (!name.starts_with("licence-card") || !name.ends_with(".bin")) return false;
    name.remove_prefix(std::string_view("licence-card").size());
    name.remove_suffix(std::string_view(".bin").size());
    if (name.empty()) return true;
    return name.size() >= 2 && name.size() <= 4 && name[0] == '-' && name.find_first_not_of("0123456789", 1) == name.npos;
}
// Those, and the cabinet's own memories (triforce.cpp): the rankings and the battery-backed settings.
bool arcade_file(const fs::path& relative) {
    return relative == "arcade-rankings.bin" || relative == "arcade-backup.bin" || licence_card(relative);
}
// A save lives on a memory card: <folder>/card-a or card-b (card.cpp), one host file each; or is the arcade's.
bool on_a_card(const fs::path& relative) {
    if (arcade_file(relative)) return true;
    const auto first = relative.begin();
    return first != relative.end() && (*first == "card-a" || *first == "card-b") && std::next(first) != relative.end();
}
bool backup_paths(const fs::path& folder, const fs::path& backup, fs::path& relative, fs::path& target, std::string& error, bool require_file = true) {
    const fs::path history = folder / "save-backups";
    relative = backup.lexically_relative(history);
    if (!plain_path(history, relative) || backup.extension() != ".bak") return fail(error, "invalid backup path");
    std::string parent = qilin::utf8_path(relative.parent_path().filename());
    if (!parent.ends_with(kSuffix)) return fail(error, "invalid backup directory");
    parent.resize(parent.size() - std::char_traits<char>::length(kSuffix));
    const fs::path destination = relative.parent_path().parent_path() / qilin::native_path(parent);
    if (!on_a_card(destination) || !plain_path(folder, destination)) return fail(error, "invalid save destination");
    target = folder / destination;
    std::error_code ec;
    if (require_file && !fs::is_regular_file(backup, ec)) return fail(error, "backup is missing", ec);
    return true;
}
// Whether two files hold the same bytes (a save and its newest backup).
bool same_save(const fs::path& a, const fs::path& b) {
    std::error_code ec;
    const auto size = fs::file_size(a, ec);
    if (ec || fs::file_size(b, ec) != size || ec) return false;
    std::ifstream left(a, std::ios::binary), right(b, std::ios::binary);
    if (!left || !right) return false;
    std::array<char, 16384> x, y;
    for (;;) {
        left.read(x.data(), x.size());
        right.read(y.data(), y.size());
        const auto count = left.gcount();
        if (left.bad() || right.bad() || right.gcount() != count || !std::equal(x.begin(), x.begin() + count, y.begin())) return false;
        if (left.eof() || right.eof()) return left.eof() && right.eof();
        if (!left || !right) return false;
    }
}

// The second line a start adds to the request it has taken up, once the copy to put back lies in its staging
// folder (<save>.stage<n>/save): that folder's number, and the save as it was then ("-" for none, or
// its size and time). The copy is renamed out of that folder over the save, so a folder without it
// proves that the save has been put back, whatever else a crash cut short.
struct Prepared {
    std::string stage;  // empty: no such line
    std::string before;
};
std::string save_state(const fs::path& save) {
    std::error_code ec;
    if (fs::symlink_status(save, ec).type() == fs::file_type::not_found) return "-";
    const auto size = fs::file_size(save, ec);
    if (ec) return "?";
    const auto written = fs::last_write_time(save, ec);
    if (ec) return "?";
    return std::to_string(size) + "/" + std::to_string(static_cast<long long>(written.time_since_epoch().count()));
}
fs::path stage_path(const fs::path& target, const std::string& number) {
    fs::path stage = target;
    stage += ".stage" + number;
    return stage;
}

// The backup a restore request (kPending or kApplying) names, as apply_request reads it; false
// (and why) when there is none, or it can't be read.
bool read_request(const fs::path& request, fs::path& backup, std::string& error, Prepared* prepared = nullptr) {
    const fs::path folder = request.parent_path();
    const size_t most = kRestoreRequestBytes + (prepared ? 96 : 0);
    std::string name;
    {
        // Closed before the request is removed at the end: Windows won't
        // delete a file that is still open. A request is one line of at most
        // 1024 bytes; one saved by a Windows editor may start with a UTF-8
        // byte-order mark and end with CR LF.
        std::ifstream in(request, std::ios::binary);
        if (!in) return fail(error, "cannot open the restore request");
        name.resize(most + 1);
        in.read(name.data(), std::streamsize(name.size()));
        if (in.bad()) return fail(error, "cannot read the restore request");
        name.resize(static_cast<size_t>(in.gcount()));
        if (name.size() > most) return fail(error, "the restore request is longer than 1024 bytes");
    }
    if (name.starts_with("\xEF\xBB\xBF")) name.erase(0, 3);
    if (name.ends_with('\n')) name.pop_back();
    if (name.ends_with('\r')) name.pop_back();
    if (const size_t split = name.find('\n'); prepared && split != std::string::npos) {
        std::string_view record = std::string_view(name).substr(split + 1);
        constexpr std::string_view start = "stage ";
        const size_t space = record.find(' ', start.size());
        if (!record.starts_with(start) || space == record.npos || space == start.size() || space > start.size() + 5 ||
            record.substr(start.size(), space - start.size()).find_first_not_of("0123456789") != record.npos)
            return fail(error, "invalid restore request");
        prepared->stage = record.substr(start.size(), space - start.size());
        prepared->before = record.substr(space + 1);
        name.resize(split);
        if (name.ends_with('\r')) name.pop_back();
    }
    if (name.empty() || name.find_first_of(std::string_view("\r\n\0", 3)) != std::string::npos) return fail(error, "invalid restore request");
    try {
        backup = folder / "save-backups" / qilin::native_path(name).make_preferred();  // (written with "/", which parts nothing in a card_data_folder)
    } catch (const std::system_error& e) {
        return fail(error, "invalid UTF-8 in restore request", e.code());
    } catch (const std::runtime_error&) {
        return fail(error, "invalid UTF-8 in restore request");
    }
    return true;
}

// The copies past the newest five go, as far as they can: the new copy is kept already, and an
// old one that can't be removed (held open by another program, say) mustn't refuse the save it
// was made for (and every later one); it is tried again at the next. The copy a restore request
// waits to put back is kept whatever its age: a save written between the choice and the restart
// (the reset lets one finish) pushed the oldest copy out, and the restore then found its backup gone.
void prune(const fs::path& folder, const fs::path& dir) {
    std::error_code ec;
    std::vector<fs::path> backups;
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec))
        if (is_backup_entry(*it)) backups.push_back(it->path());
    if (backups.size() <= kKeep) return;
    std::sort(backups.begin(), backups.end());
    fs::path pending, applying;
    std::string ignored;
    Prepared prepared;
    if (fs::is_regular_file(fs::symlink_status(folder / kPending, ec)) && !read_request(folder / kPending, pending, ignored)) pending.clear();
    if (fs::is_regular_file(fs::symlink_status(folder / kApplying, ec)) && !read_request(folder / kApplying, applying, ignored, &prepared))
        applying.clear();
    const auto chosen = [&](const fs::path& backup, const fs::path& selected) {
        return !selected.empty() && fs::equivalent(backup, selected, ec);
    };
    for (size_t i = 0; i + kKeep < backups.size(); ++i)
        if (!chosen(backups[i], pending) && !chosen(backups[i], applying)) fs::remove(backups[i], ec);
}

// A copy of `file` into its history (`dir`), unpruned; `created` is the new copy, or empty when the
// save is the same as the newest copy kept already (each session that writes the card makes one:
// identical ones would push the real history out).
bool make_snapshot(const fs::path& folder, const fs::path& file, fs::path& dir, fs::path& created, std::string& error) {
    created.clear();
    const fs::path relative = file.lexically_relative(folder);
    if (!on_a_card(relative) || !plain_path(folder, relative)) return fail(error, "invalid save path");
    std::error_code ec;
    if (!fs::is_regular_file(file, ec)) return fail(error, "save is not a regular file", ec);
    const fs::path history_root = folder / "save-backups";
    fs::path history_relative = relative;
    history_relative += kSuffix;
    if (!plain_path(history_root, history_relative)) return fail(error, "invalid history path");
    dir = history_root / history_relative;
    fs::create_directories(dir, ec);
    if (ec) return fail(error, "cannot create save history", ec);
    // Named by the time, so that the names sort in the order the copies were made and pruning takes
    // the oldest. A clock set back (by hand, a flat CMOS battery) would name a new copy before the
    // ones kept, and the pruning below would take it at once: it is named after the newest instead.
    long long ticks = std::max<long long>(
        0, std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::system_clock::now().time_since_epoch()).count());
    fs::path latest;
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        if (!is_backup_entry(*it)) continue;
        if (latest.empty() || it->path().filename() > latest.filename()) latest = it->path();
        const std::string kept = qilin::utf8_path(it->path().filename());
        long long stamp = 0;
        if (kept.size() <= 20) continue;
        const auto read = std::from_chars(kept.data(), kept.data() + 20, stamp);
        if (read.ec == std::errc() && read.ptr == kept.data() + 20 && stamp < std::numeric_limits<long long>::max())
            ticks = std::max(ticks, stamp + 1);
    }
    if (ec) return fail(error, "cannot list the save's backups", ec);
    if (!latest.empty() && same_save(file, latest)) return true;
    fs::path destination, temporary;
    for (unsigned sequence = 0;; ++sequence) {
        if (sequence > 999999) return fail(error, "no free backup name");
        std::ostringstream name;
        name.imbue(std::locale::classic());
        name << std::setw(20) << std::setfill('0') << ticks << '-' << std::setw(6) << sequence << ".bak";
        destination = dir / name.str();
        const bool exists = fs::exists(destination, ec);
        if (ec) return fail(error, "cannot inspect a backup name", ec);
        if (exists) continue;
        // A copy cut short (a crash, a power cut) leaves its .tmp, which copy_file won't write over:
        // with the clock set back the same name comes round again. The leftover goes; if it can't
        // (held open), the next name is taken.
        temporary = destination; temporary += ".tmp";
        fs::remove(temporary, ec);
        if (!ec) break;
    }
    if (!copy_flushed(file, temporary, error)) return false;
    qilin::rt::rename_file(temporary, destination, ec);
    if (ec) { const auto reason = ec; fs::remove(temporary, ec); return fail(error, "cannot commit save backup", reason); }
    created = destination;
    error.clear(); return true;
}
}  // namespace

fs::path card_data_folder(const fs::path& folder) {
#if defined(_WIN32)
    // (120 characters are room for "save-backups", the card, a save's name, ".history" and a backup's own name.)
    const auto long_form = [](const fs::path& p) { return p.native().starts_with(L"\\\\?\\") || p.native().starts_with(L"\\\\.\\"); };
    if (long_form(folder)) return folder;
    std::error_code ec;
    fs::path whole = fs::absolute(folder, ec);
    if (ec) return folder;
    if (long_form(whole)) return whole;  // (libc++'s lexically_normal would take its beginning off)
    whole = whole.lexically_normal().make_preferred();
    const std::wstring& name = whole.native();
    if (name.size() < 140) return folder;
    return name.starts_with(L"\\\\") ? L"\\\\?\\UNC\\" + name.substr(2) : L"\\\\?\\" + name;
#else
    return folder;
#endif
}

namespace {
// `file`, named in the user folder as the caller gave it, in the one used here.
fs::path within(const fs::path& user, const fs::path& folder, const fs::path& file) {
    const fs::path relative = file.lexically_relative(user);
    if (user == folder || relative.empty() || *relative.begin() == "..") return file;  // (in it already, or somewhere else)
    return folder / relative;
}
}  // namespace

bool backup_save(const fs::path& user, const fs::path& its_file, std::string& error) {
    const fs::path folder = card_data_folder(user);
    const fs::path file = within(user, folder, its_file);
    fs::path dir, created;
    if (!make_snapshot(folder, file, dir, created, error)) return false;
    prune(folder, dir);
    return true;
}

bool move_save_history(const fs::path& user, const fs::path& its_from, const fs::path& its_to, std::string& error) {
    const fs::path folder = card_data_folder(user);
    const fs::path from = within(user, folder, its_from);
    const fs::path to = within(user, folder, its_to);
    const fs::path old_relative = from.lexically_relative(folder), new_relative = to.lexically_relative(folder);
    if (!on_a_card(old_relative) || !on_a_card(new_relative) || !plain_path(folder, old_relative) || !plain_path(folder, new_relative))
        return fail(error, "invalid save path");
    const fs::path root = folder / "save-backups";
    fs::path old_history = old_relative, new_history = new_relative;
    old_history += kSuffix;
    new_history += kSuffix;
    if (!plain_path(root, old_history) || !plain_path(root, new_history)) return fail(error, "invalid history path");
    const fs::path source = root / old_history, dir = root / new_history;
    error.clear();
    std::error_code ec;
    if (old_relative == new_relative || !fs::is_directory(source, ec)) return true;
    fs::create_directories(dir, ec);
    if (ec) return fail(error, "cannot create save history", ec);
    // One by one: the new name may have a history of its own (a file of that name deleted before).
    std::vector<fs::path> backups;
    for (fs::directory_iterator it(source, ec), end; !ec && it != end; it.increment(ec))
        if (is_backup_entry(*it)) backups.push_back(it->path());
    if (ec) return fail(error, "cannot list the save's backups to move them", ec);
    for (const fs::path& backup : backups) {
        // A name taken there by a copy made at the same microsecond: its next one ("<time>-<number>.bak").
        fs::path destination = dir / backup.filename();
        for (unsigned sequence = 1; fs::exists(destination, ec); ++sequence) {
            if (sequence > 999999) return fail(error, "no free backup name");
            std::string number = std::to_string(sequence);
            number.insert(0, 6 - number.size(), '0');
            destination = dir / qilin::native_path(qilin::utf8_path(backup.filename()).substr(0, 20) + "-" + number + ".bak");
        }
        if (ec) return fail(error, "cannot inspect a backup name", ec);
        qilin::rt::rename_file(backup, destination, ec);
        if (ec) return fail(error, "cannot move a backup to the save's new name", ec);
    }
    fs::remove(source, ec);  // (only if empty: anything else in it stays)
    prune(folder, dir);
    return true;
}

std::vector<SaveBackup> save_backups(const fs::path& user) {
    const fs::path folder = card_data_folder(user);
    std::vector<SaveBackup> out;
    const fs::path root = folder / "save-backups";
    std::error_code ec;
    if (!fs::exists(root, ec)) return out;
    for (fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, ec), end;
         !ec && it != end; it.increment(ec)) {
        if (!is_backup_entry(*it)) continue;
        fs::path relative, target;
        std::string error;
        if (backup_paths(folder, it->path(), relative, target, error))
        {
            const std::string stamp = qilin::utf8_path(it->path().stem()).substr(0, 20);
            int64_t ticks = 0;
            const char* stamp_end = stamp.data() + stamp.size();
            const auto parsed = std::from_chars(stamp.data(), stamp_end, ticks);
            ticks = qilin::kept_at(it->path(), ticks);
            const char* label = "Unknown date";
            char formatted[64]{};
            if (parsed.ec == std::errc{} && parsed.ptr == stamp_end && ticks >= 0 && std::in_range<std::time_t>(ticks / 1000000)) {
                const auto seconds = static_cast<std::time_t>(ticks / 1000000);
                std::tm calendar{};
#if defined(_WIN32)
                const bool converted = localtime_s(&calendar, &seconds) == 0;
#else
                const bool converted = localtime_r(&seconds, &calendar) != nullptr;
#endif
                if (converted && std::strftime(formatted, sizeof formatted, "%Y-%m-%d %H:%M:%S", &calendar) != 0)
                    label = formatted;
            }
            const fs::path saved = target.lexically_relative(folder);
            const std::string kind = arcade_file(saved) ? "Arcade: " : *saved.begin() == "card-a" ? "Card A: " : "Card B: ";
            // The card file's name as the game gives it, not as the host's file name escapes it (%20 and
            // the like, card.cpp's host_name); and whether that save is still on the card: a deleted
            // one's copies looked like any other's, and a player looking for it couldn't tell.
            std::string shown = qilin::utf8_path(target.stem());
            for (size_t at = 0; (at = shown.find('%', at)) != std::string::npos; ++at) {
                unsigned value = 0;
                if (at + 2 < shown.size() && std::from_chars(shown.data() + at + 1, shown.data() + at + 3, value, 16).ptr == shown.data() + at + 3 &&
                    value >= 0x20 && value < 0x7F)
                    shown.replace(at, 3, 1, static_cast<char>(value));
            }
            std::error_code there_ec;
            const bool there = fs::exists(target, there_ec);
            out.push_back({it->path(), kind + shown + " / " + label + (there || there_ec ? "" : arcade_file(saved) ? " (no longer there)" : " (no longer on the card)")});
        }
    }
    std::sort(out.begin(), out.end(), [](const SaveBackup& a, const SaveBackup& b) {
        const auto a_name = a.file.filename();
        const auto b_name = b.file.filename();
        return a_name == b_name ? a.file > b.file : a_name > b_name;
    });
    // Separate choices that have the same local time, including unknown dates.
    struct Position {
        size_t total = 0;
        size_t newest_first = 0;
    };
    std::map<std::string, Position> labels;
    for (const auto& backup : out) ++labels[backup.label].total;
    for (auto& backup : out) {
        auto& position = labels.at(backup.label);
        if (position.total > 1) {
            backup.label += " (" + std::to_string(++position.newest_first) + " of " +
                            std::to_string(position.total) + ")";
        }
    }
    return out;
}

bool request_save_restore(const fs::path& user, const fs::path& its_backup, std::string& error) {
    const fs::path folder = card_data_folder(user);
    const fs::path backup = within(user, folder, its_backup);
    fs::path relative, target;
    if (!backup_paths(folder, backup, relative, target, error)) return false;
    // A card B save with no card B in (taken out from the menu: card-b.removed) made a new card B at
    // the restart, holding that one save, and the card taken out could then no longer go back in.
    if (std::error_code ec; !fs::is_directory(target.parent_path(), ec))
        return fail(error, "that save's card isn't in: put it in (Memory cards) and restore again");
    const std::u8string line = relative.generic_u8string();  // (UTF-8 whatever the code page: apply_save_restore reads it so)
    if (line.size() >= kRestoreRequestBytes || line.find_first_of(u8"\r\n") != line.npos)
        return fail(error, "the backup path cannot fit on one restore request line");
    const std::string text = std::string(line.begin(), line.end()) + '\n';
    // On the disk before it is renamed in and the game restarts (as the settings and the saves are):
    // a power cut or a crash between could otherwise leave an empty request, set aside at the next
    // start as a failed one, and the chosen save never restored.
    std::error_code ec;
    // One a start took up and couldn't remove afterwards is over: the game has been played since.
    if (fs::is_regular_file(fs::symlink_status(folder / kApplying, ec)) && !qilin::rt::remove_file(folder / kApplying, ec))
        return fail(error, "cannot remove the restore request before", ec);
    if (!qilin::rt::write_file_atomically(folder / kPending, text, &ec))
        return fail(error, "cannot commit restore request", ec);
    error.clear(); return true;
}

namespace {
// Keep the staged copy on the destination filesystem so the final rename
// can be atomic. Reserve a private directory without touching existing files.
fs::path reserve_restore_stage(const fs::path& target, std::string& number, std::string& error) {
    for (unsigned sequence = 0; sequence < 64; ++sequence) {
        number = std::to_string(sequence);
        const fs::path stage = stage_path(target, number);
        std::error_code ec;
        if (fs::create_directory(stage, ec)) return stage;
        if (ec && ec != std::errc::file_exists) {
            fail(error, "cannot reserve restore staging directory", ec);
            return {};
        }
    }
    fail(error, "no free restore staging directory");
    return {};
}

struct RestoreStage {
    fs::path directory;
    ~RestoreStage() {
        if (directory.empty()) return;
        std::error_code ec;
        fs::remove(directory / "save", ec);
        fs::remove(directory, ec);
    }
};

// The request is taken up under a name of its own before anything is written, and that file keeps
// what has been done (Prepared). A save was put back first and its request removed after: a crash
// between the two, or a request that couldn't be removed, put the same old save back once more at
// the next start, over whatever had been played since.
bool apply_request(const fs::path& folder, const fs::path& request, bool resuming, std::string& error) {
    std::error_code ec;
    fs::path backup, relative, target;
    Prepared prepared;
    if (!read_request(request, backup, error, &prepared)) return false;
    if (!backup_paths(folder, backup, relative, target, error, !resuming)) return false;
    RestoreStage stage;
    fs::path history, snapshot;
    // Done: the staging folder stays for as long as the request does, as the proof that it is done.
    // One that can't be removed is no reason to stop or to say that the restore failed.
    const auto finish = [&] {
        if (!qilin::rt::remove_file(request, ec) && ec != std::errc::no_such_file_or_directory) stage.directory.clear();
        if (!history.empty()) prune(folder, history);  // (after the request is gone: it no longer holds a copy back)
        error.clear();
        return true;
    };
    if (resuming) {
        // Cut short before the copy was ready: nothing had been changed. Whether the game has been
        // played since isn't known, so it isn't begun again: the player is told, and can choose again.
        if (prepared.stage.empty()) return fail(error, "it was interrupted before it began");
        const fs::path directory = stage_path(target, prepared.stage);
        if (!fs::is_directory(fs::symlink_status(directory, ec))) return fail(error, "it was interrupted, and its copy is gone");
        stage.directory = directory;
        const auto staged = fs::symlink_status(directory / "save", ec);
        if (staged.type() == fs::file_type::not_found || ec == std::errc::no_such_file_or_directory) {
            // An atomic rename consumes the staging file. If the live save is also
            // missing, there is no completed restore to acknowledge.
            const auto live = fs::symlink_status(target, ec);
            if (!fs::is_regular_file(live) || ec)
                return fail(error, "both the staged restore and the live save are unavailable", ec);
            return finish();
        }
        if (!fs::is_regular_file(staged)) return fail(error, "it was interrupted, and its copy can't be read", ec);
        if (prepared.before == "?" || save_state(target) != prepared.before)
            return fail(error, "it was interrupted, and the save has changed since");
    } else {
        // Stage the selected backup before snapshotting the present save: retention
        // may remove the selected old backup when the present copy is added.
        fs::create_directories(target.parent_path(), ec);
        if (ec) return fail(error, "cannot create restore destination", ec);
        stage.directory = reserve_restore_stage(target, prepared.stage, error);
        if (stage.directory.empty()) return false;
        if (!copy_flushed(backup, stage.directory / "save", error)) return false;
        // The copy has the backup's time: beside another copy of the save (<name>~2.gci) the card uses the one
        // written last, which the one just restored is.
        fs::last_write_time(stage.directory / "save", fs::file_time_type::clock::now(), ec);
        const std::u8string line = relative.generic_u8string();
        const std::string record =
            std::string(line.begin(), line.end()) + "\nstage " + prepared.stage + " " + save_state(target) + "\n";
        if (!qilin::rt::write_file_atomically(request, record, &ec)) return fail(error, "cannot prepare the restore", ec);
    }
    // The present save is copied into its history, but pruned only once the restore is in: a restore
    // that fails (the save held open) takes its copy back out, and an old backup isn't lost for it.
    const bool target_exists = fs::exists(target, ec);
    if (ec) return fail(error, "cannot inspect the current save", ec);
    if (target_exists && !make_snapshot(folder, target, history, snapshot, error)) return false;
    // A restarted child can reach this before the old process has finished closing its handles:
    // rename_file waits up to a second for a save held open. (A loop here retried it 25 times
    // more, which with that wait could hold the start for 26 s over a save another program keeps.)
    // A read-only save is replaced too: Windows refuses to rename over one, and the restore failed.
    if (target_exists && (fs::status(target, ec).permissions() & fs::perms::owner_write) == fs::perms::none)
        fs::permissions(target, fs::perms::owner_write, fs::perm_options::add, ec);
    qilin::rt::rename_file(stage.directory / "save", target, ec);
    if (ec) {
        const auto reason = ec;
        if (!snapshot.empty()) fs::remove(snapshot, ec);
        return fail(error, "cannot restore save", reason);
    }
    return finish();
}
// The staging folder of a restore a crash cut short, which tells how far it came; empty for none.
fs::path active_stage(const fs::path& folder) {
    fs::path backup, relative, target;
    Prepared prepared;
    std::string ignored;
    std::error_code ec;
    if (!fs::is_regular_file(fs::symlink_status(folder / kApplying, ec)) || !read_request(folder / kApplying, backup, ignored, &prepared) ||
        prepared.stage.empty() || !backup_paths(folder, backup, relative, target, ignored, false))
        return {};
    return stage_path(target, prepared.stage);
}
// A backup cut short (a crash, a power cut) leaves its <name>.bak.tmp. backup_save removes one only
// when its name comes round again, which with a clock running forwards it never does: they stayed in
// the history for good. Removed at the start, before any save is written (the folder is this copy's,
// locked): only ones untouched for ten minutes, as a copy takes seconds and a scripted run (which
// takes no lock) may be making one, and not one another program holds open (Windows refuses it; it
// goes at a later start).
void remove_cut_short_backups(const fs::path& folder) {
    std::error_code ec;
    const auto now = fs::file_time_type::clock::now();
    // A restore cut short leaves its staging folder beside the save (<save>.stage<n>, with the copy
    // it was putting back): the card's listing passes over folders, so they stayed for good, and
    // after 64 of them every restore failed for want of a free name. Old ones go, as below, but the
    // one that tells a restore still to be finished how far it came.
    const fs::path active = active_stage(folder);
    for (const char* card : {"card-a", "card-b", ""}) {  // ("": the arcade's files' own place)
        std::vector<fs::path> stages;
        for (fs::directory_iterator it(folder / card, ec), end; !ec && it != end; it.increment(ec)) {
            std::error_code entry_ec;
            if (!fs::is_directory(it->symlink_status(entry_ec)) || entry_ec) continue;
            const std::string extension = qilin::utf8_path(it->path().extension());
            if (!*card && !arcade_file(it->path().stem())) continue;
            if (extension.size() <= 6 || !extension.starts_with(".stage") ||
                extension.find_first_not_of("0123456789", 6) != std::string::npos)
                continue;
            const auto written = fs::last_write_time(it->path(), entry_ec);
            if (!entry_ec && now - written > std::chrono::minutes(10) && it->path() != active) stages.push_back(it->path());
        }
        ec.clear();
        for (const fs::path& stage : stages) {
            std::error_code gone;
            fs::remove(stage / "save", gone);
            fs::remove(stage, gone);
        }
    }
    ec.clear();
    const fs::path root = folder / "save-backups";
    if (!fs::is_directory(root, ec)) return;
    std::vector<fs::path> leftovers;
    for (fs::recursive_directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
        const fs::path& path = it->path();
        std::error_code entry_ec;
        if (path.extension() != ".tmp" || path.stem().extension() != ".bak" || !fs::is_regular_file(it->symlink_status(entry_ec))) continue;
        const auto written = fs::last_write_time(path, entry_ec);
        if (!entry_ec && now - written > std::chrono::minutes(10)) leftovers.push_back(path);
    }
    for (const fs::path& path : leftovers) fs::remove(path, ec);
}
}  // namespace

bool apply_save_restore(const fs::path& user, std::string& error) {
    const fs::path folder = card_data_folder(user);
    remove_cut_short_backups(folder);
    error.clear();
    // First what a start before took up and didn't finish, then the request chosen since, if any.
    std::string problems;
    for (const bool resuming : {true, false}) {
        const fs::path request = folder / kApplying, pending = folder / kPending;
        const fs::path& source = resuming ? request : pending;
        std::error_code ec;
        const auto status = fs::symlink_status(source, ec);
        if (status.type() == fs::file_type::not_found) continue;
        std::string problem;
        bool done = false, taken_up = resuming;
        if (ec)
            fail(problem, "cannot inspect restore request", ec);
        else if (!fs::is_regular_file(status))
            fail(problem, "restore request is not a regular file");
        else if (!resuming && fs::exists(fs::symlink_status(request, ec)))
            fail(problem, "the restore request before it is still there");
        else {
            if (!resuming) {
                qilin::rt::rename_file(pending, request, ec);
                taken_up = !ec;
            }
            done = !ec ? apply_request(folder, request, resuming, problem) : fail(problem, "cannot take up the restore request", ec);
        }
        if (done) continue;
        // A request that can't be carried out is set aside, so the next start plays the current save
        // rather than failing at the same request every time.
        // Under a name of its own: an earlier failure's record (the one a player may be about to report)
        // was replaced by the next.
        const fs::path& failed = taken_up ? request : pending;
        if (fs::is_regular_file(fs::symlink_status(failed, ec))) {
            std::string name = "restore-save.failed.txt";
            for (unsigned n = 2; n < 1000 && fs::exists(fs::symlink_status(folder / name, ec)); ++n)
                name = "restore-save.failed." + std::to_string(n) + ".txt";
            qilin::rt::rename_file(failed, folder / name, ec);
            if (!ec) problem += " (the request was set aside as " + name + "; the next start plays the current save)";
        }
        problems += (problems.empty() ? "" : "; ") + problem;
    }
    error = problems;
    return problems.empty();
}
}  // namespace avf
