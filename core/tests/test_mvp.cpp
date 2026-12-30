#include "tcad/features.hpp"
#include "tcad/interop.hpp"
#include "tcad/project_io.hpp"

#include <cmath>
#include <cstdlib>
#include <iostream>

using namespace tcad;

#define REQUIRE(cond) do { if (!(cond)) { std::cerr << "MVP FAIL [" << __FILE__ << ":" << __LINE__ << "]: " #cond << "\n"; std::exit(1); } } while (0)

static void test_revolve_flange_and_step_roundtrip() {
    // Stepped flange with inner bore R=10, flange R=32 (h=6), tapered neck to R=18 at z=22
    const std::vector<Vec2> rz = {
        {10.0, 0.0}, {32.0, 0.0}, {32.0, 6.0},
        {22.0, 6.0}, {18.0, 22.0}, {10.0, 22.0}
    };
    const Workplane3D wp = Workplane3D::from_origin_normal({5.0, -3.0, 2.0}, {1.0, 1.0, 2.0});
    const Solid flange = revolve_profile_on_workplane(10, wp, rz, 0.01);
    const auto mrep = flange.verify_manifold();
    REQUIRE(mrep.valid && mrep.genus == 1);

    const double exact_vol = exact_revolve_volume_mm3(rz);
    const double exact_area = exact_revolve_surface_area_mm2(rz);
    const auto mesh = tessellate_solid(flange, 0.005);
    const double vol_err = std::abs(mesh.mesh_volume_mm3() - exact_vol) / exact_vol;
    const double area_err = std::abs(mesh.mesh_surface_area_mm2() - exact_area) / exact_area;
    REQUIRE(vol_err < 1e-3);
    REQUIRE(area_err < 1e-3);

    // Full AP242 STEP export (with PRODUCT_DEFINITION tree) + round-trip import!
    const std::string step = export_step_ap242_full(flange, "SteppedFlange");
    REQUIRE(step.find("PRODUCT_DEFINITION_SHAPE") != std::string::npos);
    REQUIRE(step.find("SHAPE_DEFINITION_REPRESENTATION") != std::string::npos);
    REQUIRE(step.find("CONICAL_SURFACE") != std::string::npos);
    REQUIRE(step.find("CYLINDRICAL_SURFACE") != std::string::npos);
    REQUIRE(validate_step_ap242(step).valid);

    const Solid reimported = import_step_ap242(step);
    REQUIRE(reimported.verify_manifold().valid);
    REQUIRE(reimported.faces.size() == flange.faces.size());

    std::cout << "[PASS] Analytic 3D Revolve Flange (genus=1 DCEL OK, exact_vol=" << exact_vol
              << " mm^3, vol_err=" << vol_err << ", full STEP AP242 round-trip OK)\n";
}

