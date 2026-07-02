# claude-progress.md

State continuity file. Each Generator appends its delta. Keep it short.

## Current position
**M2 — ◆GATE◆ vulkan-interop-spike GREEN.** Exportable VkImage (R32G32B32A32_UINT) →
Win32 handle → imported by a SECOND VkDevice (+ CUDA leg) → nonce pattern round-trips
bit-for-bit, hash matches the Python reference, validation silent. Zero-copy sharing proven.
Next: M3 hydra-buffer-export — CHECK NOT YET AUTHORED (spec §m3), needs human to author verify/m3_check.sh.

## Milestone status
- [x] M1  harness-selftest — GREEN. hello_check builds, matches expected_hash.py per nonce seed, evidence.json emitted.
- [x] M2  ◆GATE◆ vulkan-interop-spike — GREEN. src/interop/interop_roundtrip.cpp; hash matches per nonce seed across {0,1,42,large,random}; CUDA leg matches; validation silent; invariants clean.
- [ ] M3  hydra-buffer-export — CHECK NOT YET AUTHORED (spec §m3)
- [ ] M4  ◆GATE◆ copernicus-consumer — CHECK NOT YET AUTHORED (spec §m4)
- [ ] M5  live-aovs — CHECK NOT YET AUTHORED (spec §m5)
- [ ] M6  tensorrt-style-node — CHECK NOT YET AUTHORED (spec §m6)
- [ ] M7  synapse-telemetry — CHECK NOT YET AUTHORED (spec §m7)
- [ ] M8  (human) aesthetics + volatility slider

## Last delta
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
- M3 check (verify/m3_check.sh) is a human-authored frontier exam and is not written yet.
- The proven M2 standalone importer (src/interop) is the consumer M3 reuses as a separate process.

## chassis graft (human intervention, 2026-07-02)
- Real CarWash chassis copied VERBATIM from C:/Users/User/CARWASH/plugin/hdCarWash into src/hdCarWash/ (excluding agent-state file).
- M3 restarts from this integration. The delegate MUST extend src/hdCarWash — the prior synthetic delegate (branch reference/m3-synthetic-round1) violated the extend-never-rewrite invariant and was quarantined.
