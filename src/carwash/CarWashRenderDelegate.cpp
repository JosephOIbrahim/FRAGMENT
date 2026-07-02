// src/carwash/CarWashRenderDelegate.cpp
#include "CarWashRenderDelegate.h"
#include "CarWashExternalBuffer.h"

#include "pxr/imaging/hd/rendererPluginRegistry.h"
#include "pxr/imaging/hd/renderPass.h"
#include "pxr/imaging/hd/tokens.h"
#include "pxr/base/tf/staticTokens.h"

PXR_NAMESPACE_OPEN_SCOPE

// Register the plugin type with USD's TfType system. This runs when the DLL is
// loaded; it pairs with the "CarWashExperimental" entry in plugInfo.json.
TF_REGISTRY_FUNCTION(TfType) {
  HdRendererPluginRegistry::Define<CarWashRendererPlugin>();
}

namespace {

// A minimal render pass. CarWashExperimental does not draw light transport; the
// feature-map fill happens where the buffers are produced. Present so the
// delegate satisfies Hydra's contract if a pass is ever created.
class CarWashRenderPass final : public HdRenderPass {
 public:
  CarWashRenderPass(HdRenderIndex* index, HdRprimCollection const& collection)
      : HdRenderPass(index, collection) {}
  ~CarWashRenderPass() override = default;

 protected:
  void _Execute(HdRenderPassStateSharedPtr const& /*renderPassState*/,
                TfTokenVector const& /*renderTags*/) override {}
};

}  // namespace

CarWashRenderDelegate::CarWashRenderDelegate() { _Init(); }

CarWashRenderDelegate::CarWashRenderDelegate(
    HdRenderSettingsMap const& settingsMap)
    : HdRenderDelegate(settingsMap) {
  _Init();
}

void CarWashRenderDelegate::_Init() {
  _resourceRegistry = std::make_shared<HdResourceRegistry>();
}

CarWashRenderDelegate::~CarWashRenderDelegate() { _resourceRegistry.reset(); }

const TfTokenVector& CarWashRenderDelegate::GetSupportedRprimTypes() const {
  static const TfTokenVector kNone;  // no shaded geometry
  return kNone;
}

const TfTokenVector& CarWashRenderDelegate::GetSupportedSprimTypes() const {
  static const TfTokenVector kNone;  // no lights/materials/cameras owned here
  return kNone;
}

const TfTokenVector& CarWashRenderDelegate::GetSupportedBprimTypes() const {
  // The feature-map AOVs are the product: render buffers only.
  static const TfTokenVector kTypes = {HdPrimTypeTokens->renderBuffer};
  return kTypes;
}

HdResourceRegistrySharedPtr CarWashRenderDelegate::GetResourceRegistry() const {
  return _resourceRegistry;
}

HdRenderPassSharedPtr CarWashRenderDelegate::CreateRenderPass(
    HdRenderIndex* index, HdRprimCollection const& collection) {
  return HdRenderPassSharedPtr(new CarWashRenderPass(index, collection));
}

HdInstancer* CarWashRenderDelegate::CreateInstancer(
    HdSceneDelegate* /*delegate*/, SdfPath const& /*id*/) {
  return nullptr;
}
void CarWashRenderDelegate::DestroyInstancer(HdInstancer* instancer) {
  delete instancer;
}

HdRprim* CarWashRenderDelegate::CreateRprim(TfToken const& /*typeId*/,
                                            SdfPath const& /*rprimId*/) {
  return nullptr;
}
void CarWashRenderDelegate::DestroyRprim(HdRprim* rPrim) { delete rPrim; }

HdSprim* CarWashRenderDelegate::CreateSprim(TfToken const& /*typeId*/,
                                            SdfPath const& /*sprimId*/) {
  return nullptr;
}
HdSprim* CarWashRenderDelegate::CreateFallbackSprim(TfToken const& /*typeId*/) {
  return nullptr;
}
void CarWashRenderDelegate::DestroySprim(HdSprim* sprim) { delete sprim; }

HdBprim* CarWashRenderDelegate::CreateBprim(TfToken const& typeId,
                                            SdfPath const& bprimId) {
  if (typeId == HdPrimTypeTokens->renderBuffer) {
    return new CarWashExternalBuffer(bprimId);
  }
  return nullptr;
}
HdBprim* CarWashRenderDelegate::CreateFallbackBprim(TfToken const& typeId) {
  if (typeId == HdPrimTypeTokens->renderBuffer) {
    return new CarWashExternalBuffer(SdfPath::EmptyPath());
  }
  return nullptr;
}
void CarWashRenderDelegate::DestroyBprim(HdBprim* bprim) { delete bprim; }

void CarWashRenderDelegate::CommitResources(HdChangeTracker* /*tracker*/) {}

// ---- HdRendererPlugin --------------------------------------------------------

HdRenderDelegate* CarWashRendererPlugin::CreateRenderDelegate() {
  return new CarWashRenderDelegate();
}
HdRenderDelegate* CarWashRendererPlugin::CreateRenderDelegate(
    HdRenderSettingsMap const& settingsMap) {
  return new CarWashRenderDelegate(settingsMap);
}
void CarWashRendererPlugin::DeleteRenderDelegate(
    HdRenderDelegate* renderDelegate) {
  delete renderDelegate;
}
bool CarWashRendererPlugin::IsSupported(bool /*gpuEnabled*/) const {
  return true;
}

PXR_NAMESPACE_CLOSE_SCOPE