static void test_multi_face_boss_pocket_sidewall_and_roundtrip() {
    // 80 x 50 x 18 mm block with R=6 fillets + 2x R=4 through-holes
    std::vector<Vec2> rect = {{0, 0}, {80, 0}, {80, 50}, {0, 50}};
    auto base_segs = fillet_polygon_corners(rect, {{0, 6}, {1, 6}, {2, 6}, {3, 6}}, false);
    std::vector<ThroughHoleSpec> holes = {{1, {12, 25}, 4.0}, {2, {68, 25}, 4.0}};
    Solid s = extrude_profile_on_workplane(1, Workplane3D::xy(), base_segs, holes, 18.0);
    const double v_base = s.exact_extruded_volume_mm3();

    // 1. Cut rounded blind pocket 32 x 26 x 8 mm (R=3 corners) into CapTop
    const std::size_t cap_top_idx = resolve_host_face_index(s, "CapTop");
    const auto pocket_prof = make_rect_profile_2d(24.0, 12.0, 32.0, 26.0, 3.0);
    apply_face_boss_or_pocket(s, 2, cap_top_idx, pocket_prof, 8.0, true, 0.01);
    const double v_pocket = (32.0 * 26.0 - (4.0 - kPi) * 9.0) * 8.0;

    // 2. Extrude cylindrical standoff boss (R=3.5, h=5) ON TOP of the recessed PocketFloor!
    const std::size_t floor_idx = resolve_host_face_index(s, "PocketFloor:2");
    apply_face_boss_or_pocket(s, 3, floor_idx, make_circle_profile_2d({40.0, 25.0}, 3.5), 5.0, false, 0.01);
    const double v_pin = kPi * 3.5 * 3.5 * 5.0;

    // 3. Cut a connector recess pocket (16 x 8 x 3 mm) directly into a vertical SidePlane!
    const std::size_t side_idx = resolve_host_face_index(s, "SidePlane:1");
    // Local frame on SidePlane:1 (y=0 face, x in [6..74], z in [0..18]):
    // Place pocket safely centered using host face bounds!
    const auto& sf = s.faces[side_idx];
    const Workplane3D swp = workplane_from_face(s, side_idx);
    Vec2 cmin{1e9, 1e9}, cmax{-1e9, -1e9};
    for (std::size_t hi : s.loops[sf.loops[0]].half_edges) {
        const Vec3 lp = swp.to_local(s.vertices[s.half_edges[hi].origin_vertex].pos);
        cmin.x = std::min(cmin.x, lp.x); cmax.x = std::max(cmax.x, lp.x);
        cmin.y = std::min(cmin.y, lp.y); cmax.y = std::max(cmax.y, lp.y);
    }
    const Vec2 sc{0.5 * (cmin.x + cmax.x), 0.5 * (cmin.y + cmax.y)};
    const double sw = std::min(16.0, 0.4 * (cmax.x - cmin.x));
    const double sh = std::min(8.0, 0.4 * (cmax.y - cmin.y));
    apply_face_boss_or_pocket(s, 4, side_idx, make_rect_profile_2d(sc.x - 0.5 * sw, sc.y - 0.5 * sh, sw, sh, 0.0), 3.0, true, 0.01);
    const double v_side_cut = sw * sh * 3.0;

    // Verify full DCEL 2-manifold after 4 nested 3D features!
    const auto mrep = s.verify_manifold();
    REQUIRE(mrep.valid);

    const double expected_vol = v_base - v_pocket + v_pin - v_side_cut;
    const auto mesh = tessellate_solid(s, 0.008);
    const double rel_err = std::abs(mesh.mesh_volume_mm3() - expected_vol) / expected_vol;
    REQUIRE(rel_err < 5e-4);

    // Full STEP AP242 Export -> Import Round-Trip -> Verify Manifold & Volume!
    const std::string step = export_step_ap242_full(s, "MultiFaceHousing");
    REQUIRE(validate_step_ap242(step).valid);
    const Solid reimported = import_step_ap242(step);
    const auto rrep = reimported.verify_manifold();
    REQUIRE(rrep.valid);
    REQUIRE(reimported.faces.size() == s.faces.size());
    const auto rmesh = tessellate_solid(reimported, 0.008);
    const double rt_err = std::abs(rmesh.mesh_volume_mm3() - expected_vol) / expected_vol;
    REQUIRE(rt_err < 1e-3);

    std::cout << "[PASS] Multi-Face Boss + Blind Pocket + Nested Pin + Side-Wall Cut (DCEL manifold OK, vol="
              << mesh.mesh_volume_mm3() << " vs exact=" << expected_vol << ", STEP round-trip err=" << rt_err << ")\n";
}

