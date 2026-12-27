#include "knn.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <limits>
#include <numeric>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

// Deterministic SplitMix64 PRNG (platform/stdlib-independent)
struct SplitMix64 {
    uint64_t s;
    explicit SplitMix64(uint64_t seed) : s(seed) {}
    uint64_t next_u64() {
        uint64_t z = (s += 0x9e3779b97f4a7c15ULL);
        z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
        z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
        return z ^ (z >> 31);
    }
    float next_uniform(float lo, float hi) {
        double u = static_cast<double>(next_u64() >> 11) * (1.0 / 9007199254740992.0);
        return static_cast<float>(lo + (hi - lo) * u);
    }
    float next_normal() {
        double u1 = std::max(1e-12, static_cast<double>(next_u64() >> 11) * (1.0 / 9007199254740992.0));
        double u2 = static_cast<double>(next_u64() >> 11) * (1.0 / 9007199254740992.0);
        return static_cast<float>(std::sqrt(-2.0 * std::log(u1)) * std::cos(6.28318530717958647692 * u2));
    }
};

// Realistic 3DGS / COLMAP SfM-like point cloud:
// 70% multi-cluster foreground (5 dense clusters), 25% spherical shell background, 5% far outliers.
std::vector<glm::vec3> make_3dgs_cloud(size_t n, uint64_t seed) {
    SplitMix64 rng(seed);
    std::vector<glm::vec3> pts;
    pts.reserve(n);
    const glm::vec3 centers[5] = {
        {0.0f, 0.0f, 0.0f},
        {2.3f, -1.1f, 0.8f},
        {-1.8f, 1.4f, -0.6f},
        {0.5f, 0.9f, 2.1f},
        {-0.7f, -2.0f, -1.5f},
    };
    const float scales[5] = {0.6f, 0.35f, 0.5f, 0.25f, 0.45f};
    for (size_t i = 0; i < n; ++i) {
        uint64_t r = rng.next_u64() % 100;
        if (r < 70) {
            size_t c = i % 5;
            float nx = rng.next_normal();
            float ny = rng.next_normal();
            float nz = rng.next_normal();
            pts.emplace_back(
                centers[c].x + scales[c] * nx,
                centers[c].y + scales[c] * ny,
                centers[c].z + scales[c] * nz);
        } else if (r < 95) {
            float x = rng.next_normal();
            float y = rng.next_normal();
            float z = rng.next_normal();
            float inv = 1.0f / std::max(1e-6f, std::sqrt(x * x + y * y + z * z));
            float rad = rng.next_uniform(6.0f, 14.0f);
            pts.emplace_back(x * inv * rad, y * inv * rad, z * inv * rad);
        } else {
            float ux = rng.next_uniform(-50.0f, 50.0f);
            float uy = rng.next_uniform(-50.0f, 50.0f);
            float uz = rng.next_uniform(-50.0f, 50.0f);
            pts.emplace_back(ux, uy, uz);
        }
    }
    return pts;
}

std::vector<glm::vec3> make_planar_cloud(size_t n, uint64_t seed) {
    SplitMix64 rng(seed);
    std::vector<glm::vec3> pts;
    pts.reserve(n);
    for (size_t i = 0; i < n; ++i) {
        float px = rng.next_uniform(-10.0f, 10.0f);
        float py = rng.next_uniform(-10.0f, 10.0f);
        pts.emplace_back(px, py, 0.0f);
    }
    return pts;
}

std::vector<glm::vec3> make_collinear_cloud(size_t n, uint64_t seed) {
    SplitMix64 rng(seed);
    std::vector<glm::vec3> pts;
    pts.reserve(n);
    for (size_t i = 0; i < n; ++i) {
        pts.emplace_back(rng.next_uniform(-10.0f, 10.0f), 0.0f, 0.0f);
    }
    return pts;
}

