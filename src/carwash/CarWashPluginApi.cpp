// src/carwash/CarWashPluginApi.cpp
//
// A tiny extern "C" surface so a headless hython script can drive the delegate
// without Python bindings for Hydra internals. It routes through the SAME path
// a live render would: instantiate CarWashRenderDelegate, ask it to
// CreateBprim(renderBuffer) — which returns a CarWashExternalBuffer — allocate
// that buffer (creating the exportable named GPU allocation), and write the
// handshake. The delegate + buffer are held alive until carwash_release_aov()
// so a SEPARATE importer process can open the named allocation.
//
// This proves M3's producer-side acceptance: the delegate instantiates in
// hython, and the AOV render buffer is allocated THROUGH CarWashExternalBuffer.

#include "CarWashRenderDelegate.h"
#include "CarWashExternalBuffer.h"
#include "Handshake.h"

#include "pxr/pxr.h"
#include "pxr/base/gf/vec3i.h"
#include "pxr/imaging/hd/tokens.h"
#include "pxr/imaging/hd/types.h"
#include "pxr/usd/sdf/path.h"

#include <cstdint>
#include <memory>

#ifdef _WIN32
#  define CARWASH_API extern "C" __declspec(dllexport)
#else
#  define CARWASH_API extern "C"
#endif

PXR_NAMESPACE_USING_DIRECTIVE

namespace {
// Single live producer bundle (the M3 test drives one at a time). Held alive
// across the separate importer process.
struct LiveProducer {
  std::unique_ptr<CarWashRenderDelegate> delegate;
  HdBprim* bprim = nullptr;  // owned; released via delegate->DestroyBprim
};
LiveProducer* g_live = nullptr;

void ReleaseLive() {
  if (!g_live) return;
  if (g_live->bprim && g_live->delegate) {
    g_live->delegate->DestroyBprim(g_live->bprim);
  }
  g_live->bprim = nullptr;
  g_live->delegate.reset();
  delete g_live;
  g_live = nullptr;
}
}  // namespace

// Allocate an exportable AOV render buffer through the delegate and write the
// handshake file. Returns 0 on success; small nonzero codes on failure.
CARWASH_API int carwash_export_aov(unsigned long long seed, unsigned int width,
                                   unsigned int height,
                                   const char* handshakePath) {
  if (!handshakePath) return 10;
  ReleaseLive();

  auto live = std::make_unique<LiveProducer>();
  live->delegate = std::make_unique<CarWashRenderDelegate>();

  // Route through the delegate exactly as Hydra would for an AOV buffer.
  HdBprim* bprim = live->delegate->CreateBprim(
      HdPrimTypeTokens->renderBuffer, SdfPath("/CarWash/aov/integrity"));
  if (!bprim) return 11;
  live->bprim = bprim;

  auto* buffer = dynamic_cast<CarWashExternalBuffer*>(bprim);
  if (!buffer) return 12;

  buffer->SetSeed(static_cast<uint64_t>(seed));
  // Int32Vec4 == 16 bytes/texel == the R32G32B32A32_UINT integrity transport.
  if (!buffer->Allocate(GfVec3i(static_cast<int>(width),
                                static_cast<int>(height), 1),
                        HdFormatInt32Vec4, /*multiSampled=*/false)) {
    return 13;
  }
  if (!buffer->IsExported()) return 14;

  if (!cw::WriteHandshake(handshakePath, buffer->Describe())) return 15;

  g_live = live.release();
  return 0;
}

// Confirm the zero-copy contract from Python: Map() must return null.
CARWASH_API int carwash_map_returns_null() {
  if (!g_live || !g_live->bprim) return -1;
  auto* buffer = dynamic_cast<CarWashExternalBuffer*>(g_live->bprim);
  if (!buffer) return -1;
  return buffer->Map() == nullptr ? 1 : 0;
}

// Release the producer bundle (RAII frees Vulkan objects, closes handles).
CARWASH_API void carwash_release_aov() { ReleaseLive(); }