static void test_shell_hollowing_and_project_persistence_rollback() {
    ProjectDocument doc;
    doc.name = "ShelledEnclosure_MVP";

    FeatureNode base;
    base.id = 1; base.type = FeatureType::BaseExtrude; base.name = "Box 60x40x20";
    base.profile_pts = {{0, 0}, {60, 0}, {60, 40}, {0, 40}};
    base.height_or_depth = 20.0;
    doc.features.push_back(base);

    FeatureNode fil;
    fil.id = 2; fil.type = FeatureType::CornerFillet; fil.name = "Fillets R6";
    fil.corner_radii = {{0, 6.0}, {1, 6.0}, {2, 6.0}, {3, 6.0}};
    doc.features.push_back(fil);

    FeatureNode sh;
    sh.id = 3; sh.type = FeatureType::Shell; sh.name = "Shell Wall 2.5mm";
    sh.wall_thickness = 2.5;
    doc.features.push_back(sh);

    // 1. Build full shelled enclosure and verify closed-form volume:
    // Outer area: 60*40 - (4-pi)*6^2; Inner cavity: 55*35 - (4-pi)*3.5^2, cavity depth = 17.5 mm
    const auto b_full = build_project(doc, 0.01);
    REQUIRE(b_full.manifold.valid);
    const double a_out = 2400.0 - (4.0 - kPi) * 36.0;
    const double a_in  = 55.0 * 35.0 - (4.0 - kPi) * 12.25;
    const double expected_shell_vol = a_out * 20.0 - a_in * 17.5;
    REQUIRE(std::abs(b_full.mesh_volume_mm3 - expected_shell_vol) / expected_shell_vol < 5e-4);

    // 2. Lossless .tcad JSON save -> reload round-trip
    const std::string saved_json = serialize_project_tcad(doc);
    ProjectDocument reloaded = deserialize_project_tcad(saved_json);
    const auto b_reloaded = build_project(reloaded, 0.01);
    REQUIRE(b_reloaded.manifold.valid);
    REQUIRE(std::abs(b_reloaded.mesh_volume_mm3 - b_full.mesh_volume_mm3) < 1e-9);

    // 3. Rollback cursor to feature 2 (before Shell) -> recovers solid un-shelled volume!
    reloaded.rollback_count = 2;
    const auto b_rolled = build_project(reloaded, 0.01);
    REQUIRE(b_rolled.manifold.valid);
    REQUIRE(std::abs(b_rolled.mesh_volume_mm3 - a_out * 20.0) / (a_out * 20.0) < 5e-4);

    // 4. Edit parameter in history (change wall thickness to 4.0mm) & suppress/unsuppress
    reloaded.rollback_count = 999;
    reloaded.find_feature(3)->wall_thickness = 4.0;
    const auto b_edited = build_project(reloaded, 0.01);
    REQUIRE(b_edited.manifold.valid && b_edited.mesh_volume_mm3 > b_full.mesh_volume_mm3);

    reloaded.toggle_suppress(3);
    const auto b_supp = build_project(reloaded, 0.01);
    REQUIRE(std::abs(b_supp.mesh_volume_mm3 - b_rolled.mesh_volume_mm3) < 1e-6);

    // 5. Export 3MF & Binary STL bytes and check headers
    const auto tmf = export_3mf_bytes(b_full.mesh, doc.name);
    REQUIRE(tmf.size() > 500 && tmf[0] == 'P' && tmf[1] == 'K');
    const auto stl = export_stl_binary(b_full.mesh, doc.name);
    const std::size_t expected_stl_len = 84 + (b_full.mesh.triangle_indices.size() / 3) * 50;
    REQUIRE(stl.size() == expected_stl_len);

    std::cout << "[PASS] Shell Hollowing + .tcad JSON Persistence + Rollback/Edit/Suppress + 3MF & Binary STL OK\n";
}

static void test_dxf_svg_2d_vector_export() {
    auto doc = ProjectDocument{};
    doc.name = "VectorDrawingTest";
    FeatureNode base;
    base.id = 1; base.type = FeatureType::BaseExtrude; base.name = "Plate";
    base.profile_pts = {{0, 0}, {60, 0}, {60, 40}, {0, 40}};
    base.height_or_depth = 12.0;
    doc.features.push_back(base);
    const auto built = build_project(doc, 0.02);
    const auto dxf = export_dxf_2d(built.mesh, doc.name);
    const auto svg = export_svg_2d(built.mesh, doc.name);
    REQUIRE(dxf.find("AC1009") != std::string::npos);
    REQUIRE(dxf.find("ENTITIES") != std::string::npos);
    REQUIRE(dxf.find("OUTLINE_FRONT") != std::string::npos);
    REQUIRE(dxf.find("OUTLINE_TOP") != std::string::npos);
    REQUIRE(dxf.find("OUTLINE_RIGHT") != std::string::npos);
    REQUIRE(dxf.find("DIMENSIONS") != std::string::npos);
    REQUIRE(dxf.find("EOF") != std::string::npos);
    REQUIRE(svg.find("<svg ") != std::string::npos);
    REQUIRE(svg.find("TOP VIEW") != std::string::npos);
    REQUIRE(svg.find("FRONT VIEW") != std::string::npos);
    REQUIRE(svg.find("RIGHT VIEW") != std::string::npos);
    REQUIRE(svg.find("<line ") != std::string::npos);
    REQUIRE(svg.find("</svg>") != std::string::npos);
    std::cout << "[PASS] 3-View Dimensioned Blueprint DXF (" << dxf.size() << " B) & SVG (" << svg.size() << " B) Exporters\n";
}

