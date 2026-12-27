#include "knn.h"
#include "vksplat_rattle.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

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
};

uint32_t f32_bits(float x) {
    uint32_t b = 0;
    std::memcpy(&b, &x, sizeof(b));
    return b;
}

uint32_t f32_to_ord_u32(float x) {
    uint32_t b = f32_bits(x);
    return (b & 0x80000000U) ? ~b : (b ^ 0x80000000U);
}

double median(std::vector<double> v) {
    std::sort(v.begin(), v.end());
    size_t n = v.size();
    return (n % 2 == 1) ? v[n / 2] : 0.5 * (v[n / 2 - 1] + v[n / 2]);
}

void test_parity() {
    SplitMix64 rng(20261227ULL);
    const size_t sizes[] = {1, 2, 3, 7, 8, 9, 15, 16, 17, 31, 32, 33, 63, 64, 65, 257, 1024};

    for (size_t n : sizes) {
        std::vector<float> px(n), py(n), pz(n);
        std::vector<glm::vec3> pts(n);
        for (size_t i = 0; i < n; ++i) {
            px[i] = rng.next_uniform(-25.0f, 25.0f);
            py[i] = rng.next_uniform(-25.0f, 25.0f);
            pz[i] = rng.next_uniform(-25.0f, 25.0f);
            pts[i] = glm::vec3(px[i], py[i], pz[i]);
        }
        float qx = rng.next_uniform(-10.0f, 10.0f);
        float qy = rng.next_uniform(-10.0f, 10.0f);
        float qz = rng.next_uniform(-10.0f, 10.0f);
        glm::vec3 q(qx, qy, qz);

        std::vector<float> out_base(n, -1.0f);
        std::vector<float> out_d2(n, -1.0f);
        vksplat_rattle_dist3_batch_base(px.data(), n, py.data(), n, pz.data(), n, qx, qy, qz, out_base.data(), n);
        vksplat_rattle_dist2_batch_opt(px.data(), n, py.data(), n, pz.data(), n, qx, qy, qz, out_d2.data(), n);

        for (size_t i = 0; i < n; ++i) {
            float ref_d = glm::distance(pts[i], q);
            float opt_d = std::sqrt(out_d2[i]);
            if (f32_bits(out_base[i]) != f32_bits(ref_d) || f32_bits(opt_d) != f32_bits(ref_d)) {
                fprintf(stderr, "FAIL batch dist n=%zu i=%zu: base=%08x opt=%08x glm=%08x\n",
                        n, i, f32_bits(out_base[i]), f32_bits(opt_d), f32_bits(ref_d));
                std::exit(1);
            }
        }

        float mb = vksplat_rattle_min_dist_base(px.data(), n, py.data(), n, pz.data(), n, qx, qy, qz);
        float mo = vksplat_rattle_min_dist_opt(px.data(), n, py.data(), n, pz.data(), n, qx, qy, qz);

        NearestNeighbors3D knn;
        knn.fit(pts);
        auto [kd_d, kd_i] = knn.kneighbors_single(q, 1, true);
        if (f32_bits(mb) != f32_bits(kd_d[0]) || f32_bits(mo) != f32_bits(kd_d[0])) {
            fprintf(stderr, "FAIL min_dist n=%zu: base=%08x opt=%08x knn=%08x\n",
                    n, f32_bits(mb), f32_bits(mo), f32_bits(kd_d[0]));
            std::exit(1);
        }

        // Test in-place quickselect on full range and interior subrange
        std::vector<uint64_t> items(n);
        for (size_t i = 0; i < n; ++i) {
            uint64_t key = (i % 7 == 0) ? f32_to_ord_u32(px[0]) : f32_to_ord_u32(px[i]);
            items[i] = (key << 32) | static_cast<uint64_t>(i);
        }
        std::vector<uint64_t> orig = items;
        size_t lo = n / 4;
        size_t hi = n - n / 5;
        if (hi <= lo) { lo = 0; hi = n; }
        size_t target = lo + (hi - lo) / 2;
        vksplat_rattle_kd_select_nth_opt(items.data(), n, lo, hi, target);

        // Frame preservation outside [lo, hi)
        for (size_t i = 0; i < lo; ++i) {
            if (items[i] != orig[i]) {
                fprintf(stderr, "FAIL frame before lo n=%zu i=%zu\n", n, i);
                std::exit(1);
            }
        }
        for (size_t i = hi; i < n; ++i) {
            if (items[i] != orig[i]) {
                fprintf(stderr, "FAIL frame after hi n=%zu i=%zu\n", n, i);
                std::exit(1);
            }
        }
        // Partition invariant inside [lo, hi)
        uint64_t piv = items[target] >> 32;
        for (size_t i = lo; i < target; ++i) {
            if ((items[i] >> 32) > piv) {
                fprintf(stderr, "FAIL partition left n=%zu i=%zu\n", n, i);
                std::exit(1);
            }
        }
        for (size_t i = target + 1; i < hi; ++i) {
            if ((items[i] >> 32) < piv) {
                fprintf(stderr, "FAIL partition right n=%zu i=%zu\n", n, i);
                std::exit(1);
            }
        }
        // Exact permutation check
        std::vector<uint64_t> s1 = items, s2 = orig;
        std::sort(s1.begin(), s1.end());
        std::sort(s2.begin(), s2.end());
        if (s1 != s2) {
            fprintf(stderr, "FAIL permutation n=%zu\n", n);
            std::exit(1);
        }
    }

    // Empty batch check (n = 0)
    float dummy = 0.0f;
    vksplat_rattle_dist3_batch_base(&dummy, 0, &dummy, 0, &dummy, 0, 1.0f, 2.0f, 3.0f, &dummy, 0);
    vksplat_rattle_dist2_batch_opt(&dummy, 0, &dummy, 0, &dummy, 0, 1.0f, 2.0f, 3.0f, &dummy, 0);

    printf("RATTLE_FFI_PARITY OK: 0 ULP across all 17 sizes (dist3_base, dist2_opt, min_dist_base, min_dist_opt, kd_select_nth_opt)\n");
}

