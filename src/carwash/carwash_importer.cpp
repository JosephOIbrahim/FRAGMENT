// src/carwash/carwash_importer.cpp
//
// The standalone importer — the proven M2 consumer, reused as a SEPARATE
// process (spec §m3). It reads the producer's handshake file, imports the SAME
// device memory and semaphore BY NAME (OPAQUE_WIN32), waits on the producer's
// signal, and reads the image back on its own Vulkan device. It hashes what
// came OUT of the importing context and prints ROUNDTRIP_HASH — the trusted
// check compares that against the Python reference for the seed.
//
// No CPU copy of the shared allocation happens on the import: the only host
// copy is the final readback into a host-visible buffer, which is the hash
// egress, NOT the zero-copy transport (identical to the M2 contract).
// RAII on every object.

#include "VulkanExternal.h"
#include "Handshake.h"
#include "hash_contract.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace {
using namespace cw;

struct Importer {
  VkInstance     instance_ = VK_NULL_HANDLE;
  VkPhysicalDevice phys_   = VK_NULL_HANDLE;
  uint32_t       qfam_     = 0;
  VkDevice       device_   = VK_NULL_HANDLE;
  VkQueue        queue_    = VK_NULL_HANDLE;
  VkCommandPool  pool_     = VK_NULL_HANDLE;
  VkImage        image_    = VK_NULL_HANDLE;
  VkDeviceMemory memory_   = VK_NULL_HANDLE;   // imported (named)
  VkBuffer       readback_    = VK_NULL_HANDLE;
  VkDeviceMemory readbackMem_ = VK_NULL_HANDLE;
  VkSemaphore    sem_      = VK_NULL_HANDLE;    // imported (named)

  PFN_vkImportSemaphoreWin32HandleKHR pfnImportSem_ = nullptr;

  ~Importer() {
    if (device_) {
      vkDeviceWaitIdle(device_);
      if (sem_)         vkDestroySemaphore(device_, sem_, nullptr);
      if (readback_)    vkDestroyBuffer(device_, readback_, nullptr);
      if (readbackMem_) vkFreeMemory(device_, readbackMem_, nullptr);
      if (image_)       vkDestroyImage(device_, image_, nullptr);
      if (memory_)      vkFreeMemory(device_, memory_, nullptr);
      if (pool_)        vkDestroyCommandPool(device_, pool_, nullptr);
      vkDestroyDevice(device_, nullptr);
    }
    if (instance_) vkDestroyInstance(instance_, nullptr);
  }

  bool createInstance() {
    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.pApplicationName = "carwash_importer";
    app.apiVersion       = VK_API_VERSION_1_2;
    VkInstanceCreateInfo ci{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    ci.pApplicationInfo = &app;
    CW_VK_TRY(vkCreateInstance(&ci, nullptr, &instance_));
    return true;
  }

  bool pickPhysical(const ExternalImageDesc& in) {
    uint32_t n = 0;
    vkEnumeratePhysicalDevices(instance_, &n, nullptr);
    if (n == 0) { std::fprintf(stderr, "[carwash] no Vulkan device\n"); return false; }
    std::vector<VkPhysicalDevice> devs(n);
    vkEnumeratePhysicalDevices(instance_, &n, devs.data());
    const std::vector<const char*> need = {
        VK_KHR_EXTERNAL_MEMORY_WIN32_EXTENSION_NAME,
        VK_KHR_EXTERNAL_SEMAPHORE_WIN32_EXTENSION_NAME};
    VkPhysicalDevice fallback = VK_NULL_HANDLE;
    uint32_t fallbackFam = 0;
    for (VkPhysicalDevice d : devs) {
      if (presentExtensions(d, need).size() != need.size()) continue;
      uint32_t fam = 0;
      if (!pickQueueFamily(d, fam)) continue;
      VkPhysicalDeviceIDProperties idp{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ID_PROPERTIES};
      VkPhysicalDeviceProperties2 p2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2};
      p2.pNext = &idp;
      vkGetPhysicalDeviceProperties2(d, &p2);
      if (fallback == VK_NULL_HANDLE) { fallback = d; fallbackFam = fam; }
      // Bind to the SAME GPU the producer exported from.
      if (std::memcmp(idp.deviceUUID, in.deviceUUID, VK_UUID_SIZE) == 0) {
        phys_ = d; qfam_ = fam; return true;
      }
    }
    if (fallback != VK_NULL_HANDLE) { phys_ = fallback; qfam_ = fallbackFam; return true; }
    std::fprintf(stderr, "[carwash] no importable device\n");
    return false;
  }

