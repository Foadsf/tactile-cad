#include "document_session.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <unordered_map>

namespace tcad_studio {

namespace {

tcad::ProjectDocument make_example_doc(int idx) {
    tcad::ProjectDocument doc;
    doc.schema_version = "1.4";
    auto make_rect_sketch = [](double x, double y, double w, double h) {
        tcad::SketchData sk;
        sk.plane_mode = "XY";
        sketch_add_rect(sk, x, y, w, h, true, true);
        return sk;
    };
    auto make_circle_sketch = [](double cx, double cy, double r) {
        tcad::SketchData sk;
        sk.plane_mode = "XY";
        sketch_add_circle(sk, cx, cy, r, true, true);
        return sk;
    };
    auto make_poly_sketch = [](const std::vector<tcad::Vec2>& pts) {
        tcad::SketchData sk;
        sk.plane_mode = "XZ";
        for (std::size_t i = 0; i < pts.size(); ++i) {
            const auto& a = pts[i];
            const auto& b = pts[(i + 1) % pts.size()];
            sketch_add_line(sk, a.x, a.y, b.x, b.y, 0.05);
        }
        return sk;
    };

    if (idx == 0) {
        doc.name = "SensorHousing";
        tcad::FeatureNode base; base.id = 1; base.type = tcad::FeatureType::BaseExtrude; base.name = "Base Plate 80x50x18";
        base.profile_pts = {{0, 0}, {80, 0}, {80, 50}, {0, 50}}; base.height_or_depth = 18.0;
        base.has_sketch = true; base.sketch = make_rect_sketch(0, 0, 80, 50);
        doc.features.push_back(base);
        tcad::FeatureNode fil; fil.id = 2; fil.type = tcad::FeatureType::CornerFillet; fil.name = "Corner Fillets R6";
        fil.edge_filter_mode = "all_vertical";
        fil.radius = 6.0;
        fil.corner_radii = {{0, 6.0}, {1, 6.0}, {2, 6.0}, {3, 6.0}};
        doc.features.push_back(fil);
        tcad::FeatureNode h1; h1.id = 3; h1.type = tcad::FeatureType::ThroughHole; h1.name = "Mount Bore Left R4";
        h1.circle_center = {12.0, 25.0}; h1.radius = 4.0;
        h1.has_sketch = true; h1.sketch = make_circle_sketch(12.0, 25.0, 4.0);
        doc.features.push_back(h1);
        tcad::FeatureNode h2; h2.id = 4; h2.type = tcad::FeatureType::ThroughHole; h2.name = "Mount Bore Right R4";
        h2.circle_center = {68.0, 25.0}; h2.radius = 4.0;
        h2.has_sketch = true; h2.sketch = make_circle_sketch(68.0, 25.0, 4.0);
        doc.features.push_back(h2);
        tcad::FeatureNode pocket; pocket.id = 5; pocket.type = tcad::FeatureType::FacePocket; pocket.name = "PCB Cavity Pocket";
        pocket.host_face_tag = "CapTop"; pocket.profile_pts = {{24, 12}, {56, 12}, {56, 38}, {24, 38}};
        pocket.corner_radius = 3.0; pocket.height_or_depth = 8.0;
        pocket.has_sketch = true; pocket.sketch = make_rect_sketch(24, 12, 32, 26);
        doc.features.push_back(pocket);
        tcad::FeatureNode pin; pin.id = 6; pin.type = tcad::FeatureType::FaceBoss; pin.name = "PCB Standoff Pin";
        pin.host_face_tag = "PocketFloor:5"; pin.is_circle_profile = true;
        pin.circle_center = {40.0, 25.0}; pin.radius = 3.5; pin.height_or_depth = 5.0;
        pin.has_sketch = true; pin.sketch = make_circle_sketch(40.0, 25.0, 3.5);
        doc.features.push_back(pin);
    } else if (idx == 1) {
        doc.name = "TurnedFlange";
        tcad::FeatureNode rev; rev.id = 1; rev.type = tcad::FeatureType::BaseRevolve; rev.name = "Stepped Flange Revolve";
        rev.profile_pts = {{10, 0}, {32, 0}, {32, 6}, {22, 6}, {18, 22}, {10, 22}};
        rev.revolve_angle_deg = 360.0;
        rev.has_sketch = true; rev.sketch = make_poly_sketch(rev.profile_pts);
        doc.features.push_back(rev);
    } else {
        doc.name = "ShelledEnclosure";
        tcad::FeatureNode base; base.id = 1; base.type = tcad::FeatureType::BaseExtrude; base.name = "Box 60x40x20";
        base.profile_pts = {{0, 0}, {60, 0}, {60, 40}, {0, 40}}; base.height_or_depth = 20.0;
        base.has_sketch = true; base.sketch = make_rect_sketch(0, 0, 60, 40);
        doc.features.push_back(base);
        tcad::FeatureNode fil; fil.id = 2; fil.type = tcad::FeatureType::CornerFillet; fil.name = "Corner Fillets R6";
        fil.edge_filter_mode = "all_vertical";
        fil.radius = 6.0;
        fil.corner_radii = {{0, 6.0}, {1, 6.0}, {2, 6.0}, {3, 6.0}};
        doc.features.push_back(fil);
        tcad::FeatureNode sh; sh.id = 3; sh.type = tcad::FeatureType::Shell; sh.name = "Shell Wall 2.5mm";
        sh.wall_thickness = 2.5;
        doc.features.push_back(sh);
    }
    doc.rollback_count = doc.features.size();
    return doc;
}

tcad::SketchPointData* find_pt(tcad::SketchData& sk, std::uint32_t id) {
    for (auto& p : sk.points) if (p.id == id) return &p;
    return nullptr;
}

} // namespace

std::uint32_t sketch_next_point_id(const tcad::SketchData& sk) {
    std::uint32_t m = 0;
    for (const auto& p : sk.points) m = std::max(m, p.id);
    return m + 1;
}

std::uint32_t sketch_next_entity_id(const tcad::SketchData& sk) {
    std::uint32_t m = 0;
    for (const auto& e : sk.entities) m = std::max(m, e.id);
    return m + 1;
}

std::uint32_t sketch_next_constraint_id(const tcad::SketchData& sk) {
    std::uint32_t m = 0;
    for (const auto& c : sk.constraints) m = std::max(m, c.id);
    return m + 1;
}

std::uint32_t sketch_add_rect(tcad::SketchData& sk, double x, double y, double w, double h, bool dim_size, bool dim_pos) {
    const std::uint32_t p0 = sketch_next_point_id(sk);
    sk.points.push_back({p0,     x,     y,     dim_pos});
    sk.points.push_back({p0 + 1, x + w, y,     false});
    sk.points.push_back({p0 + 2, x + w, y + h, false});
    sk.points.push_back({p0 + 3, x,     y + h, false});
    tcad::SketchEntityData ent;
    ent.id = sketch_next_entity_id(sk);
    ent.kind = "Rect";
    ent.p0 = p0; ent.p1 = p0 + 1; ent.p2 = p0 + 2; ent.p3 = p0 + 3;
    ent.has_dim_size = dim_size;
    ent.dim_size = w;
    ent.has_dim_height = dim_size;
    ent.dim_height = h;
    ent.has_dim_pos = dim_pos;
    ent.dim_x = x;
    ent.dim_y = y;
    sk.entities.push_back(ent);
    return ent.id;
}

std::uint32_t sketch_add_circle(tcad::SketchData& sk, double cx, double cy, double r, bool dim_size, bool dim_pos) {
    const std::uint32_t pc = sketch_next_point_id(sk);
    sk.points.push_back({pc, cx, cy, dim_pos});
    tcad::SketchEntityData ent;
    ent.id = sketch_next_entity_id(sk);
    ent.kind = "Circle";
    ent.p0 = pc;
    ent.radius = std::max(0.1, r);
    ent.has_dim_size = dim_size;
    ent.dim_size = 2.0 * ent.radius; // diameter
    ent.has_dim_pos = dim_pos;
    ent.dim_x = cx;
    ent.dim_y = cy;
    sk.entities.push_back(ent);
    return ent.id;
}

std::uint32_t sketch_add_line(tcad::SketchData& sk, double x0, double y0, double x1, double y1, double snap_tol_mm) {
    auto find_or_add = [&](double x, double y) -> std::uint32_t {
        std::uint32_t best_id = 0;
        double best_d = snap_tol_mm;
        for (const auto& p : sk.points) {
            const double d = std::hypot(p.x - x, p.y - y);
            if (d <= best_d) { best_d = d; best_id = p.id; }
        }
        if (best_id != 0) return best_id;
        const std::uint32_t nid = sketch_next_point_id(sk);
        sk.points.push_back({nid, x, y, false});
        return nid;
    };
    const std::uint32_t a = find_or_add(x0, y0);
    const std::uint32_t b = find_or_add(x1, y1);
    if (a == b) return 0;
    tcad::SketchEntityData ent;
    ent.id = sketch_next_entity_id(sk);
    ent.kind = "Line";
    ent.p0 = a;
    ent.p1 = b;
    sk.entities.push_back(ent);
    return ent.id;
}

std::uint32_t sketch_add_arc(tcad::SketchData& sk, double x0, double y0, double x1, double y1, double xm, double ym, double snap_tol_mm) {
    auto find_or_add = [&](double x, double y) -> std::uint32_t {
        std::uint32_t best_id = 0;
        double best_d = snap_tol_mm;
        for (const auto& p : sk.points) {
            const double d = std::hypot(p.x - x, p.y - y);
            if (d <= best_d) { best_d = d; best_id = p.id; }
        }
        if (best_id != 0) return best_id;
        const std::uint32_t nid = sketch_next_point_id(sk);
        sk.points.push_back({nid, x, y, false});
        return nid;
    };
    const std::uint32_t a = find_or_add(x0, y0);
    const std::uint32_t b = find_or_add(x1, y1);
    if (a == b) return 0;
    const auto* pa = find_pt(sk, a);
    const auto* pb = find_pt(sk, b);
    const double ax = pa ? pa->x : x0, ay = pa ? pa->y : y0;
    const double bx = pb ? pb->x : x1, by = pb ? pb->y : y1;

    // Circumcenter of (a, m, b)
    const double d = 2.0 * (ax * (ym - by) + xm * (by - ay) + bx * (ay - ym));
    double cx = 0.5 * (ax + bx), cy = 0.5 * (ay + by), rad = 0.5 * std::hypot(bx - ax, by - ay);
    if (std::fabs(d) > 1e-6) {
        const double a2 = ax * ax + ay * ay;
        const double m2 = xm * xm + ym * ym;
        const double b2 = bx * bx + by * by;
        cx = (a2 * (ym - by) + m2 * (by - ay) + b2 * (ay - ym)) / d;
        cy = (a2 * (bx - xm) + m2 * (ax - bx) + b2 * (xm - ax)) / d;
        rad = std::max(0.2, std::hypot(ax - cx, ay - cy));
    }
    const std::uint32_t pc = sketch_next_point_id(sk);
    sk.points.push_back({pc, cx, cy, false});
    const std::uint32_t pm = sketch_next_point_id(sk);
    sk.points.push_back({pm, xm, ym, false});

    tcad::SketchEntityData ent;
    ent.id = sketch_next_entity_id(sk);
    ent.kind = "Arc";
    ent.p0 = a;
    ent.p1 = b;
    ent.p2 = pc; // center
    ent.p3 = pm; // through/mid point
    ent.radius = rad;
    sk.entities.push_back(ent);
    return ent.id;
}

std::uint32_t sketch_add_slot(tcad::SketchData& sk, double x0, double y0, double x1, double y1, double radius, bool dim_size, bool dim_pos) {
    const std::uint32_t p0 = sketch_next_point_id(sk);
    sk.points.push_back({p0, x0, y0, dim_pos});
    sk.points.push_back({p0 + 1, x1, y1, false});
    tcad::SketchEntityData ent;
    ent.id = sketch_next_entity_id(sk);
    ent.kind = "Slot";
    ent.p0 = p0;
    ent.p1 = p0 + 1;
    ent.radius = std::max(0.2, radius);
    ent.has_dim_size = dim_size;
    ent.dim_size = std::max(0.5, std::hypot(x1 - x0, y1 - y0));
    ent.has_dim_height = dim_size;
    ent.dim_height = ent.radius;
    ent.has_dim_pos = dim_pos;
    ent.dim_x = x0;
    ent.dim_y = y0;
    sk.entities.push_back(ent);
    return ent.id;
}

bool sketch_update_slot(tcad::SketchData& sk, std::uint32_t ent_id, double length, double radius) {
    for (auto& e : sk.entities) {
        if (e.id == ent_id && e.kind == "Slot") {
            length = std::max(0.5, length);
            radius = std::max(0.2, radius);
            e.radius = radius;
            e.has_dim_size = true;
            e.dim_size = length;
            e.has_dim_height = true;
            e.dim_height = radius;
            auto* p0 = find_pt(sk, e.p0);
            auto* p1 = find_pt(sk, e.p1);
            if (p0 && p1) {
                double dx = p1->x - p0->x, dy = p1->y - p0->y;
                const double cur = std::hypot(dx, dy);
                if (cur > 1e-6) { dx /= cur; dy /= cur; } else { dx = 1.0; dy = 0.0; }
                p1->x = p0->x + dx * length;
                p1->y = p0->y + dy * length;
            }
            return true;
        }
    }
    return false;
}

bool sketch_update_arc_radius(tcad::SketchData& sk, std::uint32_t ent_id, double new_radius) {
    if (new_radius <= 0.1) return false;
    for (auto& e : sk.entities) {
        if (e.id == ent_id && e.kind == "Arc") {
            auto* p0 = find_pt(sk, e.p0);
            auto* p1 = find_pt(sk, e.p1);
            auto* pm = find_pt(sk, e.p3);
            if (!p0 || !p1 || !pm) return false;
            const double dx = p1->x - p0->x, dy = p1->y - p0->y;
            const double chord = std::hypot(dx, dy);
            if (chord < 1e-4) return false;
            const double r = std::max(new_radius, 0.5 * chord + 1e-3);
            const double mx = 0.5 * (p0->x + p1->x), my = 0.5 * (p0->y + p1->y);
            const double nx = -dy / chord, ny = dx / chord;
            const double side = ((pm->x - mx) * nx + (pm->y - my) * ny) >= 0.0 ? 1.0 : -1.0;
            const double sagitta = r - std::sqrt(std::max(0.0, r * r - 0.25 * chord * chord));
            pm->x = mx + side * nx * sagitta;
            pm->y = my + side * ny * sagitta;
            e.radius = r;
            e.has_dim_size = true;
            e.dim_size = r;
            return true;
        }
    }
    return false;
}

bool sketch_toggle_construction(tcad::SketchData& sk, std::uint32_t ent_id) {
    for (auto& e : sk.entities) {
        if (e.id == ent_id) {
            e.construction = !e.construction;
            return true;
        }
    }
    return false;
}

bool sketch_trim_at(tcad::SketchData& sk, const tcad::Vec2& click_uv) {
    std::unordered_map<std::uint32_t, tcad::Vec2> pmap;
    for (const auto& p : sk.points) pmap[p.id] = {p.x, p.y};
    // Find nearest line entity to click_uv
    std::uint32_t best_id = 0;
    double best_d = 4.0;
    double best_t = 0.5;
    for (const auto& e : sk.entities) {
        if (e.kind != "Line" || !pmap.count(e.p0) || !pmap.count(e.p1)) continue;
        const tcad::Vec2 a = pmap[e.p0], b = pmap[e.p1];
        const tcad::Vec2 ab = b - a;
        const double l2 = ab.len_sq();
        if (l2 < 1e-9) continue;
        const double t = std::clamp((click_uv - a).dot(ab) / l2, 0.0, 1.0);
        const tcad::Vec2 q = a + ab * t;
        const double d = click_uv.dist(q);
        if (d < best_d) { best_d = d; best_id = e.id; best_t = t; }
    }
    if (best_id == 0) return false;
    tcad::SketchEntityData target;
    for (const auto& e : sk.entities) if (e.id == best_id) { target = e; break; }
    const tcad::Vec2 a = pmap[target.p0], b = pmap[target.p1];
    const tcad::Vec2 d1 = b - a;
    std::vector<double> cuts = {0.0, 1.0};
    for (const auto& o : sk.entities) {
        if (o.id == best_id || o.kind != "Line" || !pmap.count(o.p0) || !pmap.count(o.p1)) continue;
        const tcad::Vec2 c = pmap[o.p0], d = pmap[o.p1];
        const tcad::Vec2 d2 = d - c;
        const double denom = d1.x * d2.y - d1.y * d2.x;
        if (std::fabs(denom) < 1e-9) continue;
        const tcad::Vec2 ac = c - a;
        const double t = (ac.x * d2.y - ac.y * d2.x) / denom;
        const double u = (ac.x * d1.y - ac.y * d1.x) / denom;
        if (t > 1e-3 && t < 1.0 - 1e-3 && u >= -1e-3 && u <= 1.0 + 1e-3) cuts.push_back(t);
    }
    std::sort(cuts.begin(), cuts.end());
    std::vector<double> uniq;
    for (double t : cuts) if (uniq.empty() || t - uniq.back() > 1e-3) uniq.push_back(t);
    // Remove target line and re-add all sub-segments except the one containing best_t
    sketch_delete_entity(sk, best_id);
    for (std::size_t i = 0; i + 1 < uniq.size(); ++i) {
        if (best_t >= uniq[i] && best_t <= uniq[i + 1]) continue;
        const tcad::Vec2 p0 = a + d1 * uniq[i];
        const tcad::Vec2 p1 = a + d1 * uniq[i + 1];
        sketch_add_line(sk, p0.x, p0.y, p1.x, p1.y, 0.2);
    }
    return true;
}

bool sketch_update_rect(tcad::SketchData& sk, std::uint32_t ent_id, double x, double y, double w, double h, bool dim_size, bool dim_pos) {
    for (auto& e : sk.entities) {
        if (e.id == ent_id && e.kind == "Rect") {
            w = std::max(0.1, w);
            h = std::max(0.1, h);
            e.has_dim_size = dim_size;
            e.dim_size = w;
            e.has_dim_height = dim_size;
            e.dim_height = h;
            e.has_dim_pos = dim_pos;
            e.dim_x = x;
            e.dim_y = y;
            if (auto* p0 = find_pt(sk, e.p0)) { p0->x = x;     p0->y = y;     p0->fixed = dim_pos; }
            if (auto* p1 = find_pt(sk, e.p1)) { p1->x = x + w; p1->y = y; }
            if (auto* p2 = find_pt(sk, e.p2)) { p2->x = x + w; p2->y = y + h; }
            if (auto* p3 = find_pt(sk, e.p3)) { p3->x = x;     p3->y = y + h; }
            return true;
        }
    }
    return false;
}

bool sketch_update_circle(tcad::SketchData& sk, std::uint32_t ent_id, double cx, double cy, double diameter, bool dim_size, bool dim_pos) {
    for (auto& e : sk.entities) {
        if (e.id == ent_id && e.kind == "Circle") {
            const double r = std::max(0.1, diameter * 0.5);
            e.radius = r;
            e.has_dim_size = dim_size;
            e.dim_size = 2.0 * r;
            e.has_dim_pos = dim_pos;
            e.dim_x = cx;
            e.dim_y = cy;
            if (auto* p0 = find_pt(sk, e.p0)) { p0->x = cx; p0->y = cy; p0->fixed = dim_pos; }
            return true;
        }
    }
    return false;
}

bool sketch_delete_entity(tcad::SketchData& sk, std::uint32_t ent_id) {
    auto it = std::find_if(sk.entities.begin(), sk.entities.end(), [&](const auto& e) { return e.id == ent_id; });
    if (it == sk.entities.end()) return false;
    sk.entities.erase(it);
    // Prune unreferenced points
    std::vector<tcad::SketchPointData> kept;
    for (const auto& p : sk.points) {
        bool used = false;
        for (const auto& e : sk.entities) {
            if (e.p0 == p.id || e.p1 == p.id || e.p2 == p.id || e.p3 == p.id) { used = true; break; }
        }
        if (used) kept.push_back(p);
    }
    sk.points = std::move(kept);
    return true;
}

SketchSolveSummary solve_and_analyze_sketch(tcad::SketchData& sk) {
    SketchSolveSummary out;
    if (sk.points.empty() && sk.entities.empty()) {
        out.status = tcad::ConstraintStatus::FullyConstrained;
        out.dof = 0;
        out.dof_label = "Empty sketch";
        return out;
    }

    tcad::Sketch2D solver;
    std::unordered_map<std::uint32_t, tcad::PointId> pt_map;
    std::unordered_map<std::uint32_t, tcad::CircleId> circ_map;

    for (const auto& p : sk.points) {
        const auto pid = solver.add_point(p.x, p.y);
        pt_map[p.id] = pid;
        if (p.fixed) solver.add_constraint(tcad::Constraint2D::fixed(pid, p.x, p.y));
    }

    for (const auto& e : sk.entities) {
        if (e.kind == "Circle" && pt_map.count(e.p0)) {
            const auto cid = solver.add_circle(pt_map[e.p0], std::max(0.1, e.radius));
            circ_map[e.id] = cid;
            if (e.has_dim_size && e.dim_size > 0.0) {
                solver.add_constraint(tcad::Constraint2D::radius(cid, e.dim_size * 0.5));
            }
            if (e.has_dim_pos && !sk.points[pt_map[e.p0]].fixed) {
                solver.add_constraint(tcad::Constraint2D::fixed(pt_map[e.p0], e.dim_x, e.dim_y));
            }
        } else if (e.kind == "Rect" && pt_map.count(e.p0) && pt_map.count(e.p1) && pt_map.count(e.p2) && pt_map.count(e.p3)) {
            const auto i0 = pt_map[e.p0], i1 = pt_map[e.p1], i2 = pt_map[e.p2], i3 = pt_map[e.p3];
            solver.add_constraint(tcad::Constraint2D::horizontal(i0, i1));
            solver.add_constraint(tcad::Constraint2D::vertical(i1, i2));
            solver.add_constraint(tcad::Constraint2D::horizontal(i2, i3));
            solver.add_constraint(tcad::Constraint2D::vertical(i3, i0));
            if (e.has_dim_pos && !sk.points[i0].fixed) {
                solver.add_constraint(tcad::Constraint2D::fixed(i0, e.dim_x, e.dim_y));
            }
            if (e.has_dim_size && e.dim_size > 0.0) {
                solver.add_constraint(tcad::Constraint2D::distance(i0, i1, e.dim_size));
            }
            if (e.has_dim_height && e.dim_height > 0.0) {
                solver.add_constraint(tcad::Constraint2D::distance(i1, i2, e.dim_height));
            }
        } else if (e.kind == "Line" && pt_map.count(e.p0) && pt_map.count(e.p1)) {
            if (e.has_dim_size && e.dim_size > 0.0) {
                solver.add_constraint(tcad::Constraint2D::distance(pt_map[e.p0], pt_map[e.p1], e.dim_size));
            }
        } else if (e.kind == "Arc" && pt_map.count(e.p0) && pt_map.count(e.p1) && pt_map.count(e.p2)) {
            const auto cid = solver.add_circle(pt_map[e.p2], std::max(0.2, e.radius));
            circ_map[e.id] = cid;
            solver.add_constraint(tcad::Constraint2D::point_on_circle(pt_map[e.p0], cid));
            solver.add_constraint(tcad::Constraint2D::point_on_circle(pt_map[e.p1], cid));
            if (pt_map.count(e.p3)) solver.add_constraint(tcad::Constraint2D::point_on_circle(pt_map[e.p3], cid));
            if (e.has_dim_size && e.dim_size > 0.0) {
                solver.add_constraint(tcad::Constraint2D::radius(cid, e.dim_size));
            }
        } else if (e.kind == "Slot" && pt_map.count(e.p0) && pt_map.count(e.p1)) {
            const auto cid = solver.add_circle(pt_map[e.p0], std::max(0.2, e.radius));
            circ_map[e.id] = cid;
            if (e.has_dim_size && e.dim_size > 0.0) {
                solver.add_constraint(tcad::Constraint2D::distance(pt_map[e.p0], pt_map[e.p1], e.dim_size));
            }
            if (e.has_dim_height && e.dim_height > 0.0) {
                solver.add_constraint(tcad::Constraint2D::radius(cid, e.dim_height));
            }
            if (e.has_dim_pos && !sk.points[pt_map[e.p0]].fixed) {
                solver.add_constraint(tcad::Constraint2D::fixed(pt_map[e.p0], e.dim_x, e.dim_y));
            }
        }
    }

    for (const auto& c : sk.constraints) {
        if (c.kind == "Fixed" && pt_map.count(c.a)) {
            const auto& p = solver.points[pt_map[c.a]];
            solver.add_constraint(tcad::Constraint2D::fixed(pt_map[c.a], p.x, p.y));
        } else if (c.kind == "Coincident" && pt_map.count(c.a) && pt_map.count(c.b))
            solver.add_constraint(tcad::Constraint2D::coincident(pt_map[c.a], pt_map[c.b]));
        else if (c.kind == "Horizontal" && pt_map.count(c.a) && pt_map.count(c.b))
            solver.add_constraint(tcad::Constraint2D::horizontal(pt_map[c.a], pt_map[c.b]));
        else if (c.kind == "Vertical" && pt_map.count(c.a) && pt_map.count(c.b))
            solver.add_constraint(tcad::Constraint2D::vertical(pt_map[c.a], pt_map[c.b]));
        else if (c.kind == "Distance" && pt_map.count(c.a) && pt_map.count(c.b) && c.value > 0.0)
            solver.add_constraint(tcad::Constraint2D::distance(pt_map[c.a], pt_map[c.b], c.value));
        else if (c.kind == "Parallel" && pt_map.count(c.a) && pt_map.count(c.b) && pt_map.count(c.c) && pt_map.count(c.d))
            solver.add_constraint(tcad::Constraint2D::parallel(pt_map[c.a], pt_map[c.b], pt_map[c.c], pt_map[c.d]));
        else if (c.kind == "Perpendicular" && pt_map.count(c.a) && pt_map.count(c.b) && pt_map.count(c.c) && pt_map.count(c.d))
            solver.add_constraint(tcad::Constraint2D::perpendicular(pt_map[c.a], pt_map[c.b], pt_map[c.c], pt_map[c.d]));
        else if (c.kind == "Equal" && pt_map.count(c.a) && pt_map.count(c.b) && pt_map.count(c.c) && pt_map.count(c.d))
            solver.add_constraint(tcad::Constraint2D::equal_length(pt_map[c.a], pt_map[c.b], pt_map[c.c], pt_map[c.d]));
        else if (c.kind == "Equal" && circ_map.count(c.ent0) && circ_map.count(c.ent1))
            solver.add_constraint(tcad::Constraint2D::equal_radius(circ_map[c.ent0], circ_map[c.ent1]));
        else if (c.kind == "Concentric" && circ_map.count(c.ent0) && circ_map.count(c.ent1))
            solver.add_constraint(tcad::Constraint2D::concentric(circ_map[c.ent0], circ_map[c.ent1]));
        else if (c.kind == "Concentric" && circ_map.count(c.a) && circ_map.count(c.b))
            solver.add_constraint(tcad::Constraint2D::concentric(circ_map[c.a], circ_map[c.b]));
        else if (c.kind == "Tangent" && pt_map.count(c.a) && pt_map.count(c.b) && circ_map.count(c.ent1))
            solver.add_constraint(tcad::Constraint2D::tangent_line_circle(pt_map[c.a], pt_map[c.b], circ_map[c.ent1]));
        else if (c.kind == "Tangent" && circ_map.count(c.ent0) && circ_map.count(c.ent1))
            solver.add_constraint(tcad::Constraint2D::tangent_circle_circle_ext(circ_map[c.ent0], circ_map[c.ent1]));
        else if (c.kind == "Midpoint" && pt_map.count(c.a) && pt_map.count(c.b) && pt_map.count(c.c))
            solver.add_constraint(tcad::Constraint2D::midpoint(pt_map[c.a], pt_map[c.b], pt_map[c.c]));
        else if (c.kind == "Symmetric" && pt_map.count(c.a) && pt_map.count(c.b) && pt_map.count(c.c) && pt_map.count(c.d))
            solver.add_constraint(tcad::Constraint2D::symmetric_line(pt_map[c.a], pt_map[c.b], pt_map[c.c], pt_map[c.d]));
        else if (c.kind == "Radius" && circ_map.count(c.ent0) && c.value > 0.0)
            solver.add_constraint(tcad::Constraint2D::radius(circ_map[c.ent0], c.value));
        else if (c.kind == "Diameter" && circ_map.count(c.ent0) && c.value > 0.0)
            solver.add_constraint(tcad::Constraint2D::radius(circ_map[c.ent0], c.value * 0.5));
        else if (c.kind == "Angle" && pt_map.count(c.a) && pt_map.count(c.b) && pt_map.count(c.c) && pt_map.count(c.d))
            solver.add_constraint(tcad::Constraint2D::angle(pt_map[c.a], pt_map[c.b], pt_map[c.c], pt_map[c.d], c.value * 3.14159265358979323846 / 180.0));
    }

    const tcad::SolveReport rep = solver.solve(120);
    out.status = rep.status;
    out.dof = rep.dof;

    // Write back solved coordinates if solver converged
    if (rep.status != tcad::ConstraintStatus::Unsolvable) {
        for (auto& p : sk.points) {
            const auto pid = pt_map[p.id];
            p.x = solver.points[pid].x;
            p.y = solver.points[pid].y;
        }
        for (auto& e : sk.entities) {
            if ((e.kind == "Circle" || e.kind == "Arc" || e.kind == "Slot") && circ_map.count(e.id)) {
                e.radius = solver.circles[circ_map[e.id]].radius;
            }
        }
    }

    if (rep.status == tcad::ConstraintStatus::FullyConstrained) {
        out.dof_label = "Fully constrained (0 DOF)";
    } else if (rep.status == tcad::ConstraintStatus::UnderConstrained) {
        out.dof_label = std::to_string(rep.dof) + " DOF";
    } else if (rep.status == tcad::ConstraintStatus::OverConstrained) {
        out.dof_label = "Over-constrained (" + std::to_string(rep.redundant_count) + " redundant)";
    } else {
        out.dof_label = "Conflicting constraints";
    }

    // Detect closed loops and open endpoints (ignore construction entities!)
    std::unordered_map<std::uint32_t, tcad::Vec2> pcoords;
    for (const auto& p : sk.points) pcoords[p.id] = {p.x, p.y};

    struct Seg { std::uint32_t a, b; bool is_arc{false}; bool used{false}; };
    std::vector<Seg> segs;
    for (const auto& e : sk.entities) {
        if (e.construction) continue;
        if (e.kind == "Circle" || e.kind == "Rect" || e.kind == "Slot") {
            ++out.closed_loop_count;
        } else if ((e.kind == "Line" || e.kind == "Arc") && pcoords.count(e.p0) && pcoords.count(e.p1) && e.p0 != e.p1) {
            segs.push_back({e.p0, e.p1, e.kind == "Arc", false});
        }
    }

    if (!segs.empty()) {
        // Merge coincident vertices within 0.05 mm
        std::vector<std::uint32_t> ids;
        for (const auto& s : segs) { ids.push_back(s.a); ids.push_back(s.b); }
        std::sort(ids.begin(), ids.end());
        ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
        std::unordered_map<std::uint32_t, std::uint32_t> canon;
        for (auto id : ids) {
            std::uint32_t rep_id = id;
            for (const auto& [k, v] : canon) {
                if (pcoords[id].dist(pcoords[v]) < 0.05) { rep_id = v; break; }
            }
            canon[id] = rep_id;
        }
        std::unordered_map<std::uint32_t, std::vector<std::size_t>> adj;
        for (std::size_t i = 0; i < segs.size(); ++i) {
            segs[i].a = canon[segs[i].a];
            segs[i].b = canon[segs[i].b];
            adj[segs[i].a].push_back(i);
            adj[segs[i].b].push_back(i);
        }
        for (const auto& [v, inc] : adj) {
            if (inc.size() % 2 != 0) {
                out.has_open_profile = true;
                out.open_endpoints.push_back(pcoords[v]);
            }
        }
        if (out.has_open_profile) {
            if (out.open_endpoints.size() >= 2) {
                out.gap_mm = out.open_endpoints[0].dist(out.open_endpoints[1]);
            }
            std::ostringstream os;
            os << std::fixed << std::setprecision(2)
               << "Open profile: gap " << out.gap_mm << " mm (close loop to extrude)";
            out.gap_message = os.str();
        } else {
            // Count closed cycles (T3: 2-edge loops with at least one Arc are valid closed profiles!)
            for (std::size_t i = 0; i < segs.size(); ++i) {
                if (segs[i].used) continue;
                std::uint32_t start = segs[i].a, cur = segs[i].b;
                bool cycle_has_arc = segs[i].is_arc;
                segs[i].used = true;
                int steps = 1;
                while (cur != start && steps < 1000) {
                    bool moved = false;
                    for (auto si : adj[cur]) {
                        if (segs[si].used) continue;
                        segs[si].used = true;
                        if (segs[si].is_arc) cycle_has_arc = true;
                        cur = (segs[si].a == cur) ? segs[si].b : segs[si].a;
                        ++steps;
                        moved = true;
                        break;
                    }
                    if (!moved) break;
                }
                if (cur == start && (steps >= 3 || (steps == 2 && cycle_has_arc))) ++out.closed_loop_count;
            }
        }
    }

    return out;
}

bool sketch_delete_constraint(tcad::SketchData& sk, std::uint32_t con_id) {
    auto it = std::find_if(sk.constraints.begin(), sk.constraints.end(), [&](const auto& c) { return c.id == con_id; });
    if (it == sk.constraints.end()) return false;
    sk.constraints.erase(it);
    return true;
}

bool sketch_clear_entity_lock(tcad::SketchData& sk, std::uint32_t ent_id, const std::string& lock_kind, std::uint32_t pt_id) {
    if (lock_kind == "PtFix" && pt_id != 0) {
        if (auto* p = find_pt(sk, pt_id)) { p->fixed = false; return true; }
        return false;
    }
    for (auto& e : sk.entities) {
        if (e.id != ent_id) continue;
        if (lock_kind == "Pos") {
            e.has_dim_pos = false;
            if (auto* p = find_pt(sk, e.p0)) p->fixed = false;
            return true;
        }
        if (lock_kind == "Size") {
            e.has_dim_size = false;
            return true;
        }
        if (lock_kind == "Height") {
            e.has_dim_height = false;
            return true;
        }
    }
    return false;
}

bool sketch_try_add_constraint(tcad::SketchData& sk, const tcad::SketchConstraintData& cn_in, std::string& err_out, ConstraintConflictInfo* conflict_out) {
    if (conflict_out) *conflict_out = {};
    auto same_pair = [](std::uint32_t a1, std::uint32_t b1, std::uint32_t a2, std::uint32_t b2) {
        return (a1 == a2 && b1 == b2) || (a1 == b2 && b1 == a2);
    };
    // Direct semantic conflict checks with clear engineering names & replaceable conflict IDs (K7 & S6)
    for (const auto& ex : sk.constraints) {
        if ((cn_in.kind == "Vertical" && ex.kind == "Horizontal" && same_pair(cn_in.a, cn_in.b, ex.a, ex.b)) ||
            (cn_in.kind == "Horizontal" && ex.kind == "Vertical" && same_pair(cn_in.a, cn_in.b, ex.a, ex.b))) {
            err_out = "Cannot add " + cn_in.kind + ": conflicts with existing " + ex.kind + " constraint on the same line";
            if (conflict_out) { conflict_out->has_conflict = true; conflict_out->message = err_out; conflict_out->conflicting_con_id = ex.id; }
            return false;
        }
        if (cn_in.kind == "Distance" && ex.kind == "Distance" && same_pair(cn_in.a, cn_in.b, ex.a, ex.b)) {
            err_out = "Cannot add Distance: conflicts with existing Distance constraint on the same segment";
            if (conflict_out) { conflict_out->has_conflict = true; conflict_out->message = err_out; conflict_out->conflicting_con_id = ex.id; }
            return false;
        }
        if (cn_in.kind == ex.kind && cn_in.a == ex.a && cn_in.b == ex.b && cn_in.c == ex.c && cn_in.d == ex.d &&
            cn_in.ent0 == ex.ent0 && cn_in.ent1 == ex.ent1) {
            err_out = "Cannot add " + cn_in.kind + ": conflicts with duplicate " + ex.kind + " constraint";
            if (conflict_out) { conflict_out->has_conflict = true; conflict_out->message = err_out; conflict_out->conflicting_con_id = ex.id; }
            return false;
        }
    }

    auto apply_to = [](tcad::SketchData& target, const tcad::SketchConstraintData& cn_src) {
        tcad::SketchConstraintData cn = cn_src;
        cn.id = sketch_next_constraint_id(target);
        if (cn.kind == "Fixed") {
            if (auto* pt = find_pt(target, cn.a)) pt->fixed = true;
        } else {
            target.constraints.push_back(cn);
        }
    };

    tcad::SketchData trial = sk;
    apply_to(trial, cn_in);

    // Check solver residual and over-constrained status on trial copy
    const SketchSolveSummary before = solve_and_analyze_sketch(sk);
    const SketchSolveSummary after = solve_and_analyze_sketch(trial);
    const bool conflicted = (after.status == tcad::ConstraintStatus::Unsolvable) ||
                            (after.status == tcad::ConstraintStatus::OverConstrained && before.status != tcad::ConstraintStatus::OverConstrained);
    if (conflicted) {
        // S6: Systematically identify WHICH explicit constraint or implicit numeric lock causes the conflict!
        auto test_resolved = [&](const tcad::SketchData& base_minus_one) -> bool {
            tcad::SketchData t2 = base_minus_one;
            apply_to(t2, cn_in);
            const auto r2 = solve_and_analyze_sketch(t2);
            return r2.status != tcad::ConstraintStatus::Unsolvable && r2.status != tcad::ConstraintStatus::OverConstrained;
        };

        // 1) Check implicit numeric locks on referenced entities first (prefer unlocking ent1 / second entity!)
        std::vector<std::uint32_t> cand_ents;
        if (cn_in.ent1 != 0) cand_ents.push_back(cn_in.ent1);
        if (cn_in.ent0 != 0 && cn_in.ent0 != cn_in.ent1) cand_ents.push_back(cn_in.ent0);
        for (const auto& e : sk.entities) {
            if (std::find(cand_ents.begin(), cand_ents.end(), e.id) == cand_ents.end()) cand_ents.push_back(e.id);
        }
        for (std::uint32_t eid : cand_ents) {
            const tcad::SketchEntityData* ep = nullptr;
            for (const auto& e : sk.entities) if (e.id == eid) { ep = &e; break; }
            if (!ep) continue;
            const auto* p0 = find_pt(sk, ep->p0);
            if (ep->has_dim_pos || (p0 && p0->fixed)) {
                tcad::SketchData probe = sk;
                sketch_clear_entity_lock(probe, eid, "Pos");
                if (test_resolved(probe)) {
                    err_out = "Cannot add " + cn_in.kind + ": conflicts with Fixed position lock on " + ep->kind + " #" + std::to_string(eid);
                    if (conflict_out) {
                        conflict_out->has_conflict = true;
                        conflict_out->message = err_out;
                        conflict_out->conflicting_lock_ent_id = eid;
                        conflict_out->conflicting_lock_kind = "Pos";
                    }
                    return false;
                }
            }
            if (ep->has_dim_size) {
                tcad::SketchData probe = sk;
                sketch_clear_entity_lock(probe, eid, "Size");
                if (test_resolved(probe)) {
                    const std::string lname = (ep->kind == "Circle" || ep->kind == "Arc") ? "Radius/Diameter lock" : "Size lock";
                    err_out = "Cannot add " + cn_in.kind + ": conflicts with " + lname + " on " + ep->kind + " #" + std::to_string(eid);
                    if (conflict_out) {
                        conflict_out->has_conflict = true;
                        conflict_out->message = err_out;
                        conflict_out->conflicting_lock_ent_id = eid;
                        conflict_out->conflicting_lock_kind = "Size";
                    }
                    return false;
                }
            }
            if (ep->has_dim_height) {
                tcad::SketchData probe = sk;
                sketch_clear_entity_lock(probe, eid, "Height");
                if (test_resolved(probe)) {
                    err_out = "Cannot add " + cn_in.kind + ": conflicts with Height lock on " + ep->kind + " #" + std::to_string(eid);
                    if (conflict_out) {
                        conflict_out->has_conflict = true;
                        conflict_out->message = err_out;
                        conflict_out->conflicting_lock_ent_id = eid;
                        conflict_out->conflicting_lock_kind = "Height";
                    }
                    return false;
                }
            }
        }
        // 2) Check explicit constraints
        for (auto it = sk.constraints.rbegin(); it != sk.constraints.rend(); ++it) {
            tcad::SketchData probe = sk;
            sketch_delete_constraint(probe, it->id);
            if (test_resolved(probe)) {
                err_out = "Cannot add " + cn_in.kind + ": conflicts with existing " + it->kind + " constraint #" + std::to_string(it->id);
                if (conflict_out) {
                    conflict_out->has_conflict = true;
                    conflict_out->message = err_out;
                    conflict_out->conflicting_con_id = it->id;
                }
                return false;
            }
        }
        // 3) Check fixed points directly
        for (const auto& pt : sk.points) {
            if (!pt.fixed) continue;
            tcad::SketchData probe = sk;
            sketch_clear_entity_lock(probe, 0, "PtFix", pt.id);
            if (test_resolved(probe)) {
                err_out = "Cannot add " + cn_in.kind + ": conflicts with Fix lock on Point #" + std::to_string(pt.id);
                if (conflict_out) {
                    conflict_out->has_conflict = true;
                    conflict_out->message = err_out;
                    conflict_out->conflicting_lock_kind = "PtFix";
                    conflict_out->conflicting_pt_id = pt.id;
                }
                return false;
            }
        }

        std::string conflict_name = !sk.constraints.empty() ? (sk.constraints.back().kind + " constraint") : "existing Fix/position lock";
        err_out = "Cannot add " + cn_in.kind + ": conflicts with " + conflict_name;
        if (conflict_out) { conflict_out->has_conflict = true; conflict_out->message = err_out; }
        return false;
    }
    sk = std::move(trial);
    return true;
}

bool sketch_replace_conflicting_constraint(tcad::SketchData& sk, const tcad::SketchConstraintData& cn, const ConstraintConflictInfo& conflict, std::string& err_out) {
    tcad::SketchData trial = sk;
    if (conflict.conflicting_con_id != 0) {
        sketch_delete_constraint(trial, conflict.conflicting_con_id);
    } else if (!conflict.conflicting_lock_kind.empty()) {
        sketch_clear_entity_lock(trial, conflict.conflicting_lock_ent_id, conflict.conflicting_lock_kind, conflict.conflicting_pt_id);
    } else {
        err_out = "No replaceable conflicting constraint identified";
        return false;
    }
    if (!sketch_try_add_constraint(trial, cn, err_out)) return false;
    sk = std::move(trial);
    return true;
}

bool sketch_update_constraint_value(tcad::SketchData& sk, std::uint32_t con_id, double new_val, std::string& err_out) {
    if (new_val <= 0.0) { err_out = "Dimension value must be greater than zero"; return false; }
    tcad::SketchData trial = sk;
    bool found = false;
    for (auto& c : trial.constraints) {
        if (c.id == con_id) { c.value = new_val; found = true; break; }
    }
    if (!found) { err_out = "Dimension not found"; return false; }
    const SketchSolveSummary rep = solve_and_analyze_sketch(trial);
    if (rep.status == tcad::ConstraintStatus::Unsolvable) {
        err_out = "Updated dimension conflicts with existing constraints";
        return false;
    }
    sk = std::move(trial);
    return true;
}

bool sketch_drag_point_solved(tcad::SketchData& sk, std::uint32_t pt_id, const tcad::Vec2& target_uv) {
    tcad::SketchData trial = sk;
    auto* p = find_pt(trial, pt_id);
    if (!p || p->fixed) return false;
    p->x = target_uv.x;
    p->y = target_uv.y;
    const SketchSolveSummary rep = solve_and_analyze_sketch(trial);
    if (rep.status == tcad::ConstraintStatus::Unsolvable) return false;
    sk = std::move(trial);
    return true;
}

DocumentSession::DocumentSession() {
    new_empty();
}

DocumentSession::~DocumentSession() = default;

void DocumentSession::new_empty() {
    doc_ = tcad::ProjectDocument{};
    doc_.schema_version = "1.3";
    doc_.name = "Untitled";
    doc_.rollback_count = 0;
    file_path_.clear();
    dirty_ = false;
    undo_stack_.clear();
    redo_stack_.clear();
    clear_autosave();
    rebuild();
}

void DocumentSession::load_example(int idx) {
    doc_ = make_example_doc(idx);
    file_path_.clear();
    dirty_ = false;
    undo_stack_.clear();
    redo_stack_.clear();
    clear_autosave();
    rebuild();
}

bool DocumentSession::open_tcad(const std::string& path, std::string& err_out) {
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs.is_open()) {
        err_out = "Could not open file: " + path;
        return false;
    }
    std::ostringstream oss;
    oss << ifs.rdbuf();
    const std::string raw = oss.str();
    if (raw.empty()) {
        err_out = "Cannot open file: the file is empty";
        return false;
    }
    try {
        tcad::ProjectDocument loaded = tcad::deserialize_project_tcad_any(raw);
        doc_ = std::move(loaded);
        doc_.rollback_count = std::min(doc_.rollback_count, doc_.features.size());
        if (doc_.rollback_count == 0 && !doc_.features.empty()) doc_.rollback_count = doc_.features.size();
        file_path_ = path;
        dirty_ = false;
        undo_stack_.clear();
        redo_stack_.clear();
        clear_autosave();
        rebuild();
        return true;
    } catch (const std::exception& ex) {
        const std::string raw_err = ex.what();
        if (raw_err.find("empty") != std::string::npos) {
            err_out = "Cannot open file: the file is empty.";
        } else if (raw_err.find("ZIP") != std::string::npos || raw_err.find("truncated") != std::string::npos || raw_err.find("EOCD") != std::string::npos) {
            err_out = "Cannot open file: the project archive is incomplete or damaged.";
        } else {
            err_out = "Cannot open file: this file is damaged or is not a valid TactileCAD project.";
        }
        return false;
    }
}