static void test_tcad_zip_container_and_wave3_schema() {
    ProjectDocument doc;
    doc.name = "CachedZipPart";
    FeatureNode base;
    base.id = 1; base.type = FeatureType::BaseExtrude; base.name = "Base";
    base.profile_pts = {{0, 0}, {50, 0}, {50, 40}, {0, 40}};
    base.height_or_depth = 15.0;
    doc.features.push_back(base);

    FeatureNode edge_fil;
    edge_fil.id = 2; edge_fil.type = FeatureType::CornerFillet; edge_fil.name = "Top Rim Fillet";
    edge_fil.edge_filter_mode = "selected_edge";
    edge_fil.selected_edge_midpoints.push_back({25.0, 0.0, 15.0});
    edge_fil.corner_radii = {{0, 3.0}};
    doc.features.push_back(edge_fil);

    FeatureNode loft;
    loft.id = 3; loft.type = FeatureType::Loft; loft.name = "Tapered Neck";
    loft.wp_origin = {25.0, 20.0, 15.0};
    loft.radius = 6.0; loft.top_scale = 0.55; loft.height_or_depth = 10.0;
    doc.features.push_back(loft);

    const auto built = build_project(doc, 0.02);
    REQUIRE(built.manifold.valid && built.mesh_volume_mm3 > 30000.0);

    const auto step = export_step_ap242_full(built.solid, doc.name);
    const auto zip_bytes = export_tcad_zip_bytes(doc, step, "{\"cached\":true}");
    REQUIRE(zip_bytes.size() > 500 && zip_bytes[0] == 'P' && zip_bytes[1] == 'K');

    const std::string raw(reinterpret_cast<const char*>(zip_bytes.data()), zip_bytes.size());
    const auto reopened = deserialize_project_tcad_any(raw);
    REQUIRE(reopened.name == "CachedZipPart" && reopened.features.size() == 3);
    REQUIRE(reopened.features[1].edge_filter_mode == "selected_edge");
    REQUIRE(reopened.features[1].selected_edge_midpoints.size() == 1);
    REQUIRE(reopened.features[2].type == FeatureType::Loft && std::abs(reopened.features[2].top_scale - 0.55) < 1e-6);
    const std::string cached_step = zip_util::extract_store_zip_entry(raw, "cache/model.step");
    REQUIRE(validate_step_ap242(cached_step).valid);

    // Multi-Body Assembly + Mate schema roundtrip
    BodyInstance cover;
    cover.id = 1; cover.name = "TopCover"; cover.prim_kind = "Box";
    cover.position = {0.0, 0.0, 15.0}; cover.size_or_r_h = {50.0, 40.0, 4.0};
    doc.bodies.push_back(cover);
    AssemblyMate mate;
    mate.id = 1; mate.kind = "Coincident"; mate.body_a = 0; mate.body_b = 1;
    mate.anchor_a = {0.0, 0.0, 15.0}; mate.anchor_b = {0.0, 0.0, 15.0}; mate.axis = {0.0, 0.0, 1.0};
    doc.mates.push_back(mate);
    const auto reopened_asm = deserialize_project_tcad(serialize_project_tcad(doc));
    REQUIRE(reopened_asm.bodies.size() == 1 && reopened_asm.mates.size() == 1 && reopened_asm.mates[0].kind == "Coincident");

    // Wave 6 Core C++20 Parity: Loft + Sweep + Mirror + Multi-Body Assembly + HLR Hidden-Line 3-View SVG
    ProjectDocument parity;
    parity.name = "Wave6CoreParity";
    FeatureNode pbase; pbase.id = 1; pbase.type = FeatureType::BaseExtrude;
    pbase.profile_pts = {{0, 0}, {50, 0}, {50, 40}, {0, 40}}; pbase.height_or_depth = 12.0;
    parity.features.push_back(pbase);
    const auto base_res = build_project(parity, 0.05);

    FeatureNode ploft; ploft.id = 2; ploft.type = FeatureType::Loft;
    ploft.wp_origin = {25, 20, 12}; ploft.radius = 8.0; ploft.top_scale = 0.5; ploft.height_or_depth = 10.0;
    parity.features.push_back(ploft);
    FeatureNode psweep; psweep.id = 3; psweep.type = FeatureType::Sweep;
    psweep.radius = 2.0; psweep.sweep_path_pts = {{8, 8, 12}, {8, 8, 22}, {18, 8, 25}};
    parity.features.push_back(psweep);
    FeatureNode pmir; pmir.id = 4; pmir.type = FeatureType::Mirror;
    pmir.pattern_origin = {-2.0, 0.0, 0.0}; pmir.pattern_axis = {1.0, 0.0, 0.0};
    parity.features.push_back(pmir);
    parity.bodies.push_back(cover);
    parity.mates.push_back(mate);

    const auto full_res = build_project(parity, 0.05);
    // Mirrored base + loft + sweep + 50x40x4 box (8000 mm^3) must exceed 2x base_res (48000 mm^3)
    REQUIRE(full_res.mesh_volume_mm3 > base_res.mesh_volume_mm3 * 2.0 + 7500.0);
    const std::string hlr_svg = export_svg_2d(full_res.mesh, "Wave6CoreParity");
    REQUIRE(hlr_svg.find("id=\"visible-edges\"") != std::string::npos);
    REQUIRE(hlr_svg.find("id=\"hidden-edges\"") != std::string::npos);
    REQUIRE(hlr_svg.find("stroke-dasharray=\"2.0 1.4\"") != std::string::npos);

    // Wave 7 ISO 10303-42 Multi-Body MANIFOLD_SOLID_BREP STEP AP242 + B_SPLINE_CURVE_WITH_KNOTS
    const std::string multi_step = export_project_step_ap242(full_res, "Wave7MultiBody");
    REQUIRE(validate_step_ap242(multi_step).valid);
    std::size_t msb_count = 0, pos = 0;
    while ((pos = multi_step.find("MANIFOLD_SOLID_BREP(", pos)) != std::string::npos) { ++msb_count; pos += 20; }
    REQUIRE(msb_count >= 3); // Primary solid + Loft solid + Mated Box solid
    std::size_t bs_id = 100;
    const std::string bs_step = emit_step_bspline_curve_with_knots("SketchSpline", 3, {{0,0,0},{10,8,0},{25,12,0},{40,2,0},{50,10,0}}, bs_id);
    REQUIRE(bs_step.find("B_SPLINE_CURVE_WITH_KNOTS('SketchSpline',3,") != std::string::npos);
    REQUIRE(validate_step_bspline_knots(3, 5, {4, 1, 4}, {0.0, 0.5, 1.0}));
    REQUIRE(!validate_step_bspline_knots(3, 5, {4, 1, 4}, {0.0, 0.6, 0.5})); // rejects non-increasing knots

    std::cout << "[PASS] Cached ZIP .tcad (" << zip_bytes.size() << " B) + Wave 6/7 Core Parity (vol="
              << full_res.mesh_volume_mm3 << " mm^3, HLR SVG=" << hlr_svg.size()
              << " B, Multi-Body STEP solids=" << msb_count << ", B-Spline ISO 10303-42 OK)\n";
}

