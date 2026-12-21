#include "dol.hpp"

#include <cstddef>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <vector>

namespace {

int inspect(std::ifstream& input)
{
    constexpr auto max_image_size = std::streamoff{64 * 1024 * 1024};
    constexpr auto guest_base = 0x80000000u;
    constexpr auto guest_size = 24 * 1024 * 1024;

    if (!input) {
        std::cerr << "Could not open the DOL file.\n";
        return 1;
    }

    const auto length = input.tellg();
    if (length < 0 || length > max_image_size) {
        std::cerr << "The DOL file size is unavailable or exceeds 64 MiB.\n";
        return 1;
    }

    std::vector<std::byte> image(static_cast<std::size_t>(length));
    if (input.seekg(0); !image.empty() &&
        !input.read(reinterpret_cast<char*>(image.data()), static_cast<std::streamsize>(length))) {
        std::cerr << "Could not read the complete DOL file.\n";
        return 1;
    }

    std::vector<std::byte> guest_memory(guest_size);
    const auto loaded = av_flipper::load_dol(image, guest_base, guest_memory);
    if (!loaded) {
        std::cerr << loaded.error() << '\n';
        return 1;
    }

    std::cout << "Loaded DOL into a 24 MiB guest memory window. Entry 0x"
              << std::hex << *loaded << '\n';
    return 0;
}

} // namespace

#ifdef _WIN32
int wmain(int argc, wchar_t** argv)
#else
int main(int argc, char** argv)
#endif
{
    if (argc != 2) {
        std::cerr << "Usage: av-flipper-dol <file.dol>\n";
        return 2;
    }
    std::ifstream input(std::filesystem::path(argv[1]), std::ios::binary | std::ios::ate);
    return inspect(input);
}
