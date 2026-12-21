#include "functions.hpp"
#include "dol.hpp"
#include "fixture_dol.hpp"
#include "guest_bus.hpp"
#include "guest_memory.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <iomanip>
#include <iostream>
#include <span>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace {

struct BusAccess {
    std::uint32_t address;
    std::uint32_t value;
    unsigned width;
    bool write;
};

struct FixtureBus {
    av_flipper::GuestBus& bus;
    std::vector<BusAccess>* trace;
};

FixtureBus* active_fixture = nullptr;

struct ColorOutput {
    av_flipper::GuestMemory bytes;
    unsigned writes = 0;
};

std::expected<void, av_flipper::GuestBusError> store_color(
    void* context, std::uint32_t offset, std::size_t width, std::uint64_t value)
{
    auto& output = *static_cast<ColorOutput*>(context);
    if (!output.bytes.write(offset, width, value)) {
        return std::unexpected(av_flipper::GuestBusError::device_fault);
    }
    ++output.writes;
    return {};
}

std::uint32_t read(qilin::rt::Cpu&, std::uint32_t address, unsigned width)
{
    const auto value = active_fixture->bus.read(address, width);
    if (!value) {
        throw std::runtime_error("Unexpected guest read in the synthetic fixture");
    }
    const auto word = static_cast<std::uint32_t>(*value);
    if (active_fixture->trace) {
        active_fixture->trace->push_back({address, word, width, false});
    }
    return word;
}

void write(qilin::rt::Cpu&, std::uint32_t address, std::uint32_t value, unsigned width)
{
    if (!active_fixture->bus.write(address, width, value)) {
        throw std::runtime_error("Unexpected guest write in the synthetic fixture");
    }
    if (active_fixture->trace) {
        active_fixture->trace->push_back({address, value, width, true});
    }
}

void print_trace(std::span<const BusAccess> trace)
{
    std::cout << std::dec << '[';
    const char* separator = "";
    for (const auto& event : trace) {
        std::cout << separator << "{\"operation\":\"" << (event.write ? "write" : "read")
                  << "\",\"address\":" << event.address << ",\"width\":" << event.width
                  << ",\"value\":" << event.value << '}';
        separator = ",";
    }
    std::cout << "]\n";
}

} // namespace

int main(int argc, char** argv)
{
    using namespace qilin;
    const bool trace_requested = argc == 2 && std::string_view(argv[1]) == "--trace";
    if (argc != 1 && !trace_requested) {
        std::cerr << "Usage: av-flipper-demo [--trace]\n";
        return 2;
    }
    if (gen::kFunctionCount != 1 || gen::kFunctions[0].address != 0x80003100u) {
        return 1;
    }

    // This synthetic address lies outside the dependency's directly backed memory,
    // so its generated loads and stores reach the fixture's host callbacks.
    constexpr std::uint32_t base = 0xD1000000u;
    constexpr std::uint32_t load_base = 0x80003100u;
    constexpr std::uint32_t data_address = 0x80003200u;
    using Byte = std::byte;
    std::array<Byte, data_address - load_base + 21> storage;
    storage.fill(Byte{0xCC});
    const auto entry = av_flipper::load_dol(fixture_dol, load_base, storage);
    if (!entry || *entry != gen::kFunctions[0].address) {
        return 2;
    }

    auto bytes = std::span<std::byte>{storage}.subspan(data_address - load_base);
    constexpr std::array expected{
        Byte{0x40}, Byte{0x20}, Byte{0xA0}, Byte{0xFF},
        Byte{0x56}, Byte{0x78}, Byte{0xFF}, Byte{0xCC},
        Byte{0x40}, Byte{0x20}, Byte{0xF8}, Byte{0x76},
        Byte{0xF8}, Byte{0x76}, Byte{0x76}, Byte{0x00},
        Byte{0x40}, Byte{0x20}, Byte{0xA0}, Byte{0xFF}, Byte{0xCC},
    };

    const auto bss = bytes.subspan(8, 12);
    auto output_memory = av_flipper::GuestMemory::create(0, bss);
    if (!output_memory || !std::ranges::all_of(bss, [](Byte value) { return value == Byte{}; })) {
        return 3;
    }
    av_flipper::GuestBus bus;
    ColorOutput output{*output_memory};
    if (!bus.map_ram(base, bytes.first(8)) ||
        !bus.map_device(base + 8, bss.size(), {.context = &output, .write = store_color})) {
        return 3;
    }
    std::vector<BusAccess> trace;
    FixtureBus fixture{bus, trace_requested ? &trace : nullptr};
    active_fixture = &fixture;
    const rt::CpuHooks hooks{.read = read, .write = write};
    rt::Cpu cpu{};
    cpu.r[3] = base;
    cpu.hooks = &hooks;
    gen::kFunctions[0].fn(cpu);
    active_fixture = nullptr;
    if (output.writes != 4 || cpu.r[3] != 0x4020F876u || !std::ranges::equal(bytes, expected)) {
        return 4;
    }
    // Read back through RAM, away from the callback-backed output registers.
    constexpr std::uint32_t output_alias = base + 0x100;
    constexpr std::uint32_t readback_address = base + 0x200;
    std::array<Byte, 12> readback{};
    if (!bus.map_ram(output_alias, bss) || !bus.map_ram(readback_address, readback) ||
        !bus.copy_ram(readback_address, output_alias, readback.size())) {
        return 5;
    }
    const auto background = bus.read(readback_address + 8, 4);
    const auto triangle = bus.read(readback_address, 4);
    if (!background || !triangle) {
        return 5;
    }
    std::cout << std::hex << std::uppercase << std::setfill('0')
              << std::setw(8) << *background << ' ' << std::setw(8) << *triangle << '\n';
    if (trace_requested) {
        print_trace(trace);
    }
}
