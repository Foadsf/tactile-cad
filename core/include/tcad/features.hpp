#pragma once

#include "tcad/brep.hpp"
#include "tcad/math.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <stdexcept>
#include <vector>

namespace tcad {

/// Closed-form exact volume (mm^3) of a revolved (r, z) polygon (Pappus-Guldinus / frustum sum).
inline double exact_revolve_volume_mm3(const std::vector<Vec2>& rz_ccw) {
    double vol = 0.0;
    const std::size_t n = rz_ccw.size();
    for (std::size_t i = 0; i < n; ++i) {
        const Vec2& a = rz_ccw[i];
        const Vec2& b = rz_ccw[(i + 1) % n];
        // Oriented CCW in (r, z): upward outer edges (+dz) contribute positive volume, downward inner edges (-dz) subtract
        vol += (kPi / 3.0) * (b.y - a.y) * (a.x * a.x + a.x * b.x + b.x * b.x);
    }
    return std::abs(vol);
}

/// Closed-form exact surface area (mm^2) of a revolved (r, z) polygon.
inline double exact_revolve_surface_area_mm2(const std::vector<Vec2>& rz_ccw) {
    double area = 0.0;
    const std::size_t n = rz_ccw.size();
    for (std::size_t i = 0; i < n; ++i) {
        const Vec2& a = rz_ccw[i];
        const Vec2& b = rz_ccw[(i + 1) % n];
        const double slant = a.dist(b);
        area += kPi * (a.x + b.x) * slant;
    }
    return area;
}

/// Builds an exact analytic 360-degree Revolved Solid (genus=1 axisymmetric ring/flange/hub)
/// from a closed 2D (r, z) profile with r > 0 on an arbitrary 3D Workplane3D.
/// Generates exact Plane3D (annular), Cylinder3D (vertical), and Cone3D (tapered) faces
/// with verified DCEL half-edge 2-manifold topology.
inline Solid revolve_profile_on_workplane(
    std::uint32_t feature_id,
    const Workplane3D& wp,
    std::vector<Vec2> rz_profile,
    double chord_tol_mm = 0.05)
{
    if (rz_profile.size() < 3) throw std::runtime_error("Revolve profile requires >= 3 (r, z) points");
    for (const auto& p : rz_profile) {
        if (p.x <= 1e-4) throw std::runtime_error("Revolve profile vertices must have r > 0 (use small bore or > 0)");
    }
    if (polygon_signed_area_2d(rz_profile) < 0.0) {
        std::reverse(rz_profile.begin(), rz_profile.end());
    }

    const std::size_t n = rz_profile.size();
    Solid s;
    s.feature_id = feature_id;
    s.workplane = wp;
    s.genus = 1; // r > 0 everywhere => exact torus-genus-1 manifold

    // 1. Seam vertices (theta = 0): v[0..n)
    for (std::size_t i = 0; i < n; ++i) {
        s.vertices.push_back({
            static_cast<std::uint32_t>(i + 1),
            {feature_id, TopoKind::Vertex, OriginKind::GenericVertex, static_cast<std::uint32_t>(i)},
            wp.to_world(rz_profile[i].x, 0.0, rz_profile[i].y)
        });
    }

    // 2. Edges: [0..n) latitude circles, [n..2n) seam meridian lines
    for (std::size_t i = 0; i < n; ++i) {
        s.edges.push_back({
            static_cast<std::uint32_t>(s.edges.size() + 1),
            {feature_id, TopoKind::Edge, OriginKind::TopEdge, static_cast<std::uint32_t>(i)},
            i, i,
            Circle3D{wp.to_world(0.0, 0.0, rz_profile[i].y), wp.normal, wp.u, rz_profile[i].x},
            false
        });
    }
    for (std::size_t i = 0; i < n; ++i) {
        const std::size_t j = (i + 1) % n;
        s.edges.push_back({
            static_cast<std::uint32_t>(s.edges.size() + 1),
            {feature_id, TopoKind::Edge, OriginKind::HoleSeam, static_cast<std::uint32_t>(i)},
            i, j,
            Line3D{s.vertices[i].pos, s.vertices[j].pos},
            true
        });
    }

    auto add_he = [&](std::size_t ei, bool fwd, std::size_t fi) -> std::size_t {
        const auto& e = s.edges[ei];
        const std::size_t hi = s.half_edges.size();
        s.half_edges.push_back({ei, fwd, fwd ? e.v0 : e.v1, fwd ? e.v1 : e.v0, kInvalidIdx, kInvalidIdx, kInvalidIdx, kInvalidIdx, fi});
        return hi;
    };

    // 3. Revolved analytic faces: one per profile segment (i -> j)
    for (std::size_t i = 0; i < n; ++i) {
        const std::size_t j = (i + 1) % n;
        const Vec2& a = rz_profile[i];
        const Vec2& b = rz_profile[j];
        const double dr = b.x - a.x;
        const double dz = b.y - a.y;
        const std::size_t fi = s.faces.size();

        BRepFace f;
        f.id = static_cast<std::uint32_t>(fi + 1);

        if (std::abs(dz) < 1e-9) {
            // Horizontal annular planar face! Outward normal is +wp.normal if dr < 0, else -wp.normal.
            const Vec3 fn = (dr < 0.0) ? wp.normal : -wp.normal;
            f.key = {feature_id, TopoKind::Face, OriginKind::RevolvePlane, static_cast<std::uint32_t>(i)};
            f.surface = Plane3D{wp.to_world(0.0, 0.0, a.y), fn};

            const double r_out = std::max(a.x, b.x);
            const double r_in  = std::min(a.x, b.x);
            const std::size_t segs = std::max<std::size_t>(24, arc_segment_count(r_out, kTau, chord_tol_mm));
            f.poly_boundary_override.reserve(segs);
            std::vector<Vec3> inner_ring;
            inner_ring.reserve(segs);
            for (std::size_t k = 0; k < segs; ++k) {
                const double ang = kTau * (static_cast<double>(k) / static_cast<double>(segs));
                f.poly_boundary_override.push_back(wp.to_world(r_out * std::cos(ang), r_out * std::sin(ang), a.y));
                inner_ring.push_back(wp.to_world(r_in * std::cos(ang), r_in * std::sin(ang), a.y));
            }
            f.hole_boundaries_override.push_back(std::move(inner_ring));
        } else if (std::abs(dr) < 1e-9) {
            // Vertical cylindrical wall!
            const bool inward = (dz < 0.0);
            const double z0 = std::min(a.y, b.y);
            const double z1 = std::max(a.y, b.y);
            f.key = {feature_id, TopoKind::Face, OriginKind::RevolveCylinder, static_cast<std::uint32_t>(i)};
            f.surface = Cylinder3D{wp.origin, wp.normal, wp.u, a.x, inward, 0.0, kTau, z0, z1};
        } else {
            // Sloped conical frustum wall!
            const bool inward = (dz < 0.0);
            const double z0 = std::min(a.y, b.y);
            const double z1 = std::max(a.y, b.y);
            const double r0 = (a.y < b.y) ? a.x : b.x;
            const double r1 = (a.y < b.y) ? b.x : a.x;
            f.key = {feature_id, TopoKind::Face, OriginKind::RevolveCone, static_cast<std::uint32_t>(i)};
            f.surface = Cone3D{wp.to_world(0.0, 0.0, z0), wp.normal, wp.u, r0, r1, z1 - z0, inward};
        }

        // Slit-loop half-edges: (c_i rev) -> (s_i fwd) -> (c_j fwd) -> (s_i rev)
        BRepLoop lp{fi, true, {add_he(i, false, fi), add_he(n + i, true, fi), add_he(j, true, fi), add_he(n + i, false, fi)}};
        f.loops.push_back(s.loops.size());
        s.loops.push_back(std::move(lp));
        s.faces.push_back(std::move(f));
    }

    s.finalize_half_edges();
    return s;
}

/// Computes the exact local right-handed Workplane3D on any planar face of a Solid.
inline Workplane3D workplane_from_face(const Solid& solid, std::size_t face_idx) {
    if (face_idx >= solid.faces.size()) throw std::runtime_error("Invalid host face index");
    const auto& f = solid.faces[face_idx];
    const auto* pl = std::get_if<Plane3D>(&f.surface);
    if (!pl) throw std::runtime_error("Sketch-on-face requires a planar host face");
    // For CapTop / CapBottom of an extruded solid, align directly with the solid's workplane U/V for clean coordinates
    if (f.key.origin == OriginKind::CapTop) {
        return {solid.workplane.to_world(0.0, 0.0, solid.height_mm), solid.workplane.u, solid.workplane.v, solid.workplane.normal};
    }
    if (f.key.origin == OriginKind::CapBottom) {
        return {solid.workplane.origin, solid.workplane.u, -solid.workplane.v, -solid.workplane.normal};
    }
    return Workplane3D::from_origin_normal(pl->origin, pl->normal);
}

/// Applies an exact manifold Face Boss (is_cut = false, outward +depth) OR
/// Blind Pocket (is_cut = true, inward -depth) onto ANY planar face of `solid`.
/// Supports mixed LineSeg2D + ArcSeg2D profiles (polygons, rounded pockets, circular bosses/pockets!).
/// Preserves strict DCEL 2-manifold topology and generalized Euler-Poincare (Delta V-E+F == +1 == Delta r).
inline void apply_face_boss_or_pocket(
    Solid& solid,
    std::uint32_t feature_id,
    std::size_t host_face_idx,
    const std::vector<ProfileSegment2D>& profile_2d_ccw,
    double depth_mm,
    bool is_cut,
    double chord_tol_mm = 0.05)
{
    if (host_face_idx >= solid.faces.size()) throw std::runtime_error("Invalid host face index");
    if (profile_2d_ccw.size() < 2) throw std::runtime_error("Face feature requires closed profile (>= 2 segments)");
    if (depth_mm <= 1e-6) throw std::runtime_error("Feature depth must be positive");

    const Workplane3D fwp = workplane_from_face(solid, host_face_idx);
    const double signed_z = is_cut ? -depth_mm : depth_mm;
    const std::size_t m = profile_2d_ccw.size();

    // Ensure host face has explicit outer boundary & existing holes populated before adding new inner loop
    {
        auto& hf = solid.faces[host_face_idx];
        if (hf.poly_boundary_override.empty()) {
            const auto& outer_lp = solid.loops[hf.loops[0]];
            for (std::size_t hi : outer_lp.half_edges) {
                const auto& he = solid.half_edges[hi];
                auto pts = sample_curve3d(solid.edges[he.edge].curve, chord_tol_mm);
                if (!he.forward) std::reverse(pts.begin(), pts.end());
                if (!pts.empty()) pts.pop_back();
                for (const auto& p : pts) hf.poly_boundary_override.push_back(p);
            }
            for (std::size_t li_idx = 1; li_idx < hf.loops.size(); ++li_idx) {
                std::vector<Vec3> hring;
                for (std::size_t hi : solid.loops[hf.loops[li_idx]].half_edges) {
                    const auto& he = solid.half_edges[hi];
                    auto pts = sample_curve3d(solid.edges[he.edge].curve, chord_tol_mm);
                    if (!he.forward) std::reverse(pts.begin(), pts.end());
                    if (!pts.empty()) pts.pop_back();
                    for (const auto& p : pts) hring.push_back(p);
                }
                if (hring.size() >= 3) hf.hole_boundaries_override.push_back(std::move(hring));
            }
        }
    }

    // 1. Add base vertices (on host face) and end vertices (at signed_z)
    const std::size_t v_base = solid.vertices.size();
    for (std::size_t i = 0; i < m; ++i) {
        solid.vertices.push_back({
            static_cast<std::uint32_t>(solid.vertices.size() + 1),
            {feature_id, TopoKind::Vertex, OriginKind::BottomVertex, static_cast<std::uint32_t>(i)},
            fwp.to_world(seg_start(profile_2d_ccw[i]), 0.0)
        });
    }
    const std::size_t v_end = solid.vertices.size();
    for (std::size_t i = 0; i < m; ++i) {
        solid.vertices.push_back({
            static_cast<std::uint32_t>(solid.vertices.size() + 1),
            {feature_id, TopoKind::Vertex, OriginKind::TopVertex, static_cast<std::uint32_t>(i)},
            fwp.to_world(seg_start(profile_2d_ccw[i]), signed_z)
        });
    }

    // 2. Add edges: base [e_base..+m), end [e_end..+m), vertical [e_vert..+m)
    const std::size_t e_base = solid.edges.size();
    for (std::size_t i = 0; i < m; ++i) {
        solid.edges.push_back({
            static_cast<std::uint32_t>(solid.edges.size() + 1),
            {feature_id, TopoKind::Edge, OriginKind::BottomEdge, static_cast<std::uint32_t>(i)},
            v_base + i, v_base + ((i + 1) % m),
            profile_seg_to_curve3d(profile_2d_ccw[i], fwp, 0.0), false
        });
    }
    const std::size_t e_end = solid.edges.size();
    for (std::size_t i = 0; i < m; ++i) {
        solid.edges.push_back({
            static_cast<std::uint32_t>(solid.edges.size() + 1),
            {feature_id, TopoKind::Edge, OriginKind::TopEdge, static_cast<std::uint32_t>(i)},
            v_end + i, v_end + ((i + 1) % m),
            profile_seg_to_curve3d(profile_2d_ccw[i], fwp, signed_z), false
        });
    }
    const std::size_t e_vert = solid.edges.size();
    for (std::size_t i = 0; i < m; ++i) {
        solid.edges.push_back({
            static_cast<std::uint32_t>(solid.edges.size() + 1),
            {feature_id, TopoKind::Edge, OriginKind::VerticalEdge, static_cast<std::uint32_t>(i)},
            v_base + i, v_end + i,
            Line3D{solid.vertices[v_base + i].pos, solid.vertices[v_end + i].pos}, false
        });
    }

    auto add_he = [&](std::size_t ei, bool fwd, std::size_t fi) -> std::size_t {
        const auto& e = solid.edges[ei];
        const std::size_t hi = solid.half_edges.size();
        solid.half_edges.push_back({ei, fwd, fwd ? e.v0 : e.v1, fwd ? e.v1 : e.v0, kInvalidIdx, kInvalidIdx, kInvalidIdx, kInvalidIdx, fi});
        return hi;
    };

    // 3. Add inner hole loop (CW = reverse base edges) to host face
    {
        BRepLoop host_inner{host_face_idx, false, {}};
        for (std::size_t i = m; i-- > 0;) host_inner.half_edges.push_back(add_he(e_base + i, false, host_face_idx));
        const std::size_t li = solid.loops.size();
        solid.loops.push_back(std::move(host_inner));
        solid.faces[host_face_idx].loops.push_back(li);

        // Add sampled 3D inner ring to host face for Eberly triangulation
        const auto sampled_2d = sample_profile_2d(profile_2d_ccw, chord_tol_mm);
        std::vector<Vec3> ring_3d;
        ring_3d.reserve(sampled_2d.size());
        for (const auto& p : sampled_2d) ring_3d.push_back(fwp.to_world(p, 0.0));
        solid.faces[host_face_idx].hole_boundaries_override.push_back(std::move(ring_3d));
    }

    // 4. Add M side walls (outward for boss, inward for blind pocket)
    const double h0 = is_cut ? -depth_mm : 0.0;
    const double h1 = is_cut ? 0.0 : depth_mm;
    for (std::size_t i = 0; i < m; ++i) {
        const std::size_t j = (i + 1) % m;
        const std::size_t fi = solid.faces.size();
        BRepFace wall;
        wall.id = static_cast<std::uint32_t>(fi + 1);
        wall.key = {feature_id, TopoKind::Face, is_cut ? OriginKind::PocketWall : OriginKind::BossWall, static_cast<std::uint32_t>(i)};

        if (const auto* l = std::get_if<LineSeg2D>(&profile_2d_ccw[i])) {
            const Vec3 d = fwp.dir_to_world(l->end - l->start);
            const Vec3 n_boss = d.cross(fwp.normal).norm();
            wall.surface = Plane3D{fwp.to_world(l->start, 0.0), is_cut ? -n_boss : n_boss};
            if (!is_cut) {
                wall.poly_boundary_override = {
                    fwp.to_world(l->start, 0.0), fwp.to_world(l->end, 0.0),
                    fwp.to_world(l->end, signed_z), fwp.to_world(l->start, signed_z)
                };
            } else {
                wall.poly_boundary_override = {
                    fwp.to_world(l->start, 0.0), fwp.to_world(l->start, signed_z),
                    fwp.to_world(l->end, signed_z), fwp.to_world(l->end, 0.0)
                };
            }
        } else {
            const auto& a = std::get<ArcSeg2D>(profile_2d_ccw[i]);
            const bool inward = (a.sweep_angle < 0.0) ^ is_cut;
            wall.surface = Cylinder3D{fwp.to_world(a.center, 0.0), fwp.normal, fwp.u, a.radius, inward, a.start_angle, a.sweep_angle, h0, h1};
        }

        BRepLoop wlp{fi, true, {
            add_he(e_base + i, true, fi),
            add_he(e_vert + j, true, fi),
            add_he(e_end + i, false, fi),
            add_he(e_vert + i, false, fi)
        }};
        wall.loops.push_back(solid.loops.size());
        solid.loops.push_back(std::move(wlp));
        solid.faces.push_back(std::move(wall));
    }

    // 5. Add End Cap (BossCap at +depth or PocketFloor at -depth, both facing +fwp.normal!)
    {
        const std::size_t fi = solid.faces.size();
        BRepFace cap;
        cap.id = static_cast<std::uint32_t>(fi + 1);
        cap.key = {feature_id, TopoKind::Face, is_cut ? OriginKind::PocketFloor : OriginKind::BossCap, 0};
        cap.surface = Plane3D{fwp.to_world(0.0, 0.0, signed_z), fwp.normal};
        const auto sampled_2d = sample_profile_2d(profile_2d_ccw, chord_tol_mm);
        cap.poly_boundary_override.reserve(sampled_2d.size());
        for (const auto& p : sampled_2d) cap.poly_boundary_override.push_back(fwp.to_world(p, signed_z));

        BRepLoop clp{fi, true, {}};
        for (std::size_t i = 0; i < m; ++i) clp.half_edges.push_back(add_he(e_end + i, true, fi));
        cap.loops.push_back(solid.loops.size());
        solid.loops.push_back(std::move(clp));
        solid.faces.push_back(std::move(cap));
    }

    solid.finalize_half_edges();
}

/// Helper: creates a 2-arc closed circular ProfileSegment2D (exact Cylinder3D boss or pocket!).
inline std::vector<ProfileSegment2D> make_circle_profile_2d(const Vec2& center, double radius) {
    return {
        ArcSeg2D{center, radius, 0.0, kPi},
        ArcSeg2D{center, radius, kPi, kPi}
    };
}

/// Helper: creates a CCW rectangular ProfileSegment2D with optional corner fillet radius.
inline std::vector<ProfileSegment2D> make_rect_profile_2d(double x0, double y0, double w, double h, double corner_r = 0.0) {
    std::vector<Vec2> rect = {{x0, y0}, {x0 + w, y0}, {x0 + w, y0 + h}, {x0, y0 + h}};
    std::vector<std::pair<std::size_t, double>> radii;
    if (corner_r > 1e-6) radii = {{0, corner_r}, {1, corner_r}, {2, corner_r}, {3, corner_r}};
    return fillet_polygon_corners(rect, radii, false);
}

/// Exact inward polygon miter offset (positive `offset_mm` shrinks a CCW polygon inward).
inline std::vector<Vec2> offset_polygon_inward_2d(const std::vector<Vec2>& poly_ccw, double offset_mm) {
    const std::size_t n = poly_ccw.size();
    if (n < 3) throw std::runtime_error("Polygon offset requires >= 3 vertices");
    std::vector<Vec2> out;
    out.reserve(n);
    for (std::size_t i = 0; i < n; ++i) {
        const Vec2& p_prev = poly_ccw[(i + n - 1) % n];
        const Vec2& p      = poly_ccw[i];
        const Vec2& p_next = poly_ccw[(i + 1) % n];
        const Vec2 d1 = (p - p_prev).norm();
        const Vec2 d2 = (p_next - p).norm();
        const Vec2 n1 = d1.perp_ccw(); // inward left normal for CCW polygon
        const Vec2 n2 = d2.perp_ccw();
        const Vec2 bis = (n1 + n2);
        const double denom = 1.0 + n1.dot(n2);
        if (denom < 1e-6) {
            out.push_back(p + n1 * offset_mm);
        } else {
            out.push_back(p + bis * (offset_mm / denom));
        }
    }
    if (polygon_signed_area_2d(out) <= 1e-6) {
        throw std::runtime_error("Shell wall thickness too large for profile");
    }
    return out;
}

/// Hollows an extruded solid from CapTop with uniform `wall_thickness_mm`, preserving concentric
/// corner fillets on the inner cavity walls and maintaining verified DCEL 2-manifold topology.
inline void apply_shell_top_open(
    Solid& solid,
    std::uint32_t feature_id,
    const std::vector<Vec2>& base_poly_ccw,
    const std::vector<std::pair<std::size_t, double>>& base_corner_radii,
    double wall_thickness_mm,
    double chord_tol_mm = 0.05)
{
    if (wall_thickness_mm <= 1e-4 || wall_thickness_mm >= solid.height_mm - 1e-4) {
        throw std::runtime_error("Shell wall thickness must lie strictly inside (0, height)");
    }
    const auto inner_poly = offset_polygon_inward_2d(base_poly_ccw, wall_thickness_mm);
    const std::size_t n = base_poly_ccw.size();
    std::vector<std::pair<std::size_t, double>> inner_radii;
    for (const auto& [idx, r] : base_corner_radii) {
        if (idx >= n || r <= 1e-6) continue;
        const Vec2& p_prev = base_poly_ccw[(idx + n - 1) % n];
        const Vec2& p      = base_poly_ccw[idx];
        const Vec2& p_next = base_poly_ccw[(idx + 1) % n];
        const bool is_convex = ((p - p_prev).cross(p_next - p) > 0.0);
        const double r_in = is_convex ? (r - wall_thickness_mm) : (r + wall_thickness_mm);
        if (r_in > 0.25) inner_radii.emplace_back(idx, r_in);
    }
    const auto inner_segs = fillet_polygon_corners(inner_poly, inner_radii, false);
    // Find CapTop face index
    std::size_t cap_top_idx = kInvalidIdx;
    for (std::size_t i = 0; i < solid.faces.size(); ++i) {
        if (solid.faces[i].key.origin == OriginKind::CapTop) { cap_top_idx = i; break; }
    }
    if (cap_top_idx == kInvalidIdx) throw std::runtime_error("CapTop face not found for shell");
    apply_face_boss_or_pocket(solid, feature_id, cap_top_idx, inner_segs, solid.height_mm - wall_thickness_mm, true, chord_tol_mm);
}

} // namespace tcad
