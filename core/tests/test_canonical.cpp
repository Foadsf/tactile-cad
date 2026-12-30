#include "tcad/brep.hpp"
#include "tcad/doc.hpp"
#include "tcad/math.hpp"
#include "tcad/solver.hpp"
#include "tcad/touch.hpp"

#include <cmath>
#include <cstdlib>
#include <fstream>
#include <iostream>

using namespace tcad;

#define REQUIRE(cond) do { if (!(cond)) { std::cerr << "FAIL [" << __FILE__ << ":" << __LINE__ << "]: " #cond << "\n"; std::exit(1); } } while (0)

static void test_householder_qr_cp() {
    Matrix a(4, 4);
    double c0[4] = {1.0, 2.0, -1.0, 3.0}, c1[4] = {-2.0, 1.0, 4.0, 0.5};
    for (std::size_t r = 0; r < 4; ++r) {
        a(r, 0) = c0[r]; a(r, 1) = c1[r];
        a(r, 2) = c0[r] + 2.0 * c1[r]; a(r, 3) = -c0[r] + 0.5 * c1[r];
    }
    double norm_a_sq = 0.0; for (double v : a.data) norm_a_sq += v * v;
    auto qr = householder_qr_cp(a);
    REQUIRE(qr.rank == 2);
    double norm_r_sq = 0.0;
    for (std::size_t r = 0; r < 4; ++r)
        for (std::size_t c = 0; c < 4; ++c) {
            if (r > c) REQUIRE(std::abs(qr.r(r, c)) < 1e-12);
            norm_r_sq += qr.r(r, c) * qr.r(r, c);
        }
    REQUIRE(std::abs(std::sqrt(norm_a_sq) - std::sqrt(norm_r_sq)) < 1e-11);
    std::cout << "[PASS] Householder QR w/ Column Pivoting (rank=2, upper-tri, Frobenius invariance <1e-11)\n";
}

static void test_all_18_jacobians_vs_fd() {
    Sketch2D sk;
    const auto p0 = sk.add_point(1.3, 2.7), p1 = sk.add_point(8.4, 5.1);
    const auto p2 = sk.add_point(-2.2, 9.6), p3 = sk.add_point(6.5, -3.4), p4 = sk.add_point(4.1, 3.8);
    const auto pc0 = sk.add_point(12.3, 7.9), pc1 = sk.add_point(21.5, 11.2);
    const auto c0 = sk.add_circle(pc0, 4.7), c1 = sk.add_circle(pc1, 2.9);

    sk.add_constraint(Constraint2D::fixed(p0, 1.0, 2.0));
    sk.add_constraint(Constraint2D::coincident(p0, p1));
    sk.add_constraint(Constraint2D::horizontal(p0, p1));
    sk.add_constraint(Constraint2D::vertical(p1, p2));
    sk.add_constraint(Constraint2D::distance(p0, p2, 10.0));
    sk.add_constraint(Constraint2D::point_on_line(p4, p0, p1));
    sk.add_constraint(Constraint2D::point_on_circle(p1, c0));
    sk.add_constraint(Constraint2D::radius(c0, 5.0));
    sk.add_constraint(Constraint2D::concentric(c0, c1));
    sk.add_constraint(Constraint2D::parallel(p0, p1, p2, p3));
    sk.add_constraint(Constraint2D::perpendicular(p0, p1, p2, p3));
    sk.add_constraint(Constraint2D::equal_length(p0, p1, p2, p3));
    sk.add_constraint(Constraint2D::tangent_line_circle(p0, p1, c0));
    sk.add_constraint(Constraint2D::tangent_circle_circle_ext(c0, c1));
    sk.add_constraint(Constraint2D::tangent_circle_circle_int(c0, c1));
    sk.add_constraint(Constraint2D::midpoint(p4, p0, p2));
    sk.add_constraint(Constraint2D::symmetric_line(p2, p3, p0, p1));
    sk.add_constraint(Constraint2D::angle(p0, p1, p2, p3, 0.73));

    auto x = sk.pack_vars();
    auto [r0, js] = sk.eval_system(x);
    Matrix j_ana(r0.size(), x.size(), 0.0);
    for (std::size_t row = 0; row < r0.size(); ++row)
        for (const auto& [col, val] : js[row].entries) j_ana(row, col) += val;

    const double eps = 1e-7;
    double max_err = 0.0;
    for (std::size_t col = 0; col < x.size(); ++col) {
        auto xp = x; xp[col] += eps; auto xm = x; xm[col] -= eps;
        auto [rp, _a] = sk.eval_system(xp); auto [rm, _b] = sk.eval_system(xm);
        for (std::size_t row = 0; row < r0.size(); ++row) {
            const double err = std::abs(j_ana(row, col) - (rp[row] - rm[row]) / (2.0 * eps));
            max_err = std::max(max_err, err);
            REQUIRE(err < 1e-6);
        }
    }
    std::cout << "[PASS] All 18 Constraint Analytic Jacobians vs Central FD (max_err=" << max_err << ")\n";
}

