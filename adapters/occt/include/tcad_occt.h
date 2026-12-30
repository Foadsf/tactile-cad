#ifndef TCAD_OCCT_H
#define TCAD_OCCT_H

/*
 * TactileCAD OpenCASCADE (OCCT 7.9+/8.x) Adapter - Opt-In LGPL-2.1 Module
 *
 * License: LGPL-2.1-only WITH OCCT-exception-1.0
 * Kept strictly isolated behind this C99/C++20 ABI so the core MIT/Apache-2.0
 * libraries remain completely permissive and vendor-agnostic.
 */

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    int32_t valid;
    int32_t shape_valid_analyzer;
    double volume_mm3;
    double surface_area_mm2;
    uint32_t solid_count;
    uint32_t face_count;
    uint32_t edge_count;
    uint32_t vertex_count;
    uint32_t mesh_vertex_count;
    uint32_t mesh_triangle_count;
    double bbox_min[3];
    double bbox_max[3];
    int32_t fillet_clamped;
    double applied_fillet_mm;
    uint32_t tracked_lineage_edges;
} tcad_occt_report_t;

typedef struct {
    float* positions;     /* 3 * vertex_count floats */
    float* normals;       /* 3 * vertex_count floats (exact BRepGProp_Face::Normal) */
    uint32_t* face_ids;   /* vertex_count uint32s */
    uint32_t* indices;    /* 3 * triangle_count uint32s */
    float* edge_positions;/* 6 * edge_segment_count floats (pairs of XYZ endpoints) */
    uint32_t vertex_count;
    uint32_t triangle_count;
    uint32_t edge_segment_count;
} tcad_occt_mesh_t;

void tcad_occt_mesh_free(tcad_occt_mesh_t* mesh);

/*
 * Builds a real 3D mechanical housing via OpenCASCADE B-Rep operations:
 *   1. Base block (width x depth x height)
 *   2. Boolean cut: blind rectangular PCB cavity on top face
 *   3. Boolean cut: two cylindrical mounting through-bores
 *   4. Boolean fuse: cylindrical PCB standoff boss on the pocket floor
 *   5. 3D rolling-ball edge fillets (BRepFilletAPI_MakeFillet) on outer vertical edges
 *   6. Optional STEP AP242 export + exact BRepGProp_Face::Normal tessellation
 */
int32_t tcad_occt_build_housing(
    double width_mm,
    double depth_mm,
    double height_mm,
    double fillet_r_mm,
    double pocket_depth_mm,
    double hole_r_mm,
    double deflection_mm,
    const char* step_out_path, /* optional, may be NULL */
    tcad_occt_report_t* out_report,
    tcad_occt_mesh_t* out_mesh /* optional, may be NULL */
);

/*
 * Builds a real 3D shelled enclosure using BRepOffsetAPI_MakeThickSolid
 * with 3D outer rolling-ball fillets and exact analytic normals.
 */
int32_t tcad_occt_build_shelled_enclosure(
    double width_mm,
    double depth_mm,
    double height_mm,
    double fillet_r_mm,
    double wall_thickness_mm,
    double deflection_mm,
    const char* step_out_path,
    tcad_occt_report_t* out_report,
    tcad_occt_mesh_t* out_mesh
);

/*
 * Builds an axisymmetric stepped flange via BRepPrimAPI_MakeRevol (360 deg)
 * with an optional 3D rolling-ball rim fillet.
 */
int32_t tcad_occt_build_revolve_flange(
    double bore_r_mm,
    double outer_r_mm,
    double neck_r_mm,
    double flange_h_mm,
    double total_h_mm,
    double rim_fillet_r_mm,
    double deflection_mm,
    const char* step_out_path,
    tcad_occt_report_t* out_report,
    tcad_occt_mesh_t* out_mesh
);

/*
 * Imports any ISO-10303-21 STEP file via STEPControl_Reader, validates topology
 * via BRepCheck_Analyzer, computes exact volume/area via BRepGProp, and optionally
 * tessellates with exact analytic normals.
 */
int32_t tcad_occt_verify_step_file(
    const char* step_in_path,
    double deflection_mm,
    tcad_occt_report_t* out_report,
    tcad_occt_mesh_t* out_mesh
);

/*
 * General parametric feature-graph evaluator for any TactileCAD .tcad JSON document:
 * executes BaseExtrude, BaseRevolve, CornerFillet (Fillet & Chamfer with soft-resistance
 * over-radius clamping), ThroughHole, arbitrary FaceBoss/FacePocket (on CapTop, PocketFloor,
 * SidePlane, or arbitrary 3D workplane), Shell, and 3D Primitive Booleans (Box/Cylinder/Cone
 * Fuse/Cut/Common) directly in OpenCASCADE B-Rep.
 */
int32_t tcad_occt_eval_project(
    const char* tcad_json,
    double deflection_mm,
    const char* step_out_path,
    tcad_occt_report_t* out_report,
    tcad_occt_mesh_t* out_mesh
);

/*
 * Exports a true OpenCASCADE HLRBRep_Algo 3-view orthographic SVG blueprint
 * (Top/Front/Right) with separate visible solid edges (VCompound) and hidden
 * dashed edges (HCompound). Returns byte length written (0 on error).
 */
size_t tcad_occt_export_hlr_svg(
    const char* tcad_json,
    char* out_buf,
    size_t out_buf_cap,
    uint32_t* out_visible_edges,
    uint32_t* out_hidden_edges
);

typedef struct {
    int32_t valid;
    uint32_t datum_count;
    uint32_t geom_tol_count;
    uint32_t dimension_count;
    uint32_t view_count;
} tcad_occt_pmi_report_t;

/*
 * Builds the OCCT B-Rep solid from .tcad JSON and writes an ISO 10303-242 (STEP AP242)
 * file containing true OpenCASCADE XCAF Semantic PMI (Datums, Geometric Tolerances / FCFs,
 * Dimensions, and MBD Saved Views) via STEPCAFControl_Writer.
 */
int32_t tcad_occt_export_pmi_step_ap242(
    const char* tcad_json,
    const char* step_out_path,
    tcad_occt_pmi_report_t* out_report
);

/*
 * Cross-oracle STEP AP242 Semantic PMI verifier: reads a STEP file via
 * STEPCAFControl_Reader (GDTMode + ViewMode) into a fresh XCAF TDocStd_Document
 * and reports recovered Datums, Geometric Tolerances, Dimensions, and Saved Views.
 */
int32_t tcad_occt_verify_pmi_step_file(
    const char* step_in_path,
    tcad_occt_pmi_report_t* out_report
);

#ifdef __cplusplus
}
#endif
#endif
