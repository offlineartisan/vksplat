# Target Sheet: `harry7557558/vksplat` (`vksplat/src/knn.h`, `vksplat/src/knn.cpp`)

## 1. Repository & Upstream Policy

- **Upstream URL:** `https://github.com/harry7557558/vksplat`
- **Default / PR base branch:** `main` (verified at `b3ad2b0`)
- **Root license:** `Apache-2.0` (`LICENSE`)
- **Target file licenses:** `vksplat/src/knn.h`, `vksplat/src/knn.cpp`, and caller `vksplat/src/gs_trainer.cpp` carry no separate file-level license headers and fall under the root `Apache-2.0` license.
- **Copyleft boundary:** Fully permissive (`Apache-2.0`). Portable `rattle-opt` branch MAY be published on our fork (`--push-rattle-opt` after `sanitize_rattle_opt.py`).
- **AI policy:** None present (no `CONTRIBUTING.md`, `AGENTS.md`, `CLAUDE.md`, or `.github/` templates).
- **CLA / DCO:** None required.
- **Build systems & compiler warning gates:**
  - `vksplat/CMakeLists.txt`: C++17 (`CMAKE_CXX_STANDARD 17`), Linux/macOS `-Wall -Wextra`, Release `-O3`, Debug `-g`, `CXX_VISIBILITY_PRESET "hidden"`, `INTERPROCEDURAL_OPTIMIZATION TRUE`; MSVC `/W4`, Release `/O2`. Links `Vulkan::Vulkan`, `glm::glm`, `pybind11`.
  - `vksplat/setup.py`: C++17 (`cxx_std=17`), Linux/macOS `-Wall -Wextra -O3 -fvisibility=hidden`, MSVC `/O2 /std:c++17`.
- **Coding conventions (read from `vksplat/src/knn.h`, `vksplat/src/knn.cpp`, `vksplat/src/colmap_reader.h`):**
  - 4-space indentation, K&R braces, `#pragma once`, `snake_case` methods/locals, `CamelCase` structs/classes, `glm::vec3` coordinates, `size_t` dataset indices, `int` neighbor counts (`n_neighbors`), `std::runtime_error` on unfitted queries.
- **Work in flight (open PRs on `harry7557558/vksplat`):**
  - `#1` (`Fix SSIM backward pass reading uninitialized push constants`) — touches `vksplat/src/gs_trainer.cpp` only (no overlap with `knn.h`/`knn.cpp`).
  - `#2` (`Select the first compute queue family instead of the last`) — touches `vksplat/src/gs_pipeline.cpp` only (no overlap).

## 2. Intended Execution Environments & Build Matrix

| Target / Preset | Hot-Path Backend | Compiler / Arch | Default FP Contraction | Stack Constraints | Verification Method |
|---|---|---|---|---|---|
| Linux x86-64 Release (`CMakeLists.txt` / `setup.py`) | CPU `NearestNeighbors3D` (`vksplat/src/knn.cpp`) | GCC 16.2.1 `-O3 -std=c++17 -Wall -Wextra` & Clang 23.1.5 `-O3 -std=c++17 -Wall -Wextra` | GCC `-ffp-contract=fast`; Clang `-ffp-contract=on` (audit both default and `-ffp-contract=off`) | Default 8 MiB Linux thread stack; eliminate recursive `unique_ptr` destructor & deep recursion | Native run on AMD Ryzen 9 7900X3D (x86-64 Linux) |
| Linux x86-64 ASan/UBSan | CPU `NearestNeighbors3D` | GCC/Clang `-O2 -g -fsanitize=address,undefined` | Same | Same | Native run |
| ARM64 Linux / macOS MoltenVK (`README.md` mentions macOS users) | CPU `NearestNeighbors3D` (portable C++17, zero x86-only code) | `zig c++ -target aarch64-linux-musl -O3 -std=c++17` (default FP contraction + `-ffp-contract=off`) | Clang ARM64 FMA contraction ON by default | 512 KiB–8 MiB thread stack | Emulated correctness run via `qemu-aarch64-static` (no ARM speed claims) |
| Windows MSVC (`CMakeLists.txt` / `setup.py`) | CPU `NearestNeighbors3D` | MSVC `/O2 /std:c++17 /W4` | MSVC `/fp:precise` | 1 MiB default Windows thread stack (iterative search + flat node vector eliminates deep recursion stack risk) | Not tested (standard C++17 only, no POSIX/GCC extensions) |

> **Host build note:** `/usr/include/glm/glm.hpp` is installed; Vulkan SDK headers (`vulkan/vulkan.h`) and Python `pybind11` are not installed on this host, so the full pybind11/Vulkan module is not linked here. `vksplat/src/knn.cpp` is self-contained (depends only on C++17 STL and GLM) and is compiled directly with upstream's exact flags (`-std=c++17 -Wall -Wextra -O3`).

## 3. Configuration Options

