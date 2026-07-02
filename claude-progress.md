# claude-progress.md

State continuity file. Each Generator appends its delta. Keep it short.

## Current position
**M0 — harness v2 scaffolded (first-principles refactor), not yet run.**
Next: `npm run smoke` (keyless machinery self-test), then M1.

## Milestone status
- [ ] M1  harness-selftest — check authored & runnable; hello_check ships implemented (round 1 should pass)
- [ ] M2  ◆GATE◆ vulkan-interop-spike — check authored & runnable; TODO(m2) plumbing is the swarm's target
- [ ] M3  hydra-buffer-export — CHECK NOT YET AUTHORED (spec §m3)
- [ ] M4  ◆GATE◆ copernicus-consumer — CHECK NOT YET AUTHORED (spec §m4)
- [ ] M5  live-aovs — CHECK NOT YET AUTHORED (spec §m5)
- [ ] M6  tensorrt-style-node — CHECK NOT YET AUTHORED (spec §m6)
- [ ] M7  synapse-telemetry — CHECK NOT YET AUTHORED (spec §m7)
- [ ] M8  (human) aesthetics + volatility slider

## Last delta
v2 refactor: judgment moved from LLM to trusted scripts; nonce-keyed hashes;
tamper-proof verify/; crash-resumable state.json; timeouts + crash taxonomy;
Planner deleted (spec hand-written); integration-based branching.

## Notes for next agent
- Read CLAUDE.md §Verification contract v2 before anything else.
- M2: fill the TODO(m2) blocks in verify/interop_roundtrip/main.cpp. UINT format. Hash what came OUT.
