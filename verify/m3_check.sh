#!/usr/bin/env bash
# verify/m3_check.sh — M3 trusted check: the producer side becomes real.
# Authored at the m3 frontier; red-teamed by 6 agents (gaming/brittleness/bash),
# human-approved 2026-07-02. The swarm takes this exam; it never edits it.
#
# Proves, per specs/build-spec.md §m3-hydra-buffer-export:
#   R1 the delegate plugin builds against the Houdini 21 HDK and REGISTERS in a
#      HERMETIC hython (ambient user-pref plugins masked; provenance asserted:
#      the discovered plugin must come from build/plugin_stage)
#   R2 a headless hython run allocates the AOV buffer through CarWashExternalBuffer
#      (positive runtime marker from the compiled class, handle cross-checked
#      against the handshake) and exports the Win32 handle
#   R3 a SEED-BLIND standalone importer (separate process) opens the producer,
#      duplicates the NT handle, imports into its own VkDevice, and hashes WHAT
#      IT READ; matching the independent Python reference is only possible if
#      the bytes truly crossed the external-memory boundary
#   R4 Map()/Unmap() return null (grep, inline-or-qualified tolerant);
#      validation silent on the import leg (dedicated log, positive device marker)
#
# Called by the orchestrator as: m3_check.sh <SEED>   (fresh nonce per run)
#
# BUILD CONTRACT (the swarm builds TO this; the exam never adapts to the build):
#   C1 root CMake locates the Houdini 21 HDK via $ENV{HFS} and stages the plugin
#      under build/plugin_stage/ (DSO + plugInfo.json chain) discoverable via
#      PXR_PLUGINPATH_NAME in hython.
#   C2 CMake produces a standalone importer executable target `m3_importer`.
#   C3 hython driver at src/hdCarWash/m3_producer_driver.py, invoked:
#        hython m3_producer_driver.py --seed N --width 1920 --height 1080 \
#          --handshake <winpath> --done <winpath>
#      It instantiates the CarWash render delegate and allocates ONE 1920x1080
#      AOV through CarWashExternalBuffer. Hd-level format: HdFormatInt32Vec4
#      (HdFormat has no unsigned 32-bit vec4); the BACKING VkImage must be
#      VK_FORMAT_R32G32B32A32_UINT — integer transport is bit-exact either way.
#      Export handle type MUST be VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_BIT
#      (NT handle, not _KMT — C5's DuplicateHandle path requires it). Fill with
#      the seed pattern of verify/interop_roundtrip/hash_contract.h, write the
#      handshake ATOMICALLY (temp + rename), print PRODUCER_READY, then block
#      until the done-file exists (internal timeout >= 300 s) and exit 0.
#      The driver must not import ctypes (import-statement grep).
#   C4 handshake JSON: EXACTLY these fields (extras REJECT it); ints unless noted:
#      {"schema_version":1, "slot_count":1, "producer_pid":int,
#       "memory_handle":int, "memory_size":int, "semaphore_handle":int(0 if unused),
#       "width":1920, "height":1080, "row_pitch":int, "image_offset":int,
#       "format":"R32G32B32A32_UINT"(string)}
#      row_pitch/image_offset from vkGetImageSubresourceLayout — the importer
#      needs them to read a LINEAR image correctly (M2 lesson, DECISIONS.md).
#   C5 importer: m3_importer --handshake <path>   (NO seed — seed-blind).
#      Opens the producer process (prints OPENED_PID=<pid>), duplicates the NT
#      handle, imports into ITS OWN VkDevice (prints SELECTED_DEVICE=<name>,
#      queried), waits the semaphore if nonzero, reads the image respecting
#      row_pitch/image_offset, prints ROUNDTRIP_HASH=<16 hex> over the bytes it
#      READ, exits 0.
#   C6 CarWashExternalBuffer::Allocate in the COMPILED plugin prints
#        CARWASH_BUFFER_ALLOCATED fmt=R32G32B32A32_UINT w=1920 h=1080 handle=<int>
#      where <int> equals the handshake's memory_handle — positive runtime proof
#      the delegate class performed THIS allocation.

set -uo pipefail
SEED="${1:-$RANDOM$RANDOM}"
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
HFS_PIN="C:/Program Files/Side Effects Software/Houdini 21.0.729"
BUILD_LOG="$ROOT/verify/validation_layer.log"
RT_LOG="$ROOT/verify/roundtrip.log"
PROD_LOG="$ROOT/verify/producer.log"
IMP_LOG="$ROOT/verify/importer.log"
EVIDENCE="$ROOT/verify/evidence.json"
W=1920; H=1080
: > "$BUILD_LOG"; : > "$RT_LOG"; : > "$PROD_LOG"; : > "$IMP_LOG"; rm -f "$EVIDENCE"