bool DocumentSession::save_tcad(const std::string& path, std::string& err_out) {
    try {
        std::string cached_step;
        std::string mesh_json;
#ifdef TCAD_HAS_OCCT
        if (occt_.last_outcome().has_shape) {
            std::string serr;
            cached_step = occt_.export_step_string(serr);
            std::ostringstream mc;
            mc << std::fixed << std::setprecision(4)
               << "{\"vertices\":" << occt_.last_outcome().vertices.size()
               << ",\"triangles\":" << (occt_.last_outcome().indices.size() / 3)
               << ",\"volume_mm3\":" << occt_.last_outcome().volume_mm3
               << ",\"area_mm2\":" << occt_.last_outcome().area_mm2 << "}";
            mesh_json = mc.str();
        }
#endif
        const std::filesystem::path p(path);
        if (doc_.name == "Untitled" || doc_.name.empty()) {
            doc_.name = p.stem().string();
        }
        const auto bytes = tcad::export_tcad_zip_bytes(doc_, cached_step, mesh_json);
        std::ofstream ofs(path, std::ios::binary);
        if (!ofs.is_open()) {
            err_out = "Could not write file: " + path;
            return false;
        }
        ofs.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        if (!ofs.good()) {
            err_out = "Failed while writing file: " + path;
            return false;
        }
        file_path_ = path;
        dirty_ = false;
        clear_autosave();
        return true;
    } catch (const std::exception& ex) {
        err_out = std::string("Save failed: ") + ex.what();
        return false;
    }
}

