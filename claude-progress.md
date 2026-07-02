# claude-progress.md

State continuity file. Each Generator appends its delta. Keep it short.

## Current position
**M3 — hydra-buffer-export producer side COMPLETE & verified green.** `CarWashExternalBuffer :
pxr::HdRenderBuffer` (inside the CarWash chassis) allocates the exportable named GPU image via
`CarWashVulkanAllocator` and exposes the handle names; `Map()/Unmap()` return null. The
`CarWashExperimental` HdRendererPlugin + HdRenderDelegate build against the Houdini 21 HDK,
register in hython, and instantiate cleanly. A headless hython run allocates the AOV buffer
THROUGH `CarWashExternalBuffer` (delegate `CreateBprim(renderBuffer)`), writes a handshake file,
and a SEPARATE importer process opens the named allocation, waits on the exported semaphore,
reads back — `ROUNDTRIP_HASH` matches the Python reference bit-for-bit across seeds. Validation
silent, invariants clean.
NOTE: the trusted `verify/m3_check.sh` is STILL the human-authored frontier stub (exit 90) — it
was NOT authored for this run, so it cannot be run green as-is (editing verify/ is wiped/forbidden).
Local proof lives in `scripts/m3_local_verify.sh` (outside verify/), which drives the exact spec
§m3 acceptance flow against the same `verify/expected_hash.py` reference.
Next: human authors `verify/m3_check.sh`; then M4 copernicus-consumer (◆GATE◆).

