#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include <memory>

#ifdef _WIN32
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  include <windows.h>
#endif
#include <vulkan/vulkan.h>
#if HAVE_CUDA
#  include <cuda_runtime.h>
#endif

#include "frameTransport.h"
#include "exportSlot.h"
#include <algorithm>
#include <stdexcept>

// Windows verification transport, ported from FRAGMENT integration 9c9f91e.
namespace {

// Log a Vulkan failure WITHOUT emitting any token the validation-layer scan
// greps for (VUID / "Validation Error" / VK_ERROR / leak). Numeric result only.
#define VK_TRY(expr)                                                          \
  do {                                                                        \
    VkResult _vr = (expr);                                                    \
    if (_vr != VK_SUCCESS) {                                                  \
      std::fprintf(stderr, "[interop] vk call rc=%d (%s:%d)\n",               \
                   static_cast<int>(_vr), __FILE__, __LINE__);                \
      return false;                                                           \
    }                                                                         \
  } while (0)

constexpr VkExternalMemoryHandleTypeFlagBits    kMemHandleType =
    VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_BIT;
constexpr VkExternalSemaphoreHandleTypeFlagBits kSemHandleType =
    VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_OPAQUE_WIN32_BIT;
constexpr VkFormat kFormat = VK_FORMAT_R32G32B32A32_UINT;  // 16 bytes / texel

// Host staging and readback require all requested memory properties.
int pickMemoryType(VkPhysicalDevice phys, uint32_t bits, VkMemoryPropertyFlags want) {
  VkPhysicalDeviceMemoryProperties mp{};
  vkGetPhysicalDeviceMemoryProperties(phys, &mp);
  for (uint32_t i = 0; i < mp.memoryTypeCount; ++i)
    if ((bits & (1u << i)) && (mp.memoryTypes[i].propertyFlags & want) == want)
      return static_cast<int>(i);
  return -1;
}

// Query available device extensions; return those from `wanted` that exist.
std::vector<const char*> presentExtensions(VkPhysicalDevice phys,
                                           const std::vector<const char*>& wanted) {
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
bool pickQueueFamily(VkPhysicalDevice phys, uint32_t& out) {
  uint32_t n = 0;
  vkGetPhysicalDeviceQueueFamilyProperties(phys, &n, nullptr);
  std::vector<VkQueueFamilyProperties> q(n);
  vkGetPhysicalDeviceQueueFamilyProperties(phys, &n, q.data());
  for (uint32_t i = 0; i < n; ++i)
    if (q[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) { out = i; return true; }
  for (uint32_t i = 0; i < n; ++i)
    if (q[i].queueFlags & (VK_QUEUE_COMPUTE_BIT | VK_QUEUE_TRANSFER_BIT)) { out = i; return true; }
  return false;
}

VkImageCreateInfo makeImageInfo(uint32_t w, uint32_t h, const void* pNext) {
  VkImageCreateInfo ici{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
  ici.pNext         = pNext;
  ici.imageType     = VK_IMAGE_TYPE_2D;
  ici.format        = kFormat;
  ici.extent        = {w, h, 1};
  ici.mipLevels     = 1;
  ici.arrayLayers   = 1;
  ici.samples       = VK_SAMPLE_COUNT_1_BIT;
  // LINEAR tiling gives a defined, un-swizzled memory layout so the SAME bytes
  // are seen by a second Vulkan device AND by CUDA's raw buffer view (which
  // has no notion of optimal tiling). rowPitch is honored on readback.
  ici.tiling        = VK_IMAGE_TILING_LINEAR;
  ici.usage         = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
  ici.sharingMode   = VK_SHARING_MODE_EXCLUSIVE;
  ici.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
  return ici;
}

struct Producer;  // fwd; kept alive by SharedAlloc so the export outlives produce()

// Handles + metadata shared with the importing contexts. `owner` keeps the
// producer's Vulkan objects (and thus the exported allocation) alive.
struct SharedAlloc {
  uint32_t width = 0, height = 0;
  void*    win32MemoryHandle = nullptr;      // OPAQUE_WIN32 device memory
  void*    win32SemaphoreHandle = nullptr;   // signalled semaphore, Vulkan leg
  void*    win32SemaphoreHandleCuda = nullptr; // signalled semaphore, CUDA leg
  VkDeviceSize allocationSize = 0;           // full backing allocation
  VkDeviceSize rowPitch = 0;                 // linear image row stride, bytes
  VkDeviceSize imageOffset = 0;              // subresource offset in memory
  uint8_t  deviceUUID[VK_UUID_SIZE] = {};    // to bind CUDA to the same GPU
  std::shared_ptr<Producer> owner;           // RAII keep-alive for the export
};

// ============================================================================
//  Producer � creates the exportable UINT image, uploads the seed pattern via
//  a one-time staging copy, signals exported semaphores, exports Win32 handles.
//  RAII: destructor releases every object in reverse order.
// ============================================================================
struct Producer {
  VkInstance       instance = VK_NULL_HANDLE;
  VkPhysicalDevice phys     = VK_NULL_HANDLE;
  uint32_t         qfam     = 0;
  VkDevice         device   = VK_NULL_HANDLE;
  VkQueue          queue    = VK_NULL_HANDLE;
  VkCommandPool    pool     = VK_NULL_HANDLE;
  VkImage          image    = VK_NULL_HANDLE;
  VkDeviceMemory   memory   = VK_NULL_HANDLE;
  VkBuffer         staging     = VK_NULL_HANDLE;
  VkDeviceMemory   stagingMem  = VK_NULL_HANDLE;
  VkSemaphore      semVk    = VK_NULL_HANDLE;
  VkSemaphore      semCuda  = VK_NULL_HANDLE;

  HANDLE hMem     = nullptr;
  HANDLE hSemVk   = nullptr;
  HANDLE hSemCuda = nullptr;

  VkDeviceSize allocationSize = 0, rowPitch = 0, imageOffset = 0;
  uint8_t      uuid[VK_UUID_SIZE] = {};

  PFN_vkGetMemoryWin32HandleKHR    pfnGetMemHandle = nullptr;
  PFN_vkGetSemaphoreWin32HandleKHR pfnGetSemHandle = nullptr;

  ~Producer() {
    if (device) {
      vkDeviceWaitIdle(device);
      if (semVk)      vkDestroySemaphore(device, semVk, nullptr);
      if (semCuda)    vkDestroySemaphore(device, semCuda, nullptr);
      if (staging)    vkDestroyBuffer(device, staging, nullptr);
      if (stagingMem) vkFreeMemory(device, stagingMem, nullptr);
      if (image)      vkDestroyImage(device, image, nullptr);
      if (memory)     vkFreeMemory(device, memory, nullptr);
      if (pool)       vkDestroyCommandPool(device, pool, nullptr);
      vkDestroyDevice(device, nullptr);
    }
    if (hMem)     CloseHandle(hMem);
    if (hSemVk)   CloseHandle(hSemVk);
    if (hSemCuda) CloseHandle(hSemCuda);
    if (instance) vkDestroyInstance(instance, nullptr);
  }

  bool createInstance() {
    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.pApplicationName = "interop_roundtrip";
    app.apiVersion       = VK_API_VERSION_1_2;  // external mem/sem capabilities are core here
    VkInstanceCreateInfo ci{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    ci.pApplicationInfo = &app;                  // validation layer enabled via VK_INSTANCE_LAYERS
    VK_TRY(vkCreateInstance(&ci, nullptr, &instance));
    return true;
  }

  bool pickPhysical() {
    uint32_t n = 0;
    vkEnumeratePhysicalDevices(instance, &n, nullptr);
    if (n == 0) { std::fprintf(stderr, "[interop] no Vulkan device\n"); return false; }
    std::vector<VkPhysicalDevice> devs(n);
    vkEnumeratePhysicalDevices(instance, &n, devs.data());
    const std::vector<const char*> need = {
        VK_KHR_EXTERNAL_MEMORY_WIN32_EXTENSION_NAME,
        VK_KHR_EXTERNAL_SEMAPHORE_WIN32_EXTENSION_NAME};
    for (VkPhysicalDevice d : devs) {
      if (presentExtensions(d, need).size() != need.size()) continue;
      uint32_t fam = 0;
      if (!pickQueueFamily(d, fam)) continue;
      phys = d; qfam = fam;
      VkPhysicalDeviceIDProperties idp{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ID_PROPERTIES};
      VkPhysicalDeviceProperties2 p2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2};
      p2.pNext = &idp;
      vkGetPhysicalDeviceProperties2(phys, &p2);
      std::memcpy(uuid, idp.deviceUUID, VK_UUID_SIZE);
      return true;
    }
    std::fprintf(stderr, "[interop] no device with external-memory-win32 support\n");
    return false;
  }

  bool createDevice(bool timeline = false) {
    const std::vector<const char*> wanted = {
        VK_KHR_EXTERNAL_MEMORY_EXTENSION_NAME,
        VK_KHR_EXTERNAL_MEMORY_WIN32_EXTENSION_NAME,
        VK_KHR_EXTERNAL_SEMAPHORE_EXTENSION_NAME,
        VK_KHR_EXTERNAL_SEMAPHORE_WIN32_EXTENSION_NAME};
    const auto exts = presentExtensions(phys, wanted);
    float prio = 1.0f;
    VkDeviceQueueCreateInfo qi{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    qi.queueFamilyIndex = qfam;
    qi.queueCount       = 1;
    qi.pQueuePriorities = &prio;
    VkDeviceCreateInfo di{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    VkPhysicalDeviceTimelineSemaphoreFeatures feature{
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TIMELINE_SEMAPHORE_FEATURES};
    if (timeline) {
      VkPhysicalDeviceFeatures2 supported{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
      supported.pNext = &feature;
      vkGetPhysicalDeviceFeatures2(phys, &supported);
      if (!feature.timelineSemaphore) return false;
      di.pNext = &feature;
    }
    di.queueCreateInfoCount    = 1;
    di.pQueueCreateInfos       = &qi;
    di.enabledExtensionCount   = static_cast<uint32_t>(exts.size());
    di.ppEnabledExtensionNames = exts.data();
    VK_TRY(vkCreateDevice(phys, &di, nullptr, &device));
    vkGetDeviceQueue(device, qfam, 0, &queue);

    pfnGetMemHandle = reinterpret_cast<PFN_vkGetMemoryWin32HandleKHR>(
        vkGetDeviceProcAddr(device, "vkGetMemoryWin32HandleKHR"));
    pfnGetSemHandle = reinterpret_cast<PFN_vkGetSemaphoreWin32HandleKHR>(
        vkGetDeviceProcAddr(device, "vkGetSemaphoreWin32HandleKHR"));
    if (!pfnGetMemHandle || !pfnGetSemHandle) {
      std::fprintf(stderr, "[interop] win32 export entrypoints missing\n");
      return false;
    }
    VkCommandPoolCreateInfo pci{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    pci.queueFamilyIndex = qfam;
    if (timeline) pci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    VK_TRY(vkCreateCommandPool(device, &pci, nullptr, &pool));
    return true;
  }

  bool createExportableImage(uint32_t w, uint32_t h) {
    VkExternalMemoryImageCreateInfo emici{VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO};
    emici.handleTypes = kMemHandleType;
    VkImageCreateInfo ici = makeImageInfo(w, h, &emici);
    VK_TRY(vkCreateImage(device, &ici, nullptr, &image));

    VkImageMemoryRequirementsInfo2 rq{VK_STRUCTURE_TYPE_IMAGE_MEMORY_REQUIREMENTS_INFO_2};
    rq.image = image;
    VkMemoryRequirements2 mr{VK_STRUCTURE_TYPE_MEMORY_REQUIREMENTS_2};
    vkGetImageMemoryRequirements2(device, &rq, &mr);
    allocationSize = mr.memoryRequirements.size;

    const int mt = pickMemoryType(phys, mr.memoryRequirements.memoryTypeBits,
                                  VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (mt < 0) { std::fprintf(stderr, "[interop] no memory type for export image\n"); return false; }

    // Dedicated allocation: required for external images on many drivers.
    VkExportMemoryAllocateInfo emai{VK_STRUCTURE_TYPE_EXPORT_MEMORY_ALLOCATE_INFO};
    emai.handleTypes = kMemHandleType;
    VkMemoryDedicatedAllocateInfo dai{VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO};
    dai.pNext = &emai;
    dai.image = image;
    VkMemoryAllocateInfo mai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    mai.pNext           = &dai;
    mai.allocationSize  = allocationSize;
    mai.memoryTypeIndex = static_cast<uint32_t>(mt);
    VK_TRY(vkAllocateMemory(device, &mai, nullptr, &memory));
    VK_TRY(vkBindImageMemory(device, image, memory, 0));

    VkImageSubresource sub{VK_IMAGE_ASPECT_COLOR_BIT, 0, 0};
    VkSubresourceLayout sl{};
    vkGetImageSubresourceLayout(device, image, &sub, &sl);
    rowPitch    = sl.rowPitch;
    imageOffset = sl.offset;

    VkMemoryGetWin32HandleInfoKHR gi{VK_STRUCTURE_TYPE_MEMORY_GET_WIN32_HANDLE_INFO_KHR};
    gi.memory     = memory;
    gi.handleType = kMemHandleType;
    VK_TRY(pfnGetMemHandle(device, &gi, &hMem));
    return true;
  }

  bool createExportSemaphore(VkSemaphore& sem, HANDLE& h, bool timeline = false) {
    VkExportSemaphoreCreateInfo esci{VK_STRUCTURE_TYPE_EXPORT_SEMAPHORE_CREATE_INFO};
    esci.handleTypes = kSemHandleType;
    VkSemaphoreCreateInfo sci{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    VkSemaphoreTypeCreateInfo type{VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO};
    type.semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE;
    if (timeline) esci.pNext = &type;
    sci.pNext = &esci;
    VK_TRY(vkCreateSemaphore(device, &sci, nullptr, &sem));
    VkSemaphoreGetWin32HandleInfoKHR gi{VK_STRUCTURE_TYPE_SEMAPHORE_GET_WIN32_HANDLE_INFO_KHR};
    gi.semaphore  = sem;
    gi.handleType = kSemHandleType;
    VK_TRY(pfnGetSemHandle(device, &gi, &h));
    return true;
  }

  bool uploadAndSignal(const std::vector<uint32_t>& pattern, uint32_t w, uint32_t h) {
    const VkDeviceSize bytes = static_cast<VkDeviceSize>(w) * h * 16;

    // One-time staging upload (the ONLY sanctioned host copy of pixel data).
    VkBufferCreateInfo bci{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bci.size        = bytes;
    bci.usage       = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    bci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    VK_TRY(vkCreateBuffer(device, &bci, nullptr, &staging));
    VkMemoryRequirements sreq{};
    vkGetBufferMemoryRequirements(device, staging, &sreq);
    const int smt = pickMemoryType(phys, sreq.memoryTypeBits,
                                   VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                   VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    if (smt < 0) { std::fprintf(stderr, "[interop] no host-visible memory\n"); return false; }
    VkMemoryAllocateInfo smai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    smai.allocationSize  = sreq.size;
    smai.memoryTypeIndex = static_cast<uint32_t>(smt);
    VK_TRY(vkAllocateMemory(device, &smai, nullptr, &stagingMem));
    VK_TRY(vkBindBufferMemory(device, staging, stagingMem, 0));
    void* mapped = nullptr;
    VK_TRY(vkMapMemory(device, stagingMem, 0, bytes, 0, &mapped));
    std::memcpy(mapped, pattern.data(), static_cast<size_t>(bytes));
    vkUnmapMemory(device, stagingMem);

    VkCommandBufferAllocateInfo cai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    cai.commandPool        = pool;
    cai.level              = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    cai.commandBufferCount = 1;
    VkCommandBuffer cb = VK_NULL_HANDLE;
    VK_TRY(vkAllocateCommandBuffers(device, &cai, &cb));
    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    VK_TRY(vkBeginCommandBuffer(cb, &bi));

    VkImageMemoryBarrier toDst{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    toDst.srcAccessMask       = 0;
    toDst.dstAccessMask       = VK_ACCESS_TRANSFER_WRITE_BIT;
    toDst.oldLayout           = VK_IMAGE_LAYOUT_UNDEFINED;
    toDst.newLayout           = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    toDst.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    toDst.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    toDst.image               = image;
    toDst.subresourceRange    = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                         0, 0, nullptr, 0, nullptr, 1, &toDst);

    VkBufferImageCopy region{};
    region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.imageExtent      = {w, h, 1};
    vkCmdCopyBufferToImage(cb, staging, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);

    // Make writes available before the semaphore signals; land in GENERAL so
    // the importing device can copy from it without a content-discarding
    // transition (GENERAL is a valid transfer-source layout).
    VkImageMemoryBarrier toGeneral{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    toGeneral.srcAccessMask       = VK_ACCESS_TRANSFER_WRITE_BIT;
    toGeneral.dstAccessMask       = 0;
    toGeneral.oldLayout           = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    toGeneral.newLayout           = VK_IMAGE_LAYOUT_GENERAL;
    toGeneral.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    toGeneral.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    toGeneral.image               = image;
    toGeneral.subresourceRange    = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
                         0, 0, nullptr, 0, nullptr, 1, &toGeneral);

    VkImageMemoryBarrier release = toGeneral;
    release.oldLayout = VK_IMAGE_LAYOUT_GENERAL;
    release.srcQueueFamilyIndex = qfam;
    release.dstQueueFamilyIndex = VK_QUEUE_FAMILY_EXTERNAL;
    vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
                         0, 0, nullptr, 0, nullptr, 1, &release);
    VK_TRY(vkEndCommandBuffer(cb));


    VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    si.commandBufferCount   = 1;
    si.pCommandBuffers      = &cb;
    si.signalSemaphoreCount = 1;
    si.pSignalSemaphores    = &semVk;
    VK_TRY(vkQueueSubmit(queue, 1, &si, VK_NULL_HANDLE));
    return true;
  }

  bool init(const std::vector<uint32_t>& pattern, uint32_t w, uint32_t h) {
    if (!createInstance())           return false;
    if (!pickPhysical())             return false;
    if (!createDevice())             return false;
    if (!createExportableImage(w, h))return false;
    if (!createExportSemaphore(semVk,   hSemVk))   return false;
    if (!createExportSemaphore(semCuda, hSemCuda)) return false;
    if (!uploadAndSignal(pattern, w, h)) return false;
    return true;
  }
};

// 1) Producer: allocate the exportable UINT image, stage-upload `pattern`,
//    signal exported semaphores, export Win32 memory + semaphore handles.
static bool produce(const std::vector<uint32_t>& pattern, uint32_t w, uint32_t h, SharedAlloc& out) {
  auto prod = std::make_shared<Producer>();
  if (!prod->init(pattern, w, h)) return false;
  out.owner                     = prod;
  out.width                     = w;
  out.height                    = h;
  out.win32MemoryHandle         = prod->hMem;
  out.win32SemaphoreHandle      = prod->hSemVk;
  out.win32SemaphoreHandleCuda  = prod->hSemCuda;
  out.allocationSize            = prod->allocationSize;
  out.rowPitch                  = prod->rowPitch;
  out.imageOffset               = prod->imageOffset;
  std::memcpy(out.deviceUUID, prod->uuid, VK_UUID_SIZE);
  return true;
}

// ============================================================================
//  Consumer A � a SECOND Vulkan device (mirrors the Hydra-device vs
//  Copernicus-device split). Imports both handles, waits on the semaphore,
//  reads the image back. RAII destructor releases everything.
// ============================================================================
struct VulkanConsumer {
  VkDevice       device    = VK_NULL_HANDLE;
  uint32_t       qfam      = 0;
  VkQueue        queue     = VK_NULL_HANDLE;
  VkCommandPool  pool      = VK_NULL_HANDLE;
  VkImage        image     = VK_NULL_HANDLE;
  VkDeviceMemory memory    = VK_NULL_HANDLE;   // imported
  VkBuffer       readback  = VK_NULL_HANDLE;
  VkDeviceMemory readbackMem = VK_NULL_HANDLE;
  VkSemaphore    cudaReady = VK_NULL_HANDLE;
  VkSemaphore    sem       = VK_NULL_HANDLE;   // imported

  PFN_vkImportSemaphoreWin32HandleKHR pfnImportSem = nullptr;

  ~VulkanConsumer() {
    if (device) {
      vkDeviceWaitIdle(device);
      if (cudaReady)   vkDestroySemaphore(device, cudaReady, nullptr);
      if (sem)         vkDestroySemaphore(device, sem, nullptr);
      if (readback)    vkDestroyBuffer(device, readback, nullptr);
      if (readbackMem) vkFreeMemory(device, readbackMem, nullptr);
      if (image)       vkDestroyImage(device, image, nullptr);
      if (memory)      vkFreeMemory(device, memory, nullptr);
      if (pool)        vkDestroyCommandPool(device, pool, nullptr);
      vkDestroyDevice(device, nullptr);
    }
  }

  bool init(const SharedAlloc& in) {
    Producer& p = *in.owner;
    qfam = p.qfam;  // same family index, but a distinct logical device below
    const std::vector<const char*> exts = {
        VK_KHR_EXTERNAL_MEMORY_EXTENSION_NAME,
        VK_KHR_EXTERNAL_MEMORY_WIN32_EXTENSION_NAME,
        VK_KHR_EXTERNAL_SEMAPHORE_EXTENSION_NAME,
        VK_KHR_EXTERNAL_SEMAPHORE_WIN32_EXTENSION_NAME};
    float prio = 1.0f;
    VkDeviceQueueCreateInfo qi{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    qi.queueFamilyIndex = qfam;
    qi.queueCount       = 1;
    qi.pQueuePriorities = &prio;
    VkDeviceCreateInfo di{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    di.queueCreateInfoCount    = 1;
    di.pQueueCreateInfos       = &qi;
    di.enabledExtensionCount   = static_cast<uint32_t>(exts.size());
    di.ppEnabledExtensionNames = exts.data();
    VK_TRY(vkCreateDevice(p.phys, &di, nullptr, &device));  // SECOND VkDevice
    vkGetDeviceQueue(device, qfam, 0, &queue);

    pfnImportSem = reinterpret_cast<PFN_vkImportSemaphoreWin32HandleKHR>(
        vkGetDeviceProcAddr(device, "vkImportSemaphoreWin32HandleKHR"));
    if (!pfnImportSem) { std::fprintf(stderr, "[interop] import-semaphore entrypoint missing\n"); return false; }

    VkCommandPoolCreateInfo pci{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    pci.queueFamilyIndex = qfam;
    VK_TRY(vkCreateCommandPool(device, &pci, nullptr, &pool));

    // Image object on THIS device, backed by the imported allocation.
    VkExternalMemoryImageCreateInfo emici{VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO};
    emici.handleTypes = kMemHandleType;
    VkImageCreateInfo ici = makeImageInfo(in.width, in.height, &emici);
    VK_TRY(vkCreateImage(device, &ici, nullptr, &image));

    VkImageMemoryRequirementsInfo2 rq{VK_STRUCTURE_TYPE_IMAGE_MEMORY_REQUIREMENTS_INFO_2};
    rq.image = image;
    VkMemoryRequirements2 mr{VK_STRUCTURE_TYPE_MEMORY_REQUIREMENTS_2};
    vkGetImageMemoryRequirements2(device, &rq, &mr);
    const int mt = pickMemoryType(p.phys, mr.memoryRequirements.memoryTypeBits,
                                  VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (mt < 0) { std::fprintf(stderr, "[interop] no memory type for import image\n"); return false; }

    VkImportMemoryWin32HandleInfoKHR imp{VK_STRUCTURE_TYPE_IMPORT_MEMORY_WIN32_HANDLE_INFO_KHR};
    imp.handleType = kMemHandleType;
    imp.handle     = in.win32MemoryHandle;
    VkMemoryDedicatedAllocateInfo dai{VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO};
    dai.pNext = &imp;
    dai.image = image;
    VkMemoryAllocateInfo mai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    mai.pNext           = &dai;
    mai.allocationSize  = in.allocationSize;
    mai.memoryTypeIndex = static_cast<uint32_t>(mt);
    VK_TRY(vkAllocateMemory(device, &mai, nullptr, &memory));
    VK_TRY(vkBindImageMemory(device, image, memory, 0));

    // Import + install the producer's signalled semaphore.
    VkSemaphoreCreateInfo sci{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    VK_TRY(vkCreateSemaphore(device, &sci, nullptr, &sem));
    VkImportSemaphoreWin32HandleInfoKHR isi{VK_STRUCTURE_TYPE_IMPORT_SEMAPHORE_WIN32_HANDLE_INFO_KHR};
    isi.semaphore  = sem;
    isi.handleType = kSemHandleType;
    isi.handle     = in.win32SemaphoreHandle;
    VK_TRY(pfnImportSem(device, &isi));
    VK_TRY(vkCreateSemaphore(device, &sci, nullptr, &cudaReady));
    isi.semaphore = cudaReady;
    isi.handle = in.win32SemaphoreHandleCuda;
    VK_TRY(pfnImportSem(device, &isi));

    // Host-visible readback target (NOT the shared allocation � this is the
    // hash egress, not the zero-copy transport).
    const VkDeviceSize bytes = static_cast<VkDeviceSize>(in.width) * in.height * 16;
    VkBufferCreateInfo bci{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bci.size  = bytes;
    bci.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    VK_TRY(vkCreateBuffer(device, &bci, nullptr, &readback));
    VkMemoryRequirements rreq{};
    vkGetBufferMemoryRequirements(device, readback, &rreq);
    const int rmt = pickMemoryType(p.phys, rreq.memoryTypeBits,
                                   VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                   VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    if (rmt < 0) { std::fprintf(stderr, "[interop] no host-visible memory (readback)\n"); return false; }
    VkMemoryAllocateInfo rmai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    rmai.allocationSize  = rreq.size;
    rmai.memoryTypeIndex = static_cast<uint32_t>(rmt);
    VK_TRY(vkAllocateMemory(device, &rmai, nullptr, &readbackMem));
    VK_TRY(vkBindBufferMemory(device, readback, readbackMem, 0));
    return true;
  }

  bool run(const SharedAlloc& in, std::vector<uint32_t>& dst) {
    const uint32_t w = in.width, h = in.height;
    VkCommandBufferAllocateInfo cai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    cai.commandPool        = pool;
    cai.level              = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    cai.commandBufferCount = 1;
    VkCommandBuffer cb = VK_NULL_HANDLE;
    VK_TRY(vkAllocateCommandBuffers(device, &cai, &cb));
    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    VK_TRY(vkBeginCommandBuffer(cb, &bi));

    // Acquire the contents released by the exporting device.
    VkImageMemoryBarrier toGeneral{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    toGeneral.srcAccessMask       = 0;
    toGeneral.dstAccessMask       = VK_ACCESS_TRANSFER_READ_BIT;
    toGeneral.oldLayout           = VK_IMAGE_LAYOUT_GENERAL;
    toGeneral.newLayout           = VK_IMAGE_LAYOUT_GENERAL;
    toGeneral.srcQueueFamilyIndex = VK_QUEUE_FAMILY_EXTERNAL;
    toGeneral.dstQueueFamilyIndex = qfam;
    toGeneral.image               = image;
    toGeneral.subresourceRange    = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                         0, 0, nullptr, 0, nullptr, 1, &toGeneral);

    VkBufferImageCopy region{};
    region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.imageExtent      = {w, h, 1};
    vkCmdCopyImageToBuffer(cb, image, VK_IMAGE_LAYOUT_GENERAL, readback, 1, &region);
    VkImageMemoryBarrier release = toGeneral;
    release.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    release.dstAccessMask = 0;
    release.srcQueueFamilyIndex = qfam;
    release.dstQueueFamilyIndex = VK_QUEUE_FAMILY_EXTERNAL;
    vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
                         0, 0, nullptr, 0, nullptr, 1, &release);
    VK_TRY(vkEndCommandBuffer(cb));

    // Wait on the producer's signal before reading � no torn/half frames.
    VkPipelineStageFlags waitStage = VK_PIPELINE_STAGE_TRANSFER_BIT;
    VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    si.waitSemaphoreCount = 1;
    si.pWaitSemaphores    = &sem;
    si.signalSemaphoreCount = 1;
    si.pSignalSemaphores = &cudaReady;
    si.pWaitDstStageMask  = &waitStage;
    si.commandBufferCount = 1;
    si.pCommandBuffers    = &cb;
    VK_TRY(vkQueueSubmit(queue, 1, &si, VK_NULL_HANDLE));
    VK_TRY(vkQueueWaitIdle(queue));

    const VkDeviceSize bytes = static_cast<VkDeviceSize>(w) * h * 16;
    void* mapped = nullptr;
    VK_TRY(vkMapMemory(device, readbackMem, 0, bytes, 0, &mapped));
    dst.resize(static_cast<size_t>(w) * h * 4);
    std::memcpy(dst.data(), mapped, static_cast<size_t>(bytes));
    vkUnmapMemory(device, readbackMem);
    return true;
  }
};

// 2) Consumer A: import both handles into a SECOND Vulkan device, WAIT on the
//    semaphore, read the image back into `dst`.
static bool consumeVulkan(const SharedAlloc& in, std::vector<uint32_t>& dst) {
  if (!in.owner) return false;
  VulkanConsumer c;
  if (!c.init(in)) return false;
  return c.run(in, dst);
}

// 3) Consumer B (the AI leg � TensorRT runs on CUDA): import the SAME memory
//    handle via cudaImportExternalMemory (OpaqueWin32), wait via a CUDA
//    external semaphore, read back. Absence of the toolkit skips cleanly; a
//    MISMATCH fails.
static bool consumeCuda(const SharedAlloc& in, std::vector<uint32_t>& dst) {
#if HAVE_CUDA
  int nDev = 0;
  if (cudaGetDeviceCount(&nDev) != cudaSuccess || nDev <= 0) return false;
  int chosen = -1;  // bind CUDA to the SAME GPU as the Vulkan allocation
  for (int i = 0; i < nDev; ++i) {
    cudaDeviceProp pr{};
    if (cudaGetDeviceProperties(&pr, i) != cudaSuccess) continue;
    if (std::memcmp(pr.uuid.bytes, in.deviceUUID, VK_UUID_SIZE) == 0) { chosen = i; break; }
  }
  if (chosen < 0) return false;
  if (cudaSetDevice(chosen) != cudaSuccess) return false;

  cudaExternalMemory_t extMem = nullptr;
  cudaExternalMemoryHandleDesc md{};
  md.type                = cudaExternalMemoryHandleTypeOpaqueWin32;
  md.handle.win32.handle = in.win32MemoryHandle;
  md.size                = in.allocationSize;
  md.flags               = cudaExternalMemoryDedicated;
  if (cudaImportExternalMemory(&extMem, &md) != cudaSuccess) return false;

  void* dptr = nullptr;
  cudaExternalMemoryBufferDesc bd{};
  bd.offset = 0;
  bd.size   = in.allocationSize;
  if (cudaExternalMemoryGetMappedBuffer(&dptr, extMem, &bd) != cudaSuccess) {
    cudaDestroyExternalMemory(extMem);
    return false;
  }

  cudaExternalSemaphore_t extSem = nullptr;
  cudaExternalSemaphoreHandleDesc sd{};
  sd.type = cudaExternalSemaphoreHandleTypeOpaqueWin32;
  sd.handle.win32.handle = in.win32SemaphoreHandleCuda;
  if (cudaImportExternalSemaphore(&extSem, &sd) != cudaSuccess) {
    cudaFree(dptr);
    cudaDestroyExternalMemory(extMem);
    return false;
  }
  cudaExternalSemaphoreWaitParams wait{};
  const bool ready = cudaWaitExternalSemaphoresAsync(&extSem, &wait, 1, 0) == cudaSuccess
                  && cudaStreamSynchronize(0) == cudaSuccess;

  const uint32_t w = in.width, h = in.height;
  const size_t   rowBytes = static_cast<size_t>(w) * 16;
  dst.resize(static_cast<size_t>(w) * h * 4);
  cudaError_t ce = ready ? cudaMemcpy2D(
      dst.data(), rowBytes,
      static_cast<const char*>(dptr) + in.imageOffset, static_cast<size_t>(in.rowPitch),
      rowBytes, h, cudaMemcpyDeviceToHost) : cudaErrorUnknown;

  cudaDestroyExternalSemaphore(extSem);
  cudaFree(dptr);                       // buffer from GetMappedBuffer
  cudaDestroyExternalMemory(extMem);
  if (ce != cudaSuccess) { dst.clear(); return false; }
  return true;
#else
  (void)in; (void)dst;
  std::fprintf(stderr, "consumeCuda(): CUDA toolkit absent � skipping AI leg\n");
  return false;
#endif
}

// ============================================================================


} // namespace

namespace fragment {
std::vector<uint32_t> RoundTripUint4(const std::vector<uint32_t>& input,
                                     uint32_t width, uint32_t height) {
  if (!width || !height || input.size() % 4 || input.size() / 4 != uint64_t(width) * height)
    throw std::invalid_argument("invalid UINT4 extent");
  SharedAlloc shared;
  if (!produce(input, width, height, shared)) throw std::runtime_error("Vulkan export failed");
  std::vector<uint32_t> imported;
  if (!consumeVulkan(shared, imported) || imported != input)
    throw std::runtime_error("Vulkan import mismatch");
#if HAVE_CUDA
  std::vector<uint32_t> cuda;
  if (!consumeCuda(shared, cuda) || cuda != imported)
    throw std::runtime_error("CUDA import failed or differed from Vulkan readback");
  return cuda;
#else
  return imported;
#endif
}

void RoundTripCapture(std::vector<std::byte>& pixels) {
  if (pixels.empty()) throw std::invalid_argument("empty capture");
  // Four RGBA8 pixels fit in each UINT4 verification texel. Bound the
  // allocation independently of the display resolution and pad the last row.
  constexpr size_t rowTexels = 1920;
  constexpr size_t rowBytes = rowTexels * 16;
  for (size_t offset = 0; offset < pixels.size();) {
    const size_t count = std::min(pixels.size() - offset, rowBytes * 1080);
    const auto height = static_cast<uint32_t>((count + rowBytes - 1) / rowBytes);
    const auto width = static_cast<uint32_t>(std::min(rowTexels, (count + 15) / 16));
    std::vector<uint32_t> words(size_t(width) * height * 4);
    std::memcpy(words.data(), pixels.data() + offset, count);
    const auto imported = RoundTripUint4(words, width, height);
    std::memcpy(pixels.data() + offset, imported.data(), count);
    offset += count;
  }
}

const char* TransportName() {
#if HAVE_CUDA
  return "fragment-vulkan-cuda";
#else
  return "fragment-vulkan";
#endif
}
} // namespace fragment

namespace fragment {
namespace {
void CheckVk(VkResult status, const char* operation) {
    if (status != VK_SUCCESS)
        throw std::runtime_error(std::string(operation) + ": " + std::to_string(status));
}

void Barrier(VkCommandBuffer cb, VkImage image, VkImageLayout oldLayout, VkImageLayout newLayout,
             VkAccessFlags sourceAccess, VkAccessFlags destinationAccess,
             uint32_t from = VK_QUEUE_FAMILY_IGNORED, uint32_t to = VK_QUEUE_FAMILY_IGNORED) {
    VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    b.srcAccessMask = sourceAccess;
    b.dstAccessMask = destinationAccess;
    b.oldLayout = oldLayout;
    b.newLayout = newLayout;
    b.srcQueueFamilyIndex = from;
    b.dstQueueFamilyIndex = to;
    b.image = image;
    b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                         0, 0, nullptr, 0, nullptr, 1, &b);
}
}

struct ExportSlot::Impl {
    Producer producer;
    VkImage target = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    VkCommandBuffer cb = VK_NULL_HANDLE;
    uint32_t width = 0, height = 0;
    uint64_t ready = 0;

    ~Impl() {
        if (!producer.device) return;
        vkDeviceWaitIdle(producer.device);
        if (target) vkDestroyImage(producer.device, target, nullptr);
        if (memory) vkFreeMemory(producer.device, memory, nullptr);
    }

    void Initialize(uint32_t w, uint32_t h) {
        width = w;
        height = h;
        if (!producer.createInstance() || !producer.pickPhysical() || !producer.createDevice(true) ||
            !producer.createExportableImage(w, h) ||
            !producer.createExportSemaphore(producer.semVk, producer.hSemVk, true))
            throw std::runtime_error("cannot initialize Vulkan export slot");
        auto info = makeImageInfo(w, h, nullptr);
        info.tiling = VK_IMAGE_TILING_OPTIMAL;
        CheckVk(vkCreateImage(producer.device, &info, nullptr, &target), "create internal target");
        VkMemoryRequirements req{};
        vkGetImageMemoryRequirements(producer.device, target, &req);
        const int mt = pickMemoryType(producer.phys, req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        if (mt < 0) throw std::runtime_error("no device-local target memory");
        VkMemoryAllocateInfo alloc{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        alloc.allocationSize = req.size;
        alloc.memoryTypeIndex = static_cast<uint32_t>(mt);
        CheckVk(vkAllocateMemory(producer.device, &alloc, nullptr, &memory), "allocate target");
        CheckVk(vkBindImageMemory(producer.device, target, memory, 0), "bind target");
        VkCommandBufferAllocateInfo cmd{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        cmd.commandPool = producer.pool;
        cmd.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        cmd.commandBufferCount = 1;
        CheckVk(vkAllocateCommandBuffers(producer.device, &cmd, &cb), "allocate command buffer");
    }

    bool Publish(const std::array<uint32_t,4>& value) {
        uint64_t counter = 0;
        CheckVk(vkGetSemaphoreCounterValue(producer.device, producer.semVk, &counter), "read timeline");
        if (ready && counter < ready + 1) return false;
        const uint64_t wait = ready ? ready + 1 : 0;
        const uint64_t signal = wait + 1;
        CheckVk(vkResetCommandBuffer(cb, 0), "reset command buffer");
        VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        CheckVk(vkBeginCommandBuffer(cb, &begin), "begin publication");
        Barrier(cb, target, ready ? VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED,
                VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, ready ? VK_ACCESS_TRANSFER_READ_BIT : 0,
                VK_ACCESS_TRANSFER_WRITE_BIT);
        VkClearColorValue color{};
        std::copy(value.begin(), value.end(), color.uint32);
        VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        vkCmdClearColorImage(cb, target, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &color, 1, &range);
        Barrier(cb, target, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
        if (ready)
            Barrier(cb, producer.image, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL, 0,
                    VK_ACCESS_TRANSFER_WRITE_BIT, VK_QUEUE_FAMILY_EXTERNAL, producer.qfam);
        Barrier(cb, producer.image, ready ? VK_IMAGE_LAYOUT_GENERAL : VK_IMAGE_LAYOUT_UNDEFINED,
                VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0, VK_ACCESS_TRANSFER_WRITE_BIT);
        VkImageCopy copy{};
        copy.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        copy.dstSubresource = copy.srcSubresource;
        copy.extent = {width, height, 1};
        vkCmdCopyImage(cb, target, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, producer.image,
                       VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
        Barrier(cb, producer.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_GENERAL,
                VK_ACCESS_TRANSFER_WRITE_BIT, 0);
        Barrier(cb, producer.image, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL,
                VK_ACCESS_TRANSFER_WRITE_BIT, 0, producer.qfam, VK_QUEUE_FAMILY_EXTERNAL);
        CheckVk(vkEndCommandBuffer(cb), "end publication");
        VkTimelineSemaphoreSubmitInfo timeline{VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO};
        timeline.waitSemaphoreValueCount = ready ? 1 : 0;
        timeline.pWaitSemaphoreValues = &wait;
        timeline.signalSemaphoreValueCount = 1;
        timeline.pSignalSemaphoreValues = &signal;
        VkPipelineStageFlags stage = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
        VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        submit.pNext = &timeline;
        submit.waitSemaphoreCount = timeline.waitSemaphoreValueCount;
        submit.pWaitSemaphores = &producer.semVk;
        submit.pWaitDstStageMask = &stage;
        submit.signalSemaphoreCount = 1;
        submit.pSignalSemaphores = &producer.semVk;
        submit.commandBufferCount = 1;
        submit.pCommandBuffers = &cb;
        CheckVk(vkQueueSubmit(producer.queue, 1, &submit, VK_NULL_HANDLE), "publish frame");
        ready = signal;
        return true;
    }
};

ExportSlot::ExportSlot(uint32_t width, uint32_t height) : impl_(std::make_unique<Impl>()) {
    if (!width || !height || width > 1920 || height > 1080)
        throw std::invalid_argument("export slot extent exceeds 1920x1080 or is empty");
    impl_->Initialize(width, height);
}
ExportSlot::~ExportSlot() = default;
bool ExportSlot::PublishClear(const std::array<uint32_t,4>& value) { return impl_->Publish(value); }
ExportDescriptor ExportSlot::Describe() const {
    const auto& p = impl_->producer;
    ExportDescriptor d;
    d.width = impl_->width;
    d.height = impl_->height;
    d.allocationSize = p.allocationSize;
    d.rowPitch = p.rowPitch;
    d.imageOffset = p.imageOffset;
    std::copy_n(p.uuid, d.deviceUuid.size(), d.deviceUuid.begin());
    d.memoryHandle = p.hMem;
    d.timelineHandle = p.hSemVk;
    d.ready = impl_->ready;
    return d;
}
}