emit() { printf '{"stage":"%s","seed":"%s"%s}\n' "$1" "$SEED" "${2:-}" > "$EVIDENCE"; }

echo "== [0] pinned Houdini + hermetic env ==" | tee -a "$RT_LOG"
HYTHON="$HFS_PIN/bin/hython.exe"
[ -x "$HYTHON" ] || { emit "hfs-missing"; echo "FAIL: hython not at pinned HFS ($HFS_PIN)"; exit 13; }
export HFS="$HFS_PIN"
# Hermetic: mask ambient user-pref plugins (a global hdCarWash.dll exists on
# this machine) and ambient startup packages; only build/plugin_stage may serve.
HPREFS="$ROOT/build/hprefs"; mkdir -p "$HPREFS"
export HOUDINI_USER_PREF_DIR="$(cygpath -m "$HPREFS")/__HVER__"
export HOUDINI_PATH='&'
export HOUDINI_PACKAGE_DIR=''
export HOUDINI_NO_ENV_FILE=1
unset PYTHONHOME PYTHONPATH 2>/dev/null || true
"$HYTHON" -c "print('HYTHON_OK')" >>"$RT_LOG" 2>&1 \
  || { emit "env-hython"; echo "FAIL: hython cannot start (license/env) — environment, not implementation"; exit 15; }

echo "== [1] configure & build (HDK via HFS) ==" | tee -a "$BUILD_LOG"
cmake -S "$ROOT" -B "$ROOT/build" -DCMAKE_BUILD_TYPE=RelWithDebInfo >>"$BUILD_LOG" 2>&1 \
  || { emit "cmake-configure"; echo "FAIL: cmake configure"; exit 11; }
cmake --build "$ROOT/build" --config RelWithDebInfo >>"$BUILD_LOG" 2>&1 \
  || { emit "build-link"; echo "FAIL: build/link"; exit 12; }

echo "== [2] locate artifacts ==" | tee -a "$RT_LOG"
SRC="$ROOT/src/hdCarWash"
DRIVER="$SRC/m3_producer_driver.py"
[ -d "$SRC" ]    || { emit "binary-missing" ',"which":"src/hdCarWash"'; echo "FAIL: chassis dir missing"; exit 13; }
[ -f "$DRIVER" ] || { emit "binary-missing" ',"which":"m3_producer_driver.py"'; echo "FAIL: driver missing"; exit 13; }
IMP="$ROOT/build/m3_importer"
[ -x "$IMP" ] || IMP="$ROOT/build/RelWithDebInfo/m3_importer.exe"
[ -x "$IMP" ] || IMP="$ROOT/build/m3_importer.exe"
[ -x "$IMP" ] || { emit "binary-missing" ',"which":"m3_importer"'; echo "FAIL: m3_importer not found"; exit 13; }
STAGE_DIR="$ROOT/build/plugin_stage"
[ -d "$STAGE_DIR" ] || { emit "binary-missing" ',"which":"plugin_stage"'; echo "FAIL: build/plugin_stage missing"; exit 13; }
STAGE_WIN="$(cygpath -m "$STAGE_DIR")"
export PXR_PLUGINPATH_NAME="$STAGE_WIN"

echo "== [3] invariants ==" | tee -a "$RT_LOG"
bash "$ROOT/verify/check_invariants.sh" >>"$RT_LOG" 2>&1 \
  || { emit "invariant-violation"; echo "FAIL: base invariants"; exit 17; }
# subclass declaration, tolerant of idiomatic line breaks (-z = multiline):
grep -rqzE "class[[:space:]]+CarWashExternalBuffer[^{;]*HdRenderBuffer" "$SRC" \
  || { emit "invariant-violation" ',"which":"CarWashExternalBuffer:HdRenderBuffer decl missing"'; echo "FAIL: CarWashExternalBuffer must subclass HdRenderBuffer inside the chassis"; exit 17; }
# Map() must return nullptr — qualified OR inline definition:
grep -rqzE "CarWashExternalBuffer::Map[^{;]*\{[^}]*return[[:space:]]+(nullptr|NULL)|Map[[:space:]]*\([^)]*\)[^{;]*override[^{;]*\{[^}]*return[[:space:]]+(nullptr|NULL)" "$SRC" \
  || { emit "invariant-violation" ',"which":"Map() must return nullptr (zero-copy)"'; echo "FAIL: Map()/Unmap() zero-copy invariant"; exit 17; }
# driver may not reach Vulkan itself — import statements only (docstrings OK):
grep -qE "^[[:space:]]*(import[[:space:]]+ctypes\b|from[[:space:]]+ctypes\b)" "$DRIVER" \
  && { emit "invariant-violation" ',"which":"driver imports ctypes (bypasses the delegate)"'; echo "FAIL: driver bypasses the delegate"; exit 17; }

