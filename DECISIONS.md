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
