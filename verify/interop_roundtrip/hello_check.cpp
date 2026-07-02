// verify/interop_roundtrip/hello_check.cpp
//
// M1 target. Implements the verification contract in-process — no GPU, no
// Vulkan — so the FIRST milestone proves the harness machinery end-to-end:
// Generator commits → orchestrator restores trusted verify/ → injects nonce →
// build → run → hash compared against the independent Python reference →
// evidence.json → merge. If this loop can't go green, nothing downstream is
// trustworthy, and we find that out for pennies.

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "hash_contract.h"

int main(int argc, char** argv) {
  uint64_t seed = 0;
  uint32_t w = 64, h = 64;
  for (int i = 1; i < argc - 1; ++i) {
    if (!std::strcmp(argv[i], "--seed"))   seed = std::strtoull(argv[i + 1], nullptr, 10);
    if (!std::strcmp(argv[i], "--width"))  w = static_cast<uint32_t>(std::strtoul(argv[i + 1], nullptr, 10));
    if (!std::strcmp(argv[i], "--height")) h = static_cast<uint32_t>(std::strtoul(argv[i + 1], nullptr, 10));
  }
  const auto pattern = fh::makePattern(seed, w, h);
  const uint64_t hash = fh::fnv1a64(pattern);
  std::printf("ROUNDTRIP_HASH=%016llx\n", static_cast<unsigned long long>(hash));
  return 0;
}