std::vector<glm::vec3> make_grid_cloud(int side) {
    std::vector<glm::vec3> pts;
    pts.reserve(static_cast<size_t>(side * side * side));
    for (int x = 0; x < side; ++x)
        for (int y = 0; y < side; ++y)
            for (int z = 0; z < side; ++z)
                pts.emplace_back(static_cast<float>(x), static_cast<float>(y), static_cast<float>(z));
    return pts;
}

std::vector<glm::vec3> make_duplicates_cloud(size_t n) {
    return std::vector<glm::vec3>(n, glm::vec3(1.25f, -3.5f, 7.75f));
}

std::vector<glm::vec3> make_extreme_cloud() {
    return {
        {0.0f, 0.0f, 0.0f},
        {-0.0f, 0.0f, -0.0f},
        {1e-18f, 0.0f, 0.0f},
        {0.0f, 1e-18f, 0.0f},
        {1e-22f, 1e-22f, 1e-22f},
        {1e-30f, 0.0f, 0.0f},
        {1.0f, 1.0f, 1.0f},
        {1.0f + 1e-6f, 1.0f, 1.0f},
        {1e18f, 0.0f, 0.0f},
        {-1e18f, 0.0f, 0.0f},
        {1e20f, 0.0f, 0.0f},
        {0.0f, 1e20f, 0.0f},
        {1.4142135f, 0.0f, 0.0f},
        {0.0f, 1.4142135f, 0.0f},
        {1.0f, 1.0f, 0.0f},
    };
}

// Exact double-precision brute-force independent reference
std::vector<double> brute_knn_double(const std::vector<glm::vec3>& data, const glm::vec3& q, int k) {
    std::vector<double> ds;
    ds.reserve(data.size());
    for (const auto& p : data) {
        double dx = static_cast<double>(q.x) - static_cast<double>(p.x);
        double dy = static_cast<double>(q.y) - static_cast<double>(p.y);
        double dz = static_cast<double>(q.z) - static_cast<double>(p.z);
        ds.push_back(std::sqrt(dx * dx + dy * dy + dz * dz));
    }
    std::sort(ds.begin(), ds.end());
    size_t keep = std::min(ds.size(), static_cast<size_t>(std::max(0, k)));
    ds.resize(keep);
    return ds;
}

// Exact float brute-force matching glm::distance(p, q)
std::vector<float> brute_knn_float(const std::vector<glm::vec3>& data, const glm::vec3& q, int k) {
    std::vector<float> ds;
    ds.reserve(data.size());
    for (const auto& p : data) {
        ds.push_back(glm::distance(p, q));
    }
    std::sort(ds.begin(), ds.end());
    size_t keep = std::min(ds.size(), static_cast<size_t>(std::max(0, k)));
    ds.resize(keep);
    return ds;
}

std::vector<float> brute_radius_float(const std::vector<glm::vec3>& data, const glm::vec3& q, float r) {
    std::vector<float> ds;
    for (const auto& p : data) {
        float d = glm::distance(p, q);
        if (d <= r) ds.push_back(d);
    }
    std::sort(ds.begin(), ds.end());
    return ds;
}

// Simple FNV-1a 64-bit hash for quick sanity (we also dump full binary for SHA-256)
uint64_t hash_floats(const std::vector<float>& v) {
    uint64_t h = 14695981039346656037ULL;
    for (float f : v) {
        uint32_t bits = 0;
        std::memcpy(&bits, &f, sizeof(bits));
        // Normalize -0.0 to +0.0 for canonical value check (record raw bits separately in dump)
        h ^= bits;
        h *= 1099511628211ULL;
    }
    return h;
}

struct OracleRecord {
    std::vector<float> all_distances;
    std::vector<float> dist_avg_10k;
    uint64_t check_count = 0;
    double max_abs_err_vs_double = 0.0;
    double max_rel_err_vs_double = 0.0;
};

