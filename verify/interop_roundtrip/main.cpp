// verify/interop_roundtrip/main.cpp
//
// M2 FEASIBILITY SPIKE — standalone, NO Houdini.
// Prove a GPU allocation can be exported via a Win32 handle and imported by
// (a) a second Vulkan device and (b) a CUDA context, with the payload
// surviving bit-for-bit. Resolves ~80% of the project's technical risk in
// roughly a day, before any delegate or Houdini work.
//
// v2 CONTRACT CHANGES (read carefully — the check enforces them):
//   * NONCE: the pattern is derived from --seed, injected fresh by the harness
//     at check time. The expected hash is computed by an independent Python
//     reference. You cannot know the answer at commit time; the only way to
//     pass is to actually move the bytes.
//   * INTEGER TRANSPORT: the image MUST be VK_FORMAT_R32G32B32A32_UINT.
//     Float formats can legally alter bits (denormal flushing); an integrity
//     gate must use a format the transport cannot touch. (Real AOVs use float
//     formats later — M3+ — this test is about transport fidelity.)
//   * HASH WHAT CAME OUT: ROUNDTRIP_HASH is computed over the bytes read back
//     from the IMPORTING context, never over the source buffer.
//
// The test scaffold below (args, pattern, hashing, sentinel) is complete and
// trusted. The Vulkan/CUDA plumbing marked TODO(m2) is the M2 Generator's
// job — implement per ZeroCopyBridge_Specification.md, RAII throughout.
// Success = `--selftest --seed N` prints ROUNDTRIP_HASH=<match> with
// validation layers silent.

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include "hash_contract.h"

// ============================================================================
//  M2 GENERATOR: implement these per the spec. RAII on every Vulkan/CUDA
//  object; no leaks; no hardcoded device indices; staging copy allowed ONLY
//  for the one-time pattern upload.
// ============================================================================

struct SharedAlloc {
  // TODO(m2): RAII-wrapped VkImage (R32G32B32A32_UINT), VkDeviceMemory with
  // VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_BIT, exported HANDLE,
  // exported semaphore (VK_KHR_external_semaphore_win32), dimensions.
  uint32_t width = 0, height = 0;
  void*    win32MemoryHandle = nullptr;
  void*    win32SemaphoreHandle = nullptr;
};

// 1) Producer: create device WITH validation layers, allocate the exportable
//    UINT image, stage-upload `pattern`, signal the exported semaphore,
//    export both Win32 handles.
static bool produce(const std::vector<uint32_t>& pattern, uint32_t w, uint32_t h, SharedAlloc& out) {
  (void)pattern; (void)w; (void)h; (void)out;
  std::fprintf(stderr, "produce(): not implemented\n");
  return false; // TODO(m2)
}

// 2) Consumer A: import both handles into a SECOND Vulkan device (mirrors the
//    Hydra-device vs Copernicus-device split), WAIT on the semaphore, read the
//    image back into `dst`.
static bool consumeVulkan(const SharedAlloc& in, std::vector<uint32_t>& dst) {
  (void)in; (void)dst;
  std::fprintf(stderr, "consumeVulkan(): not implemented\n");
  return false; // TODO(m2)
}

// 3) Consumer B (the AI leg — TensorRT runs on CUDA): import the SAME memory
//    handle via cudaImportExternalMemory (OpaqueWin32), wait via CUDA external
//    semaphore, read back. Cleanly optional if CUDA Toolkit is absent —
//    absence skips; a MISMATCH fails.
static bool consumeCuda(const SharedAlloc& in, std::vector<uint32_t>& dst) {
  (void)in; (void)dst;
  std::fprintf(stderr, "consumeCuda(): not implemented (ok to skip if no CUDA)\n");
  return false; // TODO(m2)
}

// ============================================================================

static int selftest(uint64_t seed, uint32_t w, uint32_t h) {
  const auto pattern = fh::makePattern(seed, w, h);

  SharedAlloc shared;
  if (!produce(pattern, w, h, shared)) { std::printf("ROUNDTRIP_FAILED stage=produce\n"); return 2; }

  std::vector<uint32_t> backVk;
  if (!consumeVulkan(shared, backVk)) { std::printf("ROUNDTRIP_FAILED stage=vulkan-import\n"); return 3; }
  if (backVk.size() != pattern.size()) { std::printf("ROUNDTRIP_FAILED stage=vulkan-size\n"); return 4; }

  // Optional CUDA leg: only a mismatch (not absence) fails.
  std::vector<uint32_t> backCuda;
  if (consumeCuda(shared, backCuda)) {
    if (fh::fnv1a64(backCuda) != fh::fnv1a64(backVk)) {
      std::printf("ROUNDTRIP_FAILED stage=cuda-divergence\n"); return 5;
    }
    std::printf("cuda leg: ok\n");
  }

  // Hash what came OUT of the importing context. The trusted check compares
  // this against the Python reference for the same seed.
  const uint64_t outHash = fh::fnv1a64(backVk);
  std::printf("ROUNDTRIP_HASH=%016llx\n", static_cast<unsigned long long>(outHash));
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