bool DocumentSession::import_step(const std::string& path, std::string& err_out) {
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs.is_open()) {
        err_out = "Could not open STEP file: " + path;
        return false;
    }
    std::ostringstream oss;
    oss << ifs.rdbuf();
    const std::string step_bytes = oss.str();
#ifdef TCAD_HAS_OCCT
    double vol = 0.0;
    int solids = 0;
    if (!tcad::OcctModelSession::validate_step_bytes(step_bytes, vol, solids, err_out)) {
        return false;
    }
#endif
    push_undo();
    const std::filesystem::path p(path);
    tcad::FeatureNode fn;
    fn.id = next_feature_id();
    fn.type = tcad::FeatureType::ImportStep;
    fn.name = "Import " + p.filename().string();
    fn.step_filename = p.filename().string();
    fn.step_data = step_bytes;
    doc_.features.push_back(std::move(fn));
    doc_.rollback_count = doc_.features.size();
    if (doc_.name == "Untitled") doc_.name = p.stem().string();
    dirty_ = true;
    rebuild();
    return true;
}

bool DocumentSession::export_step(const std::string& path, std::string& err_out) const {
#ifdef TCAD_HAS_OCCT
    return occt_.export_step(path, err_out);
#else
    err_out = "STEP export requires OpenCASCADE";
    return false;
#endif
}

