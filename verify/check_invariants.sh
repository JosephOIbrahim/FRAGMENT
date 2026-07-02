#!/usr/bin/env bash
# verify/check_invariants.sh — deterministic craft rules. Grep-enforceable
# invariants live here; judgment-requiring craft stays in agents/generator.md.
set -uo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
FAIL=0
scan() { # pattern, message
  local hits
  hits=$(grep -rn --include='*.cpp' --include='*.h' --include='*.hpp' -E "$1" "$ROOT/src" "$ROOT/include" 2>/dev/null || true)
  if [ -n "$hits" ]; then
    echo "INVARIANT VIOLATION: $2"
    echo "$hits"
    FAIL=1
  fi
}
# The Copernicus consumer must NOT use the deprecated COP2 API (Houdini 21).
scan '\bCOP2_' "deprecated COP2_ API used — the consumer must be a Copernicus HDK node"
exit $FAIL
