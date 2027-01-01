// N1: Randomized 2D Sketch Profile Fuzzer (>= 500 sketches)
// Independent non-OCCT fine point-grid reference oracle (ZERO code shared with OCCT)
// implementing the S2 connected/nested layer-peeling rule and verifying Extrude, Cut Through,
// and Revolve volumes against OcctModelSession within 0.5% tolerance.
//
// Usage:
//   test_random_sketches.exe [--seed N] [--count N]
//   Env overrides: TCAD_N1_SEED, TCAD_N1_COUNT

#include "document_session.hpp"
#include "tcad_occt_session.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <random>
#include <string>
#include <vector>

using namespace tcad;
using namespace tcad_studio;

namespace {

constexpr double kPi = 3.14159265358979323846;

enum class PrimKind { Rect, Circle, Slot, HalfDisc };

struct RandPrim {
    PrimKind kind{PrimKind::Rect};
    double x{0}, y{0}, w{10}, h{10}, r{5};
    bool horizontal{true};
    bool flip_arc{false}; // for HalfDisc: +Y or -Y semicircle
};

// Independent analytical point-in-primitive test (ZERO shared code with OCCT)
bool point_in_prim(const RandPrim& p, double px, double py) {
    switch (p.kind) {
    case PrimKind::Rect:
        return (px >= p.x && px <= p.x + p.w && py >= p.y && py <= p.y + p.h);
    case PrimKind::Circle: {
        const double dx = px - p.x, dy = py - p.y;
        return (dx * dx + dy * dy) <= p.r * p.r;
    }
    case PrimKind::Slot: {
        // Horizontal or vertical capsule from (x, y) to (x+w, y) or (x, y+w) with radius r
        const double x0 = p.x, y0 = p.y;
        const double x1 = p.horizontal ? (p.x + p.w) : p.x;
        const double y1 = p.horizontal ? p.y : (p.y + p.w);
        const double vx = x1 - x0, vy = y1 - y0;
        const double l2 = vx * vx + vy * vy;
        double t = (l2 > 1e-12) ? ((px - x0) * vx + (py - y0) * vy) / l2 : 0.0;
        t = std::clamp(t, 0.0, 1.0);
        const double cx = x0 + t * vx, cy = y0 + t * vy;
        const double dx = px - cx, dy = py - cy;
        return (dx * dx + dy * dy) <= p.r * p.r;
    }
    case PrimKind::HalfDisc: {
        // Flat base along y = p.y from x = p.x - p.r to p.x + p.r; semicircle above (flip=false) or below (flip=true)
        const double dx = px - p.x, dy = py - p.y;
        if ((dx * dx + dy * dy) > p.r * p.r) return false;
        return p.flip_arc ? (dy <= 0.0) : (dy >= 0.0);
    }
    }
    return false;
}

void prim_bbox(const RandPrim& p, double& x0, double& y0, double& x1, double& y1) {
    switch (p.kind) {
    case PrimKind::Rect:
        x0 = p.x; y0 = p.y; x1 = p.x + p.w; y1 = p.y + p.h; break;
    case PrimKind::Circle:
        x0 = p.x - p.r; y0 = p.y - p.r; x1 = p.x + p.r; y1 = p.y + p.r; break;
    case PrimKind::Slot: {
        const double ex = p.horizontal ? (p.x + p.w) : p.x;
        const double ey = p.horizontal ? p.y : (p.y + p.w);
        x0 = std::min(p.x, ex) - p.r; x1 = std::max(p.x, ex) + p.r;
        y0 = std::min(p.y, ey) - p.r; y1 = std::max(p.y, ey) + p.r;
        break;
    }
    case PrimKind::HalfDisc:
        x0 = p.x - p.r; x1 = p.x + p.r;
        y0 = p.flip_arc ? (p.y - p.r) : p.y;
        y1 = p.flip_arc ? p.y : (p.y + p.r);
        break;
    }
}

void add_prim_to_sketch(SketchData& sk, const RandPrim& p) {
    switch (p.kind) {
    case PrimKind::Rect:
        sketch_add_rect(sk, p.x, p.y, p.w, p.h, false, false);
        break;
    case PrimKind::Circle:
        sketch_add_circle(sk, p.x, p.y, p.r, false, false);
        break;
    case PrimKind::Slot: {
        const double x1 = p.horizontal ? (p.x + p.w) : p.x;
        const double y1 = p.horizontal ? p.y : (p.y + p.w);
        sketch_add_slot(sk, p.x, p.y, x1, y1, p.r, false, false);
        break;
    }
    case PrimKind::HalfDisc: {
        const double ax = p.x - p.r, bx = p.x + p.r, y = p.y;
        const double my = p.flip_arc ? (p.y - p.r) : (p.y + p.r);
        // 2-edge closed loop: straight base line + semicircle arc (with tiny snap tol so distinct loops stay separate)
        sketch_add_line(sk, ax, y, bx, y, 0.01);
        sketch_add_arc(sk, bx, y, ax, y, p.x, my, 0.05);
        break;
    }
    }
}

struct GridOracleResult {
    double area{0.0};
    double revolve_vol_y{0.0}; // 2*pi * integral(x dA)
    double x_min{0.0}, x_max{0.0}, y_min{0.0}, y_max{0.0};
};

// Independent non-OCCT grid oracle implementing the S2 grouping rule via bitmasks.
GridOracleResult evaluate_grid_oracle(const std::vector<RandPrim>& prims, int grid_n = 260) {
    GridOracleResult res;
    if (prims.empty()) return res;

    double gx0 = 1e18, gy0 = 1e18, gx1 = -1e18, gy1 = -1e18;
    for (const auto& p : prims) {
        double a, b, c, d;
        prim_bbox(p, a, b, c, d);
        gx0 = std::min(gx0, a); gy0 = std::min(gy0, b);
        gx1 = std::max(gx1, c); gy1 = std::max(gy1, d);
    }
    const double pad = 0.5;
    gx0 -= pad; gy0 -= pad; gx1 += pad; gy1 += pad;
    res.x_min = gx0; res.x_max = gx1; res.y_min = gy0; res.y_max = gy1;

    const double dx = (gx1 - gx0) / grid_n;
    const double dy = (gy1 - gy0) / grid_n;
    const double cell_area = dx * dy;
    const size_t total = static_cast<size_t>(grid_n) * static_cast<size_t>(grid_n);

    const size_t n = prims.size();
    std::vector<std::vector<uint8_t>> masks(n, std::vector<uint8_t>(total, 0));
    std::vector<size_t> counts(n, 0);

    for (int iy = 0; iy < grid_n; ++iy) {
        const double py = gy0 + (iy + 0.5) * dy;
        for (int ix = 0; ix < grid_n; ++ix) {
            const double px = gx0 + (ix + 0.5) * dx;
            const size_t idx = static_cast<size_t>(iy) * grid_n + ix;
            for (size_t k = 0; k < n; ++k) {
                if (point_in_prim(prims[k], px, py)) {
                    masks[k][idx] = 1;
                    counts[k]++;
                }
            }
        }
    }

    // Step 0: Deduplicate identical shapes
    std::vector<size_t> rem;
    for (size_t i = 0; i < n; ++i) {
        if (counts[i] == 0) continue;
        bool dup = false;
        for (size_t kept : rem) {
            size_t diff1 = 0, diff2 = 0;
            for (size_t idx = 0; idx < total; ++idx) {
                if (masks[i][idx] && !masks[kept][idx]) diff1++;
                if (masks[kept][idx] && !masks[i][idx]) diff2++;
            }
            if (diff1 <= std::max<size_t>(2, counts[i] / 200) &&
                diff2 <= std::max<size_t>(2, counts[kept] / 200)) {
                dup = true;
                break;
            }
        }
        if (!dup) rem.push_back(i);
    }

    // Step 1..N: S2 Layer-peeling on masks (exact mirror of the S2 mathematical rule, zero OCCT!)
    std::vector<uint8_t> final_mask(total, 0);
    int depth_lvl = 0;
    while (!rem.empty()) {
        std::vector<size_t> outer;
        for (size_t a = 0; a < rem.size(); ++a) {
            const size_t i = rem[a];
            size_t outside = 0;
            for (size_t idx = 0; idx < total; ++idx) {
                if (!masks[i][idx]) continue;
                bool in_other = false;
                for (size_t b = 0; b < rem.size(); ++b) {
                    if (a == b) continue;
                    if (masks[rem[b]][idx]) { in_other = true; break; }
                }
                if (!in_other) outside++;
            }
            if (outside > std::max<size_t>(1, counts[i] / 500)) {
                outer.push_back(i);
            }
        }
        if (outer.empty()) {
            size_t best_i = rem[0];
            for (size_t i : rem) if (counts[i] > counts[best_i]) best_i = i;
            outer.push_back(best_i);
        }

        std::vector<uint8_t> layer(total, 0);
        for (size_t i : outer) {
            for (size_t idx = 0; idx < total; ++idx) if (masks[i][idx]) layer[idx] = 1;
        }

        bool promoted = true;
        while (promoted) {
            promoted = false;
            for (size_t i : rem) {
                if (std::find(outer.begin(), outer.end(), i) != outer.end()) continue;
                size_t outside = 0;
                for (size_t idx = 0; idx < total; ++idx) {
                    if (masks[i][idx] && !layer[idx]) outside++;
                }
                if (outside > std::max<size_t>(1, counts[i] / 500)) {
                    outer.push_back(i);
                    for (size_t idx = 0; idx < total; ++idx) if (masks[i][idx]) layer[idx] = 1;
                    promoted = true;
                }
            }
        }

        if (depth_lvl % 2 == 0) {
            for (size_t idx = 0; idx < total; ++idx) if (layer[idx]) final_mask[idx] = 1;
        } else {
            for (size_t idx = 0; idx < total; ++idx) if (layer[idx]) final_mask[idx] = 0;
        }

        std::vector<size_t> next_rem;
        for (size_t i : rem) {
            if (std::find(outer.begin(), outer.end(), i) == outer.end()) next_rem.push_back(i);
        }
        rem = std::move(next_rem);
        depth_lvl++;
    }

    double area_sum = 0.0;
    double rev_sum = 0.0;
    for (int iy = 0; iy < grid_n; ++iy) {
        for (int ix = 0; ix < grid_n; ++ix) {
            const size_t idx = static_cast<size_t>(iy) * grid_n + ix;
            if (final_mask[idx]) {
                const double px = gx0 + (ix + 0.5) * dx;
                area_sum += cell_area;
                rev_sum += 2.0 * kPi * px * cell_area;
            }
        }
    }
    res.area = area_sum;
    res.revolve_vol_y = rev_sum;
    return res;
}

std::vector<RandPrim> generate_random_sketch(std::mt19937_64& rng, int case_idx) {
    auto u_int = [&](int a, int b) { return std::uniform_int_distribution<int>(a, b)(rng); };
    auto u_real = [&](double a, double b) {
        // Quantize to 0.5 mm grid so random sketches intentionally hit touching edges, shared seams, and identical loops!
        const double v = std::uniform_real_distribution<double>(a, b)(rng);
        return std::round(v * 2.0) * 0.5;
    };

    // Mix of structured stress topologies (nested, overlapping+hole, touching, identical, seam-spanning) and pure random!
    const int mode = case_idx % 6;
    std::vector<RandPrim> prims;
    const int count = u_int(2, 6);

    auto rand_prim = [&](double cx_min, double cx_max, double cy_min, double cy_max, double sz_min, double sz_max) {
        RandPrim p;
        const int k = u_int(0, 3);
        if (k == 0) {
            p.kind = PrimKind::Rect;
            p.w = u_real(sz_min, sz_max);
            p.h = u_real(sz_min, sz_max);
            p.x = u_real(cx_min, cx_max);
            p.y = u_real(cy_min, cy_max);
        } else if (k == 1) {
            p.kind = PrimKind::Circle;
            p.r = u_real(sz_min * 0.5, sz_max * 0.5);
            p.x = u_real(cx_min + p.r, cx_max + p.r);
            p.y = u_real(cy_min + p.r, cy_max + p.r);
        } else if (k == 2) {
            p.kind = PrimKind::Slot;
            p.horizontal = (u_int(0, 1) == 0);
            p.r = u_real(std::max(2.0, sz_min * 0.25), std::max(3.5, sz_max * 0.3));
            p.w = u_real(std::max(4.0, sz_min * 0.6), sz_max);
            p.x = u_real(cx_min + p.r, cx_max + p.r);
            p.y = u_real(cy_min + p.r, cy_max + p.r);
        } else {
            p.kind = PrimKind::HalfDisc;
            p.r = u_real(std::max(3.0, sz_min * 0.5), sz_max * 0.55);
            p.flip_arc = (u_int(0, 1) == 1);
            p.x = u_real(cx_min + p.r, cx_max + p.r);
            p.y = u_real(cy_min + p.r, cy_max + p.r);
        }
        return p;
    };

    if (mode == 0) {
        // Overlapping pair + hole inside shared area or spanning seam (S2 family!)
        RandPrim a = {PrimKind::Rect, 10.0, 5.0, u_real(20, 32), u_real(16, 26), 0, true, false};
        RandPrim b;
        if (u_int(0, 1) == 0) {
            b = {PrimKind::Circle, a.x + a.w, a.y + a.h * 0.5, 0, 0, u_real(6, 12), true, false};
        } else {
            b = {PrimKind::Rect, a.x + a.w - u_real(4, 10), a.y, u_real(14, 24), a.h, 0, true, false};
        }
        RandPrim hole = {PrimKind::Circle, a.x + a.w - u_real(0.5, 4.0), a.y + a.h * 0.5, 0, 0, u_real(2.0, 4.5), true, false};
        prims = {a, b, hole};
        for (int i = 3; i < count; ++i) prims.push_back(rand_prim(10.0, 45.0, 5.0, 28.0, 4.0, 12.0));
    } else if (mode == 1) {
        // Concentric / nested 2-4 levels + island inside overlapping holes (S2-3 family!)
        RandPrim outer = {PrimKind::Rect, 8.0, 4.0, u_real(44, 60), u_real(34, 46), 0, true, false};
        const double cx = outer.x + outer.w * 0.5, cy = outer.y + outer.h * 0.5;
        RandPrim h1 = {PrimKind::Circle, cx - 5.0, cy, 0, 0, u_real(8.0, 11.0), true, false};
        RandPrim h2 = {PrimKind::Circle, cx + 5.0, cy, 0, 0, u_real(8.0, 11.0), true, false};
        RandPrim isl = {PrimKind::Circle, cx, cy, 0, 0, u_real(2.0, 3.5), true, false};
        prims = {outer, h1, h2, isl};
        if (count >= 5) prims.push_back(rand_prim(outer.x + 2, outer.x + outer.w - 8, outer.y + 2, outer.y + outer.h - 8, 3.0, 6.0));
    } else if (mode == 2) {
        // Touching adjacent rectangles / slots + identical duplicate!
        RandPrim a = {PrimKind::Rect, 12.0, 6.0, u_real(14, 22), u_real(14, 22), 0, true, false};
        RandPrim b = {PrimKind::Rect, a.x + a.w, a.y + u_real(0, 4), u_real(12, 20), std::max(8.0, a.h - 4.0), 0, true, false};
        prims = {a, b};
        if (u_int(0, 1) == 0) prims.push_back(a); // Identical duplicate!
        while (static_cast<int>(prims.size()) < count) prims.push_back(rand_prim(14.0, 38.0, 8.0, 24.0, 4.0, 10.0));
    } else {
        // Pure random 2..6 mixed primitives (rects, circles, slots, half-discs) strictly in x >= 6 for Revolve!
        for (int i = 0; i < count; ++i) {
            prims.push_back(rand_prim(8.0, 36.0, 4.0, 32.0, 6.0, 22.0));
        }
    }
    return prims;
}

} // namespace