bool DocumentSession::export_stl(const std::string& path, std::string& err_out) const {
#ifdef TCAD_HAS_OCCT
    if (!occt_.last_outcome().has_shape) { err_out = "Nothing to export: part is empty"; return false; }
    const auto tb = occt_.current_tessellated_body();
    const auto bytes = tcad::export_stl_binary(tb, doc_.name);
    std::ofstream ofs(path, std::ios::binary);
    if (!ofs.is_open()) { err_out = "Could not write STL file"; return false; }
    ofs.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    return ofs.good();
#else
    err_out = "STL export requires OpenCASCADE";
    return false;
#endif
}

bool DocumentSession::export_3mf(const std::string& path, std::string& err_out) const {
#ifdef TCAD_HAS_OCCT
    if (!occt_.last_outcome().has_shape) { err_out = "Nothing to export: part is empty"; return false; }
    const auto tb = occt_.current_tessellated_body();
    const auto bytes = tcad::export_3mf_bytes(tb, doc_.name);
    std::ofstream ofs(path, std::ios::binary);
    if (!ofs.is_open()) { err_out = "Could not write 3MF file"; return false; }
    ofs.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    return ofs.good();
#else
    err_out = "3MF export requires OpenCASCADE";
    return false;
#endif
}

void DocumentSession::set_autosave_dir(const std::string& dir) {
    autosave_dir_ = dir;
}

