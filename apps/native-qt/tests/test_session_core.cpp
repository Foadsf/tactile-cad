// Windowless unit test for DocumentSession + OcctModelSession (Decisions 1-5, 7)
#include "document_session.hpp"

#include <cassert>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>

using namespace tcad;
using namespace tcad_studio;

static bool near_rel(double got, double exp, double tol = 1e-4) {
    return std::fabs(got - exp) / std::max(1.0, std::fabs(exp)) <= tol;
}

static void check(bool cond, const std::string& msg) {
    if (!cond) {
        std::cerr << "[FAIL] " << msg << "\n";
        std::exit(1);
    }
}

int main() {
    std::cout << std::fixed << std::setprecision(3);

    // 1. J1 + J4 + J8: Bracket from nothing, edit height 10->14, edit width 60->70, measure 30.000 mm
    {
        DocumentSession s;
        check(s.is_empty(), "Starts empty");

        // Sketch 1: 60x40 rect on XY
        SketchData sk1;
        sk1.plane_mode = "XY";
        sketch_add_rect(sk1, 0, 0, 60, 40, true, true);
        auto sum1 = solve_and_analyze_sketch(sk1);
        check(sum1.dof == 0 && sum1.closed_loop_count == 1 && !sum1.has_open_profile, "Sketch 1 solve failed");

        const auto f1 = s.add_sketch_extrude(sk1, "Boss", 10.0, "Base Plate");
        check(near_rel(s.outcome().volume_mm3, 24000.0), "Base extrude volume mismatch");

        // Find top face ref (z == 10, normal +Z)
        std::string top_ref;
        for (const auto& f : s.outcome().faces) {
            if (f.is_planar && f.normal[2] > 0.99 && std::fabs(f.centroid[2] - 10.0) < 0.1) top_ref = f.ref_id;
        }
        check(!top_ref.empty(), "Top face ref missing");

        // Sketch 2: undimensioned circle -> MUST have 3 DOF!
        SketchData sk2;
        sk2.plane_mode = "Face";
        sk2.host_face_ref = top_ref;
        const auto c1 = sketch_add_circle(sk2, 15, 20, 5.0, false, false);
        auto sum_free = solve_and_analyze_sketch(sk2);
        check(sum_free.dof == 3, "Undimensioned circle must have 3 DOF, got " + std::to_string(sum_free.dof));

        // Now dimension circle 1 (dia 10 at (15,20)) and add circle 2 (dia 10 at (45,20))
        sketch_update_circle(sk2, c1, 15, 20, 10.0, true, true);
        sketch_add_circle(sk2, 45, 20, 5.0, true, true);
        auto sum2 = solve_and_analyze_sketch(sk2);
        check(sum2.dof == 0 && sum2.closed_loop_count == 2, "2-circle sketch solve failed");

        s.add_sketch_extrude(sk2, "CutThrough", 10.0, "Mounting Holes");
        const double exp_h = 24000.0 - 2.0 * kPi * 25.0 * 10.0;
        check(near_rel(s.outcome().volume_mm3, exp_h), "2-hole cut volume mismatch");

        // Find the 4 vertical outer edges
        std::vector<std::string> vert_edges;
        for (const auto& e : s.outcome().edges) {
            if (e.is_linear && std::fabs(e.p0[0] - e.p1[0]) < 1e-4 && std::fabs(e.p0[1] - e.p1[1]) < 1e-4 && std::fabs(e.length_mm - 10.0) < 0.1) {
                vert_edges.push_back(e.ref_id);
            }
        }
        check(vert_edges.size() == 4, "Expected 4 vertical edges, got " + std::to_string(vert_edges.size()));

        const auto f_fil = s.add_fillet_or_chamfer(vert_edges, 5.0, false);
        const double exp_j1 = (2400.0 - (4.0 - kPi) * 25.0) * 10.0 - 2.0 * kPi * 25.0 * 10.0;
        std::cout << "[CORE J1] vol=" << s.outcome().volume_mm3 << " exp=" << exp_j1 << "\n";
        check(s.outcome().valid && near_rel(s.outcome().volume_mm3, exp_j1), "J1 bracket volume mismatch");

        // J8: measure two hole walls -> 30.000 mm
        std::vector<std::string> hole_walls;
        for (const auto& f : s.outcome().faces) {
            if (f.is_cylindrical && std::fabs(f.radius_mm - 5.0) < 0.01 && f.area_mm2 > 200.0) {
                hole_walls.push_back(f.ref_id);
            }
        }
        check(hole_walls.size() == 2, "Expected 2 hole cylindrical walls, got " + std::to_string(hole_walls.size()));
        auto m_dia = s.measure_single(hole_walls[0]);
        check(m_dia.valid && std::fabs(m_dia.primary_value - 10.0) < 1e-3, "Hole diameter measure failed: " + m_dia.summary);
        auto m_c2c = s.measure_pair(hole_walls[0], hole_walls[1]);
        std::cout << "[CORE J8] " << m_c2c.summary << "\n";
        check(m_c2c.valid && std::fabs(m_c2c.primary_value - 30.0) < 1e-3, "Hole-to-hole measure failed: " + m_c2c.summary);

        // J4: change depth 10 -> 14 and width 60 -> 70
        std::string err;
        check(s.edit_feature_value(f1, 14.0, err), err);
        auto sk1_edit = s.doc().features[0].sketch;
        sketch_update_rect(sk1_edit, sk1_edit.entities[0].id, 0, 0, 70, 40, true, true);
        check(s.edit_feature_sketch(f1, sk1_edit, err), err);
        const double exp_j4 = (2800.0 - (4.0 - kPi) * 25.0) * 14.0 - 2.0 * kPi * 25.0 * 14.0;
        std::cout << "[CORE J4] vol=" << s.outcome().volume_mm3 << " exp=" << exp_j4 << "\n";
        check(s.outcome().valid && !s.outcome().any_feature_failed && near_rel(s.outcome().volume_mm3, exp_j4),
              "J4 edit volume mismatch: " + s.outcome().first_error);

        // Delete fillet, undo, redo
        check(s.delete_feature(f_fil), "Delete fillet failed");
        check(s.undo() && near_rel(s.outcome().volume_mm3, exp_j4), "Undo delete fillet failed");
        check(s.redo() && near_rel(s.outcome().volume_mm3, 2800.0 * 14.0 - 2.0 * kPi * 25.0 * 14.0), "Redo delete fillet failed");
    }

    // 2. J2: Triangle + open profile gap detection
    {
        DocumentSession s;
        SketchData sk;
        sk.plane_mode = "XY";
        sketch_add_line(sk, 0, 0, 30, 0);
        sketch_add_line(sk, 30, 0, 15, 20);
        auto open_sum = solve_and_analyze_sketch(sk);
        check(open_sum.has_open_profile && open_sum.gap_mm > 20.0, "Open profile not detected");
        // Snap close
        sketch_add_line(sk, 15, 20, 0.3, 0.2, 1.2);
        auto closed_sum = solve_and_analyze_sketch(sk);
        check(!closed_sum.has_open_profile && closed_sum.closed_loop_count == 1, "Triangle not closed by snap");
        s.add_sketch_extrude(sk, "Boss", 8.0, "Triangle");
        std::cout << "[CORE J2] vol=" << s.outcome().volume_mm3 << " exp=2400.000\n";
        check(near_rel(s.outcome().volume_mm3, 2400.0), "J2 triangle volume mismatch");
    }

    // 3. J3: True circular pocket (1 cylindrical face, 565.49 mm3 removed)
    {
        DocumentSession s;
        SketchData sk1; sk1.plane_mode = "XY";
        sketch_add_rect(sk1, 0, 0, 40, 40, true, true);
        s.add_sketch_extrude(sk1, "Boss", 15.0, "Block");
        std::string top_ref;
        for (const auto& f : s.outcome().faces)
            if (f.is_planar && f.normal[2] > 0.99 && std::fabs(f.centroid[2] - 15.0) < 0.1) top_ref = f.ref_id;
        SketchData sk2; sk2.plane_mode = "Face"; sk2.host_face_ref = top_ref;
        sketch_add_circle(sk2, 20, 20, 6.0, true, true);
        s.add_sketch_extrude(sk2, "CutBlind", 5.0, "Circular Pocket");
        const double removed = 24000.0 - s.outcome().volume_mm3;
        const double exp_rem = kPi * 36.0 * 5.0;
        std::cout << "[CORE J3] removed=" << removed << " exp=" << exp_rem << " cyl_faces=" << s.outcome().cylindrical_face_count << "\n";
        check(near_rel(removed, exp_rem) && s.outcome().cylindrical_face_count == 1, "J3 circle pocket failed");
    }

    // 4. J5: Push/Pull on Top face, Pocket floor, and Side face
    {
        DocumentSession s;
        SketchData sk1; sk1.plane_mode = "XY";
        sketch_add_rect(sk1, 0, 0, 60, 40, true, true);
        s.add_sketch_extrude(sk1, "Boss", 12.0, "Block");
        std::string top_ref;
        for (const auto& f : s.outcome().faces)
            if (f.is_planar && f.normal[2] > 0.99 && std::fabs(f.centroid[2] - 12.0) < 0.1) top_ref = f.ref_id;
        SketchData sk2; sk2.plane_mode = "Face"; sk2.host_face_ref = top_ref;
        sketch_add_rect(sk2, 20, 10, 20, 20, true, true);
        s.add_sketch_extrude(sk2, "CutBlind", 5.0, "Pocket");
        check(near_rel(s.outcome().volume_mm3, 26800.0), "J5 setup mismatch");

        // Re-find top face (z=12), pocket floor (z=7), +X side face (x=60)
        std::string top2, floor_ref, side_x;
        for (const auto& f : s.outcome().faces) {
            if (!f.is_planar) continue;
            if (f.normal[2] > 0.99 && std::fabs(f.centroid[2] - 12.0) < 0.1) top2 = f.ref_id;
            if (f.normal[2] > 0.99 && std::fabs(f.centroid[2] - 7.0) < 0.1) floor_ref = f.ref_id;
            if (f.normal[0] > 0.99 && std::fabs(f.centroid[0] - 60.0) < 0.1) side_x = f.ref_id;
        }
        check(!top2.empty() && !floor_ref.empty() && !side_x.empty(), "J5 face refs missing");

        s.add_push_pull(top2, 3.0);
        check(near_rel(s.outcome().volume_mm3, 32800.0), "J5 top pull mismatch: " + std::to_string(s.outcome().volume_mm3));
        s.add_push_pull(floor_ref, -2.0);
        check(near_rel(s.outcome().volume_mm3, 32000.0), "J5 pocket floor push mismatch: " + std::to_string(s.outcome().volume_mm3));
        s.add_push_pull(side_x, 5.0);
        std::cout << "[CORE J5] vol=" << s.outcome().volume_mm3 << " exp=35000.000 xmax=" << s.outcome().bbox_max[0] << " zmax=" << s.outcome().bbox_max[2] << "\n";
        check(near_rel(s.outcome().volume_mm3, 35000.0), "J5 side pull mismatch: " + std::to_string(s.outcome().volume_mm3));
    }

    // 5. J6: Single edge fillet, chamfer, and oversized refusal
    {
        DocumentSession s;
        SketchData sk1; sk1.plane_mode = "XY";
        sketch_add_rect(sk1, 0, 0, 40, 30, true, true);
        s.add_sketch_extrude(sk1, "Boss", 12.0, "Box");
        std::string e0, e1;
        for (const auto& e : s.outcome().edges) {
            if (e.is_linear && std::fabs(e.p0[0] - e.p1[0]) < 1e-4 && std::fabs(e.p0[1] - e.p1[1]) < 1e-4) {
                if (e0.empty()) e0 = e.ref_id; else if (e1.empty()) e1 = e.ref_id;
            }
        }
        s.add_fillet_or_chamfer({e0}, 5.0, false);
        const double exp_f = 14400.0 - (1.0 - kPi / 4.0) * 25.0 * 12.0;
        check(near_rel(s.outcome().volume_mm3, exp_f), "J6 single fillet mismatch");
        s.undo();
        s.add_fillet_or_chamfer({e0}, 5.0, true);
        const double exp_c = 14400.0 - 0.5 * 25.0 * 12.0;
        check(near_rel(s.outcome().volume_mm3, exp_c), "J6 single chamfer mismatch");
        s.add_fillet_or_chamfer({e1}, 35.0, false);
        std::cout << "[CORE J6] oversized err='" << s.outcome().first_error << "' vol=" << s.outcome().volume_mm3 << "\n";
        check(s.outcome().any_feature_failed && near_rel(s.outcome().volume_mm3, exp_c), "J6 oversized refusal failed");
    }

    // 6. J7: Shell custom 50x30x20 box
    {
        DocumentSession s;
        SketchData sk1; sk1.plane_mode = "XY";
        sketch_add_rect(sk1, 0, 0, 50, 30, true, true);
        s.add_sketch_extrude(sk1, "Boss", 20.0, "Box");
        std::string top_ref;
        for (const auto& f : s.outcome().faces)
            if (f.is_planar && f.normal[2] > 0.99 && std::fabs(f.centroid[2] - 20.0) < 0.1) top_ref = f.ref_id;
        s.add_shell({top_ref}, 2.5);
        const double exp_sh = 50.0 * 30.0 * 20.0 - 45.0 * 25.0 * 17.5;
        std::cout << "[CORE J7] vol=" << s.outcome().volume_mm3 << " exp=" << exp_sh << "\n";
        check(near_rel(s.outcome().volume_mm3, exp_sh), "J7 shell volume mismatch");
    }

    // 7. J10: Import ref_box.step, cut hole, save & reopen
    {
        const std::string ref_step = "apps/native-qt/tests/fixtures/ref_box.step";
        if (std::filesystem::exists(ref_step)) {
            DocumentSession s;
            std::string err;
            check(s.import_step(ref_step, err), "J10 import_step failed: " + err);
            const double v_imp = s.outcome().volume_mm3;
            std::string top_ref;
            double zmax = s.outcome().bbox_max[2];
            for (const auto& f : s.outcome().faces)
                if (f.is_planar && f.normal[2] > 0.99 && std::fabs(f.centroid[2] - zmax) < 0.1) top_ref = f.ref_id;
            check(!top_ref.empty(), "J10 top face not found on ref_box.step");
            SketchData sk; sk.plane_mode = "Face"; sk.host_face_ref = top_ref;
            const double cx = 0.5 * (s.outcome().bbox_min[0] + s.outcome().bbox_max[0]);
            const double cy = 0.5 * (s.outcome().bbox_min[1] + s.outcome().bbox_max[1]);
            sketch_add_circle(sk, cx, cy, 4.0, true, true);
            s.add_sketch_extrude(sk, "CutThrough", 20.0, "Hole");
            const double v_cut = s.outcome().volume_mm3;
            check(v_cut < v_imp - 10.0, "J10 cut hole did not remove material");
            const std::string tmp_proj = "build/test_j10_roundtrip.tcad";
            check(s.save_tcad(tmp_proj, err), "J10 save failed: " + err);
            DocumentSession s2;
            check(s2.open_tcad(tmp_proj, err), "J10 reopen failed: " + err);
            std::cout << "[CORE J10] imp=" << v_imp << " cut=" << v_cut << " reopen=" << s2.outcome().volume_mm3 << "\n";
            check(near_rel(s2.outcome().volume_mm3, v_cut) && s2.doc().features.size() == 2, "J10 reopen mismatch");
            std::filesystem::remove(tmp_proj);
        }
    }

    std::cout << "[ALL CORE SESSION TESTS PASSED]\n";
    return 0;
}
