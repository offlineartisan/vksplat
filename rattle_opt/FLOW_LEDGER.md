# Flow Ledger: `harry7557558/vksplat` (`vksplat/src/knn.h`, `vksplat/src/knn.cpp`)

## Step 1: Repo Policy, Target Sheet, Oracle & Shipped Baseline

- **Upstream commit:** `b3ad2b0` (`upstream/main`)
- **Effective license:** `Apache-2.0` (root `LICENSE`, no file-level override in `knn.h`, `knn.cpp`, `gs_trainer.cpp`). Permissive; portable `rattle-opt` branch may be published.
- **AI policy:** None found (no `CONTRIBUTING.md`, `AGENTS.md`, `CLAUDE.md`, or `.github/` templates).
- **Issue-first / CLA / DCO:** None required.
- **Open PRs:** `#1` (`vksplat/src/gs_trainer.cpp`), `#2` (`vksplat/src/gs_pipeline.cpp`) — zero overlap with `knn.h` / `knn.cpp`.
- **Host:** AMD Ryzen 9 7900X3D (x86-64 Linux, AVX2/FMA/AVX-512), GCC 16.2.1, Clang 23.1.5.
- **Frozen Golden Oracle (`oracle_upstream_gcc.bin`):**
  - SHA-256: `7e1b1e4c19a682b0c2fb85bfc9d9d559d6bb4ce7cf1d63857230c2d0fe9db409`
  - Coverage: `130,101` distance checks across boundary sizes `N ∈ {0..100}`, duplicates, `6×6×6` grid, planar, collinear, extreme magnitudes, `N=1500` brute-force verified 3DGS cloud, plus `10,000` `gs_trainer.cpp:514-524` `dist_avg` values.
  - Cross-compiler parity (unmodified upstream Clang 23.1.5 vs GCC 16.2.1): `0 / 130,101` suite diffs, `0 / 10,000` `dist_avg_10k` diffs.
- **Baseline `.o` code size (`g++ -std=c++17 -O3`):** `text=68485, data=8, bss=0, dec=68493`.
- **Baseline stack usage (`-fstack-usage`):** `kneighbors=464 B`, `radius_neighbors=400 B`, `search_tree=240 B/frame`, `build_tree=224 B/frame`, `~KDNode=32 B/frame`.

## Step 2 & 3: Portable Rattle Proofs (`//base`, `//opt`, `//:vksplat_bridge`)

- **Crates proved (`#![targets("x86_64-linux")]`, `#![total]`, `proved = True`, 0 axioms, 0 `unsafe`):**
  - `//base:vksplat_base` (`vksplat_base_test` PASSED): `dist2_3d_f32_scalar`, `dist3_f32_scalar`, `dist3_batch_base`, `min_dist_base`.
  - `//opt:vksplat_opt` (`vksplat_opt_test` PASSED):
    - `dist2_3d_f32x8`, `dist2_3d_batch_opt`: AVX2 8-lane 3D squared Euclidean distance, 0-ULP bit-exact to scalar `dist2_3d_spec` (matching `glm::dot(q - p, q - p)`).
    - `min_dist_opt`: deferred-`sqrt` AVX2 min-distance scan calling `sqrt32_total` once at exit; `SqrtMono32.min_sqrt32_val_eq_sqrt32_min_val` (reusing `Rattle.dsp_core.specs.Lemmas.SqrtMono.sqrt_val_mono binary32`) proves exact rational value equivalence to `min_dist_base` for all valid non-negative binary32 squared distances.
    - `KdPrune.kd_prune_sound_{x,y,z}_32`, `KdPrune.kd_prune_no_closer_32`, `KdPrune.kd_box_prune_sound_32`, `KdPrune.kd_prune_sound_{x,y,z}_q`: exact IEEE-754 `binary32` and exact rational `ℚ` soundness of 1D hyperplane and 3D axis-aligned box squared-distance KD-tree pruning (`val ((bx + by) + bz) ≤ val (dist2_3d_spec p q)`).
    - `kd_partition_in_place`, `kd_select_nth_opt`: in-place Lomuto partition and total quickselect over packed `(key << 32) | index` slices with zero heap allocation, proving `Perm`, frame preservation outside `[lo, hi)`, and exact median split invariant (`[lo, target) ≤ key[target] ≤ (target, hi)`).
    - `kd_preorder_split`: flat preorder subtree index disjointness and coverage.
  - `//:vksplat_bridge` + `//:libvksplat_rattle.so`: C ABI exports verified clean.
  - `@rattle_dsp_proofs//dsp_core:dsp_core_test`: PASSED.
- **Duplicate scan (`dup_scan.py --min 2 --extra rattle_opt`):** 0 duplicates of `dsp_core`.
- **Codegen audit (`objdump -d rattle_opt/build/libvksplat_rattle.so`):**
  - `dist2_3d_batch_opt`: 256-bit AVX2 `ymm` loop (`vsubps`/`vmulps`/`vaddps`/`vmovups`), 0 `sqrt`, 0 `ud2`.
  - `min_dist_opt`: vector `vsubps`/`vmulps`/`vaddps` inner loop, 1 `vsqrtss` at exit, 0 `ud2`.
  - `kd_partition_in_place` / `kd_select_nth_opt`: 1 cold unreachable `ud2` inside `slice::swap`'s bounds-abort branch (discharged by `requires`).
- **Rattle planted-bug checks (all 3 caught and restored):**
  1. `base/src/lib.rt` `dist2_3d_f32_scalar`: `dz2` -> `dy2` — caught by `//base:vksplat_base` proof failure.
  2. `opt/src/lib.rt` `dist2_3d_f32x8`: `sxy + dz2` -> `sxy - dz2` — caught by `//opt:vksplat_opt` proof failure.
  3. `opt/src/lib.rt` `kd_partition_in_place`: `< pivot_key` -> `> pivot_key` — caught by `//opt:vksplat_opt` proof failure.
- **Direct C++ FFI parity & benchmark (`test_rattle_ffi`, `-ffp-contract=off`, `taskset -c 0`, 25 rounds):**
  - Parity: `0 ULP` across all 17 sizes (`N ∈ {1..1024}` + `N = 0`) vs live `glm::distance` and `NearestNeighbors3D`.
  - FFI kernel timing (`N = 100,000`): `min_dist_base = 133.8 us`, `min_dist_opt = 66.0 us` (`2.03x`); `dist3_batch_base = 27.2 us`, `dist2_batch_opt = 25.9 us` (`1.05x`).
- **Cleanroom `dsp_core` candidate (permissive Apache-2.0):**
  - Generalizing `ValidSq` / `min_sqrt_val_eq_sqrt_min_val` in `dsp_core/lemmas/SqrtMono.antt` over `(f : Format)` (so both `binary32` and `binary64` share one sequence-level deferred-`sqrt` theorem), plus format-generic IEEE-754 3D box-distance lower bound `kd_box_prune_sound`.

## Step 4: Native C++17 Backport & Multi-Target Verification

*(To be updated with interleaved quiet CPU-0 benchmarks, sanitizers, `-fstack-usage`, code size, native planted-bug checks, and ARM64 QEMU results.)*