int main(int argc, char** argv) {
    uint64_t seed = 20270101ULL;
    int num_cases = 500;

    if (const char* es = std::getenv("TCAD_N1_SEED")) seed = std::strtoull(es, nullptr, 10);
    if (const char* ec = std::getenv("TCAD_N1_COUNT")) num_cases = std::atoi(ec);
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--seed") == 0 && i + 1 < argc) seed = std::strtoull(argv[++i], nullptr, 10);
        else if (std::strcmp(argv[i], "--count") == 0 && i + 1 < argc) num_cases = std::atoi(argv[++i]);
    }

    std::cout << "[N1] Running " << num_cases << " random sketches (seed=" << seed << ")..." << std::endl;
    std::mt19937_64 rng(seed);

    int passed_ext = 0, passed_cut = 0, passed_rev = 0;
    int failed = 0;
    double max_rel_err_ext = 0.0, max_rel_err_cut = 0.0, max_rel_err_rev = 0.0;

    for (int ci = 0; ci < num_cases; ++ci) {
        const auto prims = generate_random_sketch(rng, ci);
        GridOracleResult oracle = evaluate_grid_oracle(prims, 300);
        if (oracle.area < 5.0) continue; // skip degenerate empty exact-cancel cases
        bool refined = false;
        auto ensure_refined = [&]() {
            if (!refined) {
                oracle = evaluate_grid_oracle(prims, 1200);
                refined = true;
            }
        };

        SketchData sk;
        sk.plane_mode = "XY";
        for (const auto& p : prims) add_prim_to_sketch(sk, p);

        const double h = 5.0;
        double exp_ext = oracle.area * h;

        // 1) Extrude check
        {
            ProjectDocument doc;
            FeatureNode fn;
            fn.id = 1;
            fn.type = FeatureType::SketchExtrude;
            fn.name = "N1_Ext";
            fn.has_sketch = true;
            fn.sketch = sk;
            fn.extrude_op = "Boss";
            fn.height_or_depth = h;
            doc.features.push_back(fn);
            doc.rollback_count = 1;

            OcctModelSession sess;
            const auto oc = sess.evaluate(doc, 0.25);
            double rel = std::fabs(oc.volume_mm3 - exp_ext) / std::max(1.0, exp_ext);
            if (oc.valid && !oc.any_feature_failed && rel > 0.003) {
                ensure_refined();
                exp_ext = oracle.area * h;
                rel = std::fabs(oc.volume_mm3 - exp_ext) / std::max(1.0, exp_ext);
            }
            if (!oc.has_shape || !oc.valid || oc.any_feature_failed || rel > 0.005) {
                std::cerr << "[N1 FAIL] seed=" << seed << " case=" << ci << " EXTRUDE: "
                          << "occt=" << oc.volume_mm3 << " oracle=" << exp_ext
                          << " rel=" << (rel * 100.0) << "% valid=" << oc.valid
                          << " err='" << oc.first_error << "'" << std::endl;
                ++failed;
                if (failed >= 15) break;
                continue;
            }
            max_rel_err_ext = std::max(max_rel_err_ext, rel);
            ++passed_ext;
        }

        // 2) Cut Through check (every 2nd case, cutting through a big host plate enclosing the sketch)
        if (ci % 2 == 0) {
            const double bx0 = oracle.x_min - 10.0, by0 = oracle.y_min - 10.0;
            const double bw = (oracle.x_max - oracle.x_min) + 20.0;
            const double bh = (oracle.y_max - oracle.y_min) + 20.0;
            const double block_h = 8.0;
            double exp_cut = bw * bh * block_h - oracle.area * block_h;

            ProjectDocument doc;
            FeatureNode f1;
            f1.id = 1; f1.type = FeatureType::SketchExtrude; f1.name = "Host";
            f1.has_sketch = true; f1.sketch.plane_mode = "XY";
            sketch_add_rect(f1.sketch, bx0, by0, bw, bh, false, false);
            f1.extrude_op = "Boss"; f1.height_or_depth = block_h;
            doc.features.push_back(f1);

            FeatureNode f2;
            f2.id = 2; f2.type = FeatureType::SketchExtrude; f2.name = "N1_Cut";
            f2.has_sketch = true; f2.sketch = sk;
            f2.extrude_op = "CutThrough"; f2.height_or_depth = block_h;
            doc.features.push_back(f2);
            doc.rollback_count = 2;

            OcctModelSession sess;
            const auto oc = sess.evaluate(doc, 0.25);
            double rel = std::fabs(oc.volume_mm3 - exp_cut) / std::max(1.0, exp_cut);
            if (oc.valid && !oc.any_feature_failed && rel > 0.003) {
                ensure_refined();
                exp_cut = bw * bh * block_h - oracle.area * block_h;
                rel = std::fabs(oc.volume_mm3 - exp_cut) / std::max(1.0, exp_cut);
            }
            if (!oc.has_shape || !oc.valid || oc.any_feature_failed || rel > 0.005) {
                std::cerr << "[N1 FAIL] seed=" << seed << " case=" << ci << " CUT_THROUGH: "
                          << "occt=" << oc.volume_mm3 << " oracle=" << exp_cut
                          << " rel=" << (rel * 100.0) << "% valid=" << oc.valid
                          << " err='" << oc.first_error << "'" << std::endl;
                ++failed;
                if (failed >= 15) break;
                continue;
            }
            max_rel_err_cut = std::max(max_rel_err_cut, rel);
            ++passed_cut;
        }

        // 3) Revolve check (every 5th case where sketch lies strictly in x > 2.0)
        if (ci % 5 == 0 && oracle.x_min > 2.0) {
            ProjectDocument doc;
            FeatureNode fn;
            fn.id = 1; fn.type = FeatureType::SketchRevolve; fn.name = "N1_Rev";
            fn.has_sketch = true; fn.sketch = sk;
            fn.extrude_op = "Boss"; fn.revolve_axis = "Y"; fn.revolve_angle_deg = 360.0;
            doc.features.push_back(fn);
            doc.rollback_count = 1;

            OcctModelSession sess;
            const auto oc = sess.evaluate(doc, 0.35);
            double rel = std::fabs(oc.volume_mm3 - oracle.revolve_vol_y) / std::max(1.0, oracle.revolve_vol_y);
            if (oc.valid && !oc.any_feature_failed && rel > 0.003) {
                ensure_refined();
                rel = std::fabs(oc.volume_mm3 - oracle.revolve_vol_y) / std::max(1.0, oracle.revolve_vol_y);
            }
            if (!oc.has_shape || !oc.valid || oc.any_feature_failed || rel > 0.005) {
                std::cerr << "[N1 FAIL] seed=" << seed << " case=" << ci << " REVOLVE: "
                          << "occt=" << oc.volume_mm3 << " oracle=" << oracle.revolve_vol_y
                          << " rel=" << (rel * 100.0) << "% valid=" << oc.valid
                          << " err='" << oc.first_error << "'" << std::endl;
                ++failed;
                if (failed >= 15) break;
                continue;
            }
            max_rel_err_rev = std::max(max_rel_err_rev, rel);
            ++passed_rev;
        }
    }

    std::cout << "[N1 SUMMARY] seed=" << seed
              << " cases=" << num_cases
              << " extrude_pass=" << passed_ext << " (max_err=" << (max_rel_err_ext * 100.0) << "%)"
              << " cut_pass=" << passed_cut << " (max_err=" << (max_rel_err_cut * 100.0) << "%)"
              << " revolve_pass=" << passed_rev << " (max_err=" << (max_rel_err_rev * 100.0) << "%)"
              << " failed=" << failed << std::endl;
    return failed == 0 ? 0 : 1;
}
