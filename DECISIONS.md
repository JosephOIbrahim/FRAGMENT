# Architectural Decisions & Durable Lessons

Append-only. Dated entries. Skip routine work — only invariants, trade-offs,
and gotchas that a context-free agent must know to avoid repeating.

---

## 2026-07-02 — M1 harness-selftest

### MSVC multi-config generator: output paths for nested targets

**Gotcha (cost real rounds).** When a CMake target lives inside
`add_subdirectory(verify/interop_roundtrip)`, the Visual Studio (multi-config)
generator places the built binary under `build/verify/interop_roundtrip/<config>/`,
not `build/<config>/`. The trusted shell checks probe `build/<config>/` only —
so the binary is never found (exit 13 "binary-missing"), even though the build
succeeded.

**Fix:** Set `CMAKE_RUNTIME_OUTPUT_DIRECTORY = ${CMAKE_BINARY_DIR}` in the
**root** `CMakeLists.txt`. Multi-config generators then auto-append the
`<config>` subdir on top of this root, landing executables at
`build/RelWithDebInfo/hello_check.exe` — exactly where the checks look.

**Constraint:** The fix must live in root `CMakeLists.txt`. `verify/` is
immutable (the orchestrator restores it from a trusted snapshot before every
check; edits there are discarded and wasted).

---

### Prove the harness loop before any GPU work

**Decision.** M1 is a zero-GPU milestone whose only job is to confirm that the
full verification loop (Generator commits → orchestrator restores `verify/` →
injects `--seed` nonce → cmake build → run → hash printed → compared against
independent Python reference → `evidence.json` emitted) works end-to-end.

**Rationale.** Harness plumbing bugs (wrong binary path, broken nonce
injection, Python reference drift) discovered before GPU work cost pennies.
The same bugs surfaced after a GPU milestone has been implemented cost the
entire sprint. One "non-productive" milestone up front guarantees every
subsequent milestone has a proven foundation.

**Trade-off vs. skipping M1.** Skipping saves one sprint but means the first
real milestone is simultaneously debugging the physics AND the harness. The
separation is worth it.

---

### Hash contract: XorShift64Star + FNV-1a/64, UINT-only, little-endian bytes

**Invariant.** The integrity hash used by the verification checks is:
- **Pattern:** `w × h × 4` uint32 words, `word[i] = low 32 bits of XorShift64Star(seed).next()`
- **Hash:** FNV-1a/64 over the little-endian bytes of those words
  (`h = 0xCBF29CE484222325ULL`, prime `0x100000001B3ULL`; iterate 4 bytes
  per word LSB-first)
- **No floats anywhere** on this path.

**Why UINT and not float.** Float transport (denormal flushing, flush-to-zero
modes, NaN canonicalization) can legally alter bits without constituting a
transport error. A hardware or driver that alters a float AOV pixel is still
conformant; an integrity gate using floats would silently pass a broken
transport. `VK_FORMAT_R32G32B32A32_UINT` cannot be silently mutated — any bit
change is a transport failure by definition.

**Scope.** This UINT constraint applies **only to the integrity test image**
(M1–M2). Real AOVs (M3+) use float formats — the integrity gate will already
have been passed by then.

**Little-endian note.** On x86-64, in-memory uint32 layout is natively
little-endian, so hashing raw bytes matches the Python reference automatically.
The explicit byte-loop in `hash_contract.h` keeps it correct on any host.

**C++ / Python parity.** `verify/expected_hash.py` and
`verify/interop_roundtrip/hash_contract.h` are the two halves of this
contract. They must stay byte-for-byte identical. The check fails on any drift.

---

## 2026-07-02 — M2 vulkan-interop-spike

### CRITICAL: verify/ is wiped before BOTH the Generator run AND runChecks

**Gotcha (cost many rounds).** The orchestrator issues `rm -rf verify/ && git restore verify/`
**twice per check cycle**: once before the Generator agent runs (`loop.ts:116`), and again
inside `runChecks` (`verify.ts:68`). `verify/interop_roundtrip/main.cpp` is therefore
PERMANENTLY the shipped TODO stub — any Generator edit to it is silently discarded and
never compiled. The M1 note "fill TODO in main.cpp" was therefore a dead end.

**Fix:** All implementation lives in `src/` and is wired by the **root** `CMakeLists.txt`
(both survive the restore). The root `CMakeLists.txt` builds `src/interop/interop_roundtrip.cpp`
into the `interop_roundtrip` target and pulls `hash_contract.h` from `verify/` via
`include_directories()`. The stub's nested `add_subdirectory` was dropped to avoid a
duplicate target name.

---

### LINEAR tiling required for cross-device + CUDA sharing

**Decision.** The exportable `VkImage` uses `VK_IMAGE_TILING_LINEAR`, not `VK_IMAGE_TILING_OPTIMAL`.

