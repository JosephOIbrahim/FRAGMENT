// src/carwash/CarWashExternalBuffer.h
//
// CarWashExternalBuffer : pxr::HdRenderBuffer — the producer-side render buffer
// of the CarWashExperimental delegate. It does NOT own CPU pixels: Allocate()
// creates an exportable, named GPU allocation via CarWashVulkanAllocator and
// exposes the Win32 handle names. Map()/Unmap() return null / no-op to enforce
// the zero-copy contract at the type level — nothing in Hydra can accidentally
// pull the pixels back to the host across the per-frame path.
//
// For M3 the buffer transports a seed-derived integrity pattern (integer
// R32G32B32A32_UINT). Real float AOVs arrive in M5; the exportable-allocation
// mechanism is identical.
#pragma once

#include "CarWashVulkanAllocator.h"

#include "pxr/pxr.h"
#include "pxr/imaging/hd/renderBuffer.h"
#include "pxr/imaging/hd/types.h"
#include "pxr/base/gf/vec3i.h"

#include <cstdint>
#include <memory>
#include <string>

PXR_NAMESPACE_OPEN_SCOPE

class CarWashExternalBuffer final : public HdRenderBuffer {
 public:
  explicit CarWashExternalBuffer(SdfPath const& id);
  ~CarWashExternalBuffer() override;

  // The seed uniquifies the exported OS handle names and the payload pattern.
  // Set before Allocate(); sourced from the "carwash:seed" render setting.
  void SetSeed(uint64_t seed) { _seed = seed; }

  // --- HdRenderBuffer interface ---------------------------------------------
  bool Allocate(GfVec3i const& dimensions, HdFormat format,
                bool multiSampled) override;

  unsigned int GetWidth()  const override { return _width; }
  unsigned int GetHeight() const override { return _height; }
  unsigned int GetDepth()  const override { return 1; }
  HdFormat GetFormat()     const override { return _format; }
  bool IsMultiSampled()    const override { return false; }

  // Zero-copy enforcement: the pixels live only in the shared GPU allocation.
  void* Map() override { _WarnMapAttempt(); return nullptr; }
  void  Unmap() override {}
  bool  IsMapped() const override { return false; }

  void Resolve() override {}
  bool IsConverged() const override { return true; }

  // --- CarWash producer API -------------------------------------------------
  // Metadata (including the OS handle names) the importing process needs.
  cw::ExternalImageDesc Describe() const;
  bool IsExported() const { return _alloc && _alloc->IsAllocated(); }

 protected:
  void _Deallocate() override;

 private:
  void _WarnMapAttempt() const;

  std::unique_ptr<cw::CarWashVulkanAllocator> _alloc;
  unsigned int _width  = 0;
  unsigned int _height = 0;
  HdFormat     _format = HdFormatInvalid;
  uint64_t     _seed   = 0;
};

PXR_NAMESPACE_CLOSE_SCOPE