void bench_ffi(int rounds) {
    SplitMix64 rng(999111ULL);
    const size_t n = 100000;
    std::vector<float> px(n), py(n), pz(n), out(n);
    for (size_t i = 0; i < n; ++i) {
        px[i] = rng.next_uniform(-20.0f, 20.0f);
        py[i] = rng.next_uniform(-20.0f, 20.0f);
        pz[i] = rng.next_uniform(-20.0f, 20.0f);
    }

    volatile float sink = 0.0f;
    for (int w = 0; w < 5; ++w) {
        sink = vksplat_rattle_min_dist_base(px.data(), n, py.data(), n, pz.data(), n, 0.1f, -0.2f, 0.3f);
        sink = vksplat_rattle_min_dist_opt(px.data(), n, py.data(), n, pz.data(), n, 0.1f, -0.2f, 0.3f);
    }

    std::vector<double> tb_min, to_min, tb_batch, to_batch;
    for (int r = 0; r < rounds; ++r) {
        float qx = static_cast<float>(r) * 0.01f;
        auto t0 = std::chrono::steady_clock::now();
        sink = vksplat_rattle_min_dist_base(px.data(), n, py.data(), n, pz.data(), n, qx, -0.2f, 0.3f);
        auto t1 = std::chrono::steady_clock::now();
        sink = vksplat_rattle_min_dist_opt(px.data(), n, py.data(), n, pz.data(), n, qx, -0.2f, 0.3f);
        auto t2 = std::chrono::steady_clock::now();
        vksplat_rattle_dist3_batch_base(px.data(), n, py.data(), n, pz.data(), n, qx, -0.2f, 0.3f, out.data(), n);
        auto t3 = std::chrono::steady_clock::now();
        vksplat_rattle_dist2_batch_opt(px.data(), n, py.data(), n, pz.data(), n, qx, -0.2f, 0.3f, out.data(), n);
        auto t4 = std::chrono::steady_clock::now();
        tb_min.push_back(std::chrono::duration<double, std::micro>(t1 - t0).count());
        to_min.push_back(std::chrono::duration<double, std::micro>(t2 - t1).count());
        tb_batch.push_back(std::chrono::duration<double, std::micro>(t3 - t2).count());
        to_batch.push_back(std::chrono::duration<double, std::micro>(t4 - t3).count());
    }
    double mb = median(tb_min), mo = median(to_min);
    double bb = median(tb_batch), bo = median(to_batch);
    printf("RATTLE_FFI_BENCH (N=%zu, %d rounds): min_dist base=%.1f us opt=%.1f us (%.2fx) | batch base=%.1f us opt=%.1f us (%.2fx) sink=%.3f\n",
           n, rounds, mb, mo, mb / mo, bb, bo, bb / bo, static_cast<float>(sink));
}

} // namespace

int main(int argc, char** argv) {
    test_parity();
    if (argc >= 2 && std::string(argv[1]) == "--bench") {
        int rounds = (argc >= 3) ? std::atoi(argv[2]) : 25;
        bench_ffi(rounds);
    }
    return 0;
}