static void test_comprehensive_mbd_pmi_gdt() {
    // 1. Default Sensor Housing MBD/PMI model: 3-2-1 Datums, 6 FCFs (incl. Composite), 5 Dims, 2 Surf, 5 Saved Views
    ProjectDocument doc;
    doc.name = "SensorHousing_MBD";
    FeatureNode base; base.id = 1; base.type = FeatureType::BaseExtrude;
    base.profile_pts = {{0,0},{80,0},{80,50},{0,50}}; base.height_or_depth = 18.0;
    doc.features.push_back(base);
    FeatureNode fil; fil.id = 2; fil.type = FeatureType::CornerFillet;
    fil.corner_radii = {{0,6},{1,6},{2,6},{3,6}};
    doc.features.push_back(fil);
    FeatureNode h1; h1.id = 3; h1.type = FeatureType::ThroughHole; h1.circle_center = {12, 25}; h1.radius = 4.0;
    doc.features.push_back(h1);
    FeatureNode h2; h2.id = 4; h2.type = FeatureType::ThroughHole; h2.circle_center = {68, 25}; h2.radius = 4.0;
    doc.features.push_back(h2);
    FeatureNode pkt; pkt.id = 5; pkt.type = FeatureType::FacePocket;
    pkt.host_face_tag = "CapTop"; pkt.profile_pts = {{24,12},{56,12},{56,38},{24,38}};
    pkt.corner_radius = 3.0; pkt.height_or_depth = 8.0;
    doc.features.push_back(pkt);
    FeatureNode pin; pin.id = 6; pin.type = FeatureType::FaceBoss;
    pin.host_face_tag = "PocketFloor:5"; pin.is_circle_profile = true;
    pin.circle_center = {40, 25}; pin.radius = 3.5; pin.height_or_depth = 5.0;
    doc.features.push_back(pin);
    doc.pmi = make_default_pmi_sensor_housing();

    // 2. Semantic ASME Y14.5-2018 / ISO 1101 validation + 3-2-1 DRF 6-DOF check
    const auto val = validate_pmi_model(doc.pmi);
    REQUIRE(val.valid && val.error_count == 0 && val.datum_count == 3 && val.fcf_count == 6 && val.dim_count == 5);
    bool found_6dof = false;
    for (const auto& drf : val.drf_analyses) {
        if (drf.drf_string == "A|B|C" && drf.constrained_dofs == 6 && drf.orthogonal_ok) found_6dof = true;
    }
    REQUIRE(found_6dof);

    // 3. Cogorno 3e VC/RC/Inner/Outer/Bonus for Internal Hole (MMC) & External Pin (MMC & LMC)
    const auto fb_hole = evaluate_fos_boundaries(true, 8.0, 0.015, 0.0, 0.15, MaterialModifier::MMC, 8.010);
    REQUIRE(fb_hole.valid && std::abs(fb_hole.mmc_mm - 8.0) < 1e-9);
    REQUIRE(std::abs(fb_hole.virtual_condition_mm - 7.85) < 1e-9);
    REQUIRE(std::abs(fb_hole.resultant_condition_mm - 8.18) < 1e-9);
    REQUIRE(std::abs(fb_hole.actual_bonus_mm - 0.010) < 1e-9 && std::abs(fb_hole.total_gdt_tol_mm - 0.160) < 1e-9);

    const auto fb_pin = evaluate_fos_boundaries(false, 10.0, 0.0, -0.020, 0.10, MaterialModifier::MMC, 9.990);
    REQUIRE(fb_pin.valid && std::abs(fb_pin.mmc_mm - 10.0) < 1e-9);
    REQUIRE(std::abs(fb_pin.virtual_condition_mm - 10.10) < 1e-9);
    REQUIRE(std::abs(fb_pin.resultant_condition_mm - 9.86) < 1e-9);
    REQUIRE(std::abs(fb_pin.actual_bonus_mm - 0.010) < 1e-9);

    // 4. ISO 286-2 Limits & Fits: Clearance (H7/g6), Transition (H7/k6), Interference (H7/p6)
    const auto fit_clr = compute_iso286_fit_pair(20.0, "H7/g6");
    const auto fit_trn = compute_iso286_fit_pair(20.0, "H7/k6");
    const auto fit_int = compute_iso286_fit_pair(20.0, "H7/p6");
    REQUIRE(fit_clr.valid && fit_clr.fit_type == "Clearance" && fit_clr.min_clearance_mm > 0.0);
    REQUIRE(fit_trn.valid && fit_trn.fit_type == "Transition");
    REQUIRE(fit_int.valid && fit_int.fit_type == "Interference" && fit_int.max_clearance_mm < 0.0);

    // 5. Fischer 2e Worst-Case, RSS, Adjusted 1.5x RSS Stackup
    const auto st = evaluate_tolerance_stackup({
        {"Base", +1.0, 50.0, 0.10, -0.10, 0.0},
        {"WallA", -1.0, 20.0, 0.05, -0.05, 0.0},
        {"WallB", -1.0, 10.0, 0.05, -0.05, 0.0}
    }, 19.75, 20.25);
    REQUIRE(std::abs(st.nominal_mm - 20.0) < 1e-9);
    REQUIRE(std::abs(st.worst_case_tol_mm - 0.20) < 1e-9);
    REQUIRE(std::abs(st.rss_tol_mm - std::sqrt(0.01 + 0.0025 + 0.0025)) < 1e-9);
    REQUIRE(std::abs(st.adjusted_rss_tol_mm - 1.5 * st.rss_tol_mm) < 1e-9);
    REQUIRE(st.cpk_3sigma > 1.5);

    // 6. Live B-Rep Mesh Geometric Conformance (all 6 nominal FCFs pass on nominal SensorHousing!)
    const auto built = build_project(doc, 0.03);
    const auto conf = evaluate_pmi_conformance(doc.pmi, built.mesh);
    REQUIRE(conf.size() == 6);
    for (const auto& c : conf) REQUIRE(c.pass);

    // 7. Negative semantic rule tests (illegal Form+Datum, MMC on non-FOS, Runout+MMC, bad Composite)
    PmiModel bad = doc.pmi;
    FeatureControlFrame bad_f;
    bad_f.id = 99; bad_f.characteristic = GdtCharacteristic::Flatness; bad_f.tolerance_mm = 0.05;
    bad_f.zone_shape = ZoneShape::Diameter; bad_f.mat_mod = MaterialModifier::MMC;
    bad_f.is_feature_of_size = false; bad_f.datums = {{"A", MaterialModifier::RFS}};
    bad.fcfs.push_back(bad_f);
    const auto bad_val = validate_pmi_model(bad);
    REQUIRE(!bad_val.valid && bad_val.error_count >= 3);

    // 8. .tcad JSON round-trip + STEP AP242 Semantic PMI + PMI-annotated DXF/SVG
    const auto rt = deserialize_project_tcad(serialize_project_tcad(doc));
    REQUIRE(rt.pmi.datums.size() == 3 && rt.pmi.fcfs.size() == 6 && rt.pmi.dimensions.size() == 5 && rt.pmi.saved_views.size() == 5);
    const auto step_pmi = export_project_step_ap242(built, doc.name, &doc.pmi);
    REQUIRE(validate_step_ap242(step_pmi).valid);
    REQUIRE(step_pmi.find("DATUM_SYSTEM(") != std::string::npos);
    REQUIRE(step_pmi.find("POSITION_TOLERANCE()") != std::string::npos);
    REQUIRE(step_pmi.find("FLATNESS_TOLERANCE(") != std::string::npos);
    REQUIRE(step_pmi.find("PLUS_MINUS_TOLERANCE(") != std::string::npos);
    REQUIRE(step_pmi.find("CAMERA_MODEL_D3(") != std::string::npos);
    const auto svg_pmi = export_svg_2d(built.mesh, doc.name, &doc.pmi);
    const auto dxf_pmi = export_dxf_2d(built.mesh, doc.name, &doc.pmi);
    REQUIRE(svg_pmi.find("id=\"pmi-gdt-table\"") != std::string::npos);
    REQUIRE(dxf_pmi.find("PMI_GDT") != std::string::npos);

    std::cout << "[PASS] Comprehensive MBD / PMI / GD&T Suite (15 Characteristics, 3-2-1 6-DOF DRF, Cogorno VC/Bonus, "
              << "ISO 286 H7/g6+k6+p6, Fischer WC/RSS/1.5xRSS, 6/6 Live Conformance PASS, AP242 Semantic PMI STEP="
              << step_pmi.size() << " B, PMI SVG/DXF OK)\n";
}

int main() {
    test_revolve_flange_and_step_roundtrip();
    test_multi_face_boss_pocket_sidewall_and_roundtrip();
    test_shell_hollowing_and_project_persistence_rollback();
    test_dxf_svg_2d_vector_export();
    test_tcad_zip_container_and_wave3_schema();
    test_comprehensive_mbd_pmi_gdt();
    std::cout << "\nALL C++20 MVP END-TO-END TESTS PASSED.\n";
    return 0;
}
