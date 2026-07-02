// src/carwash/carwash_producer.cpp
//
// Headless producer harness for the M3 transport. Exercises exactly the code
// the CarWashExperimental delegate uses (CarWashVulkanAllocator), WITHOUT a
// Houdini dependency, so the cross-process zero-copy round-trip is verifiable
// on any Vulkan box. The hython producer (delegate side) does the same work
// through CarWashExternalBuffer; this binary is the GPU-only equivalent.
//
// Flow: allocate the exportable named image, upload the seed pattern, signal,
// write the handshake, then HOLD the process alive (keeping the named export
// open) until the importer signals completion by creating "<handshake>.done".
// This models hython keeping the delegate/buffer alive across the importer's
// separate-process read. RAII releases everything on exit.

#include "CarWashVulkanAllocator.h"
#include "Handshake.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <thread>

int main(int argc, char** argv) {
  uint64_t seed = 0;
  uint32_t w = 1920, h = 1080;   // internal render res locked to 1080p (CLAUDE.md)
  std::string handshake;
  int holdSeconds = 60;
  for (int i = 1; i < argc; ++i) {
    if (!std::strcmp(argv[i], "--seed") && i + 1 < argc)
      seed = std::strtoull(argv[i + 1], nullptr, 10);
    else if (!std::strcmp(argv[i], "--width") && i + 1 < argc)
      w = static_cast<uint32_t>(std::strtoul(argv[i + 1], nullptr, 10));
    else if (!std::strcmp(argv[i], "--height") && i + 1 < argc)
      h = static_cast<uint32_t>(std::strtoul(argv[i + 1], nullptr, 10));
    else if (!std::strcmp(argv[i], "--handshake") && i + 1 < argc)
      handshake = argv[i + 1];
    else if (!std::strcmp(argv[i], "--hold-seconds") && i + 1 < argc)
      holdSeconds = std::atoi(argv[i + 1]);
  }
  if (handshake.empty()) {
    std::fprintf(stderr, "usage: carwash_producer --seed N --width W --height H --handshake FILE\n");
    return 2;
  }

  cw::CarWashVulkanAllocator alloc;
  if (!alloc.Allocate(w, h, seed)) { std::fprintf(stderr, "produce: allocate failed\n"); return 3; }
  if (!alloc.UploadPatternAndSignal()) { std::fprintf(stderr, "produce: upload failed\n"); return 4; }
  if (!cw::WriteHandshake(handshake, alloc.Describe())) {
    std::fprintf(stderr, "produce: handshake write failed\n");
    return 5;
  }
  std::printf("PRODUCER_READY seed=%llu %ux%u handshake=%s\n",
              static_cast<unsigned long long>(seed), w, h, handshake.c_str());
  std::fflush(stdout);

  // Hold the export open until the consumer signals it is done reading.
  const std::string done = handshake + ".done";
  const auto deadline = std::chrono::steady_clock::now() +
                        std::chrono::seconds(holdSeconds);
  while (std::chrono::steady_clock::now() < deadline) {
    std::ifstream f(done);
    if (f.good()) break;
    std::this_thread::sleep_for(std::chrono::milliseconds(25));
  }
  return 0;
}