// Verify one dataset's kNN and radius results against brute-force float and exact double reference
void check_dataset(
    const std::string& name,
    const std::vector<glm::vec3>& data,
    const std::vector<glm::vec3>& queries,
    const std::vector<int>& ks,
    const std::vector<float>& radii,
    bool do_bruteforce,
    OracleRecord& rec
) {
    NearestNeighbors3D knn;
    if (knn.is_fitted_model()) throw std::runtime_error("should not be fitted initially");
    if (knn.n_samples() != 0) throw std::runtime_error("n_samples should be 0 initially");

    knn.fit(data);
    if (!knn.is_fitted_model()) throw std::runtime_error("should be fitted after fit()");
    if (knn.n_samples() != data.size()) throw std::runtime_error("n_samples mismatch");
    if (knn.get_data().size() != data.size()) throw std::runtime_error("get_data size mismatch");

    for (int k : ks) {
        auto [dists, idxs] = knn.kneighbors(queries, k, true);
        auto [dists_no, idxs_no] = knn.kneighbors(queries, k, false);
        if (!dists_no.empty()) throw std::runtime_error("return_distance=false should yield empty dists");
        if (idxs_no.size() != queries.size() || dists.size() != queries.size() || idxs.size() != queries.size())
            throw std::runtime_error("kneighbors outer size mismatch in " + name);

        for (size_t qi = 0; qi < queries.size(); ++qi) {
            size_t expected_k = std::min(data.size(), static_cast<size_t>(std::max(0, k)));
            if (dists[qi].size() != expected_k || idxs[qi].size() != expected_k || idxs_no[qi].size() != expected_k)
                throw std::runtime_error("kneighbors inner size mismatch in " + name);

            // Check returned distances match glm::distance(data[idx], query) AND are sorted ascending
            // AND indices are in-range and distinct
            for (size_t j = 0; j < expected_k; ++j) {
                size_t idx = idxs[qi][j];
                if (idx >= data.size()) throw std::runtime_error("index out of range in " + name);
                float d_actual = glm::distance(data[idx], queries[qi]);
                uint32_t b1, b2;
                std::memcpy(&b1, &dists[qi][j], 4);
                std::memcpy(&b2, &d_actual, 4);
                if (b1 != b2) {
                    fprintf(stderr, "FAIL %s: returned dist %.9g != glm::distance %.9g\n",
                            name.c_str(), dists[qi][j], d_actual);
                    throw std::runtime_error("distance mismatch with indexed point");
                }
                if (j > 0 && dists[qi][j] < dists[qi][j - 1]) {
                    throw std::runtime_error("distances not sorted ascending in " + name);
                }
                for (size_t j2 = 0; j2 < j; ++j2) {
                    if (idxs[qi][j2] == idx) throw std::runtime_error("duplicate neighbor index in " + name);
                }
                rec.all_distances.push_back(dists[qi][j]);
                rec.check_count++;
            }

            if (do_bruteforce) {
                auto bf_f = brute_knn_float(data, queries[qi], k);
                for (size_t j = 0; j < expected_k; ++j) {
                    uint32_t b1, b2;
                    std::memcpy(&b1, &dists[qi][j], 4);
                    std::memcpy(&b2, &bf_f[j], 4);
                    if (b1 != b2) {
                        fprintf(stderr, "FAIL %s qi=%zu j=%zu: kd=%.9g (0x%08x) vs bf_f=%.9g (0x%08x)\n",
                                name.c_str(), qi, j, dists[qi][j], b1, bf_f[j], b2);
                        throw std::runtime_error("kNN float brute-force mismatch");
                    }
                }
                auto bf_d = brute_knn_double(data, queries[qi], k);
                for (size_t j = 0; j < expected_k; ++j) {
                    if (std::isfinite(dists[qi][j]) && std::isfinite(bf_d[j])) {
                        double ae = std::abs(static_cast<double>(dists[qi][j]) - bf_d[j]);
                        double re = (bf_d[j] > 0.0) ? (ae / bf_d[j]) : ae;
                        if (ae > rec.max_abs_err_vs_double) rec.max_abs_err_vs_double = ae;
                        if (re > rec.max_rel_err_vs_double) rec.max_rel_err_vs_double = re;
                    }
                }
            }
        }

        // Also test kneighbors_single on first query if non-empty
        if (!queries.empty()) {
            auto [sd, si] = knn.kneighbors_single(queries[0], k, true);
            if (sd != dists[0] || si != idxs[0])
                throw std::runtime_error("kneighbors_single mismatch in " + name);
            auto [sd0, si0] = knn.kneighbors_single(queries[0], k, false);
            if (!sd0.empty() || si0 != idxs_no[0])
                throw std::runtime_error("kneighbors_single(return_distance=false) mismatch in " + name);
        }
    }

    for (float r : radii) {
        auto [rdists, ridxs] = knn.radius_neighbors(queries, r, true);
        auto [rdists_no, ridxs_no] = knn.radius_neighbors(queries, r, false);
        if (!rdists_no.empty()) throw std::runtime_error("radius return_distance=false non-empty");
        if (rdists.size() != queries.size() || ridxs.size() != queries.size() || ridxs_no.size() != queries.size())
            throw std::runtime_error("radius outer size mismatch in " + name);

        for (size_t qi = 0; qi < queries.size(); ++qi) {
            if (rdists[qi].size() != ridxs[qi].size() || ridxs_no[qi].size() != ridxs[qi].size())
                throw std::runtime_error("radius inner size mismatch in " + name);
            for (size_t j = 0; j < rdists[qi].size(); ++j) {
                size_t idx = ridxs[qi][j];
                if (idx >= data.size()) throw std::runtime_error("radius index out of range");
                float d_actual = glm::distance(data[idx], queries[qi]);
                uint32_t b1, b2;
                std::memcpy(&b1, &rdists[qi][j], 4);
                std::memcpy(&b2, &d_actual, 4);
                if (b1 != b2) throw std::runtime_error("radius dist mismatch with point");
                if (rdists[qi][j] > r) throw std::runtime_error("radius dist > r");
                if (j > 0 && rdists[qi][j] < rdists[qi][j - 1])
                    throw std::runtime_error("radius dists not sorted");
                rec.all_distances.push_back(rdists[qi][j]);
                rec.check_count++;
            }
            if (do_bruteforce) {
                auto bf_r = brute_radius_float(data, queries[qi], r);
                if (rdists[qi].size() != bf_r.size()) {
                    fprintf(stderr, "FAIL radius %s r=%g qi=%zu: kd_len=%zu bf_len=%zu\n",
                            name.c_str(), r, qi, rdists[qi].size(), bf_r.size());
                    throw std::runtime_error("radius count mismatch");
                }
                for (size_t j = 0; j < bf_r.size(); ++j) {
                    uint32_t b1, b2;
                    std::memcpy(&b1, &rdists[qi][j], 4);
                    std::memcpy(&b2, &bf_r[j], 4);
                    if (b1 != b2) throw std::runtime_error("radius distance mismatch vs brute-force");
                }
            }
        }
        if (!queries.empty()) {
            auto [sd, si] = knn.radius_neighbors_single(queries[0], r, true);
            if (sd != rdists[0] || si != ridxs[0])
                throw std::runtime_error("radius_neighbors_single mismatch in " + name);
        }
    }
}

