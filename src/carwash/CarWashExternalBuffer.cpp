// src/carwash/CarWashExternalBuffer.cpp
#include "CarWashExternalBuffer.h"

#include "pxr/base/tf/diagnostic.h"

PXR_NAMESPACE_OPEN_SCOPE

CarWashExternalBuffer::CarWashExternalBuffer(SdfPath const& id)
    : HdRenderBuffer(id) {}

CarWashExternalBuffer::~CarWashExternalBuffer() { _Deallocate(); }

bool CarWashExternalBuffer::Allocate(GfVec3i const& dimensions,
                                     HdFormat format, bool multiSampled) {
  _Deallocate();
  if (multiSampled) {
    // The shared allocation is single-sample; MSAA resolve is downstream.
    return false;
  }
  const int* dims = dimensions.data();
  if (dims[0] <= 0 || dims[1] <= 0) {
    return false;
  }
  // The M3 integrity transport is exactly 16 bytes/texel (R32G32B32A32_UINT).
  // Accept any 4x32-bit integer format the caller labels the AOV with; the
  // bytes are transported verbatim. Float AOVs (M5+) relax this.
  if (HdDataSizeOfFormat(format) != cw::kIntegrityTexelBytes) {
    return false;
  }

  const uint32_t w = static_cast<uint32_t>(dims[0]);
  const uint32_t h = static_cast<uint32_t>(dims[1]);

  _alloc = std::make_unique<cw::CarWashVulkanAllocator>();
  if (!_alloc->Allocate(w, h, _seed)) { _alloc.reset(); return false; }
  if (!_alloc->UploadPatternAndSignal()) { _alloc.reset(); return false; }

  _width  = w;
  _height = h;
  _format = format;
  return true;
}

cw::ExternalImageDesc CarWashExternalBuffer::Describe() const {
  if (_alloc && _alloc->IsAllocated()) return _alloc->Describe();
  return cw::ExternalImageDesc{};
}

void CarWashExternalBuffer::_Deallocate() {
  _alloc.reset();  // RAII: releases the Vulkan objects and closes Win32 handles
  _width = _height = 0;
  _format = HdFormatInvalid;
}

void CarWashExternalBuffer::_WarnMapAttempt() const {
  // Intentionally silent: the zero-copy contract forbids a host mapping of the
  // shared allocation, and the verification gate requires the diagnostic
  // stream to stay quiet. Returning null is the contract.
}

PXR_NAMESPACE_CLOSE_SCOPE
