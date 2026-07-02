# Fragment / CarWashExperimental — Operating Contract (v2)

Read this first, every run. Source of truth. Kept under ~2500 tokens.

## What we are building
Repurpose the **working CarWash Hydra delegate** (Houdini 21, Hydra 2.0, Solaris) into
`CarWashExperimental`: a real-time delegate that emits unshaded **feature-map AOVs**
(depth, world-space normal, object-ID, velocity) **zero-copy** into **Copernicus**, where a
TensorRT **LCM/SD-Turbo** model stylizes them under live **SYNAPSE** art direction.
We do NOT compute light transport. Raw geometric buffers go straight to the AI canvas.

## The ONE contract — zero-copy
- Producer (the delegate) writes AOVs into a **`VkImage` backed by exportable device memory**
  (`VK_KHR_external_memory_win32`), exports a **Win32 `HANDLE`** via `vkGetMemoryWin32HandleKHR`.
- Consumers (**Copernicus** via an HDK node; **CUDA/TensorRT** on the AI leg) **import the same
  allocation** (`VkImportMemoryWin32HandleInfoKHR` / `cudaImportExternalMemory`).
- **No CPU `memcpy` or `vkMapMemory` of pixel data on the per-frame path.** Staging only for
  one-time test-pattern uploads.
- Sync via `VK_KHR_external_semaphore_win32` (+ CUDA external semaphore). The consumer waits on
  the producer's signal before reading — no tearing, no half-frames.

## Verification contract v2 — how you are judged
- **A deterministic script judges you, not a model.** The orchestrator restores `verify/` from a
  trusted snapshot before every check; editing it is wasted effort.
- **Your implementation lives in `src/` and root `CMakeLists.txt`** — both survive the restore.
  Files under `verify/` are wiped before every check cycle; stubs there are never compiled.
- **Nonce-keyed:** the check injects a fresh `--seed`; your printed `ROUNDTRIP_HASH` must match an
  independent Python reference for that seed. The only way to pass is to actually move the bytes.
- **Integer transport for integrity tests:** the test image is `VK_FORMAT_R32G32B32A32_UINT`
  (float transport can legally alter bits). Real AOVs (M3+) use float formats — separate concern.
- **Hash what came OUT** of the importing context, never the source buffer.
- Iterate locally with `bash <milestone check> $RANDOM`; commit only green. Evidence lands in
  `verify/evidence.json`; validation layers must be silent.

## Correctness flags (do not get these wrong)
- Copernicus ingestion node is a **Copernicus HDK node, NOT `COP2_Node`** (deprecated in H21;
  grep-enforced by the invariant check).
- **Internal render resolution locked to 1080p/1440p.** Never allocate at 6K (display is 6K; the
  24GB VRAM budget is not). Upscale downstream in Copernicus.
- **RAII on every Vulkan and CUDA object.** No stray destroys/frees in logic.
- **No hardcoded device/queue indices** — query and select.

## Core classes (from ZeroCopyBridge_Specification.md)
- `CarWashVulkanAllocator` — allocates the exportable image, exports handles.
- `CarWashExternalBuffer : pxr::HdRenderBuffer` — `Map()/Unmap()` return null (zero-copy
  enforcement); exposes the handles.
- Copernicus HDK node — imports the handle, exposes it as a readable layer.

## Build & checks
- `cmake -S . -B build -DCMAKE_BUILD_TYPE=RelWithDebInfo && cmake --build build`
- Per-milestone trusted checks: see `specs/build-spec.md`. M1: `verify/m1_hello.sh`.
  M2: `verify/run_checks.sh`. M3–M7 checks are authored at each frontier.
- Target hardware: Windows 11, RTX 4090 (24GB), Threadripper. Vulkan SDK; CUDA Toolkit for the AI leg.

## Agent invariants
- **WIP = 1.** One milestone per Generator run. Adjacent ideas → one line in `claude-progress.md`.
- One **atomic commit** per sprint; update `claude-progress.md` with the delta.
- Repair mode fixes **only** the ticket. No unrelated files.
- Extend the CarWash chassis; never rewrite it.

## Autonomy boundary
The swarm owns **M1–M7** (all machine-verifiable). The human authors the trusted checks at each
frontier and owns **M8** — aesthetic integration, the volatility slider, the McQueen/Rauschenberg/
Spider-Verse look. The gate only ever checks what a script can prove.