std::string DocumentSession::autosave_file_path() const {
    if (autosave_dir_.empty()) return {};
    return (std::filesystem::path(autosave_dir_) / "recovery.tcad").string();
}

bool DocumentSession::has_autosave() const {
    const std::string p = autosave_file_path();
    return !p.empty() && std::filesystem::exists(p) && std::filesystem::file_size(p) > 0;
}

bool DocumentSession::write_autosave() const {
    const std::string p = autosave_file_path();
    if (p.empty() || !dirty_ || doc_.features.empty()) return false;
    try {
        std::filesystem::create_directories(std::filesystem::path(p).parent_path());
        const auto bytes = tcad::export_tcad_zip_bytes(doc_);
        const std::string tmp = p + ".tmp";
        {
            std::ofstream ofs(tmp, std::ios::binary);
            if (!ofs.is_open()) return false;
            ofs.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        }
        std::error_code ec;
        std::filesystem::rename(tmp, p, ec);
        if (ec) {
            std::filesystem::remove(p, ec);
            std::filesystem::rename(tmp, p, ec);
        }
        return !ec;
    } catch (const std::exception&) {
        return false;
    }
}

void DocumentSession::clear_autosave() const {
    const std::string p = autosave_file_path();
    if (!p.empty()) {
        std::error_code ec;
        std::filesystem::remove(p, ec);
    }
}