**Rationale.** `OPTIMAL` tiling is driver-specific and swizzled. A second `VkDevice` that
imports the allocation has no guaranteed way to recover the row layout. CUDA's
`cudaExternalMemoryGetMappedBuffer` returns a raw buffer with no notion of tiling — it
reads bytes sequentially. `LINEAR` gives a defined row-major layout; `rowPitch` from
`vkGetImageSubresourceLayout` is the sole stride both consumers need.

**Trade-off.** LINEAR tiling may add alignment overhead and cannot be used as a framebuffer
attachment. Acceptable here: the producer only writes (never renders to this image);
consumers only read.

---

### Dedicated allocation required for external memory images

**Gotcha.** NVIDIA on Windows (and many other drivers) requires `VkMemoryDedicatedAllocateInfo`
chained into `VkMemoryAllocateInfo` when the image was created with
`VkExternalMemoryImageCreateInfo`. Without it, validation warns or the bind silently fails.
Required chain: `VkMemoryAllocateInfo → VkMemoryDedicatedAllocateInfo { .image = img }
→ VkExportMemoryAllocateInfo`.

---

### VkExportSemaphoreCreateInfo must be at semaphore CREATION, not after

**Invariant.** The export handle type must be in `VkSemaphoreCreateInfo::pNext →
VkExportSemaphoreCreateInfo::handleTypes` at the moment `vkCreateSemaphore` is called.
There is no API to retrofit the flag. Calling `vkGetSemaphoreWin32HandleKHR` on a
semaphore created without the export flag is undefined behavior.

---

### Binary semaphore: one per consumer, not one shared

**Invariant.** A binary `VkSemaphore` can be consumed exactly once per signal. Sharing a
single exported semaphore handle between two consumers is a race. M2 pattern: create two
separate semaphores (`semVk`, `semCuda`), both listed in `pSignalSemaphores[2]` of the
same `vkQueueSubmit`, each exported and handed to its respective consumer.

---

### CUDA device binding: match by deviceUUID, never by index

**Invariant.** Bind the CUDA context to the correct GPU by comparing
`VkPhysicalDeviceIDProperties::deviceUUID` (from `vkGetPhysicalDeviceProperties2`) against
`cudaDeviceProp::uuid.bytes` for each CUDA device. `cudaSetDevice(0)` on a multi-GPU
machine can land on the wrong GPU; import then silently reads the wrong memory.

---

### CUDA readback: offset by imageOffset, stride by rowPitch

**Gotcha.** `cudaExternalMemoryGetMappedBuffer` returns a pointer to the start of the
*allocation*, not the texel data. Pixel bytes begin at `dptr + imageOffset`
(`VkSubresourceLayout::offset`). Rows are `rowPitch` bytes wide, not `width × texelSize`.
Correct call: `cudaMemcpy2D(dst, width*16, dptr+imageOffset, rowPitch, width*16, height,
DeviceToHost)`. Getting the source pitch wrong silently misaligns every row.

## M3 transport architecture (human-set, 2026-07-02, from production audit)
These are standing decisions for m3+; the exam pins the ones it can check.
- **GPU-side AOV production**: delegate renders to internal OPTIMAL targets, then
  device-local copy-out to the shared LINEAR transport image. The chassis CPU
  rasterizer/_CopyFramebufferToAOVs path is reference-only; never on the frame path.
- **Resolution lock**: CarWashVulkanAllocator owns it — exportable images allocate
  at the locked internal res (1080p now) regardless of viewport size. Never 6K.
- **Allocate-once-reuse** per (AOV, slot); handles exported once, stable across
  frames; generation counter bumps on re-allocate (new dims) → consumers re-handshake.
- **Timeline semaphores** (core 1.2; CUDA-importable) for producer/consumer sync;
  binary semaphores were an M2 spike simplification, not the architecture.
- **NT handles** (VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_BIT, never _KMT);
  cross-process via OpenProcess + DuplicateHandle. Handshake schema_version=1
  carries slot_count/row_pitch/image_offset; ring depth >1 is m5 territory.
- **Layout discipline**: producer emits release barrier (family → EXTERNAL,
  GENERAL); consumer acquires (EXTERNAL → family). Never transition from
  UNDEFINED on imported images (content-discard is spec-legal).
- **Readback = check-only**: vkCmdCopyImageToBuffer/vkMapMemory egress exists for
  exams; nothing per-frame host-copies pixels on the cook path.
- **No network, no ungated file I/O on the frame path**: comfyClient + the
  C:/Temp debug ofstreams are quarantined reference. Gate any logging behind TF_DEBUG.
- **RAII everywhere incl. CUDA** (unique-handle wrappers when the CUDA leg lands
  at m4+); device selection stays queried; CUDA device = Vulkan UUID match or FAIL
  (no index-0 fallback).
- **Velocity AOV is new work** (chassis never writes motionVector): previous-frame
  transforms retained at Sync, screen-space motion computed in the Vulkan pass.
- Hydra ABI exemption: raw new/delete in Hd factory methods (Create*/Destroy*) is
  API-mandated and exempt from the RAII rule.
