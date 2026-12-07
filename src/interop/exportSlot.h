#pragma once
#include <array>
#include <cstdint>
#include <memory>

namespace fragment {

// Handles are borrowed in the producer process. Duplicate into the receiving
// process while the slot is alive. Consumers wait for ready, then signal ready+1.
struct ExportDescriptor {
    uint32_t version = 1;
    uint32_t width = 0, height = 0;
    uint64_t allocationSize = 0, rowPitch = 0, imageOffset = 0;
    std::array<uint8_t, 16> deviceUuid{};
    void* memoryHandle = nullptr;
    void* timelineHandle = nullptr;
    uint64_t ready = 0;
};

class ExportSlot {
public:
    ExportSlot(uint32_t width, uint32_t height);
    ~ExportSlot();
    ExportSlot(const ExportSlot&) = delete;
    ExportSlot& operator=(const ExportSlot&) = delete;

    // Single producer. False means the consumer still owns the last image.
    bool PublishClear(const std::array<uint32_t, 4>& value);
    ExportDescriptor Describe() const;
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}
