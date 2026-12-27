# Flow Ledger: `harry7557558/vksplat` (`vksplat/src/knn.h`, `vksplat/src/knn.cpp`)

## Step 1: Repo Policy, Target Sheet, Oracle & Shipped Baseline

- **Upstream commit:** `b3ad2b0` (`upstream/main`)
- **Effective license:** `Apache-2.0` (root `LICENSE`, no file-level override in `knn.h`, `knn.cpp`, `gs_trainer.cpp`). Permissive; portable `rattle-opt` branch may be published.
- **AI policy:** None found (no `CONTRIBUTING.md`, `AGENTS.md`, `CLAUDE.md`, or `.github/` templates).
- **Issue-first / CLA / DCO:** None required.
- **Open PRs:** `#1` (`vksplat/src/gs_trainer.cpp`), `#2` (`vksplat/src/gs_pipeline.cpp`) — zero overlap with `knn.h` / `knn.cpp`.
- **Host:** AMD Ryzen 9 7900X3D (x86-64 Linux, AVX2/FMA/AVX-512), GCC 16.2.1, Clang 23.1.5.
- **Shipped build flags (`vksplat/CMakeLists.txt`):** `-std=c++17 -Wall -Wextra -O3` (Vulkan/pybind11 absent on host; `vksplat/src/knn.cpp` compiled standalone with system GLM).
- **Frozen Golden Oracle (`oracle_upstream_gcc.bin`):**
  - SHA-256: `7e1b1e4c19a682b0c2fb85bfc9d9d559d6bb4ce7cf1d63857230c2d0fe9db409`
  - Coverage: `130,101` distance checks across boundary sizes `N ∈ {0..100}`, duplicates, `6×6×6` grid, planar, collinear, extreme magnitudes, `N=1500` brute-force verified 3DGS cloud, plus `10,000` `gs_trainer.cpp:514-524` `dist_avg` values.
  - Cross-compiler parity (unmodified upstream Clang 23.1.5 vs GCC 16.2.1): `0 / 130,101` suite diffs, `0 / 10,000` `dist_avg_10k` diffs.
- **Baseline `.o` code size (`g++ -std=c++17 -O3`):** `text=68485, data=8, bss=0, dec=68493` (minimal linked binary: `text=84077`).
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

- **Topic branch:** `perf/kdtree-flat-sqdist` (`feea96e`, off `upstream/main` `b3ad2b0`), touching only `vksplat/src/knn.h` and `vksplat/src/knn.cpp` (`+520/-175`).
- **Strict warning + parity matrix (all `0 / 130,101` suite diffs and `0 / 10,000` `dist_avg_10k` diffs vs golden upstream oracle, 0 warnings):**
  - GCC 16.2.1 `-std=c++17 -Wall -Wextra -Wshadow -Werror -O3`
  - Clang 23.1.5 `-std=c++17 -Wall -Wextra -Wshadow -Werror -O3`
  - GCC 16.2.1 `-std=c++17 -Wall -Wextra -Wshadow -Werror -O3 -fno-fast-math -ffp-contract=off`
  - Clang 23.1.5 `-std=c++17 -Wall -Wextra -Wshadow -Werror -O3 -march=native` (vs `oracle_clang_native.bin`)
  - Direct FFI parity (`test_rattle_ffi` + `libvksplat_rattle.so`): `0 ULP` across all 17 sizes.
- **Sanitizers (ASan + UBSan, `-O2 -g -fsanitize=address,undefined -fno-omit-frame-pointer`):**
  - GCC 16.2.1 + Clang 23.1.5 on `oracle_bench` (`130,101` checks + `10,000` `dist_avg`) and `edge_test` (`k <= 0`, `return_distance=false`, `radius = NaN/-1/0/+inf/3.8e-23`, 2,500-point geometric skewed cloud exercising `depth >= 32` median fallback, `1e38` extreme coordinates): **0 errors, 0 leaks, 0 diffs.**
- **Cross-architecture ARM64 QEMU (`zig c++ -target aarch64-linux-musl -std=c++17 -O3` under `qemu-aarch64-static`, emulated — correctness only, no ARM speed claims):**
  - Default FP vs `oracle_arm64_def.bin`: `0 / 130,101` suite diffs, `0 / 10,000` `dist_avg_10k` diffs.
  - `-ffp-contract=off` vs `oracle_arm64_nofma.bin` AND vs x86-64 `oracle_upstream_gcc.bin`: `0 / 130,101` suite diffs, `0 / 10,000` `dist_avg_10k` diffs.
  - `edge_test`: PASS.
- **Native planted-bug checks (all 6 caught by `oracle_bench`/`edge_test` and restored identically):**
  1. `box_overprune` (corrupt `far_box_d2`) — CAUGHT (`oracle_bench`).
  2. `leaf_skip_invert` (`min_leaf < worst_dist2` -> `>`) — CAUGHT (`oracle_bench` + `edge_test`).
  3. `heap_sift_dir` (`h[right].distance > h[left].distance` -> `<`) — CAUGHT (`oracle_bench` + `edge_test`).
  4. `radius_sq_underflow` (`nextafter` bound -> `0.5 * r^2`) — CAUGHT (`oracle_bench` + `edge_test`).
  5. `radius_boundary_strict` (`dist <= radius` -> `<`) — CAUGHT (`oracle_bench` + `edge_test`).
  6. `split_val_corrupt` (`points[mid]` -> `points[begin]`) — CAUGHT (`oracle_bench`).
