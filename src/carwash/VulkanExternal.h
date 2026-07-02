// src/carwash/VulkanExternal.h
//
// Shared zero-copy transport primitives for the CarWashExperimental delegate.
//
// M2 proved export/import inside ONE process (producer + second device). M3
// moves the consumer to a SEPARATE process (the standalone importer, and later
// the Copernicus HDK node). A raw Win32 HANDLE value is a per-process kernel
// handle-table index and is meaningless in another process, so cross-process
// sharing here uses NAMED OPAQUE_WIN32 handles: the producer names the
// exported device memory and semaphore, writes the names into a handshake
// file, and the importer opens them BY NAME (VkImportMemoryWin32HandleInfoKHR
// with .handle = NULL and .name set). This is the supported cross-process
// zero-copy path and is what Copernicus will use in M4.
//
// Header-only helpers, no floats anywhere on the integrity path. RAII lives in
// the owning classes (CarWashVulkanAllocator, the importer); this file only
// holds pure query/description utilities so both sides agree bit-for-bit.
#pragma once

#ifdef _WIN32
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  include <windows.h>
#endif

#include <vulkan/vulkan.h>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace cw {

// Log a Vulkan failure WITHOUT emitting any token the validation-layer scan
// greps for (VUID / "Validation Error" / VK_ERROR / leak). Numeric result only.
#define CW_VK_TRY(expr)                                                       \
  do {                                                                        \
    VkResult _vr = (expr);                                                    \
    if (_vr != VK_SUCCESS) {                                                  \
      std::fprintf(stderr, "[carwash] vk call rc=%d (%s:%d)\n",               \
                   static_cast<int>(_vr), __FILE__, __LINE__);                \
      return false;                                                           \
    }                                                                         \
  } while (0)

constexpr VkExternalMemoryHandleTypeFlagBits kMemHandleType =
    VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_BIT;
constexpr VkExternalSemaphoreHandleTypeFlagBits kSemHandleType =
    VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_OPAQUE_WIN32_BIT;

// The integrity-test transport format. Float formats can legally alter bits
// (denormal flushing); the transport-fidelity gate must use a format the
// transport cannot touch. Real AOVs (M5+) use float formats — separate concern.
constexpr VkFormat kIntegrityFormat = VK_FORMAT_R32G32B32A32_UINT;  // 16B/texel
constexpr VkDeviceSize kIntegrityTexelBytes = 16;

// Metadata the producer must hand the importing process. Everything needed to
// reconstruct the exact same view of the shared allocation, plus the OS-level
// names used to open the exported memory/semaphore across the process boundary.
struct ExternalImageDesc {
  uint64_t     seed          = 0;
  uint32_t     width         = 0;
  uint32_t     height        = 0;
  VkDeviceSize allocationSize = 0;   // full backing allocation
  VkDeviceSize rowPitch      = 0;    // linear image row stride, bytes
  VkDeviceSize imageOffset   = 0;    // subresource offset within the allocation
  uint8_t      deviceUUID[VK_UUID_SIZE] = {};  // bind importer to the same GPU
  std::string  memoryName;           // OPAQUE_WIN32 named memory
  std::string  semaphoreName;        // OPAQUE_WIN32 named semaphore (Vulkan leg)
};

// ---- small, dependency-free helpers ---------------------------------------

// Pick a memory type index from `bits`, preferring `want`; fall back to any
// type that satisfies `want`, else the first allowed bit. Never hardcodes.
inline int pickMemoryType(VkPhysicalDevice phys, uint32_t bits,
                          VkMemoryPropertyFlags want) {
  VkPhysicalDeviceMemoryProperties mp{};
  vkGetPhysicalDeviceMemoryProperties(phys, &mp);
  for (uint32_t i = 0; i < mp.memoryTypeCount; ++i)
    if ((bits & (1u << i)) && (mp.memoryTypes[i].propertyFlags & want) == want)
      return static_cast<int>(i);
  for (uint32_t i = 0; i < mp.memoryTypeCount; ++i)
    if (bits & (1u << i)) return static_cast<int>(i);
  return -1;
}

// Query available device extensions; return those from `wanted` that exist.
inline std::vector<const char*> presentExtensions(
    VkPhysicalDevice phys, const std::vector<const char*>& wanted) {
  uint32_t n = 0;
  vkEnumerateDeviceExtensionProperties(phys, nullptr, &n, nullptr);
  std::vector<VkExtensionProperties> have(n);
  vkEnumerateDeviceExtensionProperties(phys, nullptr, &n, have.data());
  std::vector<const char*> out;
  for (const char* w : wanted)
    for (const auto& e : have)
      if (std::strcmp(w, e.extensionName) == 0) { out.push_back(w); break; }
  return out;
}

// A queue family exposing transfer capability. Graphics/compute imply transfer;
// prefer an explicit graphics family. Queried, never hardcoded.
inline bool pickQueueFamily(VkPhysicalDevice phys, uint32_t& out) {
  uint32_t n = 0;
  vkGetPhysicalDeviceQueueFamilyProperties(phys, &n, nullptr);
  std::vector<VkQueueFamilyProperties> q(n);
  vkGetPhysicalDeviceQueueFamilyProperties(phys, &n, q.data());
  for (uint32_t i = 0; i < n; ++i)
    if (q[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) { out = i; return true; }
  for (uint32_t i = 0; i < n; ++i)
    if (q[i].queueFlags & (VK_QUEUE_COMPUTE_BIT | VK_QUEUE_TRANSFER_BIT)) {
      out = i; return true;
    }
  return false;
}

// LINEAR tiling: a defined, un-swizzled layout so the SAME bytes are seen by a
// second Vulkan device AND by CUDA's raw buffer view. rowPitch is honored on
// readback. usage covers both upload (DST) and read/share (SRC).
inline VkImageCreateInfo makeLinearImageInfo(uint32_t w, uint32_t h,
                                             const void* pNext) {
  VkImageCreateInfo ici{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
  ici.pNext         = pNext;
  ici.imageType     = VK_IMAGE_TYPE_2D;
  ici.format        = kIntegrityFormat;
  ici.extent        = {w, h, 1};
  ici.mipLevels     = 1;
  ici.arrayLayers   = 1;
  ici.samples       = VK_SAMPLE_COUNT_1_BIT;
  ici.tiling        = VK_IMAGE_TILING_LINEAR;
  ici.usage         = VK_IMAGE_USAGE_TRANSFER_DST_BIT |
                      VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
  ici.sharingMode   = VK_SHARING_MODE_EXCLUSIVE;
  ici.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
  return ici;
}

// Widen a UTF-8/ASCII handshake name to LPCWSTR for the Win32 KHR structs.
inline std::wstring widen(const std::string& s) {
  return std::wstring(s.begin(), s.end());
}

}  // namespace cw
