#pragma once

#include "tcad/math.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <iomanip>
#include <limits>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <variant>
#include <vector>

namespace tcad {

enum class TopoKind : std::uint8_t {
    None = 0,
    Vertex = 1,
    Edge = 2,
    SketchProfile = 3,
    Face = 4,
    SolidBody = 5,
};

inline constexpr std::uint32_t pack_pick_id(TopoKind kind, std::uint32_t entity_id) {
    return (static_cast<std::uint32_t>(kind) << 28u) | (entity_id & 0x0FFFFFFFu);
}

inline constexpr std::pair<TopoKind, std::uint32_t> unpack_pick_id(std::uint32_t raw) {
    const auto k = static_cast<std::uint8_t>(raw >> 28u);
    TopoKind kind = TopoKind::None;
    if (k >= 1 && k <= 5) kind = static_cast<TopoKind>(k);
    return {kind, raw & 0x0FFFFFFFu};
}

enum class OriginKind : std::uint8_t {
    CapBottom,
    CapTop,
    SidePlane,
    FilletCylinder,
    HoleBore,
    ConicalWall,
    SphericalShell,
    ClipCap,
    RevolvePlane,
    RevolveCylinder,
    RevolveCone,
    BossWall,
    BossCap,
    PocketWall,
    PocketFloor,
    ShellRim,
    ShellInnerWall,
    ShellInnerFloor,
    ImportedFace,
    BottomEdge,
    TopEdge,
    VerticalEdge,
    HoleBottomRim,
    HoleTopRim,
    HoleSeam,
    ClipEdge,
    BottomVertex,
    TopVertex,
    HoleBottomSeamVertex,
    HoleTopSeamVertex,
    GenericVertex,
};

struct TopoKey {
    std::uint32_t feature_id{0};
    TopoKind kind{TopoKind::None};
    OriginKind origin{OriginKind::GenericVertex};
    std::uint32_t index{0};

    bool operator==(const TopoKey& o) const = default;
};

struct Line3D { Vec3 start, end; };
struct Arc3D { Vec3 center, axis, ref_x; double radius{1.0}, start_angle{0.0}, sweep_angle{0.0}; };
struct Circle3D { Vec3 center, axis, ref_x; double radius{1.0}; };
using Curve3D = std::variant<Line3D, Arc3D, Circle3D>;

inline std::size_t arc_segment_count(double radius, double sweep_abs, double chord_tol_mm) {
    const double tol = std::clamp(chord_tol_mm, 1e-4, std::max(1e-3, radius * 0.5));
    const double cos_half = std::clamp(1.0 - tol / std::max(radius, tol * 2.0), -1.0, 1.0);
    const double max_dtheta = std::max(1e-3, 2.0 * std::acos(cos_half));
    const auto n = static_cast<std::size_t>(std::ceil(sweep_abs / max_dtheta));
    return std::clamp<std::size_t>(n, 4, 256);
}

inline std::vector<Vec3> sample_curve3d(const Curve3D& curve, double chord_tol_mm) {
    if (const auto* ln = std::get_if<Line3D>(&curve)) return {ln->start, ln->end};
    if (const auto* arc = std::get_if<Arc3D>(&curve)) {
        const Vec3 ref_y = arc->axis.cross(arc->ref_x).norm();
        const std::size_t segs = arc_segment_count(arc->radius, std::abs(arc->sweep_angle), chord_tol_mm);
        std::vector<Vec3> pts;
        pts.reserve(segs + 1);
        for (std::size_t i = 0; i <= segs; ++i) {
            const double a = arc->start_angle + arc->sweep_angle * (static_cast<double>(i) / static_cast<double>(segs));
            pts.push_back(arc->center + arc->ref_x * (arc->radius * std::cos(a)) + ref_y * (arc->radius * std::sin(a)));
        }
        return pts;
    }
    const auto& cir = std::get<Circle3D>(curve);
    const Vec3 ref_y = cir.axis.cross(cir.ref_x).norm();
    const std::size_t segs = std::max<std::size_t>(16, arc_segment_count(cir.radius, kTau, chord_tol_mm));
    std::vector<Vec3> pts;
    pts.reserve(segs + 1);
    for (std::size_t i = 0; i <= segs; ++i) {
        const double a = kTau * (static_cast<double>(i) / static_cast<double>(segs));
        pts.push_back(cir.center + cir.ref_x * (cir.radius * std::cos(a)) + ref_y * (cir.radius * std::sin(a)));
    }
    return pts;
}

struct Plane3D { Vec3 origin, normal; };
struct Cylinder3D {
    Vec3 origin, axis, ref_x;
    double radius{1.0};
    bool inward{false};
    double angle_start{0.0}, angle_sweep{kTau}, h_min{0.0}, h_max{1.0};
};
struct Cone3D { Vec3 origin, axis, ref_x; double r_bottom{1.0}, r_top{0.5}, height{1.0}; bool inward{false}; };
struct Sphere3D { Vec3 center; double radius{1.0}; };
using Surface3D = std::variant<Plane3D, Cylinder3D, Cone3D, Sphere3D>;

struct LineSeg2D { Vec2 start, end; };
struct ArcSeg2D { Vec2 center; double radius{1.0}, start_angle{0.0}, sweep_angle{0.0}; };
using ProfileSegment2D = std::variant<LineSeg2D, ArcSeg2D>;

inline Vec2 seg_start(const ProfileSegment2D& s) {
    if (const auto* l = std::get_if<LineSeg2D>(&s)) return l->start;
    const auto& a = std::get<ArcSeg2D>(s);
    return {a.center.x + a.radius * std::cos(a.start_angle), a.center.y + a.radius * std::sin(a.start_angle)};
}

inline double seg_length(const ProfileSegment2D& s) {
    if (const auto* l = std::get_if<LineSeg2D>(&s)) return l->start.dist(l->end);
    const auto& a = std::get<ArcSeg2D>(s);
    return a.radius * std::abs(a.sweep_angle);
}

struct ThroughHoleSpec {
    std::uint32_t id{1};
    Vec2 center{0.0, 0.0};
    double radius{1.0};
};

inline constexpr std::size_t kInvalidIdx = std::numeric_limits<std::size_t>::max();

struct BRepVertex { std::uint32_t id{0}; TopoKey key{}; Vec3 pos{}; };
struct BRepEdge {
    std::uint32_t id{0};
    TopoKey key{};
    std::size_t v0{0}, v1{0};
    Curve3D curve{Line3D{}};
    bool is_seam{false};
};
struct BRepHalfEdge {
    std::size_t edge{kInvalidIdx};
    bool forward{true};
    std::size_t origin_vertex{kInvalidIdx}, dest_vertex{kInvalidIdx};
    std::size_t twin{kInvalidIdx}, next{kInvalidIdx}, prev{kInvalidIdx};
    std::size_t loop{kInvalidIdx}, face{kInvalidIdx};
};
struct BRepLoop {
    std::size_t face{kInvalidIdx};
    bool is_outer{true};
    std::vector<std::size_t> half_edges;
};
struct BRepFace {
    std::uint32_t id{0};
    TopoKey key{};
    Surface3D surface{Plane3D{}};
    std::vector<std::size_t> loops;
    std::vector<Vec3> poly_boundary_override;
    std::vector<std::vector<Vec3>> hole_boundaries_override;
};

struct GpuVertex { std::array<float, 3> position{}, normal{}; std::uint32_t pick_id{0}; };
struct GpuEdgeVertex { std::array<float, 3> position{}; std::uint32_t pick_id{0}; };

struct TessellatedBody {
    std::vector<GpuVertex> vertices;
    std::vector<std::uint32_t> triangle_indices;
    std::vector<GpuEdgeVertex> edge_line_vertices;

    double mesh_volume_mm3() const {
        double vol6 = 0.0;
        for (std::size_t i = 0; i + 2 < triangle_indices.size(); i += 3) {
            const auto& a = vertices[triangle_indices[i]].position;
            const auto& b = vertices[triangle_indices[i + 1]].position;
            const auto& c = vertices[triangle_indices[i + 2]].position;
            const Vec3 v0{a[0], a[1], a[2]}, v1{b[0], b[1], b[2]}, v2{c[0], c[1], c[2]};
            vol6 += v0.dot(v1.cross(v2));
        }
        return vol6 / 6.0;
    }