- **Code size & stack usage (`g++ -std=c++17 -O3`):**
  - `knn.o` `.text`: `68,485 B -> 30,065 B` (`-56.1%`).
  - Minimal linked binary `.text`: `84,077 B -> 34,964 B` (`-58.4%`).
  - Stack frames (`-fstack-usage`): `search_tree` `2,672 B` static (iterative; replaces `240 B/frame` recursive), `radius_search_tree` `2,704 B` static (iterative), `kneighbors` `400 B` (was `464 B`), `radius_neighbors` `384 B` (was `400 B`), `build_tree` `192 B/frame` (was `224 B/frame`), `fit` `144 B`.
  - New undefined runtime symbols: `memset`, `nextafterf`, `sqrtf` (standard C/libm).
- **Interleaved pinned CPU-0 benchmarks (`taskset -c 0`, 21 rounds after 3 warmup rounds, `CLOCK_THREAD_CPUTIME_ID`, AMD Ryzen 9 7900X3D, x86-64 Linux, `-std=c++17 -Wall -Wextra -O3`):**
  - **GCC 16.2.1:**
    - `tiny_64` (N=64, k=4): `fit 0.004 -> 0.001 ms (3.38x)`, `knn 0.026 -> 0.011 ms (2.44x)`, `total 0.030 -> 0.012 ms (2.53x)`
    - `all_dup_5k` (N=5k, k=4): `fit 0.725 -> 0.168 ms (4.30x)`, `knn 1.895 -> 0.742 ms (2.56x)`, `total 2.612 -> 0.908 ms (2.88x)`
    - `3dgs_10k` (N=10k, k=4): `fit 3.421 -> 0.459 ms (7.46x)`, `knn 12.958 -> 5.320 ms (2.44x)`, `total 16.409 -> 5.779 ms (2.84x)`
    - `3dgs_50k` (N=50k, k=4): `fit 23.489 -> 2.782 ms (8.44x)`, `knn 78.828 -> 30.913 ms (2.55x)`, `total 102.630 -> 33.589 ms (3.06x)`
    - `3dgs_100k` (N=100k, k=4): `fit 49.543 -> 5.765 ms (8.59x)`, `knn 157.243 -> 61.221 ms (2.57x)`, `total 206.642 -> 66.952 ms (3.09x)`
    - `3dgs_200k` (N=200k, k=4): `fit 112.480 -> 12.630 ms (8.91x)`, `knn 357.834 -> 132.934 ms (2.69x)`, `total 469.700 -> 145.976 ms (3.22x)`
    - `planar_50k` (N=50k, k=4): `fit 17.690 -> 2.474 ms (7.15x)`, `knn 202.592 -> 18.363 ms (11.03x)`, `total 220.606 -> 20.829 ms (10.59x)`
    - `3dgs_50k_rad` (N=50k, 2k queries, r=0.25): `20.665 -> 14.379 ms (1.44x)`
  - **Clang 23.1.5:**
    - `tiny_64` (N=64, k=4): `fit 0.004 -> 0.001 ms (3.66x)`, `knn 0.022 -> 0.008 ms (2.69x)`, `total 0.026 -> 0.009 ms (2.81x)`
    - `all_dup_5k` (N=5k, k=4): `fit 0.390 -> 0.099 ms (3.92x)`, `knn 1.125 -> 0.412 ms (2.73x)`, `total 1.522 -> 0.512 ms (2.97x)`
    - `3dgs_10k` (N=10k, k=4): `fit 3.458 -> 0.425 ms (8.14x)`, `knn 12.635 -> 4.938 ms (2.56x)`, `total 16.111 -> 5.355 ms (3.01x)`
    - `3dgs_50k` (N=50k, k=4): `fit 24.803 -> 2.944 ms (8.43x)`, `knn 83.167 -> 29.412 ms (2.83x)`, `total 107.970 -> 32.070 ms (3.37x)`
    - `3dgs_100k` (N=100k, k=4): `fit 50.396 -> 5.432 ms (9.28x)`, `knn 155.623 -> 57.249 ms (2.72x)`, `total 206.043 -> 62.624 ms (3.29x)`
    - `3dgs_200k` (N=200k, k=4): `fit 114.590 -> 12.183 ms (9.41x)`, `knn 415.098 -> 125.839 ms (3.30x)`, `total 532.764 -> 137.901 ms (3.86x)`
    - `planar_50k` (N=50k, k=4): `fit 18.069 -> 2.428 ms (7.44x)`, `knn 217.971 -> 17.055 ms (12.78x)`, `total 236.484 -> 19.520 ms (12.12x)`
    - `3dgs_50k_rad` (N=50k, 2k queries, r=0.25): `18.190 -> 12.081 ms (1.51x)`
