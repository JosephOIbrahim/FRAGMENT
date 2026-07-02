# Fragment / CarWashExperimental — Build Specification (v2)

Hand-written, checked-in, stable. This file replaces the v1 Planner agent on
first-principles grounds: the spec is the one artifact that must be
deterministic and prompt-cacheable; regenerating it with an LLM each run adds
nondeterminism exactly where none is tolerable.

Each milestone: **Deliverable** (one sentence), **Scripted acceptance**
(assertions a headless check makes — these ARE the trusted check's contract),
**Boundary** (what this milestone explicitly does not do). `◆GATE◆` milestones
stop the whole run on failure, by design.

The verification contract shared by all milestones: nonce-keyed (`--seed`
injected fresh per check), integer-exact where transport fidelity is asserted,
evidence emitted to `verify/evidence.json`, distinct exit codes per stage.

---

## m1-harness-selftest
**Deliverable:** The full harness loop proven green on a zero-GPU target.
**Scripted acceptance** (`verify/m1_hello.sh` — authored, runnable now):
- `hello_check` builds and links (exit ≠ 11/12).
- Run with the injected seed prints `ROUNDTRIP_HASH=` matching `expected_hash.py SEED 64 64` exactly (else exit 16).
- `verify/evidence.json` written with `stage:"all"`, seed, both hashes.
**Boundary:** No Vulkan, no Houdini, no GPU. This milestone tests the *machine*, not the physics. (The shipped `hello_check.cpp` already implements the contract — round 1 should pass immediately; if it doesn't, the harness itself is broken, which is exactly what M1 exists to catch.)

## m2-vulkan-interop-spike ◆GATE◆
**Deliverable:** Standalone proof that an exported GPU allocation survives import into a second Vulkan device (and a CUDA context) bit-for-bit, synchronized by exported semaphores.
**Scripted acceptance** (`verify/run_checks.sh` — authored, runnable now):
- Build links clean (≠ 11/12); invariants grep clean (≠ 17).
- `interop_roundtrip --selftest --seed N` at 1920×1080:
  - image is `VK_FORMAT_R32G32B32A32_UINT` (float formats may not be used for the integrity path);
  - producer uploads the seed-derived pattern via a one-time staging copy, signals an exported semaphore, exports Win32 memory + semaphore handles;
  - a **second** Vulkan device imports both, waits, reads back;
  - printed `ROUNDTRIP_HASH` (computed over the bytes read back from the **importing** context) matches the Python reference for the seed (else 16);
  - CUDA leg: if the toolkit is present, the same handle imports via `cudaImportExternalMemory` and its readback matches the Vulkan readback; absence skips, mismatch fails.
- Zero `VUID`/validation/leak lines in either log (else 14). Exit 0 overall.
**Boundary:** No Houdini, no delegate, no AOVs, no performance budget yet (correctness gate first; the timing lands in evidence for later reference).

## m3-hydra-buffer-export
**Deliverable:** The producer side becomes real — `CarWashExternalBuffer : pxr::HdRenderBuffer` inside the CarWash chassis, allocating the exportable image and exposing the handles.
**Scripted acceptance** (`verify/m3_check.sh` — **to be authored** per this section before m3 runs):
- Delegate plugin builds against the Houdini 21 HDK and **registers in `hython`**: a headless script instantiates the render delegate and exits 0.
- A headless `hython` scene render allocates the AOV render buffers through `CarWashExternalBuffer`; the exported Win32 handle values are written to a handshake file.
- The **standalone importer** (the proven M2 consumer, reused as a separate process) imports those handles and round-trips a seed-derived pattern written by the delegate side; hash matches the reference.
- `Map()`/`Unmap()` on the buffer return null (zero-copy enforcement); validation silent.
**Boundary:** No Copernicus involvement yet — the consumer is still the standalone M2 process. No real AOV content; pattern only.

## m4-copernicus-consumer ◆GATE◆
**Deliverable:** The consumer moves inside Houdini: a **Copernicus HDK node** (not `COP2_Node` — grep-enforced) imports the handle and exposes the memory as a readable layer.
**Scripted acceptance** (`verify/m4_check.sh` — **to be authored**):
- `hython` cooks a minimal Copernicus network containing the bridge node fed by the delegate's exported handles; the cook completes (no exception, exit 0) within the timeout.
- A downstream Copernicus node reads the layer and writes its content hash to a handshake file; hash matches the seed reference (transport fidelity proven **inside** Houdini).
- Semaphore wait path exercised: the check runs N≥10 consecutive cooks with fresh seeds; all match (no torn/stale frames).
- Validation layers silent across the run.
**Boundary:** Static single-frame cooks; no live viewport, no ML nodes. **This is the project's second feasibility unknown** — if Copernicus cannot wrap the imported allocation by any supported path, the run stops here and the integration strategy gets revised (fallback candidates to evaluate at that point, not before: delegate-side composite, or a device-local copy inside Copernicus — the latter sacrifices zero-copy and must be measured, not assumed).

## m5-live-aovs
**Deliverable:** Real depth / world-space normal / object-ID / velocity AOVs stream from a moving viewport into the shared buffers.
**Scripted acceptance** (`verify/m5_check.sh` — **to be authored**):
- A checked-in test scene (sphere at known depth, plane, two tagged prims) renders via `hython` with a scripted 24-frame camera move.
- Per-frame readback assertions: center-pixel depth within tolerance of the analytically known value at frames {1, 12, 24}; object-ID buffer contains exactly the two expected IDs; normal buffer unit-length within epsilon on sampled pixels; depth statistics change monotonically with the scripted dolly.
- Frame-to-frame: no frame returns the previous frame's seed/frame marker (staleness guard via a per-frame tag written into a corner pixel by the delegate).
- Validation silent; per-frame producer-side time recorded in evidence.
**Boundary:** No styling, no ML. Correct geometry data in the pipe, verified against a known scene.

## m6-tensorrt-style-node
**Deliverable:** A TensorRT-backed node consumes the imported buffers and produces a stylized output tensor. The check is **tensor plumbing, not beauty** — aesthetics are M8, human territory.
**Scripted acceptance** (`verify/m6_check.sh` — **to be authored**):
- Engine builds (or loads from cache) for the target model (LCM / SD-Turbo class) — hence the long timeout; subsequent runs must hit the cache.
- Given the M5 test scene's buffers and a fixed inference seed: output tensor has the expected shape and dtype; values within the expected range; **bitwise-identical across two consecutive runs** (determinism under fixed seed — the volatility comes later, from SYNAPSE, on purpose).
- Per-frame inference latency at 1080p recorded in evidence and under the budget stated in CLAUDE.md at spec-authoring time.
- No per-frame host copy of the image payload (the CUDA import path from M2 is the ingress).
**Boundary:** Single fixed style, fixed prompt/weights. No prompt mutation, no orchestration, no look development.

## m7-synapse-telemetry
**Deliverable:** SYNAPSE's existing async event loop repurposed: scene telemetry in → Creative Manifest out → live Copernicus parameter mutation, without blocking Houdini's main thread.
**Scripted acceptance** (`verify/m7_check.sh` — **to be authored**):
- Headless telemetry replay: a checked-in 10-second telemetry recording (frame numbers, camera velocities, active IDs) streams at 60 Hz into the SYNAPSE process; it emits ≥ 590 well-formed manifests (JSON schema-validated) with p99 emission latency under budget.
- Determinism: identical telemetry + identical SYNAPSE seed ⇒ byte-identical manifest stream (twice, compared). Volatility must be seeded, or M8's slider can't be calibrated.
- In-Houdini leg: a `hython` session applies a recorded manifest stream to Copernicus parameters for 240 ticks; main-thread stall per tick stays under budget (measured via a heartbeat timer), and the final parameter state matches the manifest's last-write state.
**Boundary:** Manifests drive parameters; nobody judges whether the output is *good*. That judgment — the volatility slider's feel, the McQueen boil — is M8.

---

## The frontier-check rule (the honest autonomy boundary)

A milestone may only run once its trusted check exists. Checks for m3–m7 ship
as loud `exit 90` stubs; the harness halts with "author the check" rather than
pretending. **The human's recurring job in this system is authoring exams at
each frontier — not reviewing code.** The swarm takes the exams; it never
writes them. (An "Examiner" agent drafting checks for human approval is a
possible later refinement; it is deliberately not built now.)