    double mesh_surface_area_mm2() const {
        double area = 0.0;
        for (std::size_t i = 0; i + 2 < triangle_indices.size(); i += 3) {
            const auto& a = vertices[triangle_indices[i]].position;
            const auto& b = vertices[triangle_indices[i + 1]].position;
            const auto& c = vertices[triangle_indices[i + 2]].position;
            const Vec3 v0{a[0], a[1], a[2]}, v1{b[0], b[1], b[2]}, v2{c[0], c[1], c[2]};
            area += 0.5 * (v1 - v0).cross(v2 - v0).len();
        }
        return area;
    }
};

struct ManifoldReport {
    bool valid{false};
    std::string message;
    std::size_t vertices{0}, edges{0}, faces{0}, inner_loops{0}, genus{0};
    long long euler_lhs{0}, euler_rhs{0};
};

struct Solid {
    std::uint32_t feature_id{0};
    Workplane3D workplane{Workplane3D::xy()};
    double height_mm{0.0};
    std::size_t genus{0};
    std::vector<ProfileSegment2D> outer_segments;
    std::vector<ThroughHoleSpec> holes;
    std::vector<BRepVertex> vertices;
    std::vector<BRepEdge> edges;
    std::vector<BRepHalfEdge> half_edges;
    std::vector<BRepLoop> loops;
    std::vector<BRepFace> faces;

    void finalize_half_edges() {
        for (std::size_t li = 0; li < loops.size(); ++li) {
            const auto& hes = loops[li].half_edges;
            const std::size_t k = hes.size();
            for (std::size_t i = 0; i < k; ++i) {
                half_edges[hes[i]].next = hes[(i + 1) % k];
                half_edges[hes[i]].prev = hes[(i + k - 1) % k];
                half_edges[hes[i]].loop = li;
                half_edges[hes[i]].face = loops[li].face;
            }
        }
        std::vector<std::vector<std::size_t>> edge_to_he(edges.size());
        for (std::size_t hi = 0; hi < half_edges.size(); ++hi) {
            edge_to_he[half_edges[hi].edge].push_back(hi);
        }
        for (std::size_t ei = 0; ei < edges.size(); ++ei) {
            if (edge_to_he[ei].size() == 2) {
                const std::size_t h0 = edge_to_he[ei][0], h1 = edge_to_he[ei][1];
                half_edges[h0].twin = h1;
                half_edges[h1].twin = h0;
            }
        }
    }

    ManifoldReport verify_manifold() const {
        ManifoldReport rep;
        rep.vertices = vertices.size();
        rep.edges = edges.size();
        rep.faces = faces.size();
        rep.genus = genus;
        for (const auto& l : loops) if (!l.is_outer) ++rep.inner_loops;
        rep.euler_lhs = static_cast<long long>(rep.vertices) - static_cast<long long>(rep.edges) + static_cast<long long>(rep.faces);
        rep.euler_rhs = 2LL - 2LL * static_cast<long long>(rep.genus) + static_cast<long long>(rep.inner_loops);

        if (faces.empty() || half_edges.empty()) { rep.message = "Empty solid"; return rep; }
        std::vector<std::size_t> fwd_cnt(edges.size(), 0), rev_cnt(edges.size(), 0);
        for (std::size_t hi = 0; hi < half_edges.size(); ++hi) {
            const auto& he = half_edges[hi];
            if (he.edge >= edges.size()) { rep.message = "Invalid edge ref"; return rep; }
            if (he.forward) ++fwd_cnt[he.edge]; else ++rev_cnt[he.edge];
            if (he.twin == kInvalidIdx || he.twin >= half_edges.size()) { rep.message = "Missing twin"; return rep; }
            const auto& tw = half_edges[he.twin];
            if (tw.twin != hi || tw.edge != he.edge || tw.forward == he.forward) { rep.message = "Twin orientation mismatch"; return rep; }
            if (he.origin_vertex != tw.dest_vertex || he.dest_vertex != tw.origin_vertex) { rep.message = "Twin vertex mismatch"; return rep; }
            if (he.next == kInvalidIdx || he.prev == kInvalidIdx) { rep.message = "Unlinked loop"; return rep; }
            if (half_edges[he.next].prev != hi || half_edges[he.prev].next != hi) { rep.message = "Broken next/prev"; return rep; }
            if (he.dest_vertex != half_edges[he.next].origin_vertex) { rep.message = "Discontinuous loop chain"; return rep; }
        }
        for (std::size_t ei = 0; ei < edges.size(); ++ei) {
            if (fwd_cnt[ei] != 1 || rev_cnt[ei] != 1) { rep.message = "Non-manifold edge incidence"; return rep; }
        }
        if (rep.euler_lhs != rep.euler_rhs) {
            std::ostringstream oss;
            oss << "Euler mismatch: " << rep.euler_lhs << " != " << rep.euler_rhs;
            rep.message = oss.str();
            return rep;
        }
        rep.valid = true;
        rep.message = "OK";
        return rep;
    }

    double exact_profile_area_mm2() const {
        double area = 0.0;
        for (const auto& seg : outer_segments) {
            if (const auto* l = std::get_if<LineSeg2D>(&seg)) {
                area += 0.5 * (l->start.x * l->end.y - l->end.x * l->start.y);
            } else {
                const auto& a = std::get<ArcSeg2D>(seg);
                const double a0 = a.start_angle, a1 = a.start_angle + a.sweep_angle;
                area += 0.5 * (a.center.x * a.radius * (std::sin(a1) - std::sin(a0))
                             - a.center.y * a.radius * (std::cos(a1) - std::cos(a0))
                             + a.radius * a.radius * a.sweep_angle);
            }
        }
        double hole_area = 0.0;
        for (const auto& h : holes) hole_area += kPi * h.radius * h.radius;
        return std::abs(area) - hole_area;
    }