| Option | Default | Effect on output | Effect on speed or memory | Upstream tests that build it |
|---|---|---|---|---|
| `CMAKE_BUILD_TYPE` | `Release` (`-O3`) / `Debug` (`-g`) | None (except FP contraction under optimization) | `-O3` inlines GLM & STL helpers | None (no upstream unit test suite exists) |
| `return_distance` param (`kneighbors`, `radius_neighbors`, `*_single`) | `true` | `false` returns empty distance vector(s) | Skips final `sqrt` and distance vector population when `false` | Verified in our harness |
| `n_neighbors` param (`kneighbors`) | `5` (`4` at shipped caller `gs_trainer.cpp:516`) | Number of returned neighbors (`min(k, N)`) | Governs heap size and search pruning radius | Verified across `k ∈ {1, 4, 5, 8, 16, 27, 128}` |

## 4. Shipped-Build Impact Truth Table

| File / Symbol | Shipped Callers | Bypassed on any backend? |
|---|---|---|
| `vksplat/src/knn.cpp` (`NearestNeighbors3D::fit`, `kneighbors`) | `vksplat/src/gs_trainer.cpp:514-516` (`VulkanGSTrainer::load_dataset`: `knn.fit(points); auto [distances, indices] = knn.kneighbors(points, 4);`) — runs once on CPU for every 3DGS training scene initialization (10k–250k+ SfM points) | No — always runs on CPU regardless of Vulkan GPU vendor (NVIDIA, AMD, Intel, MoltenVK) |
| `vksplat/src/knn.cpp` (`radius_neighbors`, `kneighbors_single`, `radius_neighbors_single`) | Public `NearestNeighbors3D` API | No |

## 5. Numerical & Cross-Backend API Contract

- **Regime:** `Regime B` (0-ULP IEEE-754 distance equality at `-ffp-contract=off` and default x86-64 GCC/Clang flags without `-mfma`) + `Regime C` (exact algebraic monotonicity of `sqrt` and hyperplane lower bound over IEEE-754 `binary32` and `ℚ`).
- **Two references:**
  1. **Previous implementation (compatibility):** Unmodified `upstream/main` `NearestNeighbors3D` (`glm::distance(node->point, query_point) = sqrt((dx*dx + dy*dy) + dz*dz)`).
  2. **Independent reference (accuracy):** Brute-force `double`-precision Euclidean distance (`sqrt(dx*dx + dy*dy + dz*dz)` in `binary64`) + brute-force `float` `glm::distance` over all `N` points.
- **Tie-breaking contract:** When multiple points share an identical distance, the sorted sequence of returned `float` distances is uniquely determined (`0 ULP` identical to brute-force `glm::distance` and upstream); returned indices among equidistant points may differ when `std::nth_element` picks a different equal-coordinate pivot, while every returned index is distinct, in-bounds, and achieves the exact returned distance.
- **Edge cases:** `N = 0` (empty point cloud), `N < k`, duplicate points, collinear/coplanar clouds, `radius < 0`, `radius == 0`, `radius = +inf`, subnormal coordinates (`1e-22`), extreme coordinates (`1e20` overflowing `dx*dx` to `+inf`), unfitted calls throwing `std::runtime_error`.

## 6. Stack Frame Budget

- Baseline `g++ -std=c++17 -O3 -fstack-usage -c vksplat/src/knn.cpp`:
  - `kneighbors`: `464 B` (dynamic, bounded)
  - `radius_neighbors`: `400 B` (static)
  - `search_tree`: `240 B` per recursion frame (`~4.3 KB` at depth 18 for 200k points; unbounded on degenerate trees)
  - `build_tree`: `224 B` per recursion frame (`~4.0 KB` at depth 18)
  - `~KDNode` (`unique_ptr` recursive destruction): `32 B` per recursion frame
- Budget: keep every function stack frame `< 4 KB` (well under the `8 KB` warn / `32 KB` hard fail threshold) and bound traversal stack depth cleanly.

## 7. Role of Rattle on Each Target

- **x86-64 Linux (`rattle_opt/` on branch `rattle-opt` only):** Proved (`#![targets("x86_64-linux")]`, `#![total]`, `proved = True`, 0 axioms, 0 `unsafe`) Rattle kernels modeling:
  1. In-place KD-tree partitioning and `select_nth` (permutation preservation, frame preservation, exact median split invariant `[lo, mid) ≤ pivot ≤ (mid, hi)`),
  2. Flat preorder KD-tree subtree index disjointness & coverage,
  3. Scalar & AVX2 `f32x8` 3D squared-distance kernels (`dist2_3d_f32_scalar`, `dist2_3d_f32x8`, `dist2_3d_batch_opt`, `min_dist_base`, `min_dist_opt`),
  4. Binary32 IEEE-754 `sqrt` monotonicity (reusing `dsp_core::SqrtMono.sqrt_val_mono binary32`) and exact IEEE-754 `binary32` + `ℚ` KD-tree hyperplane pruning soundness (`val(diff * diff) ≤ val(dist2(p, q))`).
- **All shipped targets (Linux, macOS, Windows, ARM64):** Clean, idiomatic, portable C++17 in `vksplat/src/knn.h` and `vksplat/src/knn.cpp` with zero Rattle dependencies. Proofs cover only the x86-64 Linux Rattle kernels, not the C++ backport.
