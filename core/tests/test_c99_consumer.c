#include "tactile_cad.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define C_REQ(cond) do { if (!(cond)) { fprintf(stderr, "C99 FAIL [%s:%d]: %s\n", __FILE__, __LINE__, #cond); return 1; } } while (0)

int main(void) {
    tcad_doc_t* doc = tcad_doc_create();
    C_REQ(doc != NULL);
    tcad_workplane_t wp = {{0.0, 0.0, 0.0}, {0.0, 1.0, 1.0}};
    tcad_vec2_t rect[4] = {{0.0, 0.0}, {50.0, 0.0}, {50.0, 30.0}, {0.0, 30.0}};
    C_REQ(tcad_doc_create_extruded_plate(doc, 1, &wp, rect, 4, 10.0, 0.02) == 0);
    C_REQ(tcad_doc_fillet_all_corners(doc, 1, 4, 5.0, 0, 0.02) == 0);
    C_REQ(tcad_doc_add_through_hole(doc, 1, 1, 15.0, 15.0, 4.0, 0.02) == 0);
    C_REQ(tcad_doc_add_through_hole(doc, 1, 2, 35.0, 15.0, 4.0, 0.02) == 0);
    C_REQ(tcad_doc_push_top_cap(doc, 1, 5.0, 0.02) == 0);

    tcad_metrology_t m;
    C_REQ(tcad_doc_get_primary_metrology(doc, &m) == 0);
    C_REQ(m.manifold_valid == 1);
    C_REQ(fabs(m.exact_volume_mm3 - m.mesh_volume_mm3) / m.exact_volume_mm3 < 0.002);

    size_t step_len = tcad_doc_export_step_ap242(doc, "C99_ABI_Bracket", NULL, 0);
    C_REQ(step_len > 500);
    char* buf = (char*)malloc(step_len + 1);
    C_REQ(buf != NULL);
    tcad_doc_export_step_ap242(doc, "C99_ABI_Bracket", buf, step_len + 1);
    C_REQ(tcad_validate_step_ap242(buf) == 1);
    free(buf);

    uint32_t patch[9];
    for (int i = 0; i < 9; ++i) patch[i] = (4u << 28) | 2u;
    patch[4] = (2u << 28) | 7u; patch[5] = (1u << 28) | 3u;
    C_REQ(tcad_resolve_pick_patch(patch, 3, 3, 1.5f) == ((1u << 28) | 3u));

    /* Verify C99 ABI Responsive HUD LayoutSolver on ZFold Vertical Hinge + Loupe */
    tcad_viewport_env_t env = {
        1856.0, 2160.0, 374.0, 374.0,
        72.0, 0.0, 60.0, 0.0,
        1, {908.0, 0.0, 40.0, 2160.0},
        0, 0, 1.25
    };
    tcad_hud_query_t q = {1, 1, 4, 0, 1, {950.0, 220.0}, 1, {950.0, 220.0}};
    tcad_hud_layout_t hl;
    C_REQ(tcad_solve_hud_layout(&env, &q, &hl) == 0);
    C_REQ(hl.invariants_valid == 1);
    C_REQ(hl.loupe_visible == 1);
    C_REQ(hl.loupe_clearance_mm >= 22.0);
    C_REQ(hl.worst_target_mm >= 9.0);

    C_REQ(tcad_doc_undo(doc, 0.02) == 0);
    C_REQ(tcad_doc_redo(doc, 0.02) == 0);

    /* Verify C99 ABI DogLeg 2D Sketch Constraint Solver (Fully / Under / Over-constrained) */
    tcad_sketch_solve_report_t sr;
    C_REQ(tcad_solve_sketch_primitive(0, 40.0, 25.0, 24.0, 14.0, 1, 1, 0, &sr) == 0);
    C_REQ(sr.status == 0 && sr.dof == 0 && sr.max_residual < 1e-6);
    C_REQ(fabs(sr.solved_w_or_r - 24.0) < 1e-5 && fabs(sr.solved_h - 14.0) < 1e-5);
    C_REQ(tcad_solve_sketch_primitive(0, 40.0, 25.0, 24.0, 14.0, 1, 0, 0, &sr) == 0);
    C_REQ(sr.status == 1 && sr.dof >= 2);
    C_REQ(tcad_solve_sketch_primitive(1, 30.0, 20.0, 8.0, 16.0, 1, 1, 1, &sr) == 0);
    C_REQ(sr.status == 2 && sr.redundant_count >= 1);

    /* Verify C99 ABI General Multi-Entity Sketch Graph Solver (Parallel + Perp + EqualLength + Distance) */
    const char* sk_graph =
        "{\"points\":[[0.1,-0.1],[20.2,0.4],[20.1,19.8],[-0.2,19.9]],"
        "\"constraints\":["
        "{\"kind\":\"Fixed\",\"p0\":0,\"x\":0,\"y\":0},"
        "{\"kind\":\"Horizontal\",\"p0\":0,\"p1\":1},"
        "{\"kind\":\"Parallel\",\"p0\":0,\"p1\":1,\"p2\":3,\"p3\":2},"
        "{\"kind\":\"Perpendicular\",\"p0\":0,\"p1\":1,\"p2\":1,\"p3\":2},"
        "{\"kind\":\"Perpendicular\",\"p0\":0,\"p1\":1,\"p2\":0,\"p3\":3},"
        "{\"kind\":\"EqualLength\",\"p0\":0,\"p1\":1,\"p2\":1,\"p3\":2},"
        "{\"kind\":\"Distance\",\"p0\":0,\"p1\":1,\"value\":20.0}"
        "]}";
    char gbuf[4096];
    size_t glen = tcad_solve_sketch_graph_json(sk_graph, gbuf, sizeof(gbuf));
    C_REQ(glen > 40 && strstr(gbuf, "\"status\":\"FullyConstrained\"") != NULL && strstr(gbuf, "\"dof\":0") != NULL);

    /* Verify C99 ABI Native Project Eval + Export (used by Android JNI & macOS native bridge) */
    const char* mini_proj = "{\"name\":\"C99Native\",\"features\":[{\"id\":1,\"type\":\"BaseExtrude\",\"profile_pts\":[[0,0],[30,0],[30,20],[0,20]],\"height_or_depth\":10.0}]}";
    size_t mlen = tcad_eval_project_json(mini_proj, 0.05, NULL, 0);
    C_REQ(mlen > 200);
    char* mbuf = (char*)malloc(mlen + 1);
    C_REQ(mbuf != NULL);
    tcad_eval_project_json(mini_proj, 0.05, mbuf, mlen + 1);
    C_REQ(strstr(mbuf, "\"manifold_valid\":true") != NULL);
    free(mbuf);
    uint8_t zip_hdr[8] = {0};
    size_t zlen = tcad_export_project_artifact(mini_proj, "tcad-zip", 0.05, zip_hdr, sizeof(zip_hdr));
    C_REQ(zlen > 400 && zip_hdr[0] == 'P' && zip_hdr[1] == 'K');

    tcad_doc_destroy(doc);
    printf("[PASS] Pure C99 FFI Consumer Binary (B-Rep + STEP + GPU Pick + Foldable HUD + DogLeg Sketch Solver OK, loupe=%.2f mm, target=%.2f mm)\n",
           hl.loupe_clearance_mm, hl.worst_target_mm);
    return 0;
}
