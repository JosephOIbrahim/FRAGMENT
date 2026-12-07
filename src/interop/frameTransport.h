#pragma once
#include <cstddef>
#include <cstdint>
#include <vector>

namespace fragment {
std::vector<uint32_t> RoundTripUint4(const std::vector<uint32_t>& input,
                                     uint32_t width, uint32_t height);
void RoundTripCapture(std::vector<std::byte>& pixels);
const char* TransportName();
}