  bool createDevice() {
    const std::vector<const char*> exts = {
        VK_KHR_EXTERNAL_MEMORY_EXTENSION_NAME,
        VK_KHR_EXTERNAL_MEMORY_WIN32_EXTENSION_NAME,
        VK_KHR_EXTERNAL_SEMAPHORE_EXTENSION_NAME,
        VK_KHR_EXTERNAL_SEMAPHORE_WIN32_EXTENSION_NAME};
    float prio = 1.0f;
    VkDeviceQueueCreateInfo qi{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    qi.queueFamilyIndex = qfam_;
    qi.queueCount       = 1;
    qi.pQueuePriorities = &prio;
    VkDeviceCreateInfo di{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    di.queueCreateInfoCount    = 1;
    di.pQueueCreateInfos       = &qi;
    di.enabledExtensionCount   = static_cast<uint32_t>(exts.size());
    di.ppEnabledExtensionNames = exts.data();
    CW_VK_TRY(vkCreateDevice(phys_, &di, nullptr, &device_));
    vkGetDeviceQueue(device_, qfam_, 0, &queue_);
    pfnImportSem_ = reinterpret_cast<PFN_vkImportSemaphoreWin32HandleKHR>(
        vkGetDeviceProcAddr(device_, "vkImportSemaphoreWin32HandleKHR"));
    if (!pfnImportSem_) { std::fprintf(stderr, "[carwash] import-sem entrypoint missing\n"); return false; }
    VkCommandPoolCreateInfo pci{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    pci.queueFamilyIndex = qfam_;
    CW_VK_TRY(vkCreateCommandPool(device_, &pci, nullptr, &pool_));
    return true;
  }

  bool importMemoryByName(const ExternalImageDesc& in) {
    VkExternalMemoryImageCreateInfo emici{
        VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO};
    emici.handleTypes = kMemHandleType;
    VkImageCreateInfo ici = makeLinearImageInfo(in.width, in.height, &emici);
    CW_VK_TRY(vkCreateImage(device_, &ici, nullptr, &image_));

    VkImageMemoryRequirementsInfo2 rq{VK_STRUCTURE_TYPE_IMAGE_MEMORY_REQUIREMENTS_INFO_2};
    rq.image = image_;
    VkMemoryRequirements2 mr{VK_STRUCTURE_TYPE_MEMORY_REQUIREMENTS_2};
    vkGetImageMemoryRequirements2(device_, &rq, &mr);
    const int mt = pickMemoryType(phys_, mr.memoryRequirements.memoryTypeBits,
                                  VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (mt < 0) { std::fprintf(stderr, "[carwash] no memory type for import image\n"); return false; }

    // Import BY NAME: handle = NULL, name set (cross-process OPAQUE_WIN32).
    const std::wstring wMemName = widen(in.memoryName);
    VkImportMemoryWin32HandleInfoKHR imp{
        VK_STRUCTURE_TYPE_IMPORT_MEMORY_WIN32_HANDLE_INFO_KHR};
    imp.handleType = kMemHandleType;
    imp.handle     = nullptr;
    imp.name       = wMemName.c_str();
    VkMemoryDedicatedAllocateInfo dai{VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO};
    dai.pNext = &imp;
    dai.image = image_;
    VkMemoryAllocateInfo mai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    mai.pNext           = &dai;
    mai.allocationSize  = in.allocationSize;
    mai.memoryTypeIndex = static_cast<uint32_t>(mt);
    CW_VK_TRY(vkAllocateMemory(device_, &mai, nullptr, &memory_));
    CW_VK_TRY(vkBindImageMemory(device_, image_, memory_, 0));
    return true;
  }

  bool importSemaphoreByName(const ExternalImageDesc& in) {
    VkSemaphoreCreateInfo sci{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    CW_VK_TRY(vkCreateSemaphore(device_, &sci, nullptr, &sem_));
    const std::wstring wSemName = widen(in.semaphoreName);
    VkImportSemaphoreWin32HandleInfoKHR isi{
        VK_STRUCTURE_TYPE_IMPORT_SEMAPHORE_WIN32_HANDLE_INFO_KHR};
    isi.semaphore  = sem_;
    isi.handleType = kSemHandleType;
    isi.handle     = nullptr;
    isi.name       = wSemName.c_str();
    CW_VK_TRY(pfnImportSem_(device_, &isi));
    return true;
  }

  bool createReadback(const ExternalImageDesc& in) {
    const VkDeviceSize bytes =
        static_cast<VkDeviceSize>(in.width) * in.height * kIntegrityTexelBytes;
    VkBufferCreateInfo bci{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bci.size  = bytes;
    bci.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    CW_VK_TRY(vkCreateBuffer(device_, &bci, nullptr, &readback_));
    VkMemoryRequirements rreq{};
    vkGetBufferMemoryRequirements(device_, readback_, &rreq);
    const int rmt = pickMemoryType(phys_, rreq.memoryTypeBits,
                                   VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                   VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    if (rmt < 0) { std::fprintf(stderr, "[carwash] no host-visible memory (readback)\n"); return false; }
    VkMemoryAllocateInfo rmai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    rmai.allocationSize  = rreq.size;
    rmai.memoryTypeIndex = static_cast<uint32_t>(rmt);
    CW_VK_TRY(vkAllocateMemory(device_, &rmai, nullptr, &readbackMem_));
    CW_VK_TRY(vkBindBufferMemory(device_, readback_, readbackMem_, 0));
    return true;
  }

  bool readback(const ExternalImageDesc& in, std::vector<uint32_t>& dst) {
    const uint32_t w = in.width, h = in.height;
    VkCommandBufferAllocateInfo cai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    cai.commandPool        = pool_;
    cai.level              = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    cai.commandBufferCount = 1;
    VkCommandBuffer cb = VK_NULL_HANDLE;
    CW_VK_TRY(vkAllocateCommandBuffers(device_, &cai, &cb));
    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    CW_VK_TRY(vkBeginCommandBuffer(cb, &bi));

    // Adopt the shared image into GENERAL on this device. LINEAR tiling means
    // this transition does not reorganize (or discard) the backing bytes.
    VkImageMemoryBarrier toGeneral{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    toGeneral.srcAccessMask       = 0;
    toGeneral.dstAccessMask       = VK_ACCESS_TRANSFER_READ_BIT;
    toGeneral.oldLayout           = VK_IMAGE_LAYOUT_UNDEFINED;
    toGeneral.newLayout           = VK_IMAGE_LAYOUT_GENERAL;
    toGeneral.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    toGeneral.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    toGeneral.image               = image_;
    toGeneral.subresourceRange    = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                         VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0,
                         nullptr, 1, &toGeneral);

    VkBufferImageCopy region{};
    region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.imageExtent      = {w, h, 1};
    vkCmdCopyImageToBuffer(cb, image_, VK_IMAGE_LAYOUT_GENERAL, readback_, 1, &region);
    CW_VK_TRY(vkEndCommandBuffer(cb));

    // WAIT on the producer's signal before reading — no torn/half frames.
    VkPipelineStageFlags waitStage = VK_PIPELINE_STAGE_TRANSFER_BIT;
    VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    si.waitSemaphoreCount = 1;
    si.pWaitSemaphores    = &sem_;
    si.pWaitDstStageMask  = &waitStage;
    si.commandBufferCount = 1;
    si.pCommandBuffers    = &cb;
    CW_VK_TRY(vkQueueSubmit(queue_, 1, &si, VK_NULL_HANDLE));
    CW_VK_TRY(vkQueueWaitIdle(queue_));

    const VkDeviceSize bytes =
        static_cast<VkDeviceSize>(w) * h * kIntegrityTexelBytes;
    void* mapped = nullptr;
    CW_VK_TRY(vkMapMemory(device_, readbackMem_, 0, bytes, 0, &mapped));
    dst.resize(static_cast<size_t>(w) * h * 4);
    std::memcpy(dst.data(), mapped, static_cast<size_t>(bytes));
    vkUnmapMemory(device_, readbackMem_);
    return true;
  }

  bool run(const ExternalImageDesc& in, std::vector<uint32_t>& dst) {
    if (!createInstance())        return false;
    if (!pickPhysical(in))        return false;
    if (!createDevice())          return false;
    if (!importMemoryByName(in))  return false;
    if (!importSemaphoreByName(in)) return false;
    if (!createReadback(in))      return false;
    if (!readback(in, dst))       return false;
    return true;
  }
};

}  // namespace

int main(int argc, char** argv) {
  std::string handshake;
  for (int i = 1; i < argc; ++i) {
    if (!std::strcmp(argv[i], "--handshake") && i + 1 < argc) handshake = argv[i + 1];
  }
  if (handshake.empty()) {
    std::fprintf(stderr, "usage: carwash_importer --handshake <file>\n");
    return 2;
  }

  cw::ExternalImageDesc desc;
  if (!cw::ReadHandshake(handshake, desc)) {
    std::printf("ROUNDTRIP_FAILED stage=handshake-read\n");
    return 3;
  }

  std::vector<uint32_t> back;
  {
    Importer imp;
    if (!imp.run(desc, back)) { std::printf("ROUNDTRIP_FAILED stage=import\n"); return 4; }
  }
  if (back.size() != static_cast<size_t>(desc.width) * desc.height * 4) {
    std::printf("ROUNDTRIP_FAILED stage=size\n");
    return 5;
  }

  const uint64_t outHash = fh::fnv1a64(back);
  std::printf("ROUNDTRIP_HASH=%016llx\n", static_cast<unsigned long long>(outHash));
  return 0;
}
