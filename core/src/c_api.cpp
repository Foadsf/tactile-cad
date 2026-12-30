#include "tactile_cad.h"
#include "tcad/brep.hpp"
#include "tcad/doc.hpp"
#include "tcad/layout.hpp"
#include "tcad/touch.hpp"
#include <cstring>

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

} // extern "C"
