// config.ts — one place to tune models, milestones, checks, budgets.

export const CONFIG = {
  models: {
    generator:    "claude-opus-4-8",  // precision C++/Vulkan; swap -> "claude-fable-5"
    diagnostician:"claude-opus-4-8",  // root-cause quality matters; a weak diagnostician writes vague tickets
    scribe:       "claude-sonnet-4-6",
  },

  // Max Generator rounds per milestone before halting for human review.
  maxRounds: 6,

  // Tool scope per role (least privilege).
  // Diagnostician gets Write solely to rewrite the ticket file — its system
  // prompt confines it there; it never touches source. Scribe writes md only.
  tools: {
    generator:     ["Read", "Write", "Edit", "Glob", "Grep", "Bash"],
    diagnostician: ["Read", "Glob", "Grep", "Bash", "Write"],
    scribe:        ["Read", "Write", "Glob", "Grep"],
  } as Record<string, string[]>,

  // The build, decomposed into WIP=1 units in dependency order.
  //
  // check: the TRUSTED script the orchestrator runs (restored from snapshot
  //        before every invocation — the Generator cannot alter it).
  // timeoutMs: hard wall clock; a hung Vulkan call must not hang the harness.
  // gate: feasibility gate — if it can't pass in maxRounds, the WHOLE RUN
  //       stops by design. An unresolved unknown must not cascade downstream.
  //
  // NOTE the honest autonomy boundary this encodes: checks for m3–m7 are
  // deliberately shipped as loud `exit 90` stubs. The human's recurring job in
  // this system is AUTHORING EXAMS at each frontier (see specs/build-spec.md
  // for exactly what each check must assert) — not reviewing code. The swarm
  // takes the exams; it never writes them.
  milestones: [
    { id: "m1-harness-selftest",     gate: false, check: "verify/m1_hello.sh",   timeoutMs: 5  * 60_000,
      desc: "Prove the machine: compile a trivial nonce-hashing target, match the Python reference, emit evidence.json. No Vulkan. If this can't go green, nothing downstream is trustworthy." },
    { id: "m2-vulkan-interop-spike", gate: true,  check: "verify/run_checks.sh", timeoutMs: 15 * 60_000,
      desc: "Standalone (no Houdini): exportable VkImage (R32G32B32A32_UINT), Win32 handle export, import into a 2nd Vulkan device (+ CUDA leg if toolkit present), nonce-derived pattern round-trip, hash matches Python reference, validation layers silent." },
    { id: "m3-hydra-buffer-export",  gate: false, check: "verify/m3_check.sh",   timeoutMs: 20 * 60_000,
      desc: "Producer side becomes the CarWash HdRenderBuffer subclass; delegate registers in hython; exported handle verified by the standalone importer." },
    { id: "m4-copernicus-consumer",  gate: true,  check: "verify/m4_check.sh",   timeoutMs: 20 * 60_000,
      desc: "Consumer moves INSIDE Houdini via a Copernicus HDK node (NOT COP2_Node). The final answer on handle-import feasibility. Semaphore sync live." },
    { id: "m5-live-aovs",            gate: false, check: "verify/m5_check.sh",   timeoutMs: 20 * 60_000,
      desc: "Real depth/normal/ID AOVs from a scripted hython camera move land in the shared buffer; per-frame readback statistics match the known test scene." },
    { id: "m6-tensorrt-style-node",  gate: false, check: "verify/m6_check.sh",   timeoutMs: 45 * 60_000,
      desc: "TensorRT LCM/Turbo engine consumes the imported buffers. Check is tensor plumbing, not beauty: output shape/range correct, deterministic under fixed seed, latency within budget. (Engine build is slow — hence the long timeout.)" },
    { id: "m7-synapse-telemetry",    gate: false, check: "verify/m7_check.sh",   timeoutMs: 15 * 60_000,
      desc: "SYNAPSE's async loop repurposed: telemetry → Creative Manifest → live Copernicus param mutation at 60 Hz without blocking the main thread." },
    // M8 (aesthetics, volatility slider) intentionally absent. That mile is human.
  ],
} as const;

export type Milestone = (typeof CONFIG.milestones)[number];
