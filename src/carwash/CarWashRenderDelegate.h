// src/carwash/CarWashRenderDelegate.h
//
// CarWashExperimental — the Hydra 2.0 render delegate (producer side) and its
// HdRendererPlugin. Repurposed from the working CarWash chassis: it does NOT
// compute light transport. Its job in M3 is to own CarWashExternalBuffer render
// buffers that back their pixels with exportable, named GPU allocations.
//
// The delegate deliberately supports no Rprim/Sprim types (no shading, no
// lights). It supports exactly one Bprim type — the render buffer — because the
// feature-map AOVs are the entire product. Everything else is a well-behaved
// no-op so the delegate instantiates cleanly inside hython.
#pragma once

#include "pxr/pxr.h"
#include "pxr/imaging/hd/renderDelegate.h"
#include "pxr/imaging/hd/rendererPlugin.h"
#include "pxr/imaging/hd/resourceRegistry.h"

PXR_NAMESPACE_OPEN_SCOPE

class CarWashRenderDelegate final : public HdRenderDelegate {
 public:
  CarWashRenderDelegate();
  explicit CarWashRenderDelegate(HdRenderSettingsMap const& settingsMap);
  ~CarWashRenderDelegate() override;

  CarWashRenderDelegate(const CarWashRenderDelegate&) = delete;
  CarWashRenderDelegate& operator=(const CarWashRenderDelegate&) = delete;

  const TfTokenVector& GetSupportedRprimTypes() const override;
  const TfTokenVector& GetSupportedSprimTypes() const override;
  const TfTokenVector& GetSupportedBprimTypes() const override;

  HdResourceRegistrySharedPtr GetResourceRegistry() const override;

  HdRenderPassSharedPtr CreateRenderPass(
      HdRenderIndex* index, HdRprimCollection const& collection) override;

  HdInstancer* CreateInstancer(HdSceneDelegate* delegate,
                               SdfPath const& id) override;
  void DestroyInstancer(HdInstancer* instancer) override;

  HdRprim* CreateRprim(TfToken const& typeId, SdfPath const& rprimId) override;
  void DestroyRprim(HdRprim* rPrim) override;

  HdSprim* CreateSprim(TfToken const& typeId, SdfPath const& sprimId) override;
  HdSprim* CreateFallbackSprim(TfToken const& typeId) override;
  void DestroySprim(HdSprim* sprim) override;

  HdBprim* CreateBprim(TfToken const& typeId, SdfPath const& bprimId) override;
  HdBprim* CreateFallbackBprim(TfToken const& typeId) override;
  void DestroyBprim(HdBprim* bprim) override;

  void CommitResources(HdChangeTracker* tracker) override;

 private:
  void _Init();
  HdResourceRegistrySharedPtr _resourceRegistry;
};

// The plugin entry point Hydra's registry discovers via plugInfo.json.
class CarWashRendererPlugin final : public HdRendererPlugin {
 public:
  CarWashRendererPlugin() = default;
  ~CarWashRendererPlugin() override = default;

  CarWashRendererPlugin(const CarWashRendererPlugin&) = delete;
  CarWashRendererPlugin& operator=(const CarWashRendererPlugin&) = delete;

  HdRenderDelegate* CreateRenderDelegate() override;
  HdRenderDelegate* CreateRenderDelegate(
      HdRenderSettingsMap const& settingsMap) override;
  void DeleteRenderDelegate(HdRenderDelegate* renderDelegate) override;
  bool IsSupported(bool gpuEnabled = true) const override;
};

PXR_NAMESPACE_CLOSE_SCOPE
