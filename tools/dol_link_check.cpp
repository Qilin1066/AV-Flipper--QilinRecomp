#include "functions.hpp"

#include <charconv>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <span>
#include <string_view>
#include <system_error>

namespace {

bool parse_entry(std::string_view text, std::uint32_t& entry)
{
    int base = 10;
    if (text.starts_with("0x") || text.starts_with("0X")) {
        text.remove_prefix(2);
        base = 16;
    }
    if (text.empty()) {
        return false;
    }
    const auto result = std::from_chars(text.data(), text.data() + text.size(), entry, base);
    return result.ec == std::errc{} && result.ptr == text.data() + text.size() && entry % 4 == 0;
}

int check_catalog(std::uint32_t entry)
{
    const std::span<const qilin::gen::FunctionEntry> functions{
        qilin::gen::kFunctions, qilin::gen::kFunctionCount};
    if (functions.empty()) {
        std::cerr << "The linked function catalog is empty.\n";
        return 1;
    }
    bool found_entry = false;
    for (std::size_t index = 0; index < functions.size(); ++index) {
        const auto& function = functions[index];
        if (function.address % 4 != 0 || function.fn == nullptr) {
            std::cerr << "Invalid function catalog record " << index << " at address 0x"
                      << std::hex << function.address << ".\n";
            return 1;
        }
        if (index != 0 && function.address <= functions[index - 1].address) {
            std::cerr << "Function catalog addresses are not strictly ascending at record " << index
                      << " (0x" << std::hex << function.address << ").\n";
            return 1;
        }
        found_entry |= function.address == entry;
    }
    if (!found_entry) {
        std::cerr << "DOL entry 0x" << std::hex << entry << " is absent from the linked function catalog.\n";
        return 1;
    }
    std::cout << "Validated " << functions.size() << " linked function catalog entries. DOL entry 0x"
              << std::hex << entry << " is present.\n";
    return 0;
}

} // namespace

int main(int argc, char** argv)
{
    std::uint32_t entry = 0;
    if (argc != 2 || !parse_entry(argv[1], entry)) {
        std::cerr << "Usage: dol-link-check <word-aligned 32-bit DOL entry, decimal or 0x-prefixed hex>\n";
        return 2;
    }
    return check_catalog(entry);
}