bool DocumentSession::recover_autosave(std::string& err_out) {
    const std::string p = autosave_file_path();
    if (p.empty() || !std::filesystem::exists(p)) {
        err_out = "No autosave recovery file found";
        return false;
    }
    if (!open_tcad(p, err_out)) return false;
    file_path_.clear(); // Recovered file still needs Save As
    dirty_ = true;
    return true;
}

std::uint32_t DocumentSession::add_sketch_extrude(
    const tcad::SketchData& sk, const std::string& op, double depth_mm, const std::string& name, bool flip_direction)
{
    push_undo();
    tcad::FeatureNode fn;
    fn.id = next_feature_id();
    fn.type = tcad::FeatureType::SketchExtrude;
    fn.name = name;
    fn.has_sketch = true;
    fn.sketch = sk;
    fn.extrude_op = op;
    fn.flip_direction = flip_direction;
    fn.height_or_depth = depth_mm;
    doc_.features.push_back(std::move(fn));
    doc_.rollback_count = doc_.features.size();
    dirty_ = true;
    rebuild();
    return doc_.features.back().id;
}

bool DocumentSession::set_feature_flip(std::uint32_t fid, bool flip_direction, std::string& err_out) {
    auto* f = doc_.find_feature(fid);
    if (!f) { err_out = "Feature not found"; return false; }
    if (f->flip_direction == flip_direction) return true;
    push_undo();
    f = doc_.find_feature(fid);
    f->flip_direction = flip_direction;
    dirty_ = true;
    rebuild();
    return true;
}