## Milestone status
- [x] M1  harness-selftest — GREEN. hello_check builds, matches expected_hash.py per nonce seed, evidence.json emitted.
- [x] M2  ◆GATE◆ vulkan-interop-spike — GREEN. src/interop/interop_roundtrip.cpp; hash matches per nonce seed across {0,1,42,large,random}; CUDA leg matches; validation silent; invariants clean.
- [~] M3  hydra-buffer-export — PRODUCER SIDE DONE (src/carwash/*), verified via scripts/m3_local_verify.sh; trusted verify/m3_check.sh still an unauthored stub (human frontier task)
- [ ] M4  ◆GATE◆ copernicus-consumer — CHECK NOT YET AUTHORED (spec §m4)
- [ ] M5  live-aovs — CHECK NOT YET AUTHORED (spec §m5)
- [ ] M6  tensorrt-style-node — CHECK NOT YET AUTHORED (spec §m6)
- [ ] M7  synapse-telemetry — CHECK NOT YET AUTHORED (spec §m7)
- [ ] M8  (human) aesthetics + volatility slider

## Last delta (M3 — producer side)
Cross-process is the crux: M2 shared one allocation within ONE process; a raw Win32 HANDLE is a
per-process handle-table index, useless in another process. So M3 uses NAMED OPAQUE_WIN32 exports
(`VkExportMemoryWin32HandleInfoKHR.name` / `VkExportSemaphoreWin32HandleInfoKHR.name`); the importer
opens by name (`VkImport*Win32HandleInfoKHR` with handle=NULL, name set). Names are written to a
handshake JSON. This is the supported cross-process zero-copy path (and what Copernicus uses in M4).

New files (all OUTSIDE verify/, survive restore):
- `src/carwash/VulkanExternal.h` — shared helpers + `ExternalImageDesc` + `kIntegrityFormat`.
- `src/carwash/CarWashVulkanAllocator.{h,cpp}` — the M2 Producer generalised for NAMED export +
  reuse; RAII; queries device/queue; one-time staging upload of `fh::makePattern(seed)`; signals
  the exported semaphore.
- `src/carwash/Handshake.h` — flat-JSON write/read of the desc (backslash-escaped names, uuid hex).
- `src/carwash/carwash_importer.cpp` — standalone importer (reused M2 consumer): opens by name,
  waits, reads back, prints ROUNDTRIP_HASH. Picks the SAME GPU by deviceUUID.
- `src/carwash/carwash_producer.cpp` — GPU-only producer harness (no Houdini): holds the export
  open until `<handshake>.done`, so the transport is verifiable on any Vulkan box.
- `src/carwash/CarWashExternalBuffer.{h,cpp}` — `HdRenderBuffer` subclass; `Allocate()` drives the
  allocator + upload; `Map()/Unmap()` return null/no-op (zero-copy enforced at the type level);
  requires 16 B/texel (integer transport); `Describe()` exposes handle names.
- `src/carwash/CarWashRenderDelegate.{h,cpp}` — `HdRenderDelegate` (no Rprim/Sprim; one Bprim:
  renderBuffer → `CarWashExternalBuffer`) + `CarWashRendererPlugin` registered via
  `TF_REGISTRY_FUNCTION(TfType){ HdRendererPluginRegistry::Define<CarWashRendererPlugin>(); }`.
- `src/carwash/CarWashPluginApi.cpp` — extern-C surface (`carwash_export_aov` / `_map_returns_null`
  / `_release_aov`) so hython drives the delegate → CreateBprim → Allocate → handshake without
  Python bindings for Hydra internals; holds the producer alive across the importer process.
- `src/carwash/resources/plugInfo.json` — registers Types key `CarWashRendererPlugin`
  (Name "CarWashExperimental"). `src/carwash/carwash_m3_producer.py` — the hython script.
- `scripts/m3_local_verify.sh` — the local (non-exam) driver proving spec §m3 green.

CMakeLists: added `carwash_producer`/`carwash_importer` (Vulkan only) always; the
`CarWashExperimental` SHARED plugin builds only when `HFS` is set — `find_package(Houdini QUIET)`
+ link `Houdini HoudiniThirdParty Vulkan::Vulkan`. GOTCHA: `houdini_configure_target` runs
`hython -c ...` to find the pref dir and hython's startup banner corrupts the captured path
(MSBuild "Illegal characters in path"); pass `INSTDIR "${CMAKE_BINARY_DIR}"` to skip that call.
GfVec3i needs `#include pxr/base/gf/vec3i.h` (renderBuffer.h only forward-declares it) and use
`.data()` for indexing. Verified: plugin loads in hython (PLUGIN_DISCOVERED), delegate instantiates,
buffer allocates through CarWashExternalBuffer, importer round-trips, hash == expected across seeds
{14747,777,random} at 128/200/256 and 1920×1080; Map() null; validation silent on OUR instances.

## Last delta (M2)
M2 green. CRITICAL structural finding: verify/ is `rm -rf`'d and restored from the trusted
snapshot BOTH before the Generator runs (loop.ts:116) AND inside runChecks (verify.ts:68), so
verify/interop_roundtrip/main.cpp is PERMANENTLY the shipped TODO(m2) stub — editing it is
erased and never compiled. (The M1 note "fill TODO in main.cpp" was therefore a dead end.)
The real implementation lives OUTSIDE verify/, in src/interop/interop_roundtrip.cpp, wired by
the ROOT CMakeLists.txt (also outside verify/, survives restore): it builds the interop_roundtrip
target from src/ and pulls the immutable hash_contract.h from verify/ via an include dir. Dropped
the stub's add_subdirectory (would collide on the target name); hello_check now built in root too.

Implementation: one VkInstance (apiVersion 1.2), two logical VkDevices on the queried RTX 4090.
Producer allocates an exportable, dedicated, DEVICE_LOCAL, LINEAR-tiled R32G32B32A32_UINT VkImage
(VkExternalMemoryImageCreateInfo/VkExportMemoryAllocateInfo, OPAQUE_WIN32), one-time staging copy
uploads the seed pattern, transitions to GENERAL, signals TWO exported binary semaphores (one per
consumer leg — a binary semaphore can only be waited once), exports Win32 mem+sem handles. Consumer
device imports the memory (VkImportMemoryWin32HandleInfoKHR, dedicated) + semaphore
(vkImportSemaphoreWin32HandleKHR), waits, copies image→host-visible readback buffer (that map is the
hash egress, NOT the shared allocation), hashes. LINEAR tiling chosen so the raw bytes match across
the 2nd VkDevice AND CUDA's raw buffer view; readback honors rowPitch. CUDA leg: matches GPU by
Vulkan deviceUUID, cudaImportExternalMemory (dedicated) + external-semaphore wait, cudaMemcpy2D with
spitch=rowPitch → matches the Vulkan readback. RAII: Producer/VulkanConsumer destructors release in
reverse order (waitIdle → children → device → instance; CloseHandle on exports). No hardcoded
device/queue indices. Verified green across seeds {0,1,42,large,random}; validation silent; evidence.json stage:"all".

## Notes for next agent
- Read CLAUDE.md §Verification contract v2 first. THE KEY GOTCHA: verify/ is wiped+restored before
  every check — your implementation and its build wiring must live OUTSIDE verify/ (src/ + root
  CMakeLists.txt). Editing anything under verify/ is silently discarded.
- M3 producer side is DONE. The trusted verify/m3_check.sh is STILL an unauthored exit-90 stub —
  a human must author it (frontier rule). To model it on the working flow, see
  scripts/m3_local_verify.sh; the check should: build (all targets), grep invariants, then run the
  hython producer + separate importer and compare ROUNDTRIP_HASH to expected_hash.py for the seed.
- M4 (Copernicus consumer): swap the standalone importer for a Copernicus HDK node (NOT COP2_Node)
  that opens the SAME named allocation via ReadHandshake() + the import path in carwash_importer.cpp.
  The named-handle transport already crosses the process boundary, so the mechanism carries over.
- Set HFS to a Houdini 21.0.x with toolkit/cmake to build the delegate plugin; without HFS the
  transport targets still build (M1/M2 checks stay self-contained).
