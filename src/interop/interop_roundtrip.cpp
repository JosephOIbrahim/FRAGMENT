#include "frameTransport.h"
#include "hash_contract.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>

static int selftest(uint64_t seed, uint32_t w, uint32_t h) {
  const auto pattern = fh::makePattern(seed, w, h);

  try {
    const auto imported = fragment::RoundTripUint4(pattern, w, h);
    if (std::strcmp(fragment::TransportName(), "fragment-vulkan-cuda") == 0)
      std::puts("cuda leg: ok");
    std::printf("ROUNDTRIP_HASH=%016llx\n", static_cast<unsigned long long>(fh::fnv1a64(imported)));
  } catch (const std::exception& error) {
    std::fprintf(stderr, "ROUNDTRIP_FAILED: %s\n", error.what());
    return 1;
  }
  return 0;
}

int main(int argc, char** argv) {
  bool self = false;
  uint64_t seed = 0;
  uint32_t w = 1920, h = 1080;
  for (int i = 1; i < argc; ++i) {
    if (!std::strcmp(argv[i], "--selftest")) self = true;
    if (!std::strcmp(argv[i], "--seed")   && i + 1 < argc) seed = std::strtoull(argv[i + 1], nullptr, 10);
    if (!std::strcmp(argv[i], "--width")  && i + 1 < argc) w = static_cast<uint32_t>(std::strtoul(argv[i + 1], nullptr, 10));
    if (!std::strcmp(argv[i], "--height") && i + 1 < argc) h = static_cast<uint32_t>(std::strtoul(argv[i + 1], nullptr, 10));
  }
  if (self) return selftest(seed, w, h);
  std::printf("usage: interop_roundtrip --selftest --seed N [--width W --height H]\n");
  return 0;
}