std::uint32_t DocumentSession::add_sketch_revolve(
    const tcad::SketchData& sk, const std::string& axis, double angle_deg, const std::string& op, const std::string& name)
{
    push_undo();
    tcad::FeatureNode fn;
    fn.id = next_feature_id();
    fn.type = tcad::FeatureType::SketchRevolve;
    fn.name = name;
    fn.has_sketch = true;
    fn.sketch = sk;
    fn.extrude_op = op;
    fn.revolve_axis = axis.empty() ? "Y" : axis;
    fn.revolve_angle_deg = std::clamp(angle_deg, 1.0, 360.0);
    doc_.features.push_back(std::move(fn));
    doc_.rollback_count = doc_.features.size();
    dirty_ = true;
    rebuild();
    return doc_.features.back().id;
}

std::uint32_t DocumentSession::add_linear_pattern(
    std::uint32_t target_fid, std::uint32_t count_x, std::uint32_t count_y, double spacing_x, double spacing_y,
    const tcad::Vec3& axis_x, const tcad::Vec3& axis_y)
{
    push_undo();
    tcad::FeatureNode fn;
    fn.id = next_feature_id();
    fn.type = tcad::FeatureType::LinearPattern;
    fn.name = "Linear Pattern " + std::to_string(count_x) + "x" + std::to_string(count_y);
    fn.pattern_target_id = target_fid;
    fn.pattern_count = std::max<std::uint32_t>(1, count_x);
    fn.pattern_count_y = std::max<std::uint32_t>(1, count_y);
    fn.pattern_spacing_mm = spacing_x;
    fn.pattern_spacing_y_mm = spacing_y;
    fn.pattern_axis = axis_x;
    fn.pattern_axis_y = axis_y;
    doc_.features.push_back(std::move(fn));
    doc_.rollback_count = doc_.features.size();
    dirty_ = true;
    rebuild();
    return doc_.features.back().id;
}

bool DocumentSession::edit_linear_pattern(
    std::uint32_t fid, std::uint32_t count_x, std::uint32_t count_y, double spacing_x, double spacing_y, std::string& err_out)
{
    auto* f = doc_.find_feature(fid);
    if (!f || f->type != tcad::FeatureType::LinearPattern) {
        err_out = "Linear pattern feature not found";
        return false;
    }
    push_undo();
    f->pattern_count = std::max<std::uint32_t>(1, count_x);
    f->pattern_count_y = std::max<std::uint32_t>(1, count_y);
    f->pattern_spacing_mm = spacing_x;
    f->pattern_spacing_y_mm = spacing_y;
    f->name = "Linear Pattern " + std::to_string(f->pattern_count) + "x" + std::to_string(f->pattern_count_y);
    dirty_ = true;
    rebuild();
    return true;
}

std::uint32_t DocumentSession::add_circular_pattern(
    std::uint32_t target_fid, std::uint32_t count, const tcad::Vec3& origin, const tcad::Vec3& axis, double total_angle_deg)
{
    push_undo();
    tcad::FeatureNode fn;
    fn.id = next_feature_id();
    fn.type = tcad::FeatureType::CircularPattern;
    fn.name = "Circular Pattern " + std::to_string(count) + "x";
    fn.pattern_target_id = target_fid;
    fn.pattern_count = std::max<std::uint32_t>(2, count);
    fn.pattern_origin = origin;
    fn.pattern_axis = axis;
    fn.revolve_angle_deg = std::clamp(total_angle_deg, 1.0, 360.0);
    doc_.features.push_back(std::move(fn));
    doc_.rollback_count = doc_.features.size();
    dirty_ = true;
    rebuild();
    return doc_.features.back().id;
}

std::uint32_t DocumentSession::add_mirror(
    std::uint32_t target_fid, bool mirror_body, const std::string& plane_mode, const std::string& plane_ref)
{
    push_undo();
    tcad::FeatureNode fn;
    fn.id = next_feature_id();
    fn.type = tcad::FeatureType::Mirror;
    fn.name = mirror_body ? "Mirror Body" : "Mirror Feature";
    fn.pattern_target_id = target_fid;
    fn.mirror_body = mirror_body;
    fn.mirror_plane_mode = plane_mode.empty() ? "YZ" : plane_mode;
    if (!plane_ref.empty()) fn.target_refs = {plane_ref};
    doc_.features.push_back(std::move(fn));
    doc_.rollback_count = doc_.features.size();
    dirty_ = true;
    rebuild();
    return doc_.features.back().id;
}

std::uint32_t DocumentSession::add_datum_plane(
    const std::string& base_mode, const std::string& base_face_ref, double offset_mm)
{
    push_undo();
    tcad::FeatureNode fn;
    fn.id = next_feature_id();
    fn.type = tcad::FeatureType::DatumPlane;
    std::ostringstream nm;
    nm << "Datum Plane " << std::fixed << std::setprecision(1) << offset_mm << " mm";
    fn.name = nm.str();
    fn.host_face_tag = base_mode.empty() ? "XY" : base_mode;
    if (!base_face_ref.empty()) fn.target_refs = {base_face_ref};
    fn.offset_mm = offset_mm;
    doc_.features.push_back(std::move(fn));
    doc_.rollback_count = doc_.features.size();
    dirty_ = true;
    rebuild();
    return doc_.features.back().id;
}

std::uint32_t DocumentSession::apply_feature_spec(const tcad::FeatureNode& spec, std::uint32_t edit_fid) {
    push_undo();
    if (edit_fid != 0) {
        if (auto* existing = doc_.find_feature(edit_fid)) {
            tcad::FeatureNode updated = spec;
            updated.id = existing->id;
            if (!updated.has_sketch && existing->has_sketch) {
                updated.has_sketch = true;
                updated.sketch = existing->sketch;
            }
            *existing = std::move(updated);
            dirty_ = true;
            rebuild();
            return edit_fid;
        }
    }
    tcad::FeatureNode fn = spec;
    fn.id = next_feature_id();
    doc_.features.push_back(std::move(fn));
    doc_.rollback_count = doc_.features.size();
    dirty_ = true;
    rebuild();
    return doc_.features.back().id;
}

