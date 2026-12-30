#include "tactile_cad.h"
#include "tcad/brep.hpp"
#include "tcad/doc.hpp"
#include "tcad/interop.hpp"
#include "tcad/layout.hpp"
#include "tcad/project_io.hpp"
#include "tcad/touch.hpp"
#include <cstring>
#include <iomanip>
#include <map>
#include <sstream>

struct tcad_doc {
    tcad::DocumentEngine engine;
    std::uint32_t next_sketch_id{1};
};

static tcad_rect_t to_c_rect(const tcad::Rect& r) {
    return tcad_rect_t{r.x, r.y, r.w, r.h};
}

extern "C" {

tcad_doc_t* tcad_doc_create(void) { try { return new tcad_doc{}; } catch (...) { return nullptr; } }
void tcad_doc_destroy(tcad_doc_t* doc) { delete doc; }

int32_t tcad_doc_create_extruded_plate(
    tcad_doc_t* doc, uint32_t feature_id, const tcad_workplane_t* workplane,
    const tcad_vec2_t* poly_pts, size_t poly_count, double height_mm, double chord_tol_mm)
{
    if (!doc || !poly_pts || poly_count < 3) return -1;
    try {
        tcad::Workplane3D wp = workplane
            ? tcad::Workplane3D::from_origin_normal({workplane->origin[0], workplane->origin[1], workplane->origin[2]},
                                                    {workplane->normal[0], workplane->normal[1], workplane->normal[2]})
            : tcad::Workplane3D::xy();
        tcad::Sketch2D sk; std::vector<std::size_t> loop; loop.reserve(poly_count);
        for (size_t i = 0; i < poly_count; ++i) {
            const auto pid = sk.add_point(poly_pts[i].x, poly_pts[i].y);
            sk.add_constraint(tcad::Constraint2D::fixed(pid, poly_pts[i].x, poly_pts[i].y));
            loop.push_back(pid);
        }
        const uint32_t sid = doc->next_sketch_id++;
        doc->engine.push_op(tcad::OpCreateSketch{sid, wp, std::move(sk), std::move(loop)}, chord_tol_mm);
        doc->engine.push_op(tcad::OpExtrude{feature_id, sid, height_mm}, chord_tol_mm);
        return 0;
    } catch (...) { return -2; }
}

int32_t tcad_doc_fillet_all_corners(tcad_doc_t* doc, uint32_t feature_id, size_t corner_count, double radius_mm, int32_t as_chamfer, double chord_tol_mm) {
    if (!doc) return -1;
    try {
        std::vector<std::pair<std::size_t, double>> radii;
        for (size_t i = 0; i < corner_count; ++i) radii.emplace_back(i, radius_mm);
        doc->engine.push_op(tcad::OpFilletCorners{feature_id, std::move(radii), as_chamfer != 0}, chord_tol_mm);
        return 0;
    } catch (...) { return -2; }
}

int32_t tcad_doc_add_through_hole(tcad_doc_t* doc, uint32_t feature_id, uint32_t hole_id, double cx, double cy, double radius_mm, double chord_tol_mm) {
    if (!doc) return -1;
    try {
        doc->engine.push_op(tcad::OpAddThroughHole{feature_id, {hole_id, {cx, cy}, radius_mm}}, chord_tol_mm);
        return 0;
    } catch (...) { return -2; }
}

int32_t tcad_doc_push_top_cap(tcad_doc_t* doc, uint32_t feature_id, double delta_height_mm, double chord_tol_mm) {
    if (!doc) return -1;
    try {
        doc->engine.push_op(tcad::OpDirectPushFace{{feature_id, tcad::TopoKind::Face, tcad::OriginKind::CapTop, 0}, delta_height_mm}, chord_tol_mm);
        return 0;
    } catch (...) { return -2; }
}

int32_t tcad_doc_undo(tcad_doc_t* doc, double chord_tol_mm) { if (!doc) return -1; try { doc->engine.undo(chord_tol_mm); return 0; } catch (...) { return -2; } }
int32_t tcad_doc_redo(tcad_doc_t* doc, double chord_tol_mm) { if (!doc) return -1; try { doc->engine.redo(chord_tol_mm); return 0; } catch (...) { return -2; } }

int32_t tcad_doc_get_primary_metrology(const tcad_doc_t* doc, tcad_metrology_t* out) {
    if (!doc || !out) return -1;
    auto snap = doc->engine.latest_snapshot();
    if (snap->solids.empty() || snap->meshes.empty()) return -2;
    const auto& s = snap->solids.front(); const auto& m = snap->meshes.front();
    out->exact_volume_mm3 = s.exact_extruded_volume_mm3();
    out->exact_surface_area_mm2 = s.exact_extruded_surface_area_mm2();
    out->mesh_volume_mm3 = m.mesh_volume_mm3();
    out->mesh_surface_area_mm2 = m.mesh_surface_area_mm2();
    out->vertex_count = static_cast<uint32_t>(m.vertices.size());
    out->triangle_count = static_cast<uint32_t>(m.triangle_indices.size() / 3);
    out->edge_segment_count = static_cast<uint32_t>(m.edge_line_vertices.size() / 2);
    out->manifold_valid = s.verify_manifold().valid ? 1 : 0;
    return 0;
}

size_t tcad_doc_export_step_ap242(const tcad_doc_t* doc, const char* part_name, char* out_buf, size_t out_buf_cap) {
    if (!doc || !part_name) return 0;
    const std::string step = doc->engine.export_primary_step(part_name);
    if (out_buf && out_buf_cap > 0) {
        const size_t n = std::min(step.size(), out_buf_cap - 1);
        std::memcpy(out_buf, step.data(), n);
        out_buf[n] = '\0';
    }
    return step.size();
}

int32_t tcad_validate_step_ap242(const char* step_text) {
    return (step_text && tcad::validate_step_ap242(step_text).valid) ? 1 : 0;
}

uint32_t tcad_resolve_pick_patch(const uint32_t* patch, size_t width, size_t height, float pick_radius_px) {
    if (!patch || width == 0 || height == 0) return 0;
    auto hit = tcad::resolve_pick_patch(patch, width, height, pick_radius_px);
    return hit ? tcad::pack_pick_id(hit->first, hit->second) : 0u;
}

int32_t tcad_solve_hud_layout(
    const tcad_viewport_env_t* c_env,
    const tcad_hud_query_t* c_query,
    tcad_hud_layout_t* out)
{
    if (!c_env || !c_query || !out) return -1;
    try {
        tcad::ViewportEnv env;
        env.width_px = c_env->width_px;
        env.height_px = c_env->height_px;
        env.dpi_x = c_env->dpi_x;
        env.dpi_y = c_env->dpi_y;
        env.safe_insets = {c_env->inset_top, c_env->inset_right, c_env->inset_bottom, c_env->inset_left};
        if (c_env->has_fold_hinge) {
            env.fold_hinge_px = tcad::Rect{
                c_env->fold_hinge_px.x, c_env->fold_hinge_px.y,
                c_env->fold_hinge_px.w, c_env->fold_hinge_px.h
            };
        }
        env.modality = (c_env->modality <= 3) ? static_cast<tcad::InputModality>(c_env->modality) : tcad::InputModality::Finger;
        env.handedness = (c_env->handedness == 1) ? tcad::Handedness::Left : tcad::Handedness::Right;
        env.font_scale = c_env->font_scale > 0.0 ? c_env->font_scale : 1.0;

        tcad::HudQuery q;
        q.state = (c_query->state <= 5) ? static_cast<tcad::CadState>(c_query->state) : tcad::CadState::IdleNavigate;
        q.selection = {
            c_query->selection_count,
            (c_query->primary_topo_kind <= 5) ? static_cast<tcad::TopoKind>(c_query->primary_topo_kind) : tcad::TopoKind::None,
            false
        };
        q.inspector_detent = c_query->inspector_detent;
        if (c_query->has_anchor) q.selection_anchor_px = tcad::Vec2{c_query->selection_anchor_px.x, c_query->selection_anchor_px.y};
        if (c_query->has_touch) q.touch_point_px = tcad::Vec2{c_query->touch_point_px.x, c_query->touch_point_px.y};

        const auto layout = tcad::solve_hud_layout(env, q);
        const auto inv = tcad::verify_layout_invariants(env, q, layout);

        out->safe_rect = to_c_rect(layout.safe_rect);
        out->top_bar = to_c_rect(layout.top_bar.bounds);
        out->context_bar = to_c_rect(layout.context_bar.bounds);
        out->inspector = to_c_rect(layout.inspector.bounds);
        out->dimension_pill = to_c_rect(layout.dimension_pill.bounds);
        out->numpad = to_c_rect(layout.numpad.bounds);
        out->loupe = to_c_rect(layout.loupe.bounds);
        out->top_bar_visible = layout.top_bar.visible ? 1 : 0;
        out->context_bar_visible = layout.context_bar.visible ? 1 : 0;
        out->inspector_visible = layout.inspector.visible ? 1 : 0;
        out->dimension_pill_visible = layout.dimension_pill.visible ? 1 : 0;
        out->numpad_visible = layout.numpad.visible ? 1 : 0;
        out->loupe_visible = layout.loupe.visible ? 1 : 0;
        out->short_landscape_rails = layout.short_landscape_rails ? 1 : 0;
        out->numpad_grid_mode = static_cast<uint8_t>(layout.numpad_mode);
        out->unobstructed_canvas_ratio = inv.measured_canvas_ratio;
        out->loupe_clearance_mm = layout.loupe_clearance_mm;
        out->worst_target_mm = inv.worst_target_mm;
        out->invariants_valid = inv.valid ? 1 : 0;
        return 0;
    } catch (...) {
        return -2;
    }
}

int32_t tcad_solve_sketch_primitive(
    uint8_t is_circle,
    double cx, double cy,
    double w_or_r, double h,
    int32_t lock_origin,
    int32_t lock_dims,
    int32_t add_redundant_dim,
    tcad_sketch_solve_report_t* out)
{
    if (!out) return -1;
    try {
        tcad::Sketch2D sk;
        if (is_circle) {
            const double r = std::max(0.5, w_or_r);
            const auto pc = sk.add_point(cx + 0.12, cy - 0.08);
            const auto cid = sk.add_circle(pc, r * 0.96);
            if (lock_origin) sk.add_constraint(tcad::Constraint2D::fixed(pc, cx, cy));
            if (lock_dims) sk.add_constraint(tcad::Constraint2D::radius(cid, r));
            if (add_redundant_dim) sk.add_constraint(tcad::Constraint2D::radius(cid, r));
            const auto rep = sk.solve(80);
            out->status = static_cast<uint8_t>(rep.status);
            out->iterations = static_cast<uint32_t>(rep.iterations);
            out->rank = static_cast<uint32_t>(rep.rank);
            out->dof = static_cast<uint32_t>(rep.dof);
            out->redundant_count = static_cast<uint32_t>(rep.redundant_count);
            out->max_residual = rep.max_residual;
            out->solved_cx = sk.points[pc].x;
            out->solved_cy = sk.points[pc].y;
            out->solved_w_or_r = sk.circles[cid].radius;
            out->solved_h = sk.circles[cid].radius * 2.0;
            return 0;
        } else {
            const double rw = std::max(1.0, w_or_r);
            const double rh = std::max(1.0, h);
            const double x0 = cx - rw * 0.5, y0 = cy - rh * 0.5;
            const auto p0 = sk.add_point(x0 + 0.15, y0 - 0.10);
            const auto p1 = sk.add_point(x0 + rw - 0.20, y0 + 0.18);
            const auto p2 = sk.add_point(x0 + rw + 0.12, y0 + rh - 0.15);
            const auto p3 = sk.add_point(x0 - 0.14, y0 + rh + 0.11);
            if (lock_origin) sk.add_constraint(tcad::Constraint2D::fixed(p0, x0, y0));
            sk.add_constraint(tcad::Constraint2D::horizontal(p0, p1));
            sk.add_constraint(tcad::Constraint2D::vertical(p1, p2));
            sk.add_constraint(tcad::Constraint2D::horizontal(p2, p3));
            sk.add_constraint(tcad::Constraint2D::vertical(p3, p0));
            if (lock_dims) {
                sk.add_constraint(tcad::Constraint2D::distance(p0, p1, rw));
                sk.add_constraint(tcad::Constraint2D::distance(p1, p2, rh));
            }
            if (add_redundant_dim) {
                sk.add_constraint(tcad::Constraint2D::distance(p2, p3, rw));
            }
            const auto rep = sk.solve(80);
            out->status = static_cast<uint8_t>(rep.status);
            out->iterations = static_cast<uint32_t>(rep.iterations);
            out->rank = static_cast<uint32_t>(rep.rank);
            out->dof = static_cast<uint32_t>(rep.dof);
            out->redundant_count = static_cast<uint32_t>(rep.redundant_count);
            out->max_residual = rep.max_residual;
            out->solved_cx = 0.5 * (sk.points[p0].x + sk.points[p2].x);
            out->solved_cy = 0.5 * (sk.points[p0].y + sk.points[p2].y);
            out->solved_w_or_r = std::abs(sk.points[p1].x - sk.points[p0].x);
            out->solved_h = std::abs(sk.points[p2].y - sk.points[p1].y);
            return 0;
        }
    } catch (...) {
        return -2;
    }
}

size_t tcad_solve_sketch_graph_json(
    const char* sketch_json,
    char* out_buf,
    size_t out_buf_cap)
{
    if (!sketch_json || sketch_json[0] == '\0') return 0;
    try {
        const std::string input(sketch_json);
        tcad::JsonParser parser(input);
        const tcad::JsonVal root = parser.parse();
        tcad::Sketch2D sk;
        if (root.has("points") && root.at("points").is_arr()) {
            for (const auto& pv : root.at("points").as_arr()) {
                const auto& a = pv.as_arr();
                sk.add_point(a[0].as_num(), a[1].as_num());
            }
        }
        if (root.has("circles") && root.at("circles").is_arr()) {
            for (const auto& cv : root.at("circles").as_arr()) {
                const auto center = static_cast<tcad::PointId>(cv.at("center").as_num());
                const double r = cv.at("radius").as_num();
                sk.add_circle(center, r);
            }
        }
        if (root.has("constraints") && root.at("constraints").is_arr()) {
            for (const auto& cv : root.at("constraints").as_arr()) {
                const std::string kind = cv.at("kind").as_str();
                auto p = [&](const char* k) -> tcad::PointId {
                    return cv.has(k) ? static_cast<tcad::PointId>(cv.at(k).as_num()) : 0u;
                };
                auto c = [&](const char* k) -> tcad::CircleId {
                    return cv.has(k) ? static_cast<tcad::CircleId>(cv.at(k).as_num()) : 0u;
                };
                auto v = [&](const char* k) -> double {
                    return cv.has(k) ? cv.at(k).as_num() : 0.0;
                };
                if (kind == "Fixed") sk.add_constraint(tcad::Constraint2D::fixed(p("p0"), v("x"), v("y")));
                else if (kind == "Coincident") sk.add_constraint(tcad::Constraint2D::coincident(p("p0"), p("p1")));
                else if (kind == "Horizontal") sk.add_constraint(tcad::Constraint2D::horizontal(p("p0"), p("p1")));
                else if (kind == "Vertical") sk.add_constraint(tcad::Constraint2D::vertical(p("p0"), p("p1")));
                else if (kind == "Distance") sk.add_constraint(tcad::Constraint2D::distance(p("p0"), p("p1"), v("value")));
                else if (kind == "PointOnLine") sk.add_constraint(tcad::Constraint2D::point_on_line(p("p0"), p("p1"), p("p2")));
                else if (kind == "PointOnCircle") sk.add_constraint(tcad::Constraint2D::point_on_circle(p("p0"), c("c0")));
                else if (kind == "Radius") sk.add_constraint(tcad::Constraint2D::radius(c("c0"), v("value")));
                else if (kind == "Concentric") sk.add_constraint(tcad::Constraint2D::concentric(c("c0"), c("c1")));
                else if (kind == "Parallel") sk.add_constraint(tcad::Constraint2D::parallel(p("p0"), p("p1"), p("p2"), p("p3")));
                else if (kind == "Perpendicular") sk.add_constraint(tcad::Constraint2D::perpendicular(p("p0"), p("p1"), p("p2"), p("p3")));
                else if (kind == "EqualLength") sk.add_constraint(tcad::Constraint2D::equal_length(p("p0"), p("p1"), p("p2"), p("p3")));
                else if (kind == "TangentLineCircle") sk.add_constraint(tcad::Constraint2D::tangent_line_circle(p("p0"), p("p1"), c("c0")));
                else if (kind == "Midpoint") sk.add_constraint(tcad::Constraint2D::midpoint(p("p0"), p("p1"), p("p2")));
                else if (kind == "SymmetricLine") sk.add_constraint(tcad::Constraint2D::symmetric_line(p("p0"), p("p1"), p("p2"), p("p3")));
                else if (kind == "Angle") sk.add_constraint(tcad::Constraint2D::angle(p("p0"), p("p1"), p("p2"), p("p3"), v("value")));
            }
        }
        const auto rep = sk.solve(80);
        static const char* kNames[] = {"FullyConstrained", "UnderConstrained", "OverConstrained", "Unsolvable"};
        static const char* kColors[] = {"#0c7a6b", "#2563eb", "#dc2626", "#dc2626"};
        const int si = static_cast<int>(rep.status) <= 3 ? static_cast<int>(rep.status) : 3;
        std::ostringstream os;
        os << std::fixed << std::setprecision(6);
        os << "{\"status\":\"" << kNames[si] << "\","
           << "\"status_code\":" << si << ","
           << "\"color\":\"" << kColors[si] << "\","
           << "\"dof\":" << rep.dof << ","
           << "\"rank\":" << rep.rank << ","
           << "\"iterations\":" << rep.iterations << ","
           << "\"redundant_count\":" << rep.redundant_count << ","
           << "\"max_residual\":" << rep.max_residual << ","
           << "\"points\":[";
        for (std::size_t i = 0; i < sk.points.size(); ++i) {
            if (i) os << ",";
            os << "[" << sk.points[i].x << "," << sk.points[i].y << "]";
        }
        os << "],\"circles\":[";
        for (std::size_t i = 0; i < sk.circles.size(); ++i) {
            if (i) os << ",";
            os << "{\"center\":" << sk.circles[i].center << ",\"radius\":" << sk.circles[i].radius << "}";
        }
        os << "]}";
        const std::string res = os.str();
        if (out_buf && out_buf_cap > 0) {
            const size_t n = std::min(res.size(), out_buf_cap - 1);
            std::memcpy(out_buf, res.data(), n);
            out_buf[n] = '\0';
        }
        return res.size();
    } catch (...) {
        return 0;
    }
}

size_t tcad_eval_project_json(
    const char* tcad_json,
    double chord_tol_mm,
    char* out_buf,
    size_t out_buf_cap)
{
    if (!tcad_json || tcad_json[0] == '\0') return 0;
    try {
        const auto doc = tcad::deserialize_project_tcad_any(std::string(tcad_json));
        const auto built = tcad::build_project(doc, chord_tol_mm > 1e-4 ? chord_tol_mm : 0.04);
        struct FaceAcc { double sx{0}, sy{0}, sz{0}, nx{0}, ny{0}, nz{0}; std::size_t n{0}; };
        std::map<std::uint32_t, FaceAcc> faces_acc;
        for (const auto& v : built.mesh.vertices) {
            if ((v.pick_id >> 28u) != 4u) continue;
            auto& a = faces_acc[v.pick_id];
            a.sx += v.position[0]; a.sy += v.position[1]; a.sz += v.position[2];
            a.nx += v.normal[0];   a.ny += v.normal[1];   a.nz += v.normal[2];
            a.n++;
        }
        std::ostringstream os;
        os << std::fixed << std::setprecision(4);
        os << "{\"name\":\"" << doc.name << "\","
           << "\"active_features\":" << built.active_feature_count << ","
           << "\"manifold_valid\":" << (built.manifold.valid ? "true" : "false") << ","
           << "\"vertices_topo\":" << built.manifold.vertices << ","
           << "\"edges_topo\":" << built.manifold.edges << ","
           << "\"faces_topo\":" << built.manifold.faces << ","
           << "\"genus\":" << built.manifold.genus << ","
           << "\"volume_mm3\":" << built.mesh_volume_mm3 << ","
           << "\"surface_area_mm2\":" << built.mesh_surface_area_mm2 << ","
           << "\"positions\":[";
        for (std::size_t i = 0; i < built.mesh.vertices.size(); ++i) {
            if (i) os << ",";
            const auto& v = built.mesh.vertices[i];
            os << v.position[0] << "," << v.position[1] << "," << v.position[2];
        }
        os << "],\"normals\":[";
        for (std::size_t i = 0; i < built.mesh.vertices.size(); ++i) {
            if (i) os << ",";
            const auto& v = built.mesh.vertices[i];
            os << v.normal[0] << "," << v.normal[1] << "," << v.normal[2];
        }
        os << "],\"pick_ids\":[";
        for (std::size_t i = 0; i < built.mesh.vertices.size(); ++i) {
            if (i) os << ",";
            os << built.mesh.vertices[i].pick_id;
        }
        os << "],\"indices\":[";
        for (std::size_t i = 0; i < built.mesh.triangle_indices.size(); ++i) {
            if (i) os << ",";
            os << built.mesh.triangle_indices[i];
        }
        os << "],\"edge_positions\":[";
        for (std::size_t i = 0; i < built.mesh.edge_line_vertices.size(); ++i) {
            if (i) os << ",";
            const auto& e = built.mesh.edge_line_vertices[i];
            os << e.position[0] << "," << e.position[1] << "," << e.position[2];
        }
        os << "],\"edge_pick_ids\":[";
        for (std::size_t i = 0; i < built.mesh.edge_line_vertices.size(); ++i) {
            if (i) os << ",";
            const std::uint32_t eid = built.mesh.edge_line_vertices[i].pick_id;
            os << (eid != 0u ? eid : tcad::pack_pick_id(tcad::TopoKind::Edge, static_cast<std::uint32_t>((i / 2) + 1)));
        }
        os << "],\"face_planes\":[";
        bool first_f = true;
        for (const auto& [pid, a] : faces_acc) {
            if (a.n == 0) continue;
            const tcad::Vec3 nrm = tcad::Vec3{a.nx, a.ny, a.nz}.norm();
            if (!first_f) os << ",";
            first_f = false;
            os << "{\"pick_id\":" << pid
               << ",\"centroid\":[" << (a.sx / a.n) << "," << (a.sy / a.n) << "," << (a.sz / a.n) << "]"
               << ",\"normal\":[" << nrm.x << "," << nrm.y << "," << nrm.z << "]}";
        }
        os << "]}";
        const std::string res = os.str();
        if (out_buf && out_buf_cap > 0) {
            const size_t n = std::min(res.size(), out_buf_cap - 1);
            std::memcpy(out_buf, res.data(), n);
            out_buf[n] = '\0';
        }
        return res.size();
    } catch (...) {
        return 0;
    }
}

size_t tcad_export_project_artifact(
    const char* tcad_json,
    const char* fmt,
    double chord_tol_mm,
    uint8_t* out_buf,
    size_t out_buf_cap)
{
    if (!tcad_json || !fmt) return 0;
    try {
        const auto doc = tcad::deserialize_project_tcad_any(std::string(tcad_json));
        const auto built = tcad::build_project(doc, chord_tol_mm > 1e-4 ? chord_tol_mm : 0.04);
        const std::string f(fmt);
        std::vector<uint8_t> bytes;
        if (f == "step") {
            const std::string s = tcad::export_step_ap242_full(built.solid, doc.name);
            bytes.assign(s.begin(), s.end());
        } else if (f == "dxf") {
            const std::string s = tcad::export_dxf_2d(built.mesh, doc.name);
            bytes.assign(s.begin(), s.end());
        } else if (f == "svg") {
            const std::string s = tcad::export_svg_2d(built.mesh, doc.name);
            bytes.assign(s.begin(), s.end());
        } else if (f == "3mf") {
            bytes = tcad::export_3mf_bytes(built.mesh, doc.name);
        } else if (f == "stl") {
            bytes = tcad::export_stl_binary(built.mesh, "TactileCAD " + doc.name);
        } else if (f == "tcad-zip") {
            const std::string step = tcad::export_step_ap242_full(built.solid, doc.name);
            bytes = tcad::export_tcad_zip_bytes(doc, step, "");
        } else {
            return 0;
        }
        if (out_buf && out_buf_cap > 0) {
            const size_t n = std::min(bytes.size(), out_buf_cap);
            std::memcpy(out_buf, bytes.data(), n);
        }
        return bytes.size();
    } catch (...) {
        return 0;
    }
}

} // extern "C"
