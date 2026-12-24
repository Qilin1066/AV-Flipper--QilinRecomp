// A texture pack's PNG (load_png) damaged: its first bytes altered, or the file cut short (fuzz.hpp).
// What it says of its size is looked at before the decoder is asked; it reads, or is refused in words.
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <random>
#include <string>
#include <system_error>
#include <vector>

#include "fuzz.hpp"
#include "qilin/host/image.hpp"

int main() {
    namespace fs = std::filesystem;
    using qilin::host::load_png;
    int failures = 0;
    const auto check = [&](bool ok, const char* what) {
        if (!ok) std::fprintf(stderr, "FAIL: %s\n", what), ++failures;
    };
    const fs::path dir = fs::temp_directory_path() / ("qilin-png-fuzz-" + std::to_string(std::random_device{}()));
    fs::create_directories(dir);
    const fs::path file = dir / "altered.png";

    constexpr uint32_t kWidth = 24, kHeight = 16;
    std::vector<uint8_t> pixels(size_t{kWidth} * kHeight * 4), rgba;
    for (size_t i = 0; i < pixels.size(); ++i) pixels[i] = static_cast<uint8_t>(i * 13 + i / 97);
    uint32_t width = 0, height = 0;
    std::string error;
    check(qilin::host::save_png(file, kWidth, kHeight, pixels.data(), error) && load_png(file, width, height, rgba, error) &&
              width == kWidth && height == kHeight && rgba == pixels, "the picture they are all made from reads back");
    fuzz::Bytes good;
    {
        std::ifstream in(file, std::ios::binary);
        good.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    }
    constexpr size_t kHead = 33;  // the signature and the header, with its checksum
    check(good.size() > kHead, "it is longer than its header");
    fuzz::Random random(0x504E47);
    int read = 0;
    for (int i = 0; i < 60 && good.size() > kHead; ++i) {
        fuzz::Bytes b = fuzz::altered(fuzz::Bytes(good.begin(), good.begin() + kHead), kHead, random);
        if (i % 3) b.insert(b.end(), good.begin() + kHead, good.end() - static_cast<std::ptrdiff_t>(i % 2 ? random.below(good.size() - kHead) : 0));
        {
            std::ofstream out(file, std::ios::binary | std::ios::trunc);
            out.write(reinterpret_cast<const char*>(b.data()), static_cast<std::streamsize>(b.size()));
        }
        error.clear();
        if (load_png(file, width, height, rgba, error)) ++read, check(rgba.size() == size_t{width} * height * 4, "a picture has all its pixels");
        else check(!error.empty(), "a refusal says why");
    }
    std::printf("%d of 60 altered pictures read\n", read);
    check(fuzz::memory_stayed_under(3000), "no picture made it take more than the largest one does");
    std::error_code ec;
    fs::remove_all(dir, ec);
    std::printf("%s\n", failures ? "FAILED" : "all passed");
    return failures ? 1 : 0;
}
