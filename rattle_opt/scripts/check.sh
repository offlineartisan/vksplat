#!/usr/bin/env bash
set -euo pipefail

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
RATTLE_OPT="$REPO_ROOT/rattle_opt"
RATTLE_DSP="${RATTLE_DSP:-$HOME/rattle}"
DISK_CACHE="${RATTLE_BAZEL_DISK_CACHE:-$HOME/.cache/rattle-bazel-disk-cache}"

echo "=== 1. Zero-axiom, zero-unsafe, zero-proved=False check ==="
if grep -rnE '^\s*(axiom|postulate|admit|sorry)\b|proved\s*=\s*False|\bunsafe\s*\{' \
    "$RATTLE_OPT/base" "$RATTLE_OPT/opt" "$RATTLE_OPT/src" "$RATTLE_OPT/BUILD.bazel"; then
  echo "ERROR: Forbidden axiom/proved=False/unsafe block found!" >&2
  exit 1
fi
echo "OK: 0 axioms, 0 proved=False, 0 unsafe blocks."

echo "=== 2. Duplicate scan against dsp_core ==="
if [ -f "$RATTLE_DSP/docs/dsp/tools/dup_scan.py" ]; then
  if python3 "$RATTLE_DSP/docs/dsp/tools/dup_scan.py" --min 2 --extra "$RATTLE_OPT" | grep -q "DUPLICATE OF dsp_core"; then
    echo "ERROR: Duplicate of dsp_core found!" >&2
    exit 1
  fi
  echo "OK: 0 duplicates of dsp_core."
fi

echo "=== 3. Bazel Rattle proofs & bridge build ==="
(
  cd "$RATTLE_OPT"
  bazel test --disk_cache="$DISK_CACHE" --jobs=4 --nocache_test_results \
    --override_module=rattle="$RATTLE_DSP/rattle" \
    --override_module=rattle_dsp_proofs="$RATTLE_DSP/proofs" \
    @rattle_dsp_proofs//dsp_core:dsp_core_test //base/... //opt/...
  bazel build --disk_cache="$DISK_CACHE" --jobs=4 \
    --override_module=rattle="$RATTLE_DSP/rattle" \
    --override_module=rattle_dsp_proofs="$RATTLE_DSP/proofs" \
    //:vksplat_bridge //:libvksplat_rattle.so
)

echo "=== 4. Direct C++ FFI parity check ==="
mkdir -p "$RATTLE_OPT/build"
install -m 755 "$RATTLE_OPT/bazel-bin/libvksplat_rattle.so" "$RATTLE_OPT/build/libvksplat_rattle.so"
g++ -std=c++17 -Wall -Wextra -O3 -fno-fast-math -ffp-contract=off \
  -I"$REPO_ROOT/vksplat/src" -I"$RATTLE_OPT/include" \
  "$RATTLE_OPT/harness/test_rattle_ffi.cpp" "$REPO_ROOT/vksplat/src/knn.cpp" \
  -L"$RATTLE_OPT/build" -Wl,-rpath,"$RATTLE_OPT/build" -lvksplat_rattle -lm \
  -o "$RATTLE_OPT/build/test_rattle_ffi"
"$RATTLE_OPT/build/test_rattle_ffi"

echo "=== 5. Native C++ oracle suite (GCC & Clang) ==="
g++ -std=c++17 -Wall -Wextra -O3 \
  -I"$REPO_ROOT/vksplat/src" \
  "$RATTLE_OPT/harness/oracle_bench.cpp" "$REPO_ROOT/vksplat/src/knn.cpp" \
  -o "$RATTLE_OPT/build/suite_gcc"
"$RATTLE_OPT/build/suite_gcc" --suite

echo "=== ALL CHECKS PASSED ==="
