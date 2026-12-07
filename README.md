# FRAGMENT

**An experimental Hydra renderer for Houdini 21** — streams unshaded AOVs (depth · normal · object-ID · velocity) **zero-copy** from a Vulkan render delegate into **Copernicus**, where **TensorRT** stylizes them live.

Built by an **autonomous agent swarm** that is graded by scripts, never by opinions.

---

## 🗺️ You are here

| | Milestone | Status |
|---|---|---|
| ✅ | **M1** — harness self-test | **MERGED** · hash-verified, round 1 |
| ✅ | **M2** ◆GATE◆ — Vulkan zero-copy interop | **MERGED** · hash-verified, round 1 |
| 🎯 | **M3** — Hydra buffer export (`CarWashExternalBuffer`) | **exam sealed, ready to run** — needs API credit |
| 🔒 | **M4** ◆GATE◆ — Copernicus consumer node | exam not yet authored |
| 🔒 | **M5** — live AOVs from a moving viewport | exam not yet authored |
| 🔒 | **M6** — TensorRT style node | exam not yet authored (needs TensorRT install) |
| 🔒 | **M7** — SYNAPSE telemetry loop | exam not yet authored |
| 🧑‍🎨 | **M8** — aesthetics, volatility slider | **human territory, always** |

**The hard part is already proven:** bytes move GPU-to-GPU through exported Win32 handles, bit-exact, validated by nonce-keyed hashes on the RTX 4090.

---

## Houdini 22.0.504 and CARWASH

On Windows, FRAGMENT builds `fragmentFrameTransport` for use by CARWASH's
renderer and frame service. The service can verify a captured frame through
Vulkan and CUDA. The delegate can use `fragment::ExportSlot` for the diagnostic
`carwashFragmentIntegrity` AOV. It publishes a linear RGBA32_UINT image
and a timeline semaphore. The consumer waits for an odd value, reads the
image, and signals the next even value before the producer can reuse it.

**Standalone GPU round-trip.** With MSVC 2022, CMake, the Vulkan SDK, the
CUDA Toolkit, Git Bash and Python 3 installed, run these commands from the
repository root in Git Bash. The trusted check compares a 1920×1080 image
against an independent Python reference and writes `verify/evidence.json`.

```bash
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 -DFRAGMENT_REQUIRE_CUDA=ON
bash verify/run_checks.sh "$RANDOM$RANDOM"
```

**Paired renderer check.** This requires a CARWASH checkout with the December
H22 integration, including the `carwash_fragment_export_test` and
`carwash_fragment_import_test` targets. Those changes are currently local
to the companion repository. With that checkout, use PowerShell:

```powershell
python verify_carwash.py --no-hosts --carwash ../CARWASH --hfs "C:/Program Files/Side Effects Software/Houdini 22.0.504"
```

The paired check builds `hdCarWash` and `carwashd` and verifies three 1080p
GPU clear values in an independent CUDA process. It checks every pixel and
exercises backpressure and handle reuse. `--no-hosts` stops before installation
or host startup. Omitting the flag stages the package and runs the fake-backend
service checks in husk and a separate Solaris session. Host verification of the
new integrity AOV and the Copernicus consumer are still open.

## ▶️ Run it (Windows)

Three lines, **one PowerShell window**:

```powershell
cd C:\dev\fragment-harness-v2
$env:ANTHROPIC_API_KEY = "sk-...your-key..."
& "C:\Program Files\Git\bin\bash.exe" -c 'nohup npm run run > run.log 2>&1 & echo $! > run.pid; echo LAUNCHED'
```

- **Watch:** `Get-Content run.log -Wait` &nbsp;·&nbsp; **Stop:** `bash -c 'kill $(cat run.pid)'` — fully resumable
- ⚠️ Plain `bash` in PowerShell is **WSL** (wrong one) — always call Git's `bash.exe` by full path
- First time? `npm install && npm run smoke` → expect **`SMOKE: ALL PASS`** (free, keyless)

---

## 🔐 How trust works (3 rules)

> **Agent claims are untrusted; only deterministic evidence transitions state.**

1. **Scripts judge, not models.** Each milestone has a trusted exam (`verify/mN_check.sh`) restored from a sealed snapshot before every run — the swarm can't edit its own test.
2. **Nonce-keyed.** Every check gets a fresh seed; the pass hash comes from an independent Python reference. The only way to pass is to actually move the bytes.
3. **Humans write exams, never code.** Frontier stubs `exit 90` loudly until a human authors the exam per `specs/build-spec.md`. Gates (M2, M4) stop everything after 6 failed rounds — by design.

---

## 🧭 Where things live

| Path | What |
|---|---|
| `orchestrator/` | the machine — `loop.ts` driver · resumable state · trust boundary |
| `agents/` | Generator · Diagnostician · Scribe prompts |
| `verify/` | **the exams** — untouchable, snapshot-sealed |
| `specs/build-spec.md` | what every exam must prove |
| `src/hdCarWash/` | the real CarWash chassis (extend, never rewrite) — *on `integration`* |
| `DECISIONS.md` | standing architecture calls (timeline semaphores, resolution lock, NT handles…) — *on `integration`* |
| `.claude/state.json` | resume point — delete to restart from zero |

<details>
<summary>📜 Why v2 exists (the five v1 flaws it fixed)</summary>

v1 let an LLM evaluator score work (scores are agent claims), let the Generator edit its own exams, had no timeouts or crash taxonomy, wasn't resumable, and branched features from stale HEAD. v2 derives everything from the one axiom above: script-owned judgment with exit-code taxonomy (`pass / fail / crash / timeout / env_wedged`), snapshot-sealed nonce-keyed exams, hard wall clocks, an atomically persisted state machine, and a dedicated `_integration` worktree every feature branches from. The integrity image is `R32G32B32A32_UINT` because float transport can legally alter bits — an integrity gate must use a format the transport cannot touch.

</details>
