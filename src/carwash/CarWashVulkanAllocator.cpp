// src/carwash/CarWashVulkanAllocator.cpp
#include "CarWashVulkanAllocator.h"

#include "hash_contract.h"  // fh::makePattern — the trusted, float-free contract

namespace cw {

CarWashVulkanAllocator::~CarWashVulkanAllocator() { Destroy(); }

void CarWashVulkanAllocator::Destroy() {
  if (device_) {
    vkDeviceWaitIdle(device_);
    if (sem_)        vkDestroySemaphore(device_, sem_, nullptr);
    if (staging_)    vkDestroyBuffer(device_, staging_, nullptr);
    if (stagingMem_) vkFreeMemory(device_, stagingMem_, nullptr);
    if (image_)      vkDestroyImage(device_, image_, nullptr);
    if (memory_)     vkFreeMemory(device_, memory_, nullptr);
    if (pool_)       vkDestroyCommandPool(device_, pool_, nullptr);
    vkDestroyDevice(device_, nullptr);
  }
  if (hMem_) CloseHandle(hMem_);
  if (hSem_) CloseHandle(hSem_);
  if (instance_) vkDestroyInstance(instance_, nullptr);
  sem_ = VK_NULL_HANDLE; staging_ = VK_NULL_HANDLE; stagingMem_ = VK_NULL_HANDLE;
  image_ = VK_NULL_HANDLE; memory_ = VK_NULL_HANDLE; pool_ = VK_NULL_HANDLE;
  device_ = VK_NULL_HANDLE; instance_ = VK_NULL_HANDLE;
  hMem_ = nullptr; hSem_ = nullptr;
}

bool CarWashVulkanAllocator::CreateInstance() {
  VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
  app.pApplicationName = "CarWashExperimental";
  app.apiVersion       = VK_API_VERSION_1_2;  // external mem/sem are core here
  VkInstanceCreateInfo ci{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
  ci.pApplicationInfo = &app;
  CW_VK_TRY(vkCreateInstance(&ci, nullptr, &instance_));
  return true;
}

bool CarWashVulkanAllocator::PickPhysical() {
  uint32_t n = 0;
  vkEnumeratePhysicalDevices(instance_, &n, nullptr);
  if (n == 0) { std::fprintf(stderr, "[carwash] no Vulkan device\n"); return false; }
  std::vector<VkPhysicalDevice> devs(n);
  vkEnumeratePhysicalDevices(instance_, &n, devs.data());
  const std::vector<const char*> need = {
      VK_KHR_EXTERNAL_MEMORY_WIN32_EXTENSION_NAME,
      VK_KHR_EXTERNAL_SEMAPHORE_WIN32_EXTENSION_NAME};
  for (VkPhysicalDevice d : devs) {
    if (presentExtensions(d, need).size() != need.size()) continue;
    uint32_t fam = 0;
    if (!pickQueueFamily(d, fam)) continue;
    phys_ = d; qfam_ = fam;
    VkPhysicalDeviceIDProperties idp{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ID_PROPERTIES};
    VkPhysicalDeviceProperties2 p2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2};
    p2.pNext = &idp;
    vkGetPhysicalDeviceProperties2(phys_, &p2);
    std::memcpy(uuid_, idp.deviceUUID, VK_UUID_SIZE);
    return true;
  }
  std::fprintf(stderr, "[carwash] no device with external-memory-win32 support\n");
  return false;
}

bool CarWashVulkanAllocator::CreateDevice() {
  const std::vector<const char*> wanted = {
      VK_KHR_EXTERNAL_MEMORY_EXTENSION_NAME,
      VK_KHR_EXTERNAL_MEMORY_WIN32_EXTENSION_NAME,
      VK_KHR_EXTERNAL_SEMAPHORE_EXTENSION_NAME,
      VK_KHR_EXTERNAL_SEMAPHORE_WIN32_EXTENSION_NAME};
  const auto exts = presentExtensions(phys_, wanted);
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

  pfnGetMemHandle_ = reinterpret_cast<PFN_vkGetMemoryWin32HandleKHR>(
      vkGetDeviceProcAddr(device_, "vkGetMemoryWin32HandleKHR"));
  pfnGetSemHandle_ = reinterpret_cast<PFN_vkGetSemaphoreWin32HandleKHR>(
      vkGetDeviceProcAddr(device_, "vkGetSemaphoreWin32HandleKHR"));
  if (!pfnGetMemHandle_ || !pfnGetSemHandle_) {
    std::fprintf(stderr, "[carwash] win32 export entrypoints missing\n");
    return false;
  }
  VkCommandPoolCreateInfo pci{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
  pci.queueFamilyIndex = qfam_;
  CW_VK_TRY(vkCreateCommandPool(device_, &pci, nullptr, &pool_));
  return true;
}

bool CarWashVulkanAllocator::CreateExportableImage() {
  VkExternalMemoryImageCreateInfo emici{
      VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO};
  emici.handleTypes = kMemHandleType;
  VkImageCreateInfo ici = makeLinearImageInfo(width_, height_, &emici);
  CW_VK_TRY(vkCreateImage(device_, &ici, nullptr, &image_));

  VkImageMemoryRequirementsInfo2 rq{VK_STRUCTURE_TYPE_IMAGE_MEMORY_REQUIREMENTS_INFO_2};
  rq.image = image_;
  VkMemoryRequirements2 mr{VK_STRUCTURE_TYPE_MEMORY_REQUIREMENTS_2};
  vkGetImageMemoryRequirements2(device_, &rq, &mr);
  allocationSize_ = mr.memoryRequirements.size;

  const int mt = pickMemoryType(phys_, mr.memoryRequirements.memoryTypeBits,
                                VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
  if (mt < 0) { std::fprintf(stderr, "[carwash] no memory type for export image\n"); return false; }

  // NAMED OPAQUE_WIN32 export so a SEPARATE process can open the same memory.
  const std::wstring wMemName = widen(memName_);
  VkExportMemoryWin32HandleInfoKHR exportName{
      VK_STRUCTURE_TYPE_EXPORT_MEMORY_WIN32_HANDLE_INFO_KHR};
  exportName.dwAccess = GENERIC_ALL;
  exportName.name     = wMemName.c_str();

  VkExportMemoryAllocateInfo emai{VK_STRUCTURE_TYPE_EXPORT_MEMORY_ALLOCATE_INFO};
  emai.pNext       = &exportName;
  emai.handleTypes = kMemHandleType;
  // Dedicated allocation: required for external images on many drivers.
  VkMemoryDedicatedAllocateInfo dai{VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO};
  dai.pNext = &emai;
  dai.image = image_;
  VkMemoryAllocateInfo mai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
  mai.pNext           = &dai;
  mai.allocationSize  = allocationSize_;
  mai.memoryTypeIndex = static_cast<uint32_t>(mt);
  CW_VK_TRY(vkAllocateMemory(device_, &mai, nullptr, &memory_));
  CW_VK_TRY(vkBindImageMemory(device_, image_, memory_, 0));

  VkImageSubresource sub{VK_IMAGE_ASPECT_COLOR_BIT, 0, 0};
  VkSubresourceLayout sl{};
  vkGetImageSubresourceLayout(device_, image_, &sub, &sl);
  rowPitch_    = sl.rowPitch;
  imageOffset_ = sl.offset;

  // Local keep-alive handle for the named export (RAII-closed in Destroy()).
  VkMemoryGetWin32HandleInfoKHR gi{VK_STRUCTURE_TYPE_MEMORY_GET_WIN32_HANDLE_INFO_KHR};
  gi.memory     = memory_;
  gi.handleType = kMemHandleType;
  CW_VK_TRY(pfnGetMemHandle_(device_, &gi, &hMem_));
  return true;
}

bool CarWashVulkanAllocator::CreateExportSemaphore() {
  const std::wstring wSemName = widen(semName_);
  VkExportSemaphoreWin32HandleInfoKHR exportName{
      VK_STRUCTURE_TYPE_EXPORT_SEMAPHORE_WIN32_HANDLE_INFO_KHR};
  exportName.dwAccess = GENERIC_ALL;
  exportName.name     = wSemName.c_str();

  VkExportSemaphoreCreateInfo esci{VK_STRUCTURE_TYPE_EXPORT_SEMAPHORE_CREATE_INFO};
  esci.pNext       = &exportName;
  esci.handleTypes = kSemHandleType;
  VkSemaphoreCreateInfo sci{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
  sci.pNext = &esci;
  CW_VK_TRY(vkCreateSemaphore(device_, &sci, nullptr, &sem_));

  VkSemaphoreGetWin32HandleInfoKHR gi{VK_STRUCTURE_TYPE_SEMAPHORE_GET_WIN32_HANDLE_INFO_KHR};
  gi.semaphore  = sem_;
  gi.handleType = kSemHandleType;
  CW_VK_TRY(pfnGetSemHandle_(device_, &gi, &hSem_));
  return true;
}

bool CarWashVulkanAllocator::Allocate(uint32_t w, uint32_t h, uint64_t seed) {
  Destroy();  // idempotent-destructive per HdRenderBuffer::Allocate contract
  width_ = w; height_ = h; seed_ = seed;

  // Unique per-process names so concurrent producers never collide.
  char buf[128];
  const unsigned long pid = static_cast<unsigned long>(GetCurrentProcessId());
  std::snprintf(buf, sizeof(buf), "Local\\CarWashMem-%lu-%llu", pid,
                static_cast<unsigned long long>(seed));
  memName_ = buf;
  std::snprintf(buf, sizeof(buf), "Local\\CarWashSem-%lu-%llu", pid,
                static_cast<unsigned long long>(seed));
  semName_ = buf;

  if (!CreateInstance())        return false;
  if (!PickPhysical())          return false;
  if (!CreateDevice())          return false;
  if (!CreateExportableImage()) return false;
  if (!CreateExportSemaphore()) return false;
  return true;
}

bool CarWashVulkanAllocator::UploadPatternAndSignal() {
  if (!IsAllocated()) return false;
  const std::vector<uint32_t> pattern = fh::makePattern(seed_, width_, height_);
  const VkDeviceSize bytes =
      static_cast<VkDeviceSize>(width_) * height_ * kIntegrityTexelBytes;

  // One-time staging upload (the ONLY sanctioned host copy of pixel data).
  VkBufferCreateInfo bci{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
  bci.size        = bytes;
  bci.usage       = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
  bci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
  CW_VK_TRY(vkCreateBuffer(device_, &bci, nullptr, &staging_));
  VkMemoryRequirements sreq{};
  vkGetBufferMemoryRequirements(device_, staging_, &sreq);
  const int smt = pickMemoryType(phys_, sreq.memoryTypeBits,
                                 VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                 VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
  if (smt < 0) { std::fprintf(stderr, "[carwash] no host-visible memory\n"); return false; }
  VkMemoryAllocateInfo smai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
  smai.allocationSize  = sreq.size;
  smai.memoryTypeIndex = static_cast<uint32_t>(smt);
  CW_VK_TRY(vkAllocateMemory(device_, &smai, nullptr, &stagingMem_));
  CW_VK_TRY(vkBindBufferMemory(device_, staging_, stagingMem_, 0));
  void* mapped = nullptr;
  CW_VK_TRY(vkMapMemory(device_, stagingMem_, 0, bytes, 0, &mapped));
  std::memcpy(mapped, pattern.data(), static_cast<size_t>(bytes));
  vkUnmapMemory(device_, stagingMem_);

  VkCommandBufferAllocateInfo cai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
  cai.commandPool        = pool_;
  cai.level              = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
  cai.commandBufferCount = 1;
  VkCommandBuffer cb = VK_NULL_HANDLE;
  CW_VK_TRY(vkAllocateCommandBuffers(device_, &cai, &cb));
  VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
  bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
  CW_VK_TRY(vkBeginCommandBuffer(cb, &bi));

  VkImageMemoryBarrier toDst{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
  toDst.srcAccessMask       = 0;
  toDst.dstAccessMask       = VK_ACCESS_TRANSFER_WRITE_BIT;
  toDst.oldLayout           = VK_IMAGE_LAYOUT_UNDEFINED;
  toDst.newLayout           = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
  toDst.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
  toDst.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
  toDst.image               = image_;
  toDst.subresourceRange    = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
  vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                       VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr,
                       1, &toDst);

  VkBufferImageCopy region{};
  region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
  region.imageExtent      = {width_, height_, 1};
  vkCmdCopyBufferToImage(cb, staging_, image_,
                         VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);

  // Land in GENERAL so the importing device can copy from it without a
  // content-discarding transition (GENERAL is a valid transfer-source layout).
  VkImageMemoryBarrier toGeneral{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
  toGeneral.srcAccessMask       = VK_ACCESS_TRANSFER_WRITE_BIT;
  toGeneral.dstAccessMask       = 0;
  toGeneral.oldLayout           = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
  toGeneral.newLayout           = VK_IMAGE_LAYOUT_GENERAL;
  toGeneral.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
  toGeneral.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
  toGeneral.image               = image_;
  toGeneral.subresourceRange    = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
  vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT,
                       VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0, 0, nullptr, 0,
                       nullptr, 1, &toGeneral);

  CW_VK_TRY(vkEndCommandBuffer(cb));

  VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
  si.commandBufferCount   = 1;
  si.pCommandBuffers      = &cb;
  si.signalSemaphoreCount = 1;
  si.pSignalSemaphores    = &sem_;
  CW_VK_TRY(vkQueueSubmit(queue_, 1, &si, VK_NULL_HANDLE));
  return true;
}

ExternalImageDesc CarWashVulkanAllocator::Describe() const {
  ExternalImageDesc d;
  d.seed           = seed_;
  d.width          = width_;
  d.height         = height_;
  d.allocationSize = allocationSize_;
  d.rowPitch       = rowPitch_;
  d.imageOffset    = imageOffset_;
  std::memcpy(d.deviceUUID, uuid_, VK_UUID_SIZE);
  d.memoryName     = memName_;
  d.semaphoreName  = semName_;
  return d;
}

}  // namespace cw