OracleRecord run_full_suite() {
    OracleRecord rec;

    // 1. Unfitted exception checks
    {
        NearestNeighbors3D empty;
        bool threw1 = false, threw2 = false, threw3 = false;
        try { empty.kneighbors({{0, 0, 0}}, 1); } catch (const std::runtime_error&) { threw1 = true; }
        try { empty.radius_neighbors({{0, 0, 0}}, 1.0f); } catch (const std::runtime_error&) { threw2 = true; }
        try { (void)empty.get_data(); } catch (const std::runtime_error&) { threw3 = true; }
        if (!threw1 || !threw2 || !threw3) throw std::runtime_error("unfitted exception check failed");
    }

    // 2. Boundary sizes N = 0, 1, 2, 3, 4, 7, 8, 15, 16, 17, 31, 32, 33, 64, 100
    const size_t sizes[] = {0, 1, 2, 3, 4, 7, 8, 15, 16, 17, 31, 32, 33, 64, 100};
    for (size_t n : sizes) {
        auto data = make_3dgs_cloud(n, 1000 + n);
        auto queries = make_3dgs_cloud(std::min<size_t>(n + 5, 25), 2000 + n);
        if (n > 0) queries.push_back(data[0]);
        if (n > 1) queries.push_back(data[n - 1]);
        check_dataset("size_" + std::to_string(n), data, queries,
                      {1, 4, 5, 16, 128}, {-1.0f, 0.0f, 0.5f, 2.5f, 100.0f}, true, rec);
    }

    // 3. Adversarial clouds
    {
        auto dups = make_duplicates_cloud(128);
        std::vector<glm::vec3> q = {dups[0], {0.0f, 0.0f, 0.0f}, {1.25f, -3.5f, 8.75f}};
        check_dataset("duplicates_128", dups, q, {1, 4, 16}, {-0.1f, 0.0f, 1.0f, 20.0f}, true, rec);
    }
    {
        auto grid = make_grid_cloud(6); // 216 points
        std::vector<glm::vec3> q = {{2.5f, 2.5f, 2.5f}, {0.0f, 0.0f, 0.0f}, {3.0f, 2.0f, 1.0f}, {-1.0f, -1.0f, -1.0f}};
        check_dataset("grid_6x6x6", grid, q, {1, 4, 8, 27}, {0.0f, 1.0f, 1.4142135f, 2.0f}, true, rec);
    }
    {
        auto planar = make_planar_cloud(400, 3001);
        auto q = make_planar_cloud(30, 3002);
        q.push_back({0.0f, 0.0f, 1.0f});
        check_dataset("planar_400", planar, q, {1, 4, 10}, {0.0f, 1.5f, 5.0f}, true, rec);
    }
    {
        auto col = make_collinear_cloud(400, 3003);
        auto q = make_collinear_cloud(30, 3004);
        check_dataset("collinear_400", col, q, {1, 4, 10}, {0.0f, 0.5f, 3.0f}, true, rec);
    }
    {
        auto ext = make_extreme_cloud();
        check_dataset("extreme_15", ext, ext, {1, 4, 8, 15},
                      {-1.0f, 0.0f, 1e-18f, 1.4142135f, 2.0f, 1e18f, 1e20f, std::numeric_limits<float>::infinity()},
                      true, rec);
    }
    {
        // Medium brute-force-verified 3DGS cloud (N=1500)
        auto cloud = make_3dgs_cloud(1500, 4242);
        std::vector<glm::vec3> q(cloud.begin(), cloud.begin() + 120);
        auto extra = make_3dgs_cloud(80, 4243);
        q.insert(q.end(), extra.begin(), extra.end());
        check_dataset("3dgs_1500", cloud, q, {1, 4, 8, 16}, {0.0f, 0.25f, 1.0f, 3.0f}, true, rec);
    }

    // 4. Exact gs_trainer.cpp:514-524 pipeline on 10k 3DGS cloud
    {
        auto points = make_3dgs_cloud(10000, 7557558);
        NearestNeighbors3D knn;
        knn.fit(points);
        auto [distances, indices] = knn.kneighbors(points, 4);
        rec.dist_avg_10k.reserve(points.size());
        for (size_t i = 0; i < points.size(); ++i) {
            const auto& dists = distances[i];
            float sum_dist2 = 0.0f;
            for (float dist : dists) sum_dist2 += dist * dist;
            float mean_dist = std::sqrt(sum_dist2 / float(dists.size() - 1));
            rec.dist_avg_10k.push_back(mean_dist);
        }
        // Spot-check 200 points against brute-force float
        for (size_t i = 0; i < 200; ++i) {
            size_t idx = i * 50;
            auto bf = brute_knn_float(points, points[idx], 4);
            for (size_t j = 0; j < 4; ++j) {
                uint32_t b1, b2;
                std::memcpy(&b1, &distances[idx][j], 4);
                std::memcpy(&b2, &bf[j], 4);
                if (b1 != b2) throw std::runtime_error("10k spot-check mismatch");
            }
        }
    }

    return rec;
}

