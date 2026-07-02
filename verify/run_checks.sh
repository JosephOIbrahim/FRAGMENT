#!/usr/bin/env bash
# verify/run_checks.sh — the M2 trusted check (the harness's ground truth).
#
# Called by the orchestrator as: run_checks.sh <SEED>
# The seed is a fresh nonce per invocation. Exit 0 ONLY if:
#   build links AND invariants hold AND the binary's round-trip hash for THIS
#   seed matches the independent Python reference AND validation layers are
#   silent. Distinct exit codes localize the failing stage (mirrors verify.ts).
#
# This file lives in the trusted snapshot: the orchestrator overwrites the
# worktree's copy from .claude/trusted_verify/ before every run. Editing it in
# a worktree does nothing.
#
# Requires (Windows): Git Bash or WSL, MSVC on PATH, Vulkan SDK, python3,
# optionally CUDA Toolkit for the AI leg.

set -uo pipefail
SEED="${1:-$RANDOM$RANDOM}"
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
BUILD_LOG="$ROOT/verify/validation_layer.log"
RT_LOG="$ROOT/verify/roundtrip.log"
EVIDENCE="$ROOT/verify/evidence.json"
W=1920; H=1080
: > "$BUILD_LOG"; : > "$RT_LOG"; rm -f "$EVIDENCE"

emit_evidence() { # stage, extra-json-fields...
  local stage="$1"; shift
  printf '{"stage":"%s","seed":"%s"%s}\n' "$stage" "$SEED" "${1:-}" > "$EVIDENCE"
}

echo "== [1] configure & build ==" | tee -a "$BUILD_LOG"
cmake -S "$ROOT" -B "$ROOT/build" -DCMAKE_BUILD_TYPE=RelWithDebInfo >>"$BUILD_LOG" 2>&1 \
  || { emit_evidence "cmake-configure"; echo "FAIL: cmake configure"; exit 11; }
cmake --build "$ROOT/build" --config RelWithDebInfo >>"$BUILD_LOG" 2>&1 \
  || { emit_evidence "build-link"; echo "FAIL: build/link"; exit 12; }

echo "== [2] invariants ==" | tee -a "$RT_LOG"
bash "$ROOT/verify/check_invariants.sh" >>"$RT_LOG" 2>&1 \
  || { emit_evidence "invariant-violation"; echo "FAIL: invariant violation (see roundtrip.log)"; exit 17; }

echo "== [3] locate binary ==" | tee -a "$RT_LOG"
BIN="$ROOT/build/interop_roundtrip"
[ -x "$BIN" ] || BIN="$ROOT/build/RelWithDebInfo/interop_roundtrip.exe"
[ -x "$BIN" ] || BIN="$ROOT/build/interop_roundtrip.exe"
[ -x "$BIN" ] || { emit_evidence "binary-missing"; echo "FAIL: interop_roundtrip not found"; exit 13; }

echo "== [4] nonce-keyed round-trip (seed=$SEED, ${W}x${H} UINT) ==" | tee -a "$RT_LOG"
EXPECTED="$(python3 "$ROOT/verify/expected_hash.py" "$SEED" "$W" "$H")"
export VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_validation
T0=$(date +%s%3N 2>/dev/null || date +%s000)
"$BIN" --selftest --seed "$SEED" --width "$W" --height "$H" >>"$RT_LOG" 2>&1
RT=$?
T1=$(date +%s%3N 2>/dev/null || date +%s000)
MS=$((T1 - T0))

ACTUAL="$(grep -oE 'ROUNDTRIP_HASH=[0-9a-f]{16}' "$RT_LOG" | tail -1 | cut -d= -f2 || true)"

echo "== [5] validation layer scan ==" | tee -a "$RT_LOG"
if grep -Eq "VUID|Validation Error|VK_ERROR|leak" "$BUILD_LOG" "$RT_LOG"; then
  emit_evidence "validation-layer" ",\"vuid_count\":$(grep -cE 'VUID' "$RT_LOG" || echo 0)"
  echo "FAIL: validation/leak signal present"; exit 14
fi

[ "$RT" -eq 0 ] || { emit_evidence "runtime-nonzero" ",\"exit\":$RT"; echo "FAIL: round-trip exited $RT"; exit 15; }

if [ -z "$ACTUAL" ] || [ "$ACTUAL" != "$EXPECTED" ]; then
  emit_evidence "hash-mismatch" ",\"hash_expected\":\"$EXPECTED\",\"hash_actual\":\"${ACTUAL:-none}\""
  echo "FAIL: hash mismatch (expected=$EXPECTED actual=${ACTUAL:-none})"; exit 16
fi

emit_evidence "all" ",\"hash_expected\":\"$EXPECTED\",\"hash_actual\":\"$ACTUAL\",\"roundtrip_ms\":$MS"
echo "PASS: build clean + invariants + nonce hash matched ($ACTUAL) + validation silent (${MS}ms)"
exit 0
