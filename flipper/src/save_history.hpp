// Bounded save history, stored beside the memory cards' folders (card.cpp):
// <folder>/save-backups/card-a/<file>.history/<time>.bak. F-Zero AX's licence cards, which lie in
// the user folder itself (licence-card.bin, licence-card-1.bin ...: triforce.cpp), have one too, and
// so do its cabinet's memories there (arcade-rankings.bin, arcade-backup.bin).
#pragma once
#include <filesystem>
#include <string>
#include <vector>
namespace avf {
struct SaveBackup { std::filesystem::path file; std::string label; };
// The user folder as these functions and the memory cards use it: on Windows, one so deep in others that a
// save's or a backup's whole name could pass the usual limit of 260 characters is given in the form that has none.
std::filesystem::path card_data_folder(const std::filesystem::path& folder);
// Keep the five most recent pre-write copies per card file. `folder` is the
// user folder, `file` a file in its card-a or card-b, or one of the arcade's.
bool backup_save(const std::filesystem::path& folder, const std::filesystem::path& file, std::string& error);
// A card file renamed from `from` to `to` (both such files) takes its history with it, so a
// backup restores over the file under its new name rather than beside it as a second copy.
bool move_save_history(const std::filesystem::path& folder, const std::filesystem::path& from, const std::filesystem::path& to,
                       std::string& error);
std::vector<SaveBackup> save_backups(const std::filesystem::path& folder);
// A restore is applied on the next start, before any guest file is opened; apply_save_restore also
// removes backup copies a crash cut short (<name>.bak.tmp untouched for ten minutes).
// It is taken up under another name (restore-save.applying.txt) before the save is touched, which also
// keeps how far it came: one cut short is finished at the next start, and none is carried out twice.
bool request_save_restore(const std::filesystem::path& folder, const std::filesystem::path& backup, std::string& error);
bool apply_save_restore(const std::filesystem::path& folder, std::string& error);
}  // namespace avf