double median(std::vector<double> v) {
    std::sort(v.begin(), v.end());
    size_t n = v.size();
    return (n % 2 == 1) ? v[n / 2] : 0.5 * (v[n / 2 - 1] + v[n / 2]);
}

void run_benchmarks(int rounds) {
    const size_t bench_sizes[] = {10000, 50000, 100000, 200000};
    printf("BENCH_ROUNDS=%d\n", rounds);
    for (size_t n : bench_sizes) {
        auto points = make_3dgs_cloud(n, 900000 + n);
        // Warmup (3 rounds)
        double sink = 0.0;
        for (int w = 0; w < 3; ++w) {
            NearestNeighbors3D knn;
            knn.fit(points);
            auto [d, idx] = knn.kneighbors(points, 4);
            sink += d[0][1] + static_cast<double>(idx[n - 1][3]);
        }

        std::vector<double> t_fit_ms, t_knn_ms, t_tot_ms;
        t_fit_ms.reserve(rounds);
        t_knn_ms.reserve(rounds);
        t_tot_ms.reserve(rounds);

        for (int r = 0; r < rounds; ++r) {
            auto t0 = std::chrono::steady_clock::now();
            NearestNeighbors3D knn;
            knn.fit(points);
            auto t1 = std::chrono::steady_clock::now();
            auto [d, idx] = knn.kneighbors(points, 4);
            auto t2 = std::chrono::steady_clock::now();
            sink += d[r % n][3] + static_cast<double>(idx[r % n][1]);
            double fit_ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
            double knn_ms = std::chrono::duration<double, std::milli>(t2 - t1).count();
            t_fit_ms.push_back(fit_ms);
            t_knn_ms.push_back(knn_ms);
            t_tot_ms.push_back(fit_ms + knn_ms);
        }

        // Also benchmark radius_neighbors on 2000 queries for N=50k
        double rad_ms = 0.0;
        if (n == 50000) {
            NearestNeighbors3D knn;
            knn.fit(points);
            std::vector<glm::vec3> q(points.begin(), points.begin() + 2000);
            for (int w = 0; w < 3; ++w) {
                auto [rd, ri] = knn.radius_neighbors(q, 0.25f);
                sink += static_cast<double>(rd.size() + ri[0].size());
            }
            std::vector<double> t_rad;
            t_rad.reserve(rounds);
            for (int r = 0; r < rounds; ++r) {
                auto t0 = std::chrono::steady_clock::now();
                auto [rd, ri] = knn.radius_neighbors(q, 0.25f);
                auto t1 = std::chrono::steady_clock::now();
                sink += static_cast<double>(rd[r % 2000].size());
                t_rad.push_back(std::chrono::duration<double, std::milli>(t1 - t0).count());
            }
            rad_ms = median(t_rad);
        }

        printf("N=%-7zu fit_ms=%8.3f  kneighbors4_ms=%8.3f  total_ms=%8.3f",
               n, median(t_fit_ms), median(t_knn_ms), median(t_tot_ms));
        if (n == 50000) printf("  radius2k_ms=%8.3f", rad_ms);
        printf("  (sink=%.3f)\n", sink);
        fflush(stdout);
    }
}

} // namespace