static void test_dogleg_and_diagnostics() {
    Sketch2D sk;
    const auto p0 = sk.add_point(0.2, -0.3), p1 = sk.add_point(39.0, 1.2);
    const auto p2 = sk.add_point(41.5, 21.0), p3 = sk.add_point(-1.0, 18.5);
    const auto pc = sk.add_point(20.3, 12.0); const auto c0 = sk.add_circle(pc, 4.1);
    sk.add_constraint(Constraint2D::fixed(p0, 0.0, 0.0));
    sk.add_constraint(Constraint2D::horizontal(p0, p1));
    sk.add_constraint(Constraint2D::distance(p0, p1, 40.0));
    sk.add_constraint(Constraint2D::vertical(p1, p2));
    sk.add_constraint(Constraint2D::distance(p1, p2, 20.0));
    sk.add_constraint(Constraint2D::horizontal(p2, p3));
    sk.add_constraint(Constraint2D::vertical(p3, p0));
    sk.add_constraint(Constraint2D::radius(c0, 5.0));
    sk.add_constraint(Constraint2D::tangent_line_circle(p2, p3, c0));
    sk.add_constraint(Constraint2D::distance(p0, pc, 25.0));

    const auto rep = sk.solve(80);
    REQUIRE(rep.status == ConstraintStatus::FullyConstrained && rep.dof == 0 && rep.max_residual < 1e-9);
    REQUIRE(std::abs(sk.points[pc].x - 20.0) < 1e-7 && std::abs(sk.points[pc].y - 15.0) < 1e-7);

    sk.add_constraint(Constraint2D::distance(p2, p3, 40.0));
    const auto over = sk.solve(40);
    REQUIRE(over.status == ConstraintStatus::OverConstrained && over.redundant_count == 1 && !over.redundant_constraints.empty());

    sk.add_constraint(Constraint2D::distance(p0, p1, 95.0));
    const auto uns = sk.solve(50);
    REQUIRE(uns.status == ConstraintStatus::Unsolvable && !uns.conflicting_constraints.empty());
    std::cout << "[PASS] Powell DogLeg Solver + QRCP Redundancy & Conflict Pinpointing\n";
}

static void test_concave_3hole_tilted_brep() {
    std::vector<Vec2> l_poly = {{0, 0}, {60, 0}, {60, 20}, {25, 20}, {25, 50}, {0, 50}};
    auto segs = fillet_polygon_corners(l_poly, {{0, 4}, {1, 4}, {2, 3}, {3, 5}, {4, 3}, {5, 4}}, false);
    std::vector<ThroughHoleSpec> holes = {{1, {12.5, 10.0}, 3.5}, {2, {48.0, 10.0}, 4.0}, {3, {12.5, 38.0}, 4.5}};
    const Workplane3D tilted = Workplane3D::from_origin_normal({10.0, -20.0, 5.0}, {1.0, 2.0, 3.0});
    Solid solid = extrude_profile_on_workplane(101, tilted, segs, holes, 14.0);

    const auto mrep = solid.verify_manifold();
    REQUIRE(mrep.valid && mrep.genus == 3 && mrep.inner_loops == 6);

    const double kCorner = 1.0 - 0.25 * kPi;
    const double expected_area = 1950.0 - kCorner * (16 + 16 + 9 + 9 + 16) + kCorner * 25.0 - kPi * (12.25 + 16.0 + 20.25);
    REQUIRE(std::abs(solid.exact_profile_area_mm2() - expected_area) < 1e-9);
    const double exact_vol = solid.exact_extruded_volume_mm3();

    const auto mesh = tessellate_solid(solid, 0.005);
    const double mesh_vol = mesh.mesh_volume_mm3();
    const double rel_err = std::abs(mesh_vol - exact_vol) / exact_vol;
    REQUIRE(rel_err < 5e-4);

    const std::string step = export_step_ap242(solid, "TiltedConcaveFilletedLBracket");
    const auto srep = validate_step_ap242(step);
    REQUIRE(srep.valid && step.find("CYLINDRICAL_SURFACE") != std::string::npos && step.find("FACE_BOUND") != std::string::npos);

    std::ofstream("precision_manifold_bracket.step") << step;
    std::cout << "[PASS] Concave 3-Hole Tilted-Workplane B-Rep (DCEL manifold OK, exact_vol=" << exact_vol
              << " mm^3, mesh_vol=" << mesh_vol << " mm^3, rel_err=" << rel_err << ", STEP entities=" << srep.entity_count << ")\n";
}

