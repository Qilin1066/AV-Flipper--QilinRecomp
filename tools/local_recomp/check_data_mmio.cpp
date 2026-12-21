#include <qilin/rt/cpu.hpp>

#include <array>
#include <cstdint>
#include <iostream>
#include <string_view>

static_assert(QILIN_RUNTIME_DATA_MMIO == 1);

namespace {

using namespace qilin::rt;

constexpr uint32_t register_address = 0xCC003004u;
constexpr uint32_t ram_address = 0x80000100u;

struct Bank {
    uint32_t address;
    unsigned accesses = 0;
    uint64_t value = 0;
};

bool read(void* context, uint32_t address, unsigned width, uint64_t& value) {
    auto& bank = *static_cast<Bank*>(context);
    ++bank.accesses;
    if (address != bank.address || width != 4) return false;
    value = bank.value;
    return true;
}

bool write(void* context, uint32_t address, unsigned width, uint64_t value) {
    auto& bank = *static_cast<Bank*>(context);
    ++bank.accesses;
    if (address != bank.address || width != 4) return false;
    bank.value = value;
    return true;
}

struct Trap {
    uint32_t address;
    std::string_view reason;
};

void raise(Cpu&, uint32_t address, const char* reason) {
    throw Trap{address, reason};
}

bool traps(auto operation, uint32_t address, std::string_view reason) {
    try {
        operation();
    } catch (const Trap& error) {
        return error.address == address && error.reason == reason;
    }
    return false;
}

} // namespace

int main() {
    Bank device{register_address};
    Bank ram{ram_address};
    const DataMmioHooks mmio{&device, read, write};
    const DataCacheHooks cache{&ram, nullptr, read, write, nullptr};
    const CpuHooks traps_only{.trap = raise};
    Cpu cpu{};
    cpu.hooks = &traps_only;
    cpu.data_cache = &cache;
    cpu.data_mmio = &mmio;
    const Mem mem{nullptr, cpu};  // All accesses must reach the proper backend.

    write32(mem, register_address, 0x01020304u);
    write32(mem, ram_address, 0xA1A2A3A4u);
    if (read32(mem, register_address) != 0x01020304u || read32(mem, ram_address) != 0xA1A2A3A4u ||
        device.accesses != 2 || ram.accesses != 2) return 1;

    const uint32_t outside[] = {0xCBFFFFFEu, 0xCC008FFEu, 0xCC009000u, 0xFFFFFFFEu};
    constexpr std::string_view outside_reason = "access outside the serialized data-cache MEM1 backend";
    for (uint32_t address : outside) {
        if (!traps([&] { read32(mem, address); }, address, outside_reason)) return 2;
    }
    if (!traps([&] { data_cache_read(cpu, register_address, 3); }, register_address, outside_reason) ||
        !traps([&] { load_words_slow(cpu, register_address, 30); }, register_address, outside_reason) ||
        !traps([&] { store_words_slow(cpu, register_address, 30); }, register_address, outside_reason) ||
        !traps([&] { guard_data_cache_words(cpu, register_address, 4); }, register_address, outside_reason) ||
        !traps([&] { zero_block(mem, register_address); }, register_address & ~31u, outside_reason) ||
        device.accesses != 2 || ram.accesses != 2) return 3;

    if (!traps([&] { read8(mem, register_address); }, register_address, "data MMIO read rejected") ||
        !traps([&] { write32(mem, register_address + 4, 0); }, register_address + 4, "data MMIO write rejected") ||
        device.accesses != 4 || device.value != 0x01020304u) return 4;

    const std::array guarded{GuestCodeRange{register_address, 4}};
    cpu.immutable_text = guarded;
    if (!traps([&] { write32(mem, register_address, 0); }, register_address, "store overlaps immutable guest code") ||
        device.accesses != 4) return 5;
    cpu.immutable_text = {};

    const DataMmioHooks missing{};
    cpu.data_mmio = &missing;
    if (!traps([&] { write32(mem, register_address, 0); }, register_address, "data MMIO write rejected")) return 6;
    cpu.data_mmio = nullptr;
    if (!traps([&] { read32(mem, register_address); }, register_address, outside_reason)) return 7;
    std::cout << "Scalar MMIO dispatch and MEM1-only compound access checks passed.\n";
}
