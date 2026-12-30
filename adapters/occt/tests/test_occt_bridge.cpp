#include "tcad_occt.h"

#include <cmath>
#include <cstdlib>
#include <iostream>
#include <string>

#define REQUIRE(cond) do { if (!(cond)) { std::cerr << "OCCT TEST FAIL [" << __FILE__ << ":" << __LINE__ << "]: " #cond << "\n"; std::exit(1); } } while (0)

int main(int argc, char** argv) {
    constexpr double kPi = 3.14159265358979323846;

    // 1. OCCT 3D Housing: Box(80x50x18) + 4x R6 3D Fillets - Blind Pocket(32x26x8) - 2x R4 Bores + R3.5x5 Standoff Pin
    {
        tcad_occt_report_t rep{};
        tcad_occt_mesh_t mesh{};
        const char* step_path = "occt_sensor_housing.step";
        REQUIRE(tcad_occt_build_housing(80.0, 50.0, 18.0, 6.0, 8.0, 4.0, 0.05, step_path, &rep, &mesh) == 0);
        REQUIRE(rep.valid == 1 && rep.shape_valid_analyzer == 1 && rep.solid_count == 1);

        // Exact closed-form volume:
        // Base with R=6 fillets: (80*50 - (4-pi)*36)*18
        // Minus pocket (32*26*8) - 2*(pi*16*18) + pi*3.5^2*5
        const double v_base = (80.0 * 50.0 - (4.0 - kPi) * 36.0) * 18.0;
        const double v_pocket = 32.0 * 26.0 * 8.0;
        const double v_holes = 2.0 * kPi * 16.0 * 18.0;
        const double v_pin = kPi * 3.5 * 3.5 * 5.0;
        const double exact_vol = v_base - v_pocket - v_holes + v_pin;
        const double rel_err = std::abs(rep.volume_mm3 - exact_vol) / exact_vol;
        REQUIRE(rel_err < 1e-6);

        // Verify exact analytic normals are unit vectors!
        REQUIRE(mesh.vertex_count > 100 && mesh.triangle_count > 100);
        double max_norm_err = 0.0;
        for (uint32_t i = 0; i < mesh.vertex_count; ++i) {
            const double nx = mesh.normals[3 * i + 0];
            const double ny = mesh.normals[3 * i + 1];
            const double nz = mesh.normals[3 * i + 2];
            max_norm_err = std::max(max_norm_err, std::abs(std::sqrt(nx * nx + ny * ny + nz * nz) - 1.0));
        }
        REQUIRE(max_norm_err < 1e-4);
        tcad_occt_mesh_free(&mesh);

        // Round-trip STEP AP242 back through STEPControl_Reader!
        tcad_occt_report_t rt{};
        REQUIRE(tcad_occt_verify_step_file(step_path, 0.05, &rt, nullptr) == 0);
        REQUIRE(rt.valid == 1 && rt.shape_valid_analyzer == 1);
        REQUIRE(std::abs(rt.volume_mm3 - rep.volume_mm3) / rep.volume_mm3 < 1e-6);

        std::cout << "[PASS] OCCT 7.9.2 3D Boolean Housing + Rolling-Ball Fillets + STEP AP242 Round-Trip "
                  << "(vol=" << rep.volume_mm3 << " mm^3, exact_err=" << rel_err
                  << ", max_normal_err=" << max_norm_err << ", faces=" << rep.face_count << ")\n";
    }

    // 2. OCCT 3D Shelled Enclosure via BRepOffsetAPI_MakeThickSolid
    {
        tcad_occt_report_t rep{};
        REQUIRE(tcad_occt_build_shelled_enclosure(60.0, 40.0, 20.0, 6.0, 2.5, 0.05, "occt_shelled_enclosure.step", &rep, nullptr) == 0);
        REQUIRE(rep.valid == 1 && rep.shape_valid_analyzer == 1 && rep.solid_count == 1);
        const double a_out = 2400.0 - (4.0 - kPi) * 36.0;
        const double a_in  = 55.0 * 35.0 - (4.0 - kPi) * 12.25;
        const double exact_vol = a_out * 20.0 - a_in * 17.5;
        const double rel_err = std::abs(rep.volume_mm3 - exact_vol) / exact_vol;
        REQUIRE(rel_err < 1e-5);
        std::cout << "[PASS] OCCT 7.9.2 BRepOffsetAPI_MakeThickSolid Shelling (vol=" << rep.volume_mm3
                  << " mm^3, exact_err=" << rel_err << ", faces=" << rep.face_count << ")\n";
    }

    // 3. OCCT 3D Axisymmetric Revolve Flange + 3D Rim Rolling-Ball Fillet
    {
        tcad_occt_report_t rep{};
        REQUIRE(tcad_occt_build_revolve_flange(10.0, 32.0, 18.0, 6.0, 22.0, 1.5, 0.05, "occt_revolve_flange.step", &rep, nullptr) == 0);
        REQUIRE(rep.valid == 1 && rep.shape_valid_analyzer == 1 && rep.solid_count == 1);
        REQUIRE(rep.volume_mm3 > 30000.0 && rep.volume_mm3 < 33000.0);
        std::cout << "[PASS] OCCT 7.9.2 BRepPrimAPI_MakeRevol + 3D Rim Fillet (vol=" << rep.volume_mm3
                  << " mm^3, faces=" << rep.face_count << ")\n";
    }

    // 4. General OCCT Feature-Graph Evaluator: Arbitrary .tcad with Chamfer + User Boss + Cone Boolean + Over-Radius Clamp
    {
        const char* user_tcad = R"JSON({
          "name": "ArbitraryUserPart",
          "features": [
            {"id": 1, "type": "BaseExtrude", "profile_pts": [[0,0],[60,0],[60,40],[0,40]], "height_or_depth": 14.0},
            {"id": 2, "type": "CornerFillet", "as_chamfer": true, "corner_radii": [[0, 4.0],[1, 4.0],[2, 4.0],[3, 4.0]]},
            {"id": 3, "type": "ThroughHole", "circle_center": [12.0, 20.0], "radius": 3.5},
            {"id": 4, "type": "FaceBoss", "host_face_tag": "CapTop", "is_circle_profile": true, "circle_center": [30.0, 20.0], "radius": 6.0, "height_or_depth": 8.0},
            {"id": 5, "type": "PrimitiveBoolean", "prim_kind": "Cone", "bool_op": "Fuse", "wp_origin": [48.0, 20.0, 14.0], "radius": 5.0, "height_or_depth": 7.0}
          ]
        })JSON";
        tcad_occt_report_t rep{};
        tcad_occt_mesh_t mesh{};
        REQUIRE(tcad_occt_eval_project(user_tcad, 0.05, "occt_user_eval.step", &rep, &mesh) == 0);
        REQUIRE(rep.valid == 1 && rep.shape_valid_analyzer == 1 && rep.solid_count == 1);
        REQUIRE(rep.volume_mm3 > 32000.0 && rep.volume_mm3 < 36000.0);
        REQUIRE(mesh.vertex_count > 100 && mesh.triangle_count > 100);
        tcad_occt_mesh_free(&mesh);

        // Over-radius fillet soft clamping check (requested R=35mm on 40mm wide plate -> clamped safely)
        const char* over_tcad = R"JSON({
          "name": "OverRadiusClampTest",
          "features": [
            {"id": 1, "type": "BaseExtrude", "profile_pts": [[0,0],[60,0],[60,40],[0,40]], "height_or_depth": 14.0},
            {"id": 2, "type": "CornerFillet", "as_chamfer": false, "corner_radii": [[0, 35.0]]}
          ]
        })JSON";
        tcad_occt_report_t orep{};
        REQUIRE(tcad_occt_eval_project(over_tcad, 0.08, nullptr, &orep, nullptr) == 0);
        REQUIRE(orep.valid == 1 && orep.fillet_clamped == 1 && orep.applied_fillet_mm < 20.0);

        // Regression check for FacePocket on CapTop (host_normal=(0,0,1), extrude_dir=(0,0,-1)):
        // Ensures make_poly_prism does NOT flip Y-axis when extruding downward into the plate!
        const char* pocket_tcad = R"JSON({
          "name": "FacePocketYAxisRegression",
          "features": [
            {"id": 1, "type": "BaseExtrude", "profile_pts": [[0,0],[80,0],[80,50],[0,50]], "height_or_depth": 18.0},
            {"id": 2, "type": "FacePocket", "host_face_tag": "CapTop",
             "profile_pts": [[24,12],[56,12],[56,38],[24,38]], "height_or_depth": 8.0},
            {"id": 3, "type": "FaceBoss", "host_face_tag": "PocketFloor:2", "is_circle_profile": true,
             "circle_center": [40.0, 25.0], "radius": 3.5, "height_or_depth": 5.0}
          ]
        })JSON";
        tcad_occt_report_t prep{};
        REQUIRE(tcad_occt_eval_project(pocket_tcad, 0.05, nullptr, &prep, nullptr) == 0);
        REQUIRE(prep.valid == 1 && prep.shape_valid_analyzer == 1 && prep.solid_count == 1);
        const double expected_pvol = 80.0 * 50.0 * 18.0 - 32.0 * 26.0 * 8.0 + kPi * 3.5 * 3.5 * 5.0;
        const double p_rel_err = std::abs(prep.volume_mm3 - expected_pvol) / expected_pvol;
        REQUIRE(p_rel_err < 1e-5);
        std::cout << "[PASS] OCCT 7.9.2 General .tcad Feature-Graph Evaluator (Chamfer + User Boss + Cone Fuse vol="
                  << rep.volume_mm3 << " mm^3, over-radius clamped to R=" << orep.applied_fillet_mm
                  << " mm, CapTop FacePocket+Pin regression vol=" << prep.volume_mm3
                  << " mm^3, exact_err=" << p_rel_err << ")\n";
    }

    // 4b. Wave 3 Features: Selective Single Horizontal Edge Fillet + Loft + Sweep + CircularPattern + Mirror
    {
        const char* wave3_tcad = R"JSON({
          "name": "Wave3FullFeatureSuite",
          "features": [
            {"id": 1, "type": "BaseExtrude", "profile_pts": [[0,0],[60,0],[60,40],[0,40]], "height_or_depth": 14.0},
            {"id": 2, "type": "CornerFillet", "as_chamfer": false, "edge_filter_mode": "selected_edge",
             "selected_edge_midpoints": [[30.0, 0.0, 14.0]], "corner_radii": [[0, 3.0]]},
            {"id": 3, "type": "Loft", "wp_origin": [30.0, 20.0, 14.0], "radius": 8.0, "top_scale": 0.55, "height_or_depth": 10.0},
            {"id": 4, "type": "Sweep", "radius": 2.5, "sweep_path_pts": [[12.0, 20.0, 13.5], [12.0, 20.0, 24.0], [20.0, 20.0, 28.0]]},
            {"id": 5, "type": "CircularPattern", "pattern_origin": [48.0, 20.0, 14.0], "pattern_count": 4, "pattern_spacing_mm": 6.5, "radius": 1.8, "height_or_depth": 4.0},
            {"id": 6, "type": "Mirror", "pattern_origin": [0.0, 0.0, 0.0], "pattern_axis": [1.0, 0.0, 0.0]}
          ]
        })JSON";
        tcad_occt_report_t w3{};
        tcad_occt_mesh_t w3m{};
        REQUIRE(tcad_occt_eval_project(wave3_tcad, 0.08, nullptr, &w3, &w3m) == 0);
        REQUIRE(w3.valid == 1 && w3.shape_valid_analyzer == 1 && w3.solid_count == 1);
        // Base block = 60*40*14 = 33600 mm^3; mirrored across X=0 doubles it to > 67000 mm^3!
        REQUIRE(w3.volume_mm3 > 68000.0 && w3.volume_mm3 < 85000.0);
        REQUIRE(w3m.vertex_count > 400 && w3m.triangle_count > 400);
        tcad_occt_mesh_free(&w3m);
        std::cout << "[PASS] OCCT 7.9.2 Wave 3 Suite (Selective Horizontal Edge Fillet + Loft + Sweep + CircularPattern + Mirror, vol="
                  << w3.volume_mm3 << " mm^3, faces=" << w3.face_count << ", lineage_edges=" << w3.tracked_lineage_edges << ")\n";
        REQUIRE(w3.tracked_lineage_edges >= 8);
    }

    // 4c. Wave 5 Suite: Multi-Body Assembly with Mates + HLRBRep_Algo True Hidden-Line 3-View SVG Blueprint
    {
        const char* asm_tcad = R"JSON({
          "name": "MultiBodyAssembly",
          "features": [
            {"id": 1, "type": "BaseExtrude", "profile_pts": [[0,0],[50,0],[50,40],[0,40]], "height_or_depth": 12.0},
            {"id": 2, "type": "ThroughHole", "circle_center": [25.0, 20.0], "radius": 5.0}
          ],
          "bodies": [
            {"id": 1, "name": "MatedCap", "prim_kind": "Cylinder", "position": [0.0, 0.0, 0.0], "size": [10.0, 10.0, 8.0]}
          ],
          "mates": [
            {"id": 1, "kind": "Concentric", "body_a": 0, "body_b": 1, "anchor_a": [25.0, 20.0, 12.0], "anchor_b": [0.0, 0.0, 0.0], "axis": [0.0, 0.0, 1.0], "offset_mm": 0.5}
          ]
        })JSON";
        tcad_occt_report_t arep{};
        REQUIRE(tcad_occt_eval_project(asm_tcad, 0.08, nullptr, &arep, nullptr) == 0);
        REQUIRE(arep.valid == 1 && arep.solid_count == 2 && arep.volume_mm3 > 25000.0);

        uint32_t vis_e = 0, hid_e = 0;
        const size_t svg_len = tcad_occt_export_hlr_svg(asm_tcad, nullptr, 0, &vis_e, &hid_e);
        REQUIRE(svg_len > 600 && vis_e >= 6 && hid_e >= 1);
        std::string svg(svg_len + 1, '\0');
        tcad_occt_export_hlr_svg(asm_tcad, svg.data(), svg.size(), &vis_e, &hid_e);
        REQUIRE(svg.find("stroke-dasharray=") != std::string::npos);
        REQUIRE(svg.find("data-view=\"TOP\"") != std::string::npos && svg.find("data-view=\"FRONT\"") != std::string::npos);
        std::cout << "[PASS] OCCT 7.9.2 Wave 5 Suite (Multi-Body Compound solids=" << arep.solid_count
                  << ", vol=" << arep.volume_mm3 << " mm^3; HLRBRep_Algo 3-View SVG=" << svg_len
                  << " B, visible_edges=" << vis_e << ", hidden_dashed_edges=" << hid_e << ")\n";
    }

    // 4d. MBD / PMI / GD&T ISO 10303-242 (STEP AP242) XCAF Semantic PMI Export & STEPCAFControl_Reader Round-Trip
    {
        const char* pmi_tcad = R"JSON({
          "name": "PmiGdtSensorHousing",
          "features": [
            {"id": 1, "type": "BaseExtrude", "profile_pts": [[0,0],[80,0],[80,50],[0,50]], "height_or_depth": 18.0},
            {"id": 2, "type": "ThroughHole", "circle_center": [12.0, 25.0], "radius": 4.0},
            {"id": 3, "type": "ThroughHole", "circle_center": [68.0, 25.0], "radius": 4.0}
          ],
          "pmi": {
            "datums": [
              {"id": 1, "label": "A", "host_face_tag": "CapBottom", "anchor_pt": [40,25,0], "anchor_normal": [0,0,-1]},
              {"id": 2, "label": "B", "host_face_tag": "SidePlane:0", "anchor_pt": [40,0,9], "anchor_normal": [0,-1,0]},
              {"id": 3, "label": "C", "host_face_tag": "SidePlane:3", "anchor_pt": [0,25,9], "anchor_normal": [-1,0,0]}
            ],
            "fcfs": [
              {"id": 1, "name": "BaseFlatness", "characteristic": "Flatness", "tolerance_mm": 0.05, "anchor_pt": [40,25,0], "anchor_normal": [0,0,-1]},
              {"id": 2, "name": "TopParallelism", "characteristic": "Parallelism", "tolerance_mm": 0.08, "datums": [{"label": "A"}], "anchor_pt": [40,25,18], "anchor_normal": [0,0,1]},
              {"id": 3, "name": "MountBorePos", "characteristic": "Position", "zone_shape": "Diameter", "tolerance_mm": 0.15, "mat_mod": "MMC", "is_feature_of_size": true, "datums": [{"label": "A"},{"label": "B"},{"label": "C"}], "anchor_pt": [12,25,9], "anchor_normal": [0,0,1]}
            ],
            "dimensions": [
              {"id": 1, "name": "MountBoreDia", "kind": "HoleCallout", "nominal_mm": 8.0, "tol_plus_mm": 0.015, "tol_minus_mm": 0.0, "anchor_pt": [12,25,9]},
              {"id": 2, "name": "HousingHeight", "kind": "Linear", "nominal_mm": 18.0, "tol_plus_mm": 0.05, "tol_minus_mm": -0.05, "anchor_pt": [80,25,9]}
            ],
            "saved_views": [
              {"id": 1, "name": "All PMI", "yaw_deg": 38.0, "pitch_deg": 28.0, "zoom": 1.0},
              {"id": 2, "name": "Datums A|B|C", "yaw_deg": 30.0, "pitch_deg": 20.0, "zoom": 1.1}
            ]
          }
        })JSON";
        tcad_occt_pmi_report_t wrep{}, rrep{};
        const int32_t wrc = tcad_occt_export_pmi_step_ap242(pmi_tcad, "occt_pmi_ap242.step", &wrep);
        if (wrc != 0) std::cerr << "[PMI TEST] export rc=" << wrc << "\n";
        REQUIRE(wrc == 0);
        REQUIRE(wrep.valid == 1 && wrep.datum_count == 3 && wrep.geom_tol_count == 3 && wrep.dimension_count == 2 && wrep.view_count == 2);
        REQUIRE(tcad_occt_verify_pmi_step_file("occt_pmi_ap242.step", &rrep) == 0);
        REQUIRE(rrep.valid == 1 && rrep.datum_count >= 3 && rrep.geom_tol_count >= 3 && rrep.dimension_count >= 2);
        std::cout << "[PASS] OCCT 7.9.2 XCAF STEP AP242 Semantic PMI Export & STEPCAFControl_Reader Round-Trip "
                  << "(wrote D=" << wrep.datum_count << " FCF=" << wrep.geom_tol_count << " Dim=" << wrep.dimension_count << " Views=" << wrep.view_count
                  << " -> read back D=" << rrep.datum_count << " FCF=" << rrep.geom_tol_count << " Dim=" << rrep.dimension_count << " Views=" << rrep.view_count << ")\n";
    }

    // 5. Optional Independent Cross-Oracle: Import external STEP files produced by pure C++20 core!
    for (int i = 1; i < argc; ++i) {
        tcad_occt_report_t ext{};
        REQUIRE(tcad_occt_verify_step_file(argv[i], 0.05, &ext, nullptr) == 0);
        REQUIRE(ext.valid == 1 && ext.face_count >= 6 && ext.volume_mm3 > 100.0);
        std::cout << "[PASS] OCCT Cross-Oracle Imported Core STEP '" << argv[i]
                  << "' (analyzer=" << ext.shape_valid_analyzer << ", solids=" << ext.solid_count
                  << ", faces=" << ext.face_count << ", vol=" << ext.volume_mm3 << " mm^3)\n";
    }

    std::cout << "\nALL OPENCASCADE 7.9.2 ADAPTER TESTS PASSED.\n";
    return 0;
}
