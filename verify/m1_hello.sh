#!/usr/bin/env bash
# verify/m1_hello.sh — M1 trusted check: prove the machine before the physics.
# Compiles a trivial C++ target that implements the SAME integer hash contract
# as expected_hash.py, runs it with the injected nonce, compares. No Vulkan.
set -uo pipefail
SEED="${1:-$RANDOM$RANDOM}"
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
EVIDENCE="$ROOT/verify/evidence.json"
LOG="$ROOT/verify/roundtrip.log"
: > "$LOG"; rm -f "$EVIDENCE"
W=64; H=64

emit() { printf '{"stage":"%s","seed":"%s"%s}\n' "$1" "$SEED" "${2:-}" > "$EVIDENCE"; }

cmake -S "$ROOT" -B "$ROOT/build" -DCMAKE_BUILD_TYPE=RelWithDebInfo >>"$LOG" 2>&1 || { emit cmake-configure; exit 11; }
cmake --build "$ROOT/build" --config RelWithDebInfo --target hello_check >>"$LOG" 2>&1 || { emit build-link; exit 12; }

BIN="$ROOT/build/hello_check"
[ -x "$BIN" ] || BIN="$ROOT/build/RelWithDebInfo/hello_check.exe"
[ -x "$BIN" ] || BIN="$ROOT/build/hello_check.exe"
[ -x "$BIN" ] || { emit binary-missing; exit 13; }

EXPECTED="$(python3 "$ROOT/verify/expected_hash.py" "$SEED" "$W" "$H")"
"$BIN" --seed "$SEED" --width "$W" --height "$H" >>"$LOG" 2>&1 || { emit runtime-nonzero; exit 15; }
ACTUAL="$(grep -oE 'ROUNDTRIP_HASH=[0-9a-f]{16}' "$LOG" | tail -1 | cut -d= -f2 || true)"
[ -n "$ACTUAL" ] && [ "$ACTUAL" = "$EXPECTED" ] || {
  emit hash-mismatch ",\"hash_expected\":\"$EXPECTED\",\"hash_actual\":\"${ACTUAL:-none}\""
  echo "FAIL: hash mismatch"; exit 16; }
emit all ",\"hash_expected\":\"$EXPECTED\",\"hash_actual\":\"$ACTUAL\""
echo "PASS: M1 nonce-hash contract green ($ACTUAL)"
exit 0