static void test_frustum_and_3d_halfspace_clip() {
    const Workplane3D wp = Workplane3D::from_origin_normal({-5, 12, 3}, {2, -1, 4});
    const Solid cone = make_frustum_on_workplane(202, wp, 15.0, 8.0, 24.0);
    REQUIRE(cone.verify_manifold().valid);
    const double cone_exact = (kPi * 24.0 / 3.0) * (225.0 + 120.0 + 64.0);
    const double cone_rel = std::abs(tessellate_solid(cone, 0.005).mesh_volume_mm3() - cone_exact) / cone_exact;
    REQUIRE(cone_rel < 1e-3);
    const std::string cone_step = export_step_ap242(cone, "AnalyticFrustum");
    REQUIRE(validate_step_ap242(cone_step).valid && cone_step.find("CONICAL_SURFACE") != std::string::npos);

    // 40x30x20 block clipped by x + z <= 52 -> removes 960 mm^3 -> exact 23040 mm^3
    Solid box = extrude_profile_on_workplane(301, Workplane3D::xy(), fillet_polygon_corners({{0,0},{40,0},{40,30},{0,30}}, {}, false), {}, 20.0);
    Solid ch = clip_polyhedral_solid_by_halfspace(box, 302, {40, 0, 12}, Vec3{1, 0, 1}.norm());
    REQUIRE(ch.verify_manifold().valid && ch.faces.size() == 7);
    const double ch_vol = tessellate_solid(ch, 0.05).mesh_volume_mm3();
    REQUIRE(std::abs(ch_vol - 23040.0) < 1e-2);

    Solid corner = clip_polyhedral_solid_by_halfspace(ch, 303, {40, 30, 4}, Vec3{1, 1, 1}.norm());
    REQUIRE(corner.verify_manifold().valid && corner.faces.size() == 8);
    REQUIRE(validate_step_ap242(export_step_ap242(corner, "ChamferedBlock3D")).valid);
    std::cout << "[PASS] Analytic Frustum (rel_err=" << cone_rel << ") + True 3D Half-Space Clipping (7 & 8-face DCEL manifold OK, vol=" << ch_vol << " mm^3)\n";
}

static void test_touch_and_doc() {
    PalmRejector pr;
    REQUIRE(pr.should_accept({100, 100, 0.6, 20, 1.0, InputModality::ActiveStylus, 500.0}));
    REQUIRE(!pr.should_accept({180, 210, 0.2, 0, 11.5, InputModality::Finger, 540.0}));
    const auto phone = resolve_layout(360.0, 840.0);
    REQUIRE(phone.profile == LayoutProfile::PhonePortrait && phone.unobstructed_canvas_ratio >= 0.85 && phone.loupe_vertical_offset_mm >= 22.0);
    std::vector<Vec2> arc_pts;
    for (int i = 0; i <= 20; ++i) {
        const double a = 0.2 + 2.1 * (static_cast<double>(i) / 20.0);
        arc_pts.emplace_back(30.0 + 18.0 * std::cos(a), -10.0 + 18.0 * std::sin(a));
    }
    const auto ar = regularize_stroke(arc_pts);
    REQUIRE(std::holds_alternative<StrokeArc>(ar) && std::abs(std::get<StrokeArc>(ar).radius - 18.0) < 0.2);

    std::vector<std::uint32_t> patch(25, pack_pick_id(TopoKind::Face, 2));
    patch[12] = pack_pick_id(TopoKind::Edge, 11); patch[13] = pack_pick_id(TopoKind::Vertex, 4);
    const auto hit = resolve_pick_patch(patch.data(), 5, 5, 2.5f);
    REQUIRE(hit && hit->first == TopoKind::Vertex && hit->second == 4);

    DocumentEngine doc;
    Sketch2D sk; auto a = sk.add_point(0,0), b = sk.add_point(40,0), c = sk.add_point(40,20), d = sk.add_point(0,20);
    sk.add_constraint(Constraint2D::fixed(a,0,0)); sk.add_constraint(Constraint2D::fixed(b,40,0));
    sk.add_constraint(Constraint2D::fixed(c,40,20)); sk.add_constraint(Constraint2D::fixed(d,0,20));
    doc.push_op(OpCreateSketch{1, Workplane3D::xy(), sk, {a,b,c,d}}, 0.05);
    REQUIRE(std::abs(doc.push_op(OpExtrude{1, 1, 10.0}, 0.05)->solids[0].exact_extruded_volume_mm3() - 8000.0) < 1e-6);
    REQUIRE(std::abs(doc.push_op(OpDirectPushFace{{1, TopoKind::Face, OriginKind::CapTop, 0}, 6.0}, 0.05)->solids[0].exact_extruded_volume_mm3() - 12800.0) < 1e-6);
    REQUIRE(std::abs(doc.undo(0.05)->solids[0].exact_extruded_volume_mm3() - 8000.0) < 1e-6);
    REQUIRE(std::abs(doc.redo(0.05)->solids[0].exact_extruded_volume_mm3() - 12800.0) < 1e-6);
    std::cout << "[PASS] Touch FSM, Palm Rejection, Arc Stroke Regularizer, GPU Pick & DocEngine Undo/Redo\n";
}

int main() {
    test_householder_qr_cp();
    test_all_18_jacobians_vs_fd();
    test_dogleg_and_diagnostics();
    test_concave_3hole_tilted_brep();
    test_frustum_and_3d_halfspace_clip();
    test_touch_and_doc();
    std::cout << "\nALL C++20 CANONICAL TESTS PASSED.\n";
    return 0;
}
