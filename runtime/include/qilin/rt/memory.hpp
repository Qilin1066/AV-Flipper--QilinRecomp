// The guest's 32-bit address space, reserved flat in the host's 64-bit one:
// guest address a is host address base() + a. Only committed ranges (MEM1,
// the locked cache, pages a game maps itself, and in tests a scratch window) are backed; touching anything else
// faults, which is how the runtime fails loudly on a stray access.
//
// Runtime code: no std::format here (macOS 10.15, see CMakeLists.txt).
#pragma once

#include <cstdint>

namespace qilin::rt {

class GuestMemory {
public:
    GuestMemory() = default;
    ~GuestMemory();
    GuestMemory(const GuestMemory&) = delete;
    GuestMemory& operator=(const GuestMemory&) = delete;

    bool reserve();                                // 4 GB of address space, nothing backed
    bool commit(uint32_t address, uint32_t size);  // back a range with zeroed, writable memory
    // Whether a committed range can be written (whole host pages: up to 16 KB on some systems).
    bool set_writable(uint32_t address, uint32_t size, bool writable);
    uint8_t* base() const { return base_; }

private:
    uint8_t* base_ = nullptr;
};

}  // namespace qilin::rt