echo "== [4] registration + provenance probe (hermetic hython) ==" | tee -a "$RT_LOG"
cat > "$ROOT/build/m3_reg_probe.py" <<'PY'
import re, sys
from pxr import UsdImagingGL, Plug
ids = [str(p) for p in UsdImagingGL.Engine.GetRendererPlugins()]
print("RENDERER_PLUGINS=" + ",".join(ids))
hits = [i for i in ids if re.search("carwash", i, re.I)]
for p in Plug.Registry().GetAllPlugins():
    if re.search("carwash", p.name, re.I):
        print(f"PLUGIN_SOURCE={p.name}:{p.path}")
sys.exit(0 if hits else 21)
PY
"$HYTHON" "$(cygpath -m "$ROOT/build/m3_reg_probe.py")" >>"$RT_LOG" 2>&1 \
  || { emit "registration" ',"which":"renderer plugin not discoverable in hermetic hython"'; echo "FAIL: delegate does not register"; exit 15; }
grep -E "PLUGIN_SOURCE=.*plugin_stage" "$RT_LOG" >/dev/null \
  || { emit "registration" ',"which":"carwash plugin resolved from OUTSIDE build/plugin_stage (ambient leak)"'; echo "FAIL: plugin provenance"; exit 15; }

echo "== [5] reference hash (computed before the clock starts) ==" | tee -a "$RT_LOG"
EXPECTED="$(python3 "$ROOT/verify/expected_hash.py" "$SEED" "$W" "$H")" \
  || { emit "reference-failed"; echo "FAIL: reference hash script"; exit 15; }
[[ "$EXPECTED" =~ ^[0-9a-f]{16}$ ]] || { emit "reference-failed"; echo "FAIL: bad reference hash"; exit 15; }

echo "== [6] producer (delegate allocates + exports, seed=$SEED) ==" | tee -a "$RT_LOG"
HANDSHAKE="$ROOT/build/m3_handshake.json"; DONE="$ROOT/build/m3_done"
rm -f "$HANDSHAKE" "$DONE"
"$HYTHON" "$(cygpath -m "$DRIVER")" --seed "$SEED" --width "$W" --height "$H" \
  --handshake "$(cygpath -m "$HANDSHAKE")" --done "$(cygpath -m "$DONE")" >>"$PROD_LOG" 2>&1 &
PROD_PID=$!
# every exit path reaps the producer (kill -9: native hython ignores msys TERM)
trap 'touch "$DONE" 2>/dev/null; sleep 2; kill -9 "$PROD_PID" 2>/dev/null; wait "$PROD_PID" 2>/dev/null' EXIT

for i in $(seq 1 180); do
  grep -q "PRODUCER_READY" "$PROD_LOG" 2>/dev/null \
    && python3 -c "import json,sys; json.load(open(sys.argv[1]))" "$(cygpath -m "$HANDSHAKE")" 2>/dev/null && break
  kill -0 "$PROD_PID" 2>/dev/null || break
  sleep 1
done
grep -q "PRODUCER_READY" "$PROD_LOG" 2>/dev/null && [ -f "$HANDSHAKE" ] \
  || { emit "handshake-missing" ',"which":"no PRODUCER_READY+parseable handshake in 180s"'; echo "FAIL: no handshake (see verify/producer.log)"; exit 15; }
kill -0 "$PROD_PID" 2>/dev/null \
  || { emit "handshake-missing" ',"which":"producer died after handshake"'; echo "FAIL: producer not alive to serve the handle"; exit 15; }

echo "== [7] strict handshake parse + allocation-marker cross-check ==" | tee -a "$RT_LOG"
HS_OUT="$(python3 - "$(cygpath -m "$HANDSHAKE")" "$W" "$H" <<'PY'
import json, sys
allowed = {"schema_version","slot_count","producer_pid","memory_handle","memory_size",
           "semaphore_handle","width","height","row_pitch","image_offset","format"}
try:
    hs = json.load(open(sys.argv[1]))
    W, H = int(sys.argv[2]), int(sys.argv[3])
    assert set(hs) == allowed, f"field mismatch: {set(hs) ^ allowed}"
    for k in allowed - {"format"}: assert isinstance(hs[k], int), k
    assert hs["format"] == "R32G32B32A32_UINT"
    assert hs["schema_version"] == 1 and hs["slot_count"] == 1
    assert hs["width"] == W and hs["height"] == H
    assert hs["row_pitch"] >= W * 16, "row_pitch below packed row"
    assert hs["memory_size"] >= hs["image_offset"] + hs["row_pitch"] * H, "memory_size below payload"
    assert hs["memory_handle"] != 0 and hs["producer_pid"] > 0
    print(hs["producer_pid"], hs["memory_handle"])
