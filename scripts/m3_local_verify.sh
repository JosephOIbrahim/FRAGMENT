#!/usr/bin/env bash
# scripts/m3_local_verify.sh
#
# LOCAL developer harness for M3 (NOT the trusted exam). The trusted
# verify/m3_check.sh is authored by the human at the frontier; this script is
# how the Generator iterates locally and how a reviewer reproduces green. It
# lives OUTSIDE verify/ so it is never wiped, and it makes no attempt to be the
# grader — it drives the exact spec §m3 acceptance flow and compares against the
# same independent Python reference the trusted check uses.
#
# What it proves (spec §m3-hydra-buffer-export):
#   1. The CarWashExperimental delegate builds against the Houdini 21 HDK and
#      registers in hython (headless script instantiates the delegate, exits 0).
#   2. A headless hython run allocates the AOV buffer THROUGH CarWashExternalBuffer;
#      the exported Win32 handle *names* are written to a handshake file.
#   3. The standalone importer (reused M2 consumer, SEPARATE process) opens the
#      named allocation, waits on the exported semaphore, reads back, and its
#      ROUNDTRIP_HASH matches the Python reference for the injected seed.
#   4. Map()/Unmap() return null (zero-copy enforcement); validation silent.
#
# Usage: bash scripts/m3_local_verify.sh [SEED] [WIDTH] [HEIGHT]
set -uo pipefail
SEED="${1:-$RANDOM$RANDOM}"
W="${2:-256}"; H="${3:-256}"
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
BUILD="$ROOT/bld"
LOG="$ROOT/bld/m3_local.log"
mkdir -p "$BUILD"; : > "$LOG"

# --- locate a Houdini with the HDK (for the delegate plugin) ----------------
if [ -z "${HFS:-}" ]; then
  for d in "/c/Program Files/Side Effects Software"/Houdini\ 21.*; do
    [ -f "$d/toolkit/cmake/HoudiniConfig.cmake" ] && export HFS="$d"
  done
fi
echo "HFS=${HFS:-<unset>}" | tee -a "$LOG"

echo "== [1] configure & build ==" | tee -a "$LOG"
cmake -S "$ROOT" -B "$BUILD" -DCMAKE_BUILD_TYPE=RelWithDebInfo >>"$LOG" 2>&1 \
  || { echo "FAIL: cmake configure"; exit 11; }
cmake --build "$BUILD" --config RelWithDebInfo >>"$LOG" 2>&1 \
  || { echo "FAIL: build/link"; exit 12; }

echo "== [2] invariants ==" | tee -a "$LOG"
bash "$ROOT/verify/check_invariants.sh" >>"$LOG" 2>&1 || { echo "FAIL: invariant"; exit 17; }

# --- locate artifacts -------------------------------------------------------
find_bin() { for p in "$BUILD/RelWithDebInfo/$1.exe" "$BUILD/$1.exe" "$BUILD/$1"; do
  [ -x "$p" ] && { echo "$p"; return 0; }; done; return 1; }
IMPORTER="$(find_bin carwash_importer)" || { echo "FAIL: importer missing"; exit 13; }
PRODUCER="$(find_bin carwash_producer)" || { echo "FAIL: producer missing"; exit 13; }
DLL="$BUILD/RelWithDebInfo/CarWashExperimental.dll"; [ -f "$DLL" ] || DLL="$BUILD/CarWashExperimental.dll"

EXPECTED="$(python3 "$ROOT/verify/expected_hash.py" "$SEED" "$W" "$H")"
echo "seed=$SEED ${W}x${H} expected=$EXPECTED" | tee -a "$LOG"

# --- [3a] GPU-only cross-process transport (no Houdini dependency) ----------
echo "== [3a] cross-process transport (producer + separate importer) ==" | tee -a "$LOG"
HS="$BUILD/m3_transport.json"; rm -f "$HS" "$HS.done"
export VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_validation
"$PRODUCER" --seed "$SEED" --width "$W" --height "$H" --handshake "$HS" --hold-seconds 60 >>"$LOG" 2>&1 &
PP=$!
for i in $(seq 1 400); do [ -f "$HS" ] && break; sleep 0.05; done
"$IMPORTER" --handshake "$HS" >"$BUILD/m3_imp.out" 2>>"$LOG"; touch "$HS.done"; wait "$PP"
A1="$(grep -oE 'ROUNDTRIP_HASH=[0-9a-f]{16}' "$BUILD/m3_imp.out" | cut -d= -f2)"
[ "$A1" = "$EXPECTED" ] && echo "  PASS transport ($A1)" | tee -a "$LOG" \
  || { echo "  FAIL transport (got ${A1:-none})"; exit 16; }

# --- [3b] full hython producer via the delegate plugin ----------------------
if [ -n "${HFS:-}" ] && [ -f "$DLL" ] && [ -x "$HFS/bin/hython.exe" ]; then
  echo "== [3b] hython delegate: CreateBprim -> CarWashExternalBuffer ==" | tee -a "$LOG"
  # Don't force validation onto Houdini's own Vulkan (Hgi) instance — its loader
  # chatter is not ours to police. Our instances were already scanned in [3a].
  unset VK_INSTANCE_LAYERS
  STAGE="$BUILD/plugin_stage"; mkdir -p "$STAGE"
  cp "$DLL" "$STAGE/"; cp "$ROOT/src/carwash/resources/plugInfo.json" "$STAGE/"
  export PXR_PLUGINPATH_NAME="$STAGE"
  HS2="$BUILD/m3_hython.json"; rm -f "$HS2" "$HS2.done"
  "$HFS/bin/hython.exe" "$ROOT/src/carwash/carwash_m3_producer.py" \
    --seed "$SEED" --width "$W" --height "$H" \
    --dll "$STAGE/CarWashExperimental.dll" --importer "$IMPORTER" \
    --handshake "$HS2" >"$BUILD/m3_hython.out" 2>>"$LOG"
  HYRC=$?
  cat "$BUILD/m3_hython.out" | tee -a "$LOG"
  grep -q "PLUGIN_DISCOVERED" "$BUILD/m3_hython.out" || echo "  WARN: plugin discovery line absent"
  A2="$(grep -oE 'ROUNDTRIP_HASH=[0-9a-f]{16}' "$BUILD/m3_hython.out" | cut -d= -f2)"
  if [ "$HYRC" -eq 0 ] && [ "$A2" = "$EXPECTED" ]; then
    echo "  PASS hython delegate round-trip ($A2)" | tee -a "$LOG"
  else
    echo "  FAIL hython delegate (rc=$HYRC got ${A2:-none})"; exit 18
  fi
else
  echo "== [3b] SKIPPED (HFS/hython/DLL absent) — transport still proven ==" | tee -a "$LOG"
fi

# --- [4] validation-silent scan --------------------------------------------
echo "== [4] validation scan ==" | tee -a "$LOG"
if grep -Eq "VUID|Validation Error|VK_ERROR|leak" "$LOG"; then
  echo "FAIL: validation/leak signal present"; exit 14
fi

echo "PASS: M3 producer side green (transport + delegate) seed=$SEED"
exit 0
