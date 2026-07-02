# claude-progress.md

State continuity file. Each Generator appends its delta. Keep it short.

## Current position
**M1 — harness-selftest GREEN.** Nonce-hash loop proven end-to-end on a zero-GPU target.
Next: M2 ◆GATE◆ vulkan-interop-spike — fill TODO(m2) in verify/interop_roundtrip/main.cpp.

## Milestone status
- [x] M1  harness-selftest — GREEN. hello_check builds, matches expected_hash.py per nonce seed, evidence.json emitted.
- [ ] M2  ◆GATE◆ vulkan-interop-spike — check authored & runnable; TODO(m2) plumbing is the swarm's target
- [ ] M3  hydra-buffer-export — CHECK NOT YET AUTHORED (spec §m3)
- [ ] M4  ◆GATE◆ copernicus-consumer — CHECK NOT YET AUTHORED (spec §m4)
- [ ] M5  live-aovs — CHECK NOT YET AUTHORED (spec §m5)
- [ ] M6  tensorrt-style-node — CHECK NOT YET AUTHORED (spec §m6)
- [ ] M7  synapse-telemetry — CHECK NOT YET AUTHORED (spec §m7)
- [ ] M8  (human) aesthetics + volatility slider

## Last delta
M1 green. hello_check.cpp already implemented the contract; the only fix needed
was output placement: on the MSVC multi-config generator, targets defined in
verify/interop_roundtrip/ nested their binaries under
build/verify/interop_roundtrip/<config>/, where m1_hello.sh's probe list (build/
and build/<config>/) couldn't find them (exit 13). Set
CMAKE_RUNTIME_OUTPUT_DIRECTORY=${CMAKE_BINARY_DIR} in the ROOT CMakeLists.txt
(verify/ is immutable/trusted) so executables land at build/<config>/. Verified
green across seeds {0,1,random,large-nonce}; evidence.json stage:"all".

## Notes for next agent
- Read CLAUDE.md §Verification contract v2 before anything else.
- M2: fill the TODO(m2) blocks in verify/interop_roundtrip/main.cpp. UINT format. Hash what came OUT.