int main(int argc, char** argv) {
    std::string mode = (argc >= 2) ? argv[1] : "--suite";
    if (mode == "--dump" && argc >= 3) {
        auto rec = run_full_suite();
        std::ofstream out(argv[2], std::ios::binary);
        if (!out) { fprintf(stderr, "Cannot open %s\n", argv[2]); return 1; }
        uint64_t n1 = rec.all_distances.size();
        uint64_t n2 = rec.dist_avg_10k.size();
        out.write(reinterpret_cast<const char*>(&n1), sizeof(n1));
        out.write(reinterpret_cast<const char*>(rec.all_distances.data()), static_cast<std::streamsize>(n1 * sizeof(float)));
        out.write(reinterpret_cast<const char*>(&n2), sizeof(n2));
        out.write(reinterpret_cast<const char*>(rec.dist_avg_10k.data()), static_cast<std::streamsize>(n2 * sizeof(float)));
        printf("ORACLE_DUMP OK: checks=%llu suite_floats=%llu dist_avg_10k=%llu "
               "hash_suite=%016llx hash_10k=%016llx max_abs_vs_f64=%.3e max_rel_vs_f64=%.3e\n",
               (unsigned long long)rec.check_count,
               (unsigned long long)n1, (unsigned long long)n2,
               (unsigned long long)hash_floats(rec.all_distances),
               (unsigned long long)hash_floats(rec.dist_avg_10k),
               rec.max_abs_err_vs_double, rec.max_rel_err_vs_double);
        return 0;
    } else if (mode == "--verify" && argc >= 3) {
        auto rec = run_full_suite();
        std::ifstream in(argv[2], std::ios::binary);
        if (!in) { fprintf(stderr, "Cannot open %s\n", argv[2]); return 1; }
        uint64_t n1 = 0, n2 = 0;
        in.read(reinterpret_cast<char*>(&n1), sizeof(n1));
        std::vector<float> ref1(n1);
        in.read(reinterpret_cast<char*>(ref1.data()), static_cast<std::streamsize>(n1 * sizeof(float)));
        in.read(reinterpret_cast<char*>(&n2), sizeof(n2));
        std::vector<float> ref2(n2);
        in.read(reinterpret_cast<char*>(ref2.data()), static_cast<std::streamsize>(n2 * sizeof(float)));
        if (n1 != rec.all_distances.size() || n2 != rec.dist_avg_10k.size()) {
            fprintf(stderr, "FAIL: oracle count mismatch (%llu vs %zu, %llu vs %zu)\n",
                    (unsigned long long)n1, rec.all_distances.size(),
                    (unsigned long long)n2, rec.dist_avg_10k.size());
            return 1;
        }
        size_t diffs1 = 0, diffs2 = 0;
        float max_diff1 = 0.0f, max_diff2 = 0.0f;
        for (size_t i = 0; i < n1; ++i) {
            uint32_t a, b;
            std::memcpy(&a, &ref1[i], 4);
            std::memcpy(&b, &rec.all_distances[i], 4);
            if (a != b) {
                ++diffs1;
                max_diff1 = std::max(max_diff1, std::abs(ref1[i] - rec.all_distances[i]));
            }
        }
        for (size_t i = 0; i < n2; ++i) {
            uint32_t a, b;
            std::memcpy(&a, &ref2[i], 4);
            std::memcpy(&b, &rec.dist_avg_10k[i], 4);
            if (a != b) {
                ++diffs2;
                max_diff2 = std::max(max_diff2, std::abs(ref2[i] - rec.dist_avg_10k[i]));
            }
        }
        printf("ORACLE_VERIFY: checks=%llu suite_diffs=%zu/%llu (max_abs=%.3e) "
               "dist_avg_10k_diffs=%zu/%llu (max_abs=%.3e) max_rel_vs_f64=%.3e\n",
               (unsigned long long)rec.check_count,
               diffs1, (unsigned long long)n1, max_diff1,
               diffs2, (unsigned long long)n2, max_diff2,
               rec.max_rel_err_vs_double);
        return (diffs1 == 0 && diffs2 == 0) ? 0 : 1;
    } else if (mode == "--bench") {
        int rounds = (argc >= 3) ? std::atoi(argv[2]) : 21;
        run_benchmarks(rounds);
        return 0;
    } else {
        auto rec = run_full_suite();
        printf("SUITE OK: checks=%llu max_rel_vs_f64=%.3e\n",
               (unsigned long long)rec.check_count, rec.max_rel_err_vs_double);
        return 0;
    }
}
