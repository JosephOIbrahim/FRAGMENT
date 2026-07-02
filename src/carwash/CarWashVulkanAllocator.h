// src/carwash/CarWashVulkanAllocator.h
//
// CarWashVulkanAllocator — the producer-side engine named in the ZeroCopyBridge
// specification: it allocates the exportable, DEVICE_LOCAL, LINEAR-tiled
// R32G32B32A32_UINT VkImage backed by NAMED OPAQUE_WIN32 device memory, uploads
// a one-time seed-derived pattern via staging (the only sanctioned host copy),
// signals an exported (named) semaphore, and exports the OS-level names so a
// separate process can import the SAME allocation zero-copy.
//
// This is the M2 Producer generalised for cross-process sharing and reuse by
// CarWashExternalBuffer (the HdRenderBuffer subclass). RAII: the destructor
// releases every Vulkan object in reverse order and closes every Win32 handle.
// No hardcoded device/queue indices — everything is queried and selected.
#pragma once

#include "VulkanExternal.h"

#include <memory>
#include <string>

namespace cw {

class CarWashVulkanAllocator {
 public:
  CarWashVulkanAllocator() = default;
  ~CarWashVulkanAllocator();

  CarWashVulkanAllocator(const CarWashVulkanAllocator&) = delete;
  CarWashVulkanAllocator& operator=(const CarWashVulkanAllocator&) = delete;

  // Allocate the exportable image at (w,h) and export named handles. `seed`
  // uniquifies the OS handle names and (via UploadPattern) the payload.
  // Idempotent-destructive per the HdRenderBuffer contract: a second call
  // tears the old allocation down first.
  bool Allocate(uint32_t w, uint32_t h, uint64_t seed);

  // One-time staging upload of the seed-derived integrity pattern, then signal
  // the exported semaphore so a waiting consumer may read a complete frame.
  bool UploadPatternAndSignal();

  bool IsAllocated() const { return image_ != VK_NULL_HANDLE; }

  // Everything the importing process needs, including the OS handle names.
  ExternalImageDesc Describe() const;

  uint32_t width()  const { return width_; }
  uint32_t height() const { return height_; }

 private:
  void Destroy();
  bool CreateInstance();
  bool PickPhysical();
  bool CreateDevice();
  bool CreateExportableImage();
  bool CreateExportSemaphore();

  VkInstance       instance_ = VK_NULL_HANDLE;
  VkPhysicalDevice phys_     = VK_NULL_HANDLE;
  uint32_t         qfam_     = 0;
  VkDevice         device_   = VK_NULL_HANDLE;
  VkQueue          queue_    = VK_NULL_HANDLE;
  VkCommandPool    pool_     = VK_NULL_HANDLE;
  VkImage          image_    = VK_NULL_HANDLE;
  VkDeviceMemory   memory_   = VK_NULL_HANDLE;
  VkBuffer         staging_    = VK_NULL_HANDLE;
  VkDeviceMemory   stagingMem_ = VK_NULL_HANDLE;
  VkSemaphore      sem_      = VK_NULL_HANDLE;

  HANDLE hMem_ = nullptr;   // local keep-alive of the named export
  HANDLE hSem_ = nullptr;

  uint32_t     width_  = 0, height_ = 0;
  uint64_t     seed_   = 0;
  VkDeviceSize allocationSize_ = 0, rowPitch_ = 0, imageOffset_ = 0;
  uint8_t      uuid_[VK_UUID_SIZE] = {};
  std::string  memName_, semName_;

  PFN_vkGetMemoryWin32HandleKHR    pfnGetMemHandle_ = nullptr;
  PFN_vkGetSemaphoreWin32HandleKHR pfnGetSemHandle_ = nullptr;
};

}  // namespace cw