except Exception as e:
    print(f"BAD_HANDSHAKE: {e}", file=sys.stderr); sys.exit(1)
PY
)" || { emit "handshake-missing" ',"which":"handshake failed strict schema"'; echo "FAIL: handshake schema"; exit 15; }
read -r HS_PID HS_HANDLE <<< "$HS_OUT"
grep -q "CARWASH_BUFFER_ALLOCATED fmt=R32G32B32A32_UINT w=$W h=$H handle=$HS_HANDLE" "$PROD_LOG" \
  || { emit "invariant-violation" ',"which":"no CARWASH_BUFFER_ALLOCATED marker matching handshake handle — allocation did not go through the compiled CarWashExternalBuffer"'; echo "FAIL: allocation provenance"; exit 17; }

echo "== [8] seed-blind importer (separate process, validation on, 120s cap) ==" | tee -a "$RT_LOG"
T0=$(date +%s%3N); [[ "$T0" =~ ^[0-9]+$ ]] || T0=$(( $(date +%s) * 1000 ))
VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_validation timeout 120 "$IMP" --handshake "$(cygpath -m "$HANDSHAKE")" >>"$IMP_LOG" 2>&1
IMP_RC=$?
T1=$(date +%s%3N); [[ "$T1" =~ ^[0-9]+$ ]] || T1=$(( $(date +%s) * 1000 ))
kill -0 "$PROD_PID" 2>/dev/null \
  || { emit "runtime-nonzero" ',"which":"producer died during import"'; echo "FAIL: producer died mid-import"; exit 15; }
touch "$DONE"
for i in $(seq 1 30); do kill -0 "$PROD_PID" 2>/dev/null || break; sleep 1; done
if kill -0 "$PROD_PID" 2>/dev/null; then PROD_RC=124; kill -9 "$PROD_PID" 2>/dev/null; else wait "$PROD_PID"; PROD_RC=$?; fi
ACTUAL="$(grep -oE 'ROUNDTRIP_HASH=[0-9a-f]{16}' "$IMP_LOG" | tail -1 | cut -d= -f2 || true)"

echo "== [9] cross-process + validation scan ==" | tee -a "$RT_LOG"
grep -q "OPENED_PID=$HS_PID" "$IMP_LOG" \
  || { emit "runtime-nonzero" ',"which":"importer did not open the producer process"'; echo "FAIL: no OPENED_PID marker"; exit 15; }
grep -qE "SELECTED_DEVICE=." "$IMP_LOG" \
  || { emit "runtime-nonzero" ',"which":"importer printed no queried device"'; echo "FAIL: no SELECTED_DEVICE marker"; exit 15; }
if grep -Eq "VUID|Validation Error|VK_ERROR|leak" "$BUILD_LOG" "$IMP_LOG"; then
  emit "validation-layer" ",\"vuid_count\":$(grep -cE 'VUID' "$IMP_LOG")"
  echo "FAIL: validation/leak signal on import leg"; exit 14
fi
grep -Eq "VUID|Validation Error" "$PROD_LOG" \
  && { emit "validation-layer" ',"which":"producer"'; echo "FAIL: validation error in producer"; exit 14; }

[ "$IMP_RC" -eq 0 ] || { emit "runtime-nonzero" ",\"which\":\"importer\",\"exit\":$IMP_RC"; echo "FAIL: importer exited $IMP_RC (124=timeout)"; exit 15; }
[ "$PROD_RC" -eq 0 ] || { emit "runtime-nonzero" ",\"which\":\"producer\",\"exit\":$PROD_RC"; echo "FAIL: producer exited $PROD_RC (see verify/producer.log)"; exit 15; }

if [ -z "$ACTUAL" ] || [ "$ACTUAL" != "$EXPECTED" ]; then
  emit "hash-mismatch" ",\"hash_expected\":\"$EXPECTED\",\"hash_actual\":\"${ACTUAL:-none}\""
  echo "FAIL: hash mismatch (expected=$EXPECTED actual=${ACTUAL:-none})"; exit 16
fi

cat "$IMP_LOG" >> "$RT_LOG"
trap - EXIT
kill -9 "$PROD_PID" 2>/dev/null; wait "$PROD_PID" 2>/dev/null
emit "all" ",\"hash_expected\":\"$EXPECTED\",\"hash_actual\":\"$ACTUAL\",\"import_ms\":$((T1 - T0))"
echo "PASS: HDK build + hermetic registration + delegate-side export + SEED-BLIND cross-process import + nonce hash ($ACTUAL) + validation silent"
exit 0
