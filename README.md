# Fragment Harness v2

A long-running agent harness that builds **CarWashExperimental** — a real-time
Hydra delegate streaming feature-map AOVs zero-copy into Copernicus for live AI
stylization under SYNAPSE direction — with the human out of the *build* loop.

## The derivation (why v2 exists)

v1 translated the Boris Cherny pattern (built for web apps + Playwright) into
C++/Vulkan land and kept its shapes. v2 derives from a single axiom instead:

> **Agent claims are untrusted; only deterministic evidence transitions state.**

Everything else follows, and it corrected five real v1 flaws:

| v1 | v2 |
|---|---|
| LLM Evaluator scores; a JSON gate parses them — **scores are agent claims** | **Judgment is script-owned.** Trusted checks + exit codes gate. LLMs shrink to *Diagnostician* (failure→ticket, runs only on FAIL) and *Scribe* (memory, runs only on PASS). Scored Evaluator, Planner agent, and `gate.ts` deleted |
| Generator can edit `verify/` and knows the sentinel — **it can rewrite its own exam** | `verify/` restored from a **trusted snapshot** before every check; checks are **nonce-keyed** (fresh `--seed`, expected hash from an independent Python reference). Passing requires moving actual bytes |
| No timeouts, no crash taxonomy — a hung `vkQueueSubmit` hangs the harness forever | Hard wall clock per check; outcomes classified **pass / fail / crash / timeout / env_wedged**; a wedged GPU halts the run with "reboot," never burns rounds |
| Not resumable — a power blip at hour five loses everything | **Crash-resumable state machine**, atomically persisted to `.claude/state.json`. Kill anytime; rerun continues. Delete state.json to restart |
| Merges mutated the orchestrator's own checkout; features branched from stale HEAD (m3 wouldn't contain merged m2) | Dedicated `_integration` worktree; **every feature branches from `integration`**; orchestrator cwd never changes branches |

Plus one physics-level fix: the integrity image is **`R32G32B32A32_UINT`** —
float transport can legally alter bits (denormal flushing); an integrity gate
must use a format the transport cannot touch. The whole nonce contract is
pure-integer for the same reason (bit-exact across C++ and Python).

## Verified in this build (evidence, not claims)

- `tsc --noEmit` clean against the **pinned** SDK `@anthropic-ai/claude-agent-sdk@0.3.198`
- `npm run smoke` — 13/13: state persistence & resume, all five outcome
  classifications via real spawned scripts, **tamper-proofing** (a worktree edit
  to a check gets overwritten and cannot change the verdict), skeleton-ticket
  content, hash-reference determinism
- **Cross-language contract exact:** compiled `hello_check` matches
  `expected_hash.py` on seeds {0, 12345, 987654321, 2⁶⁴−1}

## Run

```bash
git init && git add -A && git commit -m "harness v2"   # if not already a repo
npm install
npm run smoke                    # keyless self-test of the machinery
export ANTHROPIC_API_KEY=sk-...
npm run run                      # grinds M1 → M7; resumable; stops at gates
```

## You are here

```
M0  harness v2 verified (smoke green)  ◄── YOU ARE HERE
M1  harness self-test .............. check AUTHORED; hello_check ships implemented → round 1 should pass
M2  ◆GATE◆ Vulkan/CUDA interop ..... check AUTHORED; TODO(m2) plumbing is the swarm's first real target
M3  Hydra buffer export ............ check NOT authored (spec §m3)
M4  ◆GATE◆ Copernicus consumer ..... check NOT authored (spec §m4) — the second feasibility unknown
M5  live AOVs ...................... check NOT authored (spec §m5)
M6  TensorRT style node ............ check NOT authored (spec §m6)
M7  SYNAPSE telemetry .............. check NOT authored (spec §m7)
────────────────────────────────────  swarm owns M1–M7
M8  aesthetics + volatility slider .. YOURS
```

## The honest autonomy boundary

"No human in the loop" means no human in the **build** loop. The human's
recurring job in this system is **authoring exams at each frontier** —
`specs/build-spec.md` defines exactly what each `mN_check.sh` must assert, and
the stubs `exit 90` loudly until written. The swarm takes exams; it never
writes them. (Code review is what the human *stops* doing.) M2/M4 remain the
gates that turn a timeline guess into an estimate — no hero number before they
resolve.

## Layout

```
orchestrator/   loop.ts (driver) · state.ts (resumable FSM) · verify.ts (trust boundary) · config.ts · smoke.ts
agents/         generator.md · diagnostician.md · scribe.md
verify/         run_checks.sh (M2) · m1_hello.sh · m3–m7 stubs · check_invariants.sh · expected_hash.py
                interop_roundtrip/ (hash_contract.h · hello_check.cpp · main.cpp · CMakeLists.txt)
specs/          build-spec.md (hand-written; replaces the Planner agent)
CLAUDE.md       operating contract (<2500 tokens, prompt-cached)
.claude/        settings.json (allow-list; worktree/push/rm-rf denied to agents)
```
