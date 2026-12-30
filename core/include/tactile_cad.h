#ifndef TACTILE_CAD_H
#define TACTILE_CAD_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct tcad_doc tcad_doc_t;
typedef struct { double x; double y; } tcad_vec2_t;
typedef struct { double x; double y; double w; double h; } tcad_rect_t;
typedef struct { double origin[3]; double normal[3]; } tcad_workplane_t;

typedef struct {
    double exact_volume_mm3;
    double exact_surface_area_mm2;
    double mesh_volume_mm3;
    double mesh_surface_area_mm2;
    uint32_t vertex_count;
    uint32_t triangle_count;
    uint32_t edge_segment_count;
    int32_t manifold_valid;
} tcad_metrology_t;

typedef struct {
    double width_px;
    double height_px;
    double dpi_x;
    double dpi_y;
    double inset_top;
    double inset_right;
    double inset_bottom;
    double inset_left;
    int32_t has_fold_hinge;
    tcad_rect_t fold_hinge_px;
    uint8_t modality;     /* 0=Finger, 1=ActiveStylus, 2=StylusHover, 3=Palm */
    uint8_t handedness;   /* 0=Right, 1=Left */
    double font_scale;    /* 1.0 .. 1.5 */
} tcad_viewport_env_t;

typedef struct {
    uint8_t state;             /* 0=Idle,1=Loupe,2=Selected,3=DirectManip,4=Sketch,5=Numpad */
    uint8_t selection_count;
    uint8_t primary_topo_kind; /* 0=None,1=Vertex,2=Edge,3=Profile,4=Face,5=Solid */
    uint8_t inspector_detent;  /* 0=Hidden, 1=Peek, 2=Expanded */
    int32_t has_anchor;
    tcad_vec2_t selection_anchor_px;
    int32_t has_touch;
    tcad_vec2_t touch_point_px;
} tcad_hud_query_t;

typedef struct {
    tcad_rect_t safe_rect;
    tcad_rect_t top_bar;
    tcad_rect_t context_bar;
    tcad_rect_t inspector;
    tcad_rect_t dimension_pill;
    tcad_rect_t numpad;
    tcad_rect_t loupe;
    uint8_t top_bar_visible;
    uint8_t context_bar_visible;
    uint8_t inspector_visible;
    uint8_t dimension_pill_visible;
    uint8_t numpad_visible;
    uint8_t loupe_visible;
    uint8_t short_landscape_rails;
    uint8_t numpad_grid_mode; /* 0=4x5, 1=6x3 */
    double unobstructed_canvas_ratio;
    double loupe_clearance_mm;
    double worst_target_mm;
    int32_t invariants_valid;
} tcad_hud_layout_t;

tcad_doc_t* tcad_doc_create(void);
void tcad_doc_destroy(tcad_doc_t* doc);

int32_t tcad_doc_create_extruded_plate(
    tcad_doc_t* doc, uint32_t feature_id, const tcad_workplane_t* workplane,
    const tcad_vec2_t* poly_pts, size_t poly_count, double height_mm, double chord_tol_mm);

int32_t tcad_doc_fillet_all_corners(
    tcad_doc_t* doc, uint32_t feature_id, size_t corner_count,
    double radius_mm, int32_t as_chamfer, double chord_tol_mm);

int32_t tcad_doc_add_through_hole(
    tcad_doc_t* doc, uint32_t feature_id, uint32_t hole_id,
    double cx, double cy, double radius_mm, double chord_tol_mm);

int32_t tcad_doc_push_top_cap(
    tcad_doc_t* doc, uint32_t feature_id, double delta_height_mm, double chord_tol_mm);

int32_t tcad_doc_undo(tcad_doc_t* doc, double chord_tol_mm);
int32_t tcad_doc_redo(tcad_doc_t* doc, double chord_tol_mm);
int32_t tcad_doc_get_primary_metrology(const tcad_doc_t* doc, tcad_metrology_t* out);

size_t tcad_doc_export_step_ap242(
    const tcad_doc_t* doc, const char* part_name, char* out_buf, size_t out_buf_cap);

int32_t tcad_validate_step_ap242(const char* step_text);
uint32_t tcad_resolve_pick_patch(const uint32_t* patch, size_t width, size_t height, float pick_radius_px);

int32_t tcad_solve_hud_layout(
    const tcad_viewport_env_t* env,
    const tcad_hud_query_t* query,
    tcad_hud_layout_t* out);

typedef struct {
    uint8_t status;         /* 0=FullyConstrained, 1=UnderConstrained, 2=OverConstrained, 3=Unsolvable */
    uint32_t iterations;
    uint32_t rank;
    uint32_t dof;
    uint32_t redundant_count;
    double max_residual;
    double solved_cx;
    double solved_cy;
    double solved_w_or_r;
    double solved_h;
} tcad_sketch_solve_report_t;

int32_t tcad_solve_sketch_primitive(
    uint8_t is_circle,
    double cx, double cy,
    double w_or_r, double h,
    int32_t lock_origin,
    int32_t lock_dims,
    int32_t add_redundant_dim,
    tcad_sketch_solve_report_t* out);

/* General multi-entity 2D sketch DogLeg solver (JSON in -> JSON out).
 * Returns required byte length (excluding NUL), or 0 on error. */
size_t tcad_solve_sketch_graph_json(
    const char* sketch_json,
    char* out_buf,
    size_t out_buf_cap);

/* Evaluates a .tcad project JSON into a full tessellated mesh + metrology JSON.
 * Used directly by Android JNI and macOS native bridges (zero subprocesses). */
size_t tcad_eval_project_json(
    const char* tcad_json,
    double chord_tol_mm,
    char* out_buf,
    size_t out_buf_cap);

/* Exports a .tcad project JSON to "step", "dxf", "svg", "3mf", "stl", or "tcad-zip".
 * Writes raw bytes into out_buf (up to out_buf_cap) and returns full byte size (0 on error). */
size_t tcad_export_project_artifact(
    const char* tcad_json,
    const char* fmt,
    double chord_tol_mm,
    uint8_t* out_buf,
    size_t out_buf_cap);

/* Evaluates full MBD / PMI / GD&T semantic rule validation (ASME Y14.5-2018 / ISO 1101),
 * 3-2-1 DRF DOF analysis, Virtual Condition / Bonus Tolerance, ISO 286 fits, Fischer 2e
 * Worst-Case/RSS/1.5xRSS stackup, and live B-Rep geometric conformance as JSON. */
size_t tcad_analyze_pmi_json(
    const char* tcad_json,
    double chord_tol_mm,
    char* out_buf,
    size_t out_buf_cap);

/* Evaluates an ISO 286-2 tolerance class ("H7", "g6") or mating fit pair ("H7/g6") as JSON. */
size_t tcad_compute_iso286_json(
    double nominal_mm,
    const char* fit_spec,
    char* out_buf,
    size_t out_buf_cap);

#ifdef __cplusplus
}
#endif
#endif