    double exact_extruded_volume_mm3() const { return exact_profile_area_mm2() * height_mm; }
    double exact_extruded_surface_area_mm2() const {
        double perim = 0.0;
        for (const auto& s : outer_segments) perim += seg_length(s);
        for (const auto& h : holes) perim += kTau * h.radius;
        return 2.0 * exact_profile_area_mm2() + perim * height_mm;
    }
};

inline double polygon_signed_area_2d(const std::vector<Vec2>& pts) {
    double s = 0.0;
    const std::size_t n = pts.size();
    for (std::size_t i = 0; i < n; ++i) {
        const std::size_t j = (i + 1) % n;
        s += pts[i].x * pts[j].y - pts[j].x * pts[i].y;
    }
    return 0.5 * s;
}

inline bool point_in_triangle_2d(const Vec2& p, const Vec2& a, const Vec2& b, const Vec2& c) {
    const double c1 = (b - a).cross(p - a);
    const double c2 = (c - b).cross(p - b);
    const double c3 = (a - c).cross(p - c);
    const bool has_neg = (c1 < -1e-11) || (c2 < -1e-11) || (c3 < -1e-11);
    const bool has_pos = (c1 > 1e-11) || (c2 > 1e-11) || (c3 > 1e-11);
    return !(has_neg && has_pos);
}

inline std::vector<std::array<std::size_t, 3>> ear_clip_2d(const std::vector<Vec2>& pts) {
    const std::size_t n = pts.size();
    if (n < 3) return {};
    std::vector<std::size_t> idx(n);
    std::iota(idx.begin(), idx.end(), 0);
    std::vector<std::array<std::size_t, 3>> tris;
    tris.reserve(n - 2);

    while (idx.size() > 3) {
        const std::size_t m = idx.size();
        bool found = false;
        for (std::size_t i = 0; i < m; ++i) {
            const std::size_t prev = idx[(i + m - 1) % m], curr = idx[i], next = idx[(i + 1) % m];
            const Vec2 &a = pts[prev], &b = pts[curr], &c = pts[next];
            if ((b - a).cross(c - b) <= 1e-11) continue;
            bool blocked = false;
            for (std::size_t other : idx) {
                if (other == prev || other == curr || other == next) continue;
                const Vec2& o = pts[other];
                if (o.dist(a) < 1e-11 || o.dist(b) < 1e-11 || o.dist(c) < 1e-11) continue;
                if (point_in_triangle_2d(o, a, b, c)) { blocked = true; break; }
            }
            if (!blocked) {
                tris.push_back({prev, curr, next});
                idx.erase(idx.begin() + static_cast<std::ptrdiff_t>(i));
                found = true;
                break;
            }
        }
        if (!found) {
            bool removed_collinear = false;
            for (std::size_t i = 0; i < m; ++i) {
                const Vec2& a = pts[idx[(i + m - 1) % m]];
                const Vec2& b = pts[idx[i]];
                const Vec2& c = pts[idx[(i + 1) % m]];
                if (std::abs((b - a).cross(c - b)) <= 1e-9) {
                    idx.erase(idx.begin() + static_cast<std::ptrdiff_t>(i));
                    removed_collinear = true;
                    break;
                }
            }
            if (!removed_collinear) {
                tris.push_back({idx[0], idx[1], idx[2]});
                idx.erase(idx.begin() + 1);
            }
        }
    }
    if (idx.size() == 3) tris.push_back({idx[0], idx[1], idx[2]});
    return tris;
}

/// True Eberly mutually-visible bridge splicer for arbitrary concave polygons with multiple holes.
inline std::pair<std::vector<Vec2>, std::vector<std::array<std::size_t, 3>>>
triangulate_polygon_with_holes_eberly(
    const std::vector<Vec2>& outer_ccw,
    const std::vector<std::vector<Vec2>>& holes_cw)
{
    std::vector<Vec2> poly = outer_ccw;
    struct HoleOrder { double max_x; std::size_t max_idx; const std::vector<Vec2>* ring; };
    std::vector<HoleOrder> ordered;
    ordered.reserve(holes_cw.size());
    for (const auto& h : holes_cw) {
        std::size_t bi = 0;
        for (std::size_t i = 1; i < h.size(); ++i) if (h[i].x > h[bi].x) bi = i;
        ordered.push_back({h[bi].x, bi, &h});
    }
    std::sort(ordered.begin(), ordered.end(), [](const HoleOrder& a, const HoleOrder& b) { return a.max_x > b.max_x; });

    for (const auto& ho : ordered) {
        const auto& hole = *ho.ring;
        const Vec2 M = hole[ho.max_idx];
        const std::size_t np = poly.size();

        double best_ix = std::numeric_limits<double>::infinity();
        std::size_t hit_edge = kInvalidIdx;
        bool exact_v_hit = false;
        std::size_t exact_v_idx = kInvalidIdx;

        for (std::size_t i = 0; i < np; ++i) {
            const Vec2& a = poly[i];
            const Vec2& b = poly[(i + 1) % np];
            if (std::abs(a.y - M.y) < 1e-11 && a.x >= M.x - 1e-11 && a.x < best_ix) {
                best_ix = a.x; exact_v_hit = true; exact_v_idx = i; hit_edge = i; continue;
            }
            const bool straddles = (a.y <= M.y && b.y > M.y) || (b.y <= M.y && a.y > M.y);
            if (!straddles) continue;
            const double t = (M.y - a.y) / (b.y - a.y);
            const double ix = a.x + t * (b.x - a.x);
            if (ix >= M.x - 1e-11 && ix < best_ix - 1e-12) {
                best_ix = ix; hit_edge = i; exact_v_hit = false;
            }
        }

        std::size_t visible_idx = 0;
        if (exact_v_hit && exact_v_idx != kInvalidIdx) {
            visible_idx = exact_v_idx;
        } else if (hit_edge != kInvalidIdx) {
            const Vec2 I{best_ix, M.y};
            const std::size_t i0 = hit_edge, i1 = (hit_edge + 1) % np;
            const std::size_t p_idx = (poly[i0].x >= poly[i1].x) ? i0 : i1;
            const Vec2 P = poly[p_idx];

            std::size_t best_reflex = kInvalidIdx;
            double best_angle = std::numeric_limits<double>::infinity();
            double best_dist = std::numeric_limits<double>::infinity();

            for (std::size_t k = 0; k < np; ++k) {
                if (k == p_idx) continue;
                const Vec2& prev = poly[(k + np - 1) % np];
                const Vec2& curr = poly[k];
                const Vec2& next = poly[(k + 1) % np];
                if ((curr - prev).cross(next - curr) >= -1e-11) continue;
                if (curr.x < M.x - 1e-11) continue;
                if (point_in_triangle_2d(curr, M, I, P)) {
                    const Vec2 d = curr - M;
                    const double ang = std::abs(std::atan2(d.y, d.x));
                    const double dist = d.len();
                    if (ang < best_angle - 1e-11 || (std::abs(ang - best_angle) <= 1e-11 && dist < best_dist)) {
                        best_angle = ang; best_dist = dist; best_reflex = k;
                    }
                }
            }
            visible_idx = (best_reflex != kInvalidIdx) ? best_reflex : p_idx;
        }

        std::vector<Vec2> merged;
        merged.reserve(poly.size() + hole.size() + 2);
        for (std::size_t i = 0; i <= visible_idx; ++i) merged.push_back(poly[i]);
        for (std::size_t k = 0; k < hole.size(); ++k) merged.push_back(hole[(ho.max_idx + k) % hole.size()]);
        merged.push_back(hole[ho.max_idx]);
        merged.push_back(poly[visible_idx]);
        for (std::size_t i = visible_idx + 1; i < poly.size(); ++i) merged.push_back(poly[i]);
        poly = std::move(merged);
    }

    auto tris = ear_clip_2d(poly);
    return {poly, tris};
}

inline std::vector<ProfileSegment2D> fillet_polygon_corners(
    const std::vector<Vec2>& poly_ccw,
    const std::vector<std::pair<std::size_t, double>>& corner_radii,
    bool as_chamfer = false)
{
    const std::size_t n = poly_ccw.size();
    if (n < 3) throw std::runtime_error("Polygon requires >= 3 vertices");
    std::vector<double> radii(n, 0.0);
    for (const auto& [idx, r] : corner_radii) if (idx < n && r > 1e-6) radii[idx] = r;

    std::vector<Vec2> t_in(n), t_out(n);
    struct ArcSpec { bool active{false}; Vec2 center; double r{0.0}, a0{0.0}, sweep{0.0}; };
    std::vector<ArcSpec> arcs(n);

    for (std::size_t i = 0; i < n; ++i) {
        const Vec2 p_prev = poly_ccw[(i + n - 1) % n], p = poly_ccw[i], p_next = poly_ccw[(i + 1) % n];
        const double r = radii[i];
        if (r <= 0.0) { t_in[i] = p; t_out[i] = p; continue; }
        const Vec2 u1 = (p_prev - p).norm(), u2 = (p_next - p).norm();
        const double cos_t = std::clamp(u1.dot(u2), -0.999999, 0.999999);
        const double half = 0.5 * std::acos(cos_t);
        const double setback = r / std::tan(half);
        if (setback >= 0.49 * p.dist(p_prev) || setback >= 0.49 * p.dist(p_next)) {
            throw std::runtime_error("Fillet radius exceeds local edge half-length");
        }
        t_in[i] = p + u1 * setback;
        t_out[i] = p + u2 * setback;
        if (!as_chamfer) {
            const Vec2 bis = (u1 + u2).norm();
            const Vec2 center = p + bis * (r / std::sin(half));
            const double a0 = std::atan2(t_in[i].y - center.y, t_in[i].x - center.x);
            const double a1 = std::atan2(t_out[i].y - center.y, t_out[i].x - center.x);
            double sweep = a1 - a0;
            while (sweep <= -kPi) sweep += kTau;
            while (sweep > kPi) sweep -= kTau;
            arcs[i] = {true, center, r, a0, sweep};
        }
    }

    std::vector<ProfileSegment2D> segs;
    segs.reserve(n * 2);
    for (std::size_t i = 0; i < n; ++i) {
        const std::size_t j = (i + 1) % n;
        if (arcs[i].active) segs.push_back(ArcSeg2D{arcs[i].center, arcs[i].r, arcs[i].a0, arcs[i].sweep});
        else if (t_in[i].dist(t_out[i]) > 1e-9) segs.push_back(LineSeg2D{t_in[i], t_out[i]});
        if (t_out[i].dist(t_in[j]) > 1e-9) segs.push_back(LineSeg2D{t_out[i], t_in[j]});
    }
    return segs;
}

inline Curve3D profile_seg_to_curve3d(const ProfileSegment2D& seg, const Workplane3D& wp, double z) {
    if (const auto* l = std::get_if<LineSeg2D>(&seg)) return Line3D{wp.to_world(l->start, z), wp.to_world(l->end, z)};
    const auto& a = std::get<ArcSeg2D>(seg);
    return Arc3D{wp.to_world(a.center, z), wp.normal, wp.u, a.radius, a.start_angle, a.sweep_angle};
}

inline Solid extrude_profile_on_workplane(
    std::uint32_t feature_id,
    const Workplane3D& wp,
    const std::vector<ProfileSegment2D>& outer_segments,
    const std::vector<ThroughHoleSpec>& holes,
    double height_mm)
{
    if (outer_segments.size() < 2) throw std::runtime_error("Profile requires >= 2 segments");
    if (height_mm <= 1e-6) throw std::runtime_error("Extrusion height must be positive");

    Solid s;
    s.feature_id = feature_id;
    s.workplane = wp;
    s.height_mm = height_mm;
    s.genus = holes.size();
    s.outer_segments = outer_segments;
    s.holes = holes;

    const std::size_t n = outer_segments.size();
    auto add_he = [&](std::size_t ei, bool fwd, std::size_t fi) -> std::size_t {
        const auto& e = s.edges[ei];
        const std::size_t hi = s.half_edges.size();
        s.half_edges.push_back({ei, fwd, fwd ? e.v0 : e.v1, fwd ? e.v1 : e.v0, kInvalidIdx, kInvalidIdx, kInvalidIdx, kInvalidIdx, fi});
        return hi;
    };

    for (std::size_t i = 0; i < n; ++i) {
        s.vertices.push_back({static_cast<std::uint32_t>(s.vertices.size() + 1), {feature_id, TopoKind::Vertex, OriginKind::BottomVertex, static_cast<std::uint32_t>(i)}, wp.to_world(seg_start(outer_segments[i]), 0.0)});
    }
    for (std::size_t i = 0; i < n; ++i) {
        s.vertices.push_back({static_cast<std::uint32_t>(s.vertices.size() + 1), {feature_id, TopoKind::Vertex, OriginKind::TopVertex, static_cast<std::uint32_t>(i)}, wp.to_world(seg_start(outer_segments[i]), height_mm)});
    }
    for (std::size_t i = 0; i < n; ++i) {
        s.edges.push_back({static_cast<std::uint32_t>(s.edges.size() + 1), {feature_id, TopoKind::Edge, OriginKind::BottomEdge, static_cast<std::uint32_t>(i)}, i, (i + 1) % n, profile_seg_to_curve3d(outer_segments[i], wp, 0.0), false});
    }
    for (std::size_t i = 0; i < n; ++i) {
        s.edges.push_back({static_cast<std::uint32_t>(s.edges.size() + 1), {feature_id, TopoKind::Edge, OriginKind::TopEdge, static_cast<std::uint32_t>(i)}, n + i, n + ((i + 1) % n), profile_seg_to_curve3d(outer_segments[i], wp, height_mm), false});
    }
    for (std::size_t i = 0; i < n; ++i) {
        s.edges.push_back({static_cast<std::uint32_t>(s.edges.size() + 1), {feature_id, TopoKind::Edge, OriginKind::VerticalEdge, static_cast<std::uint32_t>(i)}, i, n + i, Line3D{s.vertices[i].pos, s.vertices[n + i].pos}, false});
    }

    s.faces.push_back({1, {feature_id, TopoKind::Face, OriginKind::CapBottom, 0}, Plane3D{wp.to_world(0, 0, 0), -wp.normal}, {}, {}, {}});
    s.faces.push_back({2, {feature_id, TopoKind::Face, OriginKind::CapTop, 0}, Plane3D{wp.to_world(0, 0, height_mm), wp.normal}, {}, {}, {}});

    {
        BRepLoop bl{0, true, {}};
        for (std::size_t i = n; i-- > 0;) bl.half_edges.push_back(add_he(i, false, 0));
        s.faces[0].loops.push_back(s.loops.size()); s.loops.push_back(std::move(bl));

        BRepLoop tl{1, true, {}};
        for (std::size_t i = 0; i < n; ++i) tl.half_edges.push_back(add_he(n + i, true, 1));
        s.faces[1].loops.push_back(s.loops.size()); s.loops.push_back(std::move(tl));
    }

    for (std::size_t i = 0; i < n; ++i) {
        const std::size_t j = (i + 1) % n;
        const std::size_t fi = s.faces.size();
        BRepFace f; f.id = static_cast<std::uint32_t>(fi + 1);
        if (const auto* l = std::get_if<LineSeg2D>(&outer_segments[i])) {
            f.key = {feature_id, TopoKind::Face, OriginKind::SidePlane, static_cast<std::uint32_t>(i)};
            f.surface = Plane3D{wp.to_world(l->start, 0.0), wp.dir_to_world(l->end - l->start).cross(wp.normal).norm()};
        } else {
            const auto& a = std::get<ArcSeg2D>(outer_segments[i]);
            f.key = {feature_id, TopoKind::Face, OriginKind::FilletCylinder, static_cast<std::uint32_t>(i)};
            f.surface = Cylinder3D{wp.to_world(a.center, 0.0), wp.normal, wp.u, a.radius, a.sweep_angle < 0.0, a.start_angle, a.sweep_angle, 0.0, height_mm};
        }
        BRepLoop lp{fi, true, {add_he(i, true, fi), add_he(2 * n + j, true, fi), add_he(n + i, false, fi), add_he(2 * n + i, false, fi)}};
        f.loops.push_back(s.loops.size()); s.loops.push_back(std::move(lp));
        s.faces.push_back(std::move(f));
    }

    for (const auto& hole : holes) {
        if (hole.radius <= 1e-6) throw std::runtime_error("Hole radius must be positive");
        const Vec2 seam_2d{hole.center.x + hole.radius, hole.center.y};
        const std::size_t vb = s.vertices.size();
        s.vertices.push_back({static_cast<std::uint32_t>(s.vertices.size() + 1), {feature_id, TopoKind::Vertex, OriginKind::HoleBottomSeamVertex, hole.id}, wp.to_world(seam_2d, 0.0)});
        const std::size_t vt = s.vertices.size();
        s.vertices.push_back({static_cast<std::uint32_t>(s.vertices.size() + 1), {feature_id, TopoKind::Vertex, OriginKind::HoleTopSeamVertex, hole.id}, wp.to_world(seam_2d, height_mm)});

        const std::size_t eb = s.edges.size();
        s.edges.push_back({static_cast<std::uint32_t>(s.edges.size() + 1), {feature_id, TopoKind::Edge, OriginKind::HoleBottomRim, hole.id}, vb, vb, Circle3D{wp.to_world(hole.center, 0.0), wp.normal, wp.u, hole.radius}, false});
        const std::size_t et = s.edges.size();
        s.edges.push_back({static_cast<std::uint32_t>(s.edges.size() + 1), {feature_id, TopoKind::Edge, OriginKind::HoleTopRim, hole.id}, vt, vt, Circle3D{wp.to_world(hole.center, height_mm), wp.normal, wp.u, hole.radius}, false});
        const std::size_t es = s.edges.size();
        s.edges.push_back({static_cast<std::uint32_t>(s.edges.size() + 1), {feature_id, TopoKind::Edge, OriginKind::HoleSeam, hole.id}, vb, vt, Line3D{s.vertices[vb].pos, s.vertices[vt].pos}, true});

        BRepLoop bi{0, false, {add_he(eb, true, 0)}};
        s.faces[0].loops.push_back(s.loops.size()); s.loops.push_back(std::move(bi));
        BRepLoop ti{1, false, {add_he(et, false, 1)}};
        s.faces[1].loops.push_back(s.loops.size()); s.loops.push_back(std::move(ti));

        const std::size_t fi = s.faces.size();
        BRepFace bf; bf.id = static_cast<std::uint32_t>(fi + 1);
        bf.key = {feature_id, TopoKind::Face, OriginKind::HoleBore, hole.id};
        bf.surface = Cylinder3D{wp.to_world(hole.center, 0.0), wp.normal, wp.u, hole.radius, true, 0.0, kTau, 0.0, height_mm};
        BRepLoop blp{fi, true, {add_he(eb, false, fi), add_he(es, true, fi), add_he(et, true, fi), add_he(es, false, fi)}};
        bf.loops.push_back(s.loops.size()); s.loops.push_back(std::move(blp));
        s.faces.push_back(std::move(bf));
    }

    s.finalize_half_edges();
    return s;
}

inline Solid make_frustum_on_workplane(std::uint32_t feature_id, const Workplane3D& wp, double r_bottom, double r_top, double height_mm) {
    if (r_bottom <= 1e-6 || r_top <= 1e-6 || height_mm <= 1e-6) throw std::runtime_error("Invalid frustum dims");
    Solid s; s.feature_id = feature_id; s.workplane = wp; s.height_mm = height_mm; s.genus = 0;
    s.vertices.push_back({1, {feature_id, TopoKind::Vertex, OriginKind::BottomVertex, 0}, wp.to_world(r_bottom, 0, 0)});
    s.vertices.push_back({2, {feature_id, TopoKind::Vertex, OriginKind::TopVertex, 0}, wp.to_world(r_top, 0, height_mm)});
    s.edges.push_back({1, {feature_id, TopoKind::Edge, OriginKind::BottomEdge, 0}, 0, 0, Circle3D{wp.origin, wp.normal, wp.u, r_bottom}, false});
    s.edges.push_back({2, {feature_id, TopoKind::Edge, OriginKind::TopEdge, 0}, 1, 1, Circle3D{wp.to_world(0, 0, height_mm), wp.normal, wp.u, r_top}, false});
    s.edges.push_back({3, {feature_id, TopoKind::Edge, OriginKind::VerticalEdge, 0}, 0, 1, Line3D{s.vertices[0].pos, s.vertices[1].pos}, true});
    auto add_he = [&](std::size_t ei, bool fwd, std::size_t fi) {
        const auto& e = s.edges[ei];
        const std::size_t hi = s.half_edges.size();
        s.half_edges.push_back({ei, fwd, fwd ? e.v0 : e.v1, fwd ? e.v1 : e.v0, kInvalidIdx, kInvalidIdx, kInvalidIdx, kInvalidIdx, fi});
        return hi;
    };
    s.faces.push_back({1, {feature_id, TopoKind::Face, OriginKind::CapBottom, 0}, Plane3D{wp.origin, -wp.normal}, {}, {}, {}});
    s.faces.push_back({2, {feature_id, TopoKind::Face, OriginKind::CapTop, 0}, Plane3D{wp.to_world(0, 0, height_mm), wp.normal}, {}, {}, {}});
    s.faces.push_back({3, {feature_id, TopoKind::Face, OriginKind::ConicalWall, 0}, Cone3D{wp.origin, wp.normal, wp.u, r_bottom, r_top, height_mm, false}, {}, {}, {}});
    s.faces[0].loops.push_back(0); s.loops.push_back({0, true, {add_he(0, false, 0)}});
    s.faces[1].loops.push_back(1); s.loops.push_back({1, true, {add_he(1, true, 1)}});
    s.faces[2].loops.push_back(2); s.loops.push_back({2, true, {add_he(0, true, 2), add_he(2, true, 2), add_he(1, false, 2), add_he(2, false, 2)}});
    s.finalize_half_edges();
    return s;
}

inline Solid clip_polyhedral_solid_by_halfspace(const Solid& in, std::uint32_t new_feature_id, const Vec3& plane_origin, const Vec3& plane_normal_outward) {
    const Vec3 cn = plane_normal_outward.norm();
    auto sdist = [&](const Vec3& p) { return (p - plane_origin).dot(cn); };
    struct PF { TopoKey key; Vec3 normal; std::vector<Vec3> pts; };
    std::vector<PF> clipped_faces;
    std::vector<std::pair<Vec3, Vec3>> cut_segs;
    constexpr double kTol = 1e-8;

    for (const auto& f : in.faces) {
        const auto* pl = std::get_if<Plane3D>(&f.surface);
        if (!pl) throw std::runtime_error("Polyhedral halfspace clip requires planar faces");
        std::vector<Vec3> poly;
        if (!f.poly_boundary_override.empty()) poly = f.poly_boundary_override;
        else {
            for (std::size_t hi : in.loops[f.loops[0]].half_edges) poly.push_back(in.vertices[in.half_edges[hi].origin_vertex].pos);
        }
        std::vector<Vec3> out_poly;
        const std::size_t m = poly.size();
        for (std::size_t i = 0; i < m; ++i) {
            const Vec3 &A = poly[i], &B = poly[(i + 1) % m];
            const double dA = sdist(A), dB = sdist(B);
            const bool inA = (dA <= kTol), inB = (dB <= kTol);
            if (inA && inB) out_poly.push_back(B);
            else if (inA && !inB) out_poly.push_back(A + (B - A) * (dA / (dA - dB)));
            else if (!inA && inB) { out_poly.push_back(A + (B - A) * (dA / (dA - dB))); out_poly.push_back(B); }
        }
        std::vector<Vec3> clean;
        for (const auto& p : out_poly) if (clean.empty() || clean.back().dist(p) > 1e-7) clean.push_back(p);
        if (clean.size() >= 2 && clean.front().dist(clean.back()) <= 1e-7) clean.pop_back();
        if (clean.size() >= 3) {
            clipped_faces.push_back({f.key, pl->normal.norm(), clean});
            for (std::size_t i = 0; i < clean.size(); ++i) {
                const Vec3 &p0 = clean[i], &p1 = clean[(i + 1) % clean.size()];
                if (std::abs(sdist(p0)) <= 1e-6 && std::abs(sdist(p1)) <= 1e-6 && p0.dist(p1) > 1e-7) {
                    cut_segs.push_back({p1, p0});
                }
            }
        }
    }

    if (!cut_segs.empty()) {
        std::vector<Vec3> cap_pts;
        std::vector<bool> used(cut_segs.size(), false);
        cap_pts.push_back(cut_segs[0].first);
        Vec3 curr = cut_segs[0].second;
        used[0] = true;
        for (std::size_t step = 1; step < cut_segs.size(); ++step) {
            cap_pts.push_back(curr);
            bool linked = false;
            for (std::size_t j = 0; j < cut_segs.size(); ++j) {
                if (!used[j] && cut_segs[j].first.dist(curr) < 1e-5) {
                    used[j] = true; curr = cut_segs[j].second; linked = true; break;
                }
            }
            if (!linked) break;
        }
        if (cap_pts.size() >= 3) {
            auto [u, v] = orthonormal_basis(cn);
            std::vector<Vec2> c2d;
            for (const auto& p : cap_pts) { Vec3 d = p - plane_origin; c2d.emplace_back(d.dot(u), d.dot(v)); }
            if (polygon_signed_area_2d(c2d) < 0.0) std::reverse(cap_pts.begin(), cap_pts.end());
            clipped_faces.push_back({{new_feature_id, TopoKind::Face, OriginKind::ClipCap, 0}, cn, std::move(cap_pts)});
        }
    }

    Solid out; out.feature_id = new_feature_id; out.workplane = in.workplane; out.height_mm = in.height_mm; out.genus = 0;
    auto find_or_add_v = [&](const Vec3& p) -> std::size_t {
        for (std::size_t i = 0; i < out.vertices.size(); ++i) if (out.vertices[i].pos.dist(p) < 1e-5) return i;
        const std::size_t id = out.vertices.size();
        out.vertices.push_back({static_cast<std::uint32_t>(id + 1), {new_feature_id, TopoKind::Vertex, OriginKind::GenericVertex, static_cast<std::uint32_t>(id)}, p});
        return id;
    };
    std::map<std::pair<std::size_t, std::size_t>, std::size_t> emap;
    auto find_or_add_e = [&](std::size_t a, std::size_t b) -> std::pair<std::size_t, bool> {
        const auto key = std::make_pair(std::min(a, b), std::max(a, b));
        auto it = emap.find(key);
        if (it != emap.end()) return {it->second, out.edges[it->second].v0 == a && out.edges[it->second].v1 == b};
        const std::size_t ei = out.edges.size();
        out.edges.push_back({static_cast<std::uint32_t>(ei + 1), {new_feature_id, TopoKind::Edge, OriginKind::ClipEdge, static_cast<std::uint32_t>(ei)}, a, b, Line3D{out.vertices[a].pos, out.vertices[b].pos}, false});
        emap[key] = ei;
        return {ei, true};
    };

    for (const auto& pf : clipped_faces) {
        const std::size_t fi = out.faces.size();
        BRepFace f; f.id = static_cast<std::uint32_t>(fi + 1); f.key = pf.key;
        f.surface = Plane3D{pf.pts[0], pf.normal}; f.poly_boundary_override = pf.pts;
        BRepLoop lp{fi, true, {}};
        const std::size_t m = pf.pts.size();
        for (std::size_t i = 0; i < m; ++i) {
            const std::size_t va = find_or_add_v(pf.pts[i]), vb = find_or_add_v(pf.pts[(i + 1) % m]);
            if (va == vb) continue;
            auto [ei, fwd] = find_or_add_e(va, vb);
            const std::size_t hi = out.half_edges.size();
            out.half_edges.push_back({ei, fwd, va, vb, kInvalidIdx, kInvalidIdx, kInvalidIdx, kInvalidIdx, fi});
            lp.half_edges.push_back(hi);
        }
        f.loops.push_back(out.loops.size()); out.loops.push_back(std::move(lp));
        out.faces.push_back(std::move(f));
    }
    out.finalize_half_edges();
    return out;
}

inline std::vector<Vec2> sample_profile_2d(const std::vector<ProfileSegment2D>& segs, double chord_tol_mm) {
    std::vector<Vec2> pts;
    for (const auto& seg : segs) {
        if (const auto* l = std::get_if<LineSeg2D>(&seg)) pts.push_back(l->start);
        else {
            const auto& a = std::get<ArcSeg2D>(seg);
            const std::size_t steps = arc_segment_count(a.radius, std::abs(a.sweep_angle), chord_tol_mm);
            for (std::size_t i = 0; i < steps; ++i) {
                const double ang = a.start_angle + a.sweep_angle * (static_cast<double>(i) / static_cast<double>(steps));
                pts.emplace_back(a.center.x + a.radius * std::cos(ang), a.center.y + a.radius * std::sin(ang));
            }
        }
    }
    return pts;
}

inline std::vector<Vec2> sample_circle_2d_cw(const Vec2& center, double radius, double chord_tol_mm) {
    const std::size_t steps = std::max<std::size_t>(16, arc_segment_count(radius, kTau, chord_tol_mm));
    std::vector<Vec2> pts; pts.reserve(steps);
    for (std::size_t i = 0; i < steps; ++i) {
        const double ang = -kTau * (static_cast<double>(i) / static_cast<double>(steps));
        pts.emplace_back(center.x + radius * std::cos(ang), center.y + radius * std::sin(ang));
    }
    return pts;
}

inline TessellatedBody tessellate_solid(const Solid& solid, double chord_tol_mm = 0.05) {
    TessellatedBody out;
    std::vector<Vec2> cap_verts_2d;
    std::vector<std::array<std::size_t, 3>> cap_tris;
    const bool has_extrude_caps = !solid.outer_segments.empty();
    if (has_extrude_caps) {
        const auto outer_2d = sample_profile_2d(solid.outer_segments, chord_tol_mm);
        std::vector<std::vector<Vec2>> holes_cw;
        for (const auto& h : solid.holes) holes_cw.push_back(sample_circle_2d_cw(h.center, h.radius, chord_tol_mm));
        std::tie(cap_verts_2d, cap_tris) = triangulate_polygon_with_holes_eberly(outer_2d, holes_cw);
    }

    for (const auto& f : solid.faces) {
        const std::uint32_t pid = pack_pick_id(TopoKind::Face, f.id);
        if (const auto* pl = std::get_if<Plane3D>(&f.surface)) {
            const auto n32 = pl->normal.norm().to_f32();
            if (has_extrude_caps && (f.key.origin == OriginKind::CapTop || f.key.origin == OriginKind::CapBottom) && f.hole_boundaries_override.empty() && f.loops.size() == 1 + solid.holes.size()) {
                const bool is_top = (f.key.origin == OriginKind::CapTop);
                const double z = is_top ? solid.height_mm : 0.0;
                const auto base = static_cast<std::uint32_t>(out.vertices.size());
                for (const auto& p2 : cap_verts_2d) out.vertices.push_back({solid.workplane.to_world(p2, z).to_f32(), n32, pid});
                for (const auto& t : cap_tris) {
                    if (is_top) out.triangle_indices.insert(out.triangle_indices.end(), {base + static_cast<std::uint32_t>(t[0]), base + static_cast<std::uint32_t>(t[1]), base + static_cast<std::uint32_t>(t[2])});
                    else out.triangle_indices.insert(out.triangle_indices.end(), {base + static_cast<std::uint32_t>(t[0]), base + static_cast<std::uint32_t>(t[2]), base + static_cast<std::uint32_t>(t[1])});
                }
            } else {
                std::vector<Vec3> loop_pts;
                if (!f.poly_boundary_override.empty()) loop_pts = f.poly_boundary_override;
                else {
                    for (std::size_t hi : solid.loops[f.loops[0]].half_edges) {
                        const auto& he = solid.half_edges[hi];
                        auto pts = sample_curve3d(solid.edges[he.edge].curve, chord_tol_mm);
                        if (!he.forward) std::reverse(pts.begin(), pts.end());
                        if (!pts.empty()) pts.pop_back();
                        for (const auto& p : pts) loop_pts.push_back(p);
                    }
                }
                if (loop_pts.size() >= 3) {
                    auto [u, v] = orthonormal_basis(pl->normal);
                    const Vec3 origin0 = loop_pts[0];
                    std::vector<Vec2> p2d; p2d.reserve(loop_pts.size());
                    for (const auto& p : loop_pts) { Vec3 d = p - origin0; p2d.emplace_back(d.dot(u), d.dot(v)); }
                    if (polygon_signed_area_2d(p2d) < 0.0) { std::reverse(p2d.begin(), p2d.end()); std::reverse(loop_pts.begin(), loop_pts.end()); }

                    // Collect any inner loops from hole_boundaries_override or DCEL non-outer loops
                    std::vector<std::vector<Vec2>> holes_cw;
                    if (!f.hole_boundaries_override.empty()) {
                        for (const auto& h3 : f.hole_boundaries_override) {
                            std::vector<Vec2> h2; h2.reserve(h3.size());
                            for (const auto& p : h3) { Vec3 d = p - origin0; h2.emplace_back(d.dot(u), d.dot(v)); }
                            if (h2.size() >= 3) {
                                if (polygon_signed_area_2d(h2) > 0.0) std::reverse(h2.begin(), h2.end());
                                holes_cw.push_back(std::move(h2));
                            }
                        }
                    } else if (f.loops.size() > 1) {
                        for (std::size_t k = 1; k < f.loops.size(); ++k) {
                            std::vector<Vec2> h2;
                            for (std::size_t hi : solid.loops[f.loops[k]].half_edges) {
                                const auto& he = solid.half_edges[hi];
                                auto pts = sample_curve3d(solid.edges[he.edge].curve, chord_tol_mm);
                                if (!he.forward) std::reverse(pts.begin(), pts.end());
                                if (!pts.empty()) pts.pop_back();
                                for (const auto& p : pts) { Vec3 d = p - origin0; h2.emplace_back(d.dot(u), d.dot(v)); }
                            }
                            if (h2.size() >= 3) {
                                if (polygon_signed_area_2d(h2) > 0.0) std::reverse(h2.begin(), h2.end());
                                holes_cw.push_back(std::move(h2));
                            }
                        }
                    }

                    const auto base = static_cast<std::uint32_t>(out.vertices.size());
                    if (holes_cw.empty()) {
                        for (const auto& p : loop_pts) out.vertices.push_back({p.to_f32(), n32, pid});
                        for (const auto& t : ear_clip_2d(p2d)) {
                            out.triangle_indices.insert(out.triangle_indices.end(), {base + static_cast<std::uint32_t>(t[0]), base + static_cast<std::uint32_t>(t[1]), base + static_cast<std::uint32_t>(t[2])});
                        }
                    } else {
                        auto [merged_2d, tris] = triangulate_polygon_with_holes_eberly(p2d, holes_cw);
                        for (const auto& q2 : merged_2d) {
                            const Vec3 wp3 = origin0 + u * q2.x + v * q2.y;
                            out.vertices.push_back({wp3.to_f32(), n32, pid});
                        }
                        for (const auto& t : tris) {
                            out.triangle_indices.insert(out.triangle_indices.end(), {base + static_cast<std::uint32_t>(t[0]), base + static_cast<std::uint32_t>(t[1]), base + static_cast<std::uint32_t>(t[2])});
                        }
                    }
                }
            }
        } else if (const auto* cyl = std::get_if<Cylinder3D>(&f.surface)) {
            const Vec3 ref_y = cyl->axis.cross(cyl->ref_x).norm();
            const std::size_t segs = std::max<std::size_t>(8, arc_segment_count(cyl->radius, std::abs(cyl->angle_sweep), chord_tol_mm));
            const auto base = static_cast<std::uint32_t>(out.vertices.size());
            for (std::size_t i = 0; i <= segs; ++i) {
                const double a = cyl->angle_start + cyl->angle_sweep * (static_cast<double>(i) / static_cast<double>(segs));
                const Vec3 radial = cyl->ref_x * std::cos(a) + ref_y * std::sin(a);
                const Vec3 n = cyl->inward ? -radial : radial;
                out.vertices.push_back({(cyl->origin + radial * cyl->radius + cyl->axis * cyl->h_min).to_f32(), n.to_f32(), pid});
                out.vertices.push_back({(cyl->origin + radial * cyl->radius + cyl->axis * cyl->h_max).to_f32(), n.to_f32(), pid});
            }
            const bool flip = (cyl->angle_sweep < 0.0) ^ cyl->inward;
            for (std::size_t i = 0; i < segs; ++i) {
                const std::uint32_t k = base + static_cast<std::uint32_t>(2 * i);
                if (!flip) out.triangle_indices.insert(out.triangle_indices.end(), {k, k + 2, k + 3, k, k + 3, k + 1});
                else out.triangle_indices.insert(out.triangle_indices.end(), {k, k + 3, k + 2, k, k + 1, k + 3});
            }
        } else if (const auto* cone = std::get_if<Cone3D>(&f.surface)) {
            const Vec3 ref_y = cone->axis.cross(cone->ref_x).norm();
            const std::size_t segs = std::max<std::size_t>(16, arc_segment_count(std::max(cone->r_bottom, cone->r_top), kTau, chord_tol_mm));
            const auto base = static_cast<std::uint32_t>(out.vertices.size());
            const double dr = cone->r_bottom - cone->r_top;
            for (std::size_t i = 0; i <= segs; ++i) {
                const double a = kTau * (static_cast<double>(i) / static_cast<double>(segs));
                const Vec3 radial = cone->ref_x * std::cos(a) + ref_y * std::sin(a);
                const Vec3 n_out = (radial * cone->height + cone->axis * dr).norm();
                const Vec3 n = cone->inward ? -n_out : n_out;
                out.vertices.push_back({(cone->origin + radial * cone->r_bottom).to_f32(), n.to_f32(), pid});
                out.vertices.push_back({(cone->origin + cone->axis * cone->height + radial * cone->r_top).to_f32(), n.to_f32(), pid});
            }
            for (std::size_t i = 0; i < segs; ++i) {
                const std::uint32_t k = base + static_cast<std::uint32_t>(2 * i);
                if (!cone->inward) out.triangle_indices.insert(out.triangle_indices.end(), {k, k + 2, k + 3, k, k + 3, k + 1});
                else out.triangle_indices.insert(out.triangle_indices.end(), {k, k + 3, k + 2, k, k + 1, k + 3});
            }
        }
    }

    for (const auto& e : solid.edges) {
        if (e.is_seam) continue;
        const std::uint32_t pid = pack_pick_id(TopoKind::Edge, e.id);
        const auto pts = sample_curve3d(e.curve, chord_tol_mm);
        for (std::size_t i = 0; i + 1 < pts.size(); ++i) {
            out.edge_line_vertices.push_back({pts[i].to_f32(), pid});
            out.edge_line_vertices.push_back({pts[i + 1].to_f32(), pid});
        }
    }
    return out;
}

inline std::string export_step_ap242(const Solid& solid, const std::string& part_name) {
    std::ostringstream s;
    s << std::fixed << std::setprecision(6);
    std::size_t next_id = 1;
    auto alloc = [&]() { return next_id++; };

    s << "ISO-10303-21;\nHEADER;\n";
    s << "FILE_DESCRIPTION(('TactileCAD Canonical Analytic B-Rep'),'2;1');\n";
    s << "FILE_NAME('" << part_name << ".step','2026-12-29T00:00:00',('TactileCAD'),('TactileCAD'),'','tcad-brep','');\n";
    s << "FILE_SCHEMA(('AP242_MANAGED_MODEL_BASED_3D_ENGINEERING_MIM_LF'));\n";
    s << "ENDSEC;\nDATA;\n";

    const auto app_ctx = alloc();
    s << "#" << app_ctx << "=APPLICATION_CONTEXT('managed model based 3d engineering');\n";
    const auto len_unit = alloc();
    s << "#" << len_unit << "=(LENGTH_UNIT()NAMED_UNIT(*)SI_UNIT(.MILLI.,.METRE.));\n";
    const auto ang_unit = alloc();
    s << "#" << ang_unit << "=(NAMED_UNIT(*)PLANE_ANGLE_UNIT()SI_UNIT($,.RADIAN.));\n";
    const auto geom_ctx = alloc();
    s << "#" << geom_ctx << "=(GEOMETRIC_REPRESENTATION_CONTEXT(3)GLOBAL_UNIT_ASSIGNED_CONTEXT((#" << len_unit << ",#" << ang_unit << "))REPRESENTATION_CONTEXT('" << part_name << "','3D'));\n";

    std::vector<std::pair<std::size_t, std::size_t>> vp_ids;
    for (const auto& v : solid.vertices) {
        const auto cp = alloc();
        s << "#" << cp << "=CARTESIAN_POINT('',(" << v.pos.x << "," << v.pos.y << "," << v.pos.z << "));\n";
        const auto vp = alloc();
        s << "#" << vp << "=VERTEX_POINT('',#" << cp << ");\n";
        vp_ids.emplace_back(cp, vp);
    }

    std::vector<std::size_t> ec_ids;
    for (const auto& e : solid.edges) {
        std::size_t cid = 0;
        if (const auto* ln = std::get_if<Line3D>(&e.curve)) {
            const Vec3 d = (ln->end - ln->start).norm();
            const auto dir = alloc(); s << "#" << dir << "=DIRECTION('',(" << d.x << "," << d.y << "," << d.z << "));\n";
            const auto vec = alloc(); s << "#" << vec << "=VECTOR('',#" << dir << ",1.0);\n";
            cid = alloc(); s << "#" << cid << "=LINE('',#" << vp_ids[e.v0].first << ",#" << vec << ");\n";
        } else if (const auto* arc = std::get_if<Arc3D>(&e.curve)) {
            const Vec3 ax_d = (arc->sweep_angle >= 0.0) ? arc->axis : -arc->axis;
            const auto cpt = alloc(); s << "#" << cpt << "=CARTESIAN_POINT('',(" << arc->center.x << "," << arc->center.y << "," << arc->center.z << "));\n";
            const auto zd = alloc(); s << "#" << zd << "=DIRECTION('',(" << ax_d.x << "," << ax_d.y << "," << ax_d.z << "));\n";
            const auto xd = alloc(); s << "#" << xd << "=DIRECTION('',(" << arc->ref_x.x << "," << arc->ref_x.y << "," << arc->ref_x.z << "));\n";
            const auto ax = alloc(); s << "#" << ax << "=AXIS2_PLACEMENT_3D('',#" << cpt << ",#" << zd << ",#" << xd << ");\n";
            cid = alloc(); s << "#" << cid << "=CIRCLE('',#" << ax << "," << arc->radius << ");\n";
        } else {
            const auto& cir = std::get<Circle3D>(e.curve);
            const auto cpt = alloc(); s << "#" << cpt << "=CARTESIAN_POINT('',(" << cir.center.x << "," << cir.center.y << "," << cir.center.z << "));\n";
            const auto zd = alloc(); s << "#" << zd << "=DIRECTION('',(" << cir.axis.x << "," << cir.axis.y << "," << cir.axis.z << "));\n";
            const auto xd = alloc(); s << "#" << xd << "=DIRECTION('',(" << cir.ref_x.x << "," << cir.ref_x.y << "," << cir.ref_x.z << "));\n";
            const auto ax = alloc(); s << "#" << ax << "=AXIS2_PLACEMENT_3D('',#" << cpt << ",#" << zd << ",#" << xd << ");\n";
            cid = alloc(); s << "#" << cid << "=CIRCLE('',#" << ax << "," << cir.radius << ");\n";
        }
        const auto ec = alloc();
        s << "#" << ec << "=EDGE_CURVE('',#" << vp_ids[e.v0].second << ",#" << vp_ids[e.v1].second << ",#" << cid << ",.T.);\n";
        ec_ids.push_back(ec);
    }

    std::vector<std::size_t> af_ids;
    for (const auto& f : solid.faces) {
        std::vector<std::size_t> bnd_ids;
        for (std::size_t li : f.loops) {
            const auto& lp = solid.loops[li];
            std::vector<std::size_t> oe_ids;
            for (std::size_t hi : lp.half_edges) {
                const auto& he = solid.half_edges[hi];
                const auto oe = alloc();
                s << "#" << oe << "=ORIENTED_EDGE('',*,*,#" << ec_ids[he.edge] << "," << (he.forward ? ".T." : ".F.") << ");\n";
                oe_ids.push_back(oe);
            }
            const auto el = alloc();
            s << "#" << el << "=EDGE_LOOP('',(";
            for (std::size_t i = 0; i < oe_ids.size(); ++i) s << (i ? "," : "") << "#" << oe_ids[i];
            s << "));\n";
            const auto bnd = alloc();
            s << "#" << bnd << "=" << (lp.is_outer ? "FACE_OUTER_BOUND" : "FACE_BOUND") << "('',#" << el << ",.T.);\n";
            bnd_ids.push_back(bnd);
        }
        std::size_t sid = 0;
        const char* sense = ".T.";
        if (const auto* pl = std::get_if<Plane3D>(&f.surface)) {
            auto [u, _v] = orthonormal_basis(pl->normal);
            const auto op = alloc(); s << "#" << op << "=CARTESIAN_POINT('',(" << pl->origin.x << "," << pl->origin.y << "," << pl->origin.z << "));\n";
            const auto zd = alloc(); s << "#" << zd << "=DIRECTION('',(" << pl->normal.x << "," << pl->normal.y << "," << pl->normal.z << "));\n";
            const auto xd = alloc(); s << "#" << xd << "=DIRECTION('',(" << u.x << "," << u.y << "," << u.z << "));\n";
            const auto ax = alloc(); s << "#" << ax << "=AXIS2_PLACEMENT_3D('',#" << op << ",#" << zd << ",#" << xd << ");\n";
            sid = alloc(); s << "#" << sid << "=PLANE('',#" << ax << ");\n";
        } else if (const auto* cyl = std::get_if<Cylinder3D>(&f.surface)) {
            const auto op = alloc(); s << "#" << op << "=CARTESIAN_POINT('',(" << cyl->origin.x << "," << cyl->origin.y << "," << cyl->origin.z << "));\n";
            const auto zd = alloc(); s << "#" << zd << "=DIRECTION('',(" << cyl->axis.x << "," << cyl->axis.y << "," << cyl->axis.z << "));\n";
            const auto xd = alloc(); s << "#" << xd << "=DIRECTION('',(" << cyl->ref_x.x << "," << cyl->ref_x.y << "," << cyl->ref_x.z << "));\n";
            const auto ax = alloc(); s << "#" << ax << "=AXIS2_PLACEMENT_3D('',#" << op << ",#" << zd << ",#" << xd << ");\n";
            sid = alloc(); s << "#" << sid << "=CYLINDRICAL_SURFACE('',#" << ax << "," << cyl->radius << ");\n";
            sense = cyl->inward ? ".F." : ".T.";
        } else if (const auto* cone = std::get_if<Cone3D>(&f.surface)) {
            const double semi = std::atan2(cone->r_top - cone->r_bottom, cone->height);
            const auto op = alloc(); s << "#" << op << "=CARTESIAN_POINT('',(" << cone->origin.x << "," << cone->origin.y << "," << cone->origin.z << "));\n";
            const auto zd = alloc(); s << "#" << zd << "=DIRECTION('',(" << cone->axis.x << "," << cone->axis.y << "," << cone->axis.z << "));\n";
            const auto xd = alloc(); s << "#" << xd << "=DIRECTION('',(" << cone->ref_x.x << "," << cone->ref_x.y << "," << cone->ref_x.z << "));\n";
            const auto ax = alloc(); s << "#" << ax << "=AXIS2_PLACEMENT_3D('',#" << op << ",#" << zd << ",#" << xd << ");\n";
            sid = alloc(); s << "#" << sid << "=CONICAL_SURFACE('',#" << ax << "," << cone->r_bottom << "," << semi << ");\n";
        }
        const auto af = alloc();
        s << "#" << af << "=ADVANCED_FACE('',(";
        for (std::size_t i = 0; i < bnd_ids.size(); ++i) s << (i ? "," : "") << "#" << bnd_ids[i];
        s << "),#" << sid << "," << sense << ");\n";
        af_ids.push_back(af);
    }

    const auto shell = alloc();
    s << "#" << shell << "=CLOSED_SHELL('',(";
    for (std::size_t i = 0; i < af_ids.size(); ++i) s << (i ? "," : "") << "#" << af_ids[i];
    s << "));\n";
    const auto brep = alloc();
    s << "#" << brep << "=MANIFOLD_SOLID_BREP('" << part_name << "',#" << shell << ");\n";
    const auto rep = alloc();
    s << "#" << rep << "=ADVANCED_BREP_SHAPE_REPRESENTATION('" << part_name << "',(#" << brep << "),#" << geom_ctx << ");\n";
    s << "ENDSEC;\nEND-ISO-10303-21;\n";
    return s.str();
}

struct StepValidationReport {
    bool valid{false};
    std::string message;
    std::size_t entity_count{0};
    std::size_t reference_count{0};
};

inline StepValidationReport validate_step_ap242(const std::string& step_text) {
    StepValidationReport rep;
    if (step_text.find("ISO-10303-21;") == std::string::npos ||
        step_text.find("END-ISO-10303-21;") == std::string::npos ||
        step_text.find("MANIFOLD_SOLID_BREP") == std::string::npos) {
        rep.message = "Missing ISO-10303-21 envelope or MANIFOLD_SOLID_BREP";
        return rep;
    }
    std::set<std::size_t> defined_ids;
    std::vector<std::size_t> referenced_ids;
    std::istringstream iss(step_text);
    std::string line;
    bool in_data = false;
    while (std::getline(iss, line)) {
        if (line == "DATA;") { in_data = true; continue; }
        if (line == "ENDSEC;") { in_data = false; continue; }
        if (!in_data || line.empty()) continue;
        if (line[0] != '#' || line.back() != ';') { rep.message = "Malformed entity: " + line; return rep; }
        int depth = 0;
        for (char ch : line) {
            if (ch == '(') ++depth;
            else if (ch == ')') --depth;
            if (depth < 0) { rep.message = "Unbalanced parens"; return rep; }
        }
        if (depth != 0) { rep.message = "Unclosed parens"; return rep; }
        const auto eq = line.find('=');
        if (eq == std::string::npos) { rep.message = "Missing '='"; return rep; }
        const std::size_t id = std::stoull(line.substr(1, eq - 1));
        if (!defined_ids.insert(id).second) { rep.message = "Duplicate ID"; return rep; }
        for (std::size_t i = eq + 1; i < line.size(); ++i) {
            if (line[i] == '#') {
                std::size_t j = i + 1;
                while (j < line.size() && std::isdigit(static_cast<unsigned char>(line[j]))) ++j;
                if (j > i + 1) {
                    referenced_ids.push_back(std::stoull(line.substr(i + 1, j - (i + 1))));
                    i = j - 1;
                }
            }
        }
    }
    for (std::size_t ref : referenced_ids) {
        if (defined_ids.find(ref) == defined_ids.end()) {
            rep.message = "Dangling ref #" + std::to_string(ref);
            return rep;
        }
    }
    rep.valid = true;
    rep.message = "OK";
    rep.entity_count = defined_ids.size();
    rep.reference_count = referenced_ids.size();
    return rep;
}

} // namespace tcad