bool DocumentSession::edit_feature_value(std::uint32_t fid, double new_val, std::string& err_out) {
    auto* f = doc_.find_feature(fid);
    if (!f) { err_out = "Feature not found"; return false; }
    push_undo();
    if (f->type == tcad::FeatureType::BaseExtrude || f->type == tcad::FeatureType::SketchExtrude ||
        f->type == tcad::FeatureType::FaceBoss || f->type == tcad::FeatureType::FacePocket) {
        f->height_or_depth = new_val;
    } else if (f->type == tcad::FeatureType::CornerFillet) {
        f->radius = new_val;
        for (auto& [idx, r] : f->corner_radii) r = new_val;
    } else if (f->type == tcad::FeatureType::Shell) {
        f->wall_thickness = new_val;
    } else if (f->type == tcad::FeatureType::FaceOffset) {
        f->offset_mm = new_val;
    } else if (f->type == tcad::FeatureType::ThroughHole) {
        f->radius = std::max(0.1, new_val * 0.5);
        if (f->has_sketch && !f->sketch.entities.empty() && f->sketch.entities[0].kind == "Circle") {
            sketch_update_circle(f->sketch, f->sketch.entities[0].id, f->circle_center.x, f->circle_center.y, new_val, true, true);
        }
    } else if (f->type == tcad::FeatureType::BaseRevolve || f->type == tcad::FeatureType::SketchRevolve) {
        f->revolve_angle_deg = std::clamp(new_val, 1.0, 360.0);
    } else if (f->type == tcad::FeatureType::CircularPattern) {
        f->pattern_count = static_cast<std::uint32_t>(std::max(1.0, std::round(new_val)));
    } else if (f->type == tcad::FeatureType::DatumPlane) {
        f->offset_mm = new_val;
    } else {
        err_out = "Feature does not have an editable numeric parameter";
        return false;
    }
    dirty_ = true;
    rebuild();
    return true;
}

bool DocumentSession::edit_feature_sketch(std::uint32_t fid, const tcad::SketchData& updated_sk, std::string& err_out) {
    auto* f = doc_.find_feature(fid);
    if (!f || !f->has_sketch) { err_out = "Feature does not have an editable sketch"; return false; }
    push_undo();
    f->sketch = updated_sk;
    // Sync legacy feature fields when editing example features (R11 & K8)
    if (!updated_sk.entities.empty()) {
        const auto& e0 = updated_sk.entities[0];
        auto get_pt = [&](std::uint32_t pid) -> tcad::Vec2 {
            for (const auto& p : updated_sk.points) if (p.id == pid) return {p.x, p.y};
            return {0.0, 0.0};
        };
        if (f->type == tcad::FeatureType::ThroughHole && e0.kind == "Circle") {
            f->circle_center = get_pt(e0.p0);
            f->radius = std::max(0.1, e0.radius);
        } else if (f->type == tcad::FeatureType::FaceBoss && f->is_circle_profile && e0.kind == "Circle") {
            f->circle_center = get_pt(e0.p0);
            f->radius = std::max(0.1, e0.radius);
        } else if ((f->type == tcad::FeatureType::FacePocket || f->type == tcad::FeatureType::BaseExtrude) && e0.kind == "Rect") {
            f->profile_pts = {get_pt(e0.p0), get_pt(e0.p1), get_pt(e0.p2), get_pt(e0.p3)};
        } else if (f->type == tcad::FeatureType::BaseRevolve && !updated_sk.points.empty()) {
            f->profile_pts.clear();
            for (const auto& p : updated_sk.points) f->profile_pts.push_back({p.x, p.y});
        }
    }
    dirty_ = true;
    rebuild();
    return true;
}

std::uint32_t DocumentSession::add_fillet_or_chamfer(
    const std::vector<std::string>& edge_refs, double radius_mm, bool as_chamfer)
{
    push_undo();
    tcad::FeatureNode fn;
    fn.id = next_feature_id();
    fn.type = tcad::FeatureType::CornerFillet;
    std::ostringstream nm;
    nm << (as_chamfer ? "Chamfer C" : "Fillet R") << std::fixed << std::setprecision(1) << radius_mm;
    fn.name = nm.str();
    fn.as_chamfer = as_chamfer;
    fn.radius = radius_mm;
    fn.edge_filter_mode = "selected_edge";
    fn.target_refs = edge_refs;
    doc_.features.push_back(std::move(fn));
    doc_.rollback_count = doc_.features.size();
    dirty_ = true;
    rebuild();
    return doc_.features.back().id;
}

std::uint32_t DocumentSession::add_push_pull(const std::string& face_ref, double offset_mm) {
    push_undo();
    tcad::FeatureNode fn;
    fn.id = next_feature_id();
    fn.type = tcad::FeatureType::FaceOffset;
    std::ostringstream nm;
    nm << "Push/Pull " << (offset_mm >= 0.0 ? "+" : "") << std::fixed << std::setprecision(1) << offset_mm << " mm";
    fn.name = nm.str();
    fn.target_refs = {face_ref};
    fn.offset_mm = offset_mm;
    doc_.features.push_back(std::move(fn));
    doc_.rollback_count = doc_.features.size();
    dirty_ = true;
    rebuild();
    return doc_.features.back().id;
}

std::uint32_t DocumentSession::add_shell(const std::vector<std::string>& face_refs, double wall_mm) {
    push_undo();
    tcad::FeatureNode fn;
    fn.id = next_feature_id();
    fn.type = tcad::FeatureType::Shell;
    std::ostringstream nm;
    nm << "Shell " << std::fixed << std::setprecision(1) << wall_mm << " mm";
    fn.name = nm.str();
    fn.target_refs = face_refs;
    fn.wall_thickness = wall_mm;
    doc_.features.push_back(std::move(fn));
    doc_.rollback_count = doc_.features.size();
    dirty_ = true;
    rebuild();
    return doc_.features.back().id;
}

bool DocumentSession::delete_feature(std::uint32_t fid) {
    if (!doc_.find_feature(fid)) return false;
    push_undo();
    doc_.delete_feature(fid);
    doc_.rollback_count = doc_.features.size();
    dirty_ = true;
    rebuild();
    return true;
}

bool DocumentSession::toggle_suppress(std::uint32_t fid) {
    if (!doc_.find_feature(fid)) return false;
    push_undo();
    doc_.toggle_suppress(fid);
    dirty_ = true;
    rebuild();
    return true;
}

bool DocumentSession::rename_feature(std::uint32_t fid, const std::string& new_name) {
    auto* f = doc_.find_feature(fid);
    if (!f || new_name.empty()) return false;
    push_undo();
    f->name = new_name;
    dirty_ = true;
    return true;
}

void DocumentSession::set_rollback(std::size_t count) {
    doc_.rollback_count = std::min(count, doc_.features.size());
    rebuild();
}

bool DocumentSession::undo() {
    if (undo_stack_.empty()) return false;
    redo_stack_.push_back(tcad::serialize_project_tcad(doc_));
    doc_ = tcad::deserialize_project_tcad(undo_stack_.back());
    undo_stack_.pop_back();
    dirty_ = true;
    rebuild();
    return true;
}

bool DocumentSession::redo() {
    if (redo_stack_.empty()) return false;
    undo_stack_.push_back(tcad::serialize_project_tcad(doc_));
    doc_ = tcad::deserialize_project_tcad(redo_stack_.back());
    redo_stack_.pop_back();
    dirty_ = true;
    rebuild();
    return true;
}

std::string DocumentSession::display_name() const {
    if (!file_path_.empty()) {
        return std::filesystem::path(file_path_).filename().string();
    }
    return doc_.name.empty() ? "Untitled" : doc_.name;
}

void DocumentSession::rebuild(double deflection_mm) {
#ifdef TCAD_HAS_OCCT
    occt_.evaluate(doc_, deflection_mm);
#else
    (void)deflection_mm;
#endif
}

void DocumentSession::push_undo() {
    undo_stack_.push_back(tcad::serialize_project_tcad(doc_));
    if (undo_stack_.size() > 64) undo_stack_.erase(undo_stack_.begin());
    redo_stack_.clear();
}

std::uint32_t DocumentSession::next_feature_id() const {
    std::uint32_t m = 0;
    for (const auto& f : doc_.features) m = std::max(m, f.id);
    return m + 1;
}

} // namespace tcad_studio
