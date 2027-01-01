#pragma once

#include "tcad/brep.hpp"
#include "tcad/pmi.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <iomanip>
#include <map>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace tcad {

// ---------------------------------------------------------------------------
// ISO 10303-42 Clause 4.4.35 / 4.6.22 B_SPLINE_CURVE_WITH_KNOTS Validator & Emitter
// ---------------------------------------------------------------------------
inline bool validate_step_bspline_knots(
    int degree,
    std::size_t control_point_count,
    const std::vector<int>& knot_multiplicities,
    const std::vector<double>& knots)
{
    if (degree < 1 || control_point_count < 2) return false;
    const std::size_t upper_ctrl = control_point_count - 1;
    if (upper_ctrl < static_cast<std::size_t>(degree)) return false;
    if (knots.size() < 2 || knot_multiplicities.size() != knots.size()) return false;
    for (std::size_t i = 1; i < knots.size(); ++i) {
        if (!(knots[i] > knots[i - 1])) return false;
    }
    int sum_m = 0;
    for (std::size_t i = 0; i < knot_multiplicities.size(); ++i) {
        const int m = knot_multiplicities[i];
        const bool is_end = (i == 0 || i + 1 == knot_multiplicities.size());
        if (m < 1 || m > (is_end ? (degree + 1) : degree)) return false;
        sum_m += m;
    }
    return sum_m == degree + static_cast<int>(upper_ctrl) + 2;
}

inline std::string emit_step_bspline_curve_with_knots(
    const std::string& label,
    int degree,
    const std::vector<Vec3>& ctrl_pts,
    std::size_t& next_id)
{
    if (ctrl_pts.size() < static_cast<std::size_t>(degree + 1)) {
        throw std::runtime_error("B_SPLINE_CURVE_WITH_KNOTS requires at least degree+1 control points");
    }
    const int n_int = static_cast<int>(ctrl_pts.size()) - degree - 1;
    std::vector<int> mults;
    std::vector<double> knots;
    mults.push_back(degree + 1);
    knots.push_back(0.0);
    for (int i = 1; i <= n_int; ++i) {
        mults.push_back(1);
        knots.push_back(static_cast<double>(i) / static_cast<double>(n_int + 1));
    }
    mults.push_back(degree + 1);
    knots.push_back(1.0);
    if (!validate_step_bspline_knots(degree, ctrl_pts.size(), mults, knots)) {
        throw std::runtime_error("ISO 10303-42 constraints_param_b_spline violated");
    }
    std::ostringstream os;
    os << std::fixed << std::setprecision(6);
    std::vector<std::size_t> pt_ids;
    for (const auto& p : ctrl_pts) {
        const std::size_t pid = next_id++;
        os << "#" << pid << "=CARTESIAN_POINT('',(" << p.x << "," << p.y << "," << p.z << "));\n";
        pt_ids.push_back(pid);
    }
    const std::size_t cid = next_id++;
    os << "#" << cid << "=B_SPLINE_CURVE_WITH_KNOTS('" << label << "'," << degree << ",(";
    for (std::size_t i = 0; i < pt_ids.size(); ++i) os << (i ? "," : "") << "#" << pt_ids[i];
    os << "),.UNSPECIFIED.,.F.,.F.,(";
    for (std::size_t i = 0; i < mults.size(); ++i) os << (i ? "," : "") << mults[i];
    os << "),(";
    for (std::size_t i = 0; i < knots.size(); ++i) os << (i ? "," : "") << knots[i];
    os << "),.UNSPECIFIED.);\n";
    return os.str();
}

// ---------------------------------------------------------------------------
// Complete ISO-10303-21 / Part 42 Multi-Body STEP AP242 Exporter
// Emits one or more exact analytic MANIFOLD_SOLID_BREP items (Clause 6.4.2)
// plus world AXIS2_PLACEMENT_3D (Clause 4.4.19 WR1-WR4) in ADVANCED_BREP_SHAPE_REPRESENTATION.
// ---------------------------------------------------------------------------
inline std::string export_step_ap242_multi(
    const std::vector<std::pair<std::string, Solid>>& solids,
    const std::string& part_name,
    const PmiModel* pmi = nullptr)
{
    if (solids.empty()) throw std::runtime_error("export_step_ap242_multi requires at least one solid");
    std::ostringstream s;
    s << std::fixed << std::setprecision(6);
    std::size_t next_id = 1;
    auto alloc = [&]() { return next_id++; };

    s << "ISO-10303-21;\nHEADER;\n";
    s << "FILE_DESCRIPTION(('TactileCAD Analytic B-Rep (ISO 10303-42 AP242 Multi-Body)'),'2;1');\n";
    s << "FILE_NAME('" << part_name << ".step','2026-12-30T00:00:00',('TactileCAD'),('TactileCAD'),'tcad-brep 0.8','TactileCAD','');\n";
    s << "FILE_SCHEMA(('AP242_MANAGED_MODEL_BASED_3D_ENGINEERING_MIM_LF'));\n";
    s << "ENDSEC;\nDATA;\n";

    // 1. Full AP242 Application & Product Definition Tree (ISO 10303-41)
    const auto app_ctx = alloc();
    s << "#" << app_ctx << "=APPLICATION_CONTEXT('managed model based 3d engineering');\n";
    const auto app_proto = alloc();
    s << "#" << app_proto << "=APPLICATION_PROTOCOL_DEFINITION('international standard','ap242_managed_model_based_3d_engineering',2014,#" << app_ctx << ");\n";
    const auto prod_ctx = alloc();
    s << "#" << prod_ctx << "=PRODUCT_CONTEXT('',#" << app_ctx << ",'mechanical');\n";
    const auto product = alloc();
    s << "#" << product << "=PRODUCT('" << part_name << "','" << part_name << "','',(#" << prod_ctx << "));\n";
    const auto prod_rel_cat = alloc();
    s << "#" << prod_rel_cat << "=PRODUCT_RELATED_PRODUCT_CATEGORY('part','',(#" << product << "));\n";
    const auto pdf = alloc();
    s << "#" << pdf << "=PRODUCT_DEFINITION_FORMATION('1','',#" << product << ");\n";
    const auto pd_ctx = alloc();
    s << "#" << pd_ctx << "=PRODUCT_DEFINITION_CONTEXT('part definition',#" << app_ctx << ",'design');\n";
    const auto pd = alloc();
    s << "#" << pd << "=PRODUCT_DEFINITION('design','',#" << pdf << ",#" << pd_ctx << ");\n";
    const auto pds = alloc();
    s << "#" << pds << "=PRODUCT_DEFINITION_SHAPE('','',#" << pd << ");\n";

    // 2. Units & Global Uncertainty Context
    const auto len_unit = alloc();
    s << "#" << len_unit << "=(LENGTH_UNIT()NAMED_UNIT(*)SI_UNIT(.MILLI.,.METRE.));\n";
    const auto ang_unit = alloc();
    s << "#" << ang_unit << "=(NAMED_UNIT(*)PLANE_ANGLE_UNIT()SI_UNIT($,.RADIAN.));\n";
    const auto sol_ang = alloc();
    s << "#" << sol_ang << "=(NAMED_UNIT(*)SI_UNIT($,.STERADIAN.)SOLID_ANGLE_UNIT());\n";
    const auto unc = alloc();
    s << "#" << unc << "=UNCERTAINTY_MEASURE_WITH_UNIT(LENGTH_MEASURE(1.0E-06),#" << len_unit << ",'distance_accuracy_value','confusion accuracy');\n";
    const auto geom_ctx = alloc();
    s << "#" << geom_ctx << "=(GEOMETRIC_REPRESENTATION_CONTEXT(3)GLOBAL_UNCERTAINTY_ASSIGNED_CONTEXT((#" << unc
      << "))GLOBAL_UNIT_ASSIGNED_CONTEXT((#" << len_unit << ",#" << ang_unit << ",#" << sol_ang
      << "))REPRESENTATION_CONTEXT('" << part_name << "','3D'));\n";

    // World AXIS2_PLACEMENT_3D (ISO 10303-42 Clause 4.4.19 WR1-WR4: orthogonal Z and X)
    const auto w_orig = alloc(); s << "#" << w_orig << "=CARTESIAN_POINT('',(0.0,0.0,0.0));\n";
    const auto w_z = alloc(); s << "#" << w_z << "=DIRECTION('',(0.0,0.0,1.0));\n";
    const auto w_x = alloc(); s << "#" << w_x << "=DIRECTION('',(1.0,0.0,0.0));\n";
    const auto w_ax = alloc(); s << "#" << w_ax << "=AXIS2_PLACEMENT_3D('',#" << w_orig << ",#" << w_z << ",#" << w_x << ");\n";

    std::vector<std::size_t> rep_items;
    rep_items.push_back(w_ax);

    for (const auto& [solid_label, solid] : solids) {
        if (solid.vertices.empty() || solid.faces.empty()) continue;

        // Vertices
        std::vector<std::pair<std::size_t, std::size_t>> vp_ids;
        vp_ids.reserve(solid.vertices.size());
        for (const auto& v : solid.vertices) {
            const auto cp = alloc();
            s << "#" << cp << "=CARTESIAN_POINT('',(" << v.pos.x << "," << v.pos.y << "," << v.pos.z << "));\n";
            const auto vp = alloc();
            s << "#" << vp << "=VERTEX_POINT('',#" << cp << ");\n";
            vp_ids.emplace_back(cp, vp);
        }

        // Edges (LINE and CIRCLE)
        std::vector<std::size_t> ec_ids;
        ec_ids.reserve(solid.edges.size());
        for (const auto& e : solid.edges) {
            std::size_t cid = 0;
            if (const auto* ln = std::get_if<Line3D>(&e.curve)) {
                const Vec3 d = (ln->end - ln->start).norm();
                const auto dir = alloc(); s << "#" << dir << "=DIRECTION('',(" << d.x << "," << d.y << "," << d.z << "));\n";
                const auto vec = alloc(); s << "#" << vec << "=VECTOR('',#" << dir << ",1.0);\n";
                cid = alloc(); s << "#" << cid << "=LINE('',#" << vp_ids[e.v0].first << ",#" << vec << ");\n";
            } else if (const auto* arc = std::get_if<Arc3D>(&e.curve)) {
                const Vec3 ax_d = (arc->sweep_angle >= 0.0) ? arc->axis : -arc->axis;
                const auto cpt = alloc(); s << "#" << cpt << "=CARTESIAN_POINT('',(" << arc->center.x << "," << arc->center.y << "," << arc->center.z << "));\n";
                const auto zd = alloc(); s << "#" << zd << "=DIRECTION('',(" << ax_d.x << "," << ax_d.y << "," << ax_d.z << "));\n";
                const auto xd = alloc(); s << "#" << xd << "=DIRECTION('',(" << arc->ref_x.x << "," << arc->ref_x.y << "," << arc->ref_x.z << "));\n";
                const auto ax = alloc(); s << "#" << ax << "=AXIS2_PLACEMENT_3D('',#" << cpt << ",#" << zd << ",#" << xd << ");\n";
                cid = alloc(); s << "#" << cid << "=CIRCLE('',#" << ax << "," << arc->radius << ");\n";
            } else {
                const auto& cir = std::get<Circle3D>(e.curve);
                const auto cpt = alloc(); s << "#" << cpt << "=CARTESIAN_POINT('',(" << cir.center.x << "," << cir.center.y << "," << cir.center.z << "));\n";
                const auto zd = alloc(); s << "#" << zd << "=DIRECTION('',(" << cir.axis.x << "," << cir.axis.y << "," << cir.axis.z << "));\n";
                const auto xd = alloc(); s << "#" << xd << "=DIRECTION('',(" << cir.ref_x.x << "," << cir.ref_x.y << "," << cir.ref_x.z << "));\n";
                const auto ax = alloc(); s << "#" << ax << "=AXIS2_PLACEMENT_3D('',#" << cpt << ",#" << zd << ",#" << xd << ");\n";
                cid = alloc(); s << "#" << cid << "=CIRCLE('',#" << ax << "," << cir.radius << ");\n";
            }
            const auto ec = alloc();
            s << "#" << ec << "=EDGE_CURVE('',#" << vp_ids[e.v0].second << ",#" << vp_ids[e.v1].second << ",#" << cid << ",.T.);\n";
            ec_ids.push_back(ec);
        }

        // Faces (PLANE, CYLINDRICAL_SURFACE, CONICAL_SURFACE)
        std::vector<std::size_t> af_ids;
        for (const auto& f : solid.faces) {
            std::vector<std::size_t> bnd_ids;
            for (std::size_t li : f.loops) {
                const auto& lp = solid.loops[li];
                std::vector<std::size_t> oe_ids;
                for (std::size_t hi : lp.half_edges) {
                    const auto& he = solid.half_edges[hi];
                    const auto oe = alloc();
                    s << "#" << oe << "=ORIENTED_EDGE('',*,*,#" << ec_ids[he.edge] << "," << (he.forward ? ".T." : ".F.") << ");\n";
                    oe_ids.push_back(oe);
                }
                const auto el = alloc();
                s << "#" << el << "=EDGE_LOOP('',(";
                for (std::size_t i = 0; i < oe_ids.size(); ++i) s << (i ? "," : "") << "#" << oe_ids[i];
                s << "));\n";
                const auto bnd = alloc();
                s << "#" << bnd << "=" << (lp.is_outer ? "FACE_OUTER_BOUND" : "FACE_BOUND") << "('',#" << el << ",.T.);\n";
                bnd_ids.push_back(bnd);
            }

            std::size_t sid = 0;
            const char* sense = ".T.";
            if (const auto* pl = std::get_if<Plane3D>(&f.surface)) {
                auto [u, _v] = orthonormal_basis(pl->normal);
                const auto op = alloc(); s << "#" << op << "=CARTESIAN_POINT('',(" << pl->origin.x << "," << pl->origin.y << "," << pl->origin.z << "));\n";
                const auto zd = alloc(); s << "#" << zd << "=DIRECTION('',(" << pl->normal.x << "," << pl->normal.y << "," << pl->normal.z << "));\n";
                const auto xd = alloc(); s << "#" << xd << "=DIRECTION('',(" << u.x << "," << u.y << "," << u.z << "));\n";
                const auto ax = alloc(); s << "#" << ax << "=AXIS2_PLACEMENT_3D('',#" << op << ",#" << zd << ",#" << xd << ");\n";
                sid = alloc(); s << "#" << sid << "=PLANE('',#" << ax << ");\n";
            } else if (const auto* cyl = std::get_if<Cylinder3D>(&f.surface)) {
                const auto op = alloc(); s << "#" << op << "=CARTESIAN_POINT('',(" << cyl->origin.x << "," << cyl->origin.y << "," << cyl->origin.z << "));\n";
                const auto zd = alloc(); s << "#" << zd << "=DIRECTION('',(" << cyl->axis.x << "," << cyl->axis.y << "," << cyl->axis.z << "));\n";
                const auto xd = alloc(); s << "#" << xd << "=DIRECTION('',(" << cyl->ref_x.x << "," << cyl->ref_x.y << "," << cyl->ref_x.z << "));\n";
                const auto ax = alloc(); s << "#" << ax << "=AXIS2_PLACEMENT_3D('',#" << op << ",#" << zd << ",#" << xd << ");\n";
                sid = alloc(); s << "#" << sid << "=CYLINDRICAL_SURFACE('',#" << ax << "," << cyl->radius << ");\n";
                sense = cyl->inward ? ".F." : ".T.";
            } else if (const auto* cone = std::get_if<Cone3D>(&f.surface)) {
                const bool narrowing = (cone->r_top < cone->r_bottom);
                const Vec3 c_orig = narrowing ? (cone->origin + cone->axis * cone->height) : cone->origin;
                const Vec3 c_axis = narrowing ? -cone->axis : cone->axis;
                const double c_r0 = narrowing ? cone->r_top : cone->r_bottom;
                const double semi = std::atan2(std::abs(cone->r_top - cone->r_bottom), cone->height);
                const auto op = alloc(); s << "#" << op << "=CARTESIAN_POINT('',(" << c_orig.x << "," << c_orig.y << "," << c_orig.z << "));\n";
                const auto zd = alloc(); s << "#" << zd << "=DIRECTION('',(" << c_axis.x << "," << c_axis.y << "," << c_axis.z << "));\n";
                const auto xd = alloc(); s << "#" << xd << "=DIRECTION('',(" << cone->ref_x.x << "," << cone->ref_x.y << "," << cone->ref_x.z << "));\n";
                const auto ax = alloc(); s << "#" << ax << "=AXIS2_PLACEMENT_3D('',#" << op << ",#" << zd << ",#" << xd << ");\n";
                sid = alloc(); s << "#" << sid << "=CONICAL_SURFACE('',#" << ax << "," << c_r0 << "," << semi << ");\n";
                sense = cone->inward ? ".F." : ".T.";
            }
            const auto af = alloc();
            s << "#" << af << "=ADVANCED_FACE('',(";
            for (std::size_t i = 0; i < bnd_ids.size(); ++i) s << (i ? "," : "") << "#" << bnd_ids[i];
            s << "),#" << sid << "," << sense << ");\n";
            af_ids.push_back(af);
        }

        const auto shell = alloc();
        s << "#" << shell << "=CLOSED_SHELL('',(";
        for (std::size_t i = 0; i < af_ids.size(); ++i) s << (i ? "," : "") << "#" << af_ids[i];
        s << "));\n";
        const auto brep = alloc();
        s << "#" << brep << "=MANIFOLD_SOLID_BREP('" << solid_label << "',#" << shell << ");\n";
        rep_items.push_back(brep);
    }

    const auto rep = alloc();
    s << "#" << rep << "=ADVANCED_BREP_SHAPE_REPRESENTATION('" << part_name << "',(";
    for (std::size_t i = 0; i < rep_items.size(); ++i) s << (i ? "," : "") << "#" << rep_items[i];
    s << "),#" << geom_ctx << ");\n";
    const auto sdr = alloc();
    s << "#" << sdr << "=SHAPE_DEFINITION_REPRESENTATION(#" << pds << ",#" << rep << ");\n";
    if (pmi && !pmi->empty()) {
        s << emit_step_ap242_semantic_pmi_block(*pmi, pds, len_unit, geom_ctx, next_id);
    }
    s << "ENDSEC;\nEND-ISO-10303-21;\n";
    return s.str();
}

inline std::string export_step_ap242_full(const Solid& solid, const std::string& part_name, const PmiModel* pmi = nullptr) {
    return export_step_ap242_multi({{part_name, solid}}, part_name, pmi);
}

// ---------------------------------------------------------------------------
// ISO-10303-21 STEP AP242 Importer -> tcad::Solid (Full DCEL Reconstruction)
// ---------------------------------------------------------------------------
namespace step_parse {

inline std::vector<double> extract_numbers(const std::string& s) {
    std::vector<double> out;
    std::size_t i = 0;
    while (i < s.size()) {
        if (s[i] == '#') {
            ++i;
            while (i < s.size() && std::isdigit(static_cast<unsigned char>(s[i]))) ++i;
            continue;
        }
        if (s[i] == '\'') {
            ++i;
            while (i < s.size() && s[i] != '\'') ++i;
            if (i < s.size()) ++i;
            continue;
        }
        if (std::isdigit(static_cast<unsigned char>(s[i])) ||
            ((s[i] == '-' || s[i] == '+') && i + 1 < s.size() && (std::isdigit(static_cast<unsigned char>(s[i + 1])) || s[i + 1] == '.'))) {
            char* endp = nullptr;
            const double val = std::strtod(s.c_str() + i, &endp);
            if (endp && endp > s.c_str() + i) {
                out.push_back(val);
                i = static_cast<std::size_t>(endp - s.c_str());
                continue;
            }
        }
        ++i;
    }
    return out;
}

inline std::vector<std::size_t> extract_refs(const std::string& s) {
    std::vector<std::size_t> refs;
    for (std::size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '#') {
            std::size_t j = i + 1;
            while (j < s.size() && std::isdigit(static_cast<unsigned char>(s[j]))) ++j;
            if (j > i + 1) {
                refs.push_back(std::stoull(s.substr(i + 1, j - (i + 1))));
                i = j - 1;
            }
        }
    }
    return refs;
}

} // namespace step_parse

/// Parses an ISO-10303-21 STEP AP242 B-Rep file into a verified `tcad::Solid`.
inline Solid import_step_ap242(const std::string& step_text) {
    const auto vrep = validate_step_ap242(step_text);
    if (!vrep.valid) throw std::runtime_error("Invalid STEP AP242: " + vrep.message);

    struct Entity { std::string type; std::string args; };
    std::map<std::size_t, Entity> entities;

    std::istringstream iss(step_text);
    std::string line;
    bool in_data = false;
    while (std::getline(iss, line)) {
        if (line == "DATA;") { in_data = true; continue; }
        if (line == "ENDSEC;") { in_data = false; continue; }
        if (!in_data || line.empty() || line[0] != '#') continue;
        const auto eq = line.find('=');
        const auto lp = line.find('(', eq);
        if (eq == std::string::npos || lp == std::string::npos) continue;
        const std::size_t id = std::stoull(line.substr(1, eq - 1));
        const std::string type = line.substr(eq + 1, lp - eq - 1);
        const std::string args = line.substr(lp);
        entities[id] = {type, args};
    }

    auto get_point = [&](std::size_t cp_id) -> Vec3 {
        const auto nums = step_parse::extract_numbers(entities.at(cp_id).args);
        if (nums.size() < 3) throw std::runtime_error("Bad CARTESIAN_POINT");
        return {nums[0], nums[1], nums[2]};
    };
    auto get_dir = [&](std::size_t d_id) -> Vec3 {
        const auto nums = step_parse::extract_numbers(entities.at(d_id).args);
        if (nums.size() < 3) throw std::runtime_error("Bad DIRECTION");
        return Vec3{nums[0], nums[1], nums[2]}.norm();
    };
    struct Axis2 { Vec3 origin, z, x; };
    auto get_axis2 = [&](std::size_t ax_id) -> Axis2 {
        const auto refs = step_parse::extract_refs(entities.at(ax_id).args);
        const Vec3 o = get_point(refs[0]);
        const Vec3 z = (refs.size() >= 2) ? get_dir(refs[1]) : Vec3{0, 0, 1};
        const Vec3 x = (refs.size() >= 3) ? get_dir(refs[2]) : orthonormal_basis(z).first;
        return {o, z, x};
    };

    // Locate MANIFOLD_SOLID_BREP -> CLOSED_SHELL -> ADVANCED_FACE list
    std::size_t shell_id = 0;
    for (const auto& [id, ent] : entities) {
        if (ent.type == "MANIFOLD_SOLID_BREP") {
            const auto refs = step_parse::extract_refs(ent.args);
            if (!refs.empty()) { shell_id = refs[0]; break; }
        }
    }
    if (shell_id == 0) throw std::runtime_error("No MANIFOLD_SOLID_BREP found");

    Solid out;
    out.feature_id = 900;
    std::map<std::size_t, std::size_t> vp_to_vidx;
    std::map<std::size_t, std::size_t> ec_to_eidx;

    auto ensure_vertex = [&](std::size_t vp_id) -> std::size_t {
        if (auto it = vp_to_vidx.find(vp_id); it != vp_to_vidx.end()) return it->second;
        const auto refs = step_parse::extract_refs(entities.at(vp_id).args);
        const Vec3 p = get_point(refs[0]);
        const std::size_t idx = out.vertices.size();
        out.vertices.push_back({static_cast<std::uint32_t>(idx + 1), {900, TopoKind::Vertex, OriginKind::GenericVertex, static_cast<std::uint32_t>(idx)}, p});
        vp_to_vidx[vp_id] = idx;
        return idx;
    };

    auto ensure_edge = [&](std::size_t ec_id) -> std::size_t {
        if (auto it = ec_to_eidx.find(ec_id); it != ec_to_eidx.end()) return it->second;
        const auto refs = step_parse::extract_refs(entities.at(ec_id).args);
        const std::size_t v0 = ensure_vertex(refs[0]);
        const std::size_t v1 = ensure_vertex(refs[1]);
        const std::size_t curve_id = refs[2];
        const auto& cent = entities.at(curve_id);

        Curve3D curve = Line3D{out.vertices[v0].pos, out.vertices[v1].pos};
        if (cent.type == "CIRCLE") {
            const auto crefs = step_parse::extract_refs(cent.args);
            const auto cnums = step_parse::extract_numbers(cent.args);
            const auto ax = get_axis2(crefs[0]);
            const double rad = cnums.back();
            if (v0 == v1) {
                curve = Circle3D{ax.origin, ax.z, ax.x, rad};
            } else {
                const Vec3 ax_y = ax.z.cross(ax.x).norm();
                const Vec3 d0 = out.vertices[v0].pos - ax.origin;
                const Vec3 d1 = out.vertices[v1].pos - ax.origin;
                const double a0 = std::atan2(d0.dot(ax_y), d0.dot(ax.x));
                const double a1 = std::atan2(d1.dot(ax_y), d1.dot(ax.x));
                double sweep = a1 - a0;
                while (sweep <= 0.0) sweep += kTau;
                if (sweep > kTau - 1e-6) sweep = kTau;
                curve = Arc3D{ax.origin, ax.z, ax.x, rad, a0, sweep};
            }
        }
        const std::size_t idx = out.edges.size();
        out.edges.push_back({static_cast<std::uint32_t>(idx + 1), {900, TopoKind::Edge, OriginKind::ClipEdge, static_cast<std::uint32_t>(idx)}, v0, v1, curve, false});
        ec_to_eidx[ec_id] = idx;
        return idx;
    };

    const auto face_refs = step_parse::extract_refs(entities.at(shell_id).args);
    for (std::size_t af_id : face_refs) {
        const auto& af = entities.at(af_id);
        const auto refs = step_parse::extract_refs(af.args);
        if (refs.size() < 2) continue;
        const std::size_t surf_id = refs.back();
        const bool same_sense = (af.args.find(".F.") == std::string::npos);

        const std::size_t fi = out.faces.size();
        BRepFace f;
        f.id = static_cast<std::uint32_t>(fi + 1);
        f.key = {900, TopoKind::Face, OriginKind::ImportedFace, static_cast<std::uint32_t>(fi)};

        // Reconstruct face loops & collect face vertices for cylinder/cone parameter bounds
        std::vector<Vec3> face_pts;
        for (std::size_t bi = 0; bi + 1 < refs.size(); ++bi) {
            const auto& bnd = entities.at(refs[bi]);
            const bool is_outer = (bnd.type == "FACE_OUTER_BOUND");
            const std::size_t el_id = step_parse::extract_refs(bnd.args)[0];
            const auto oe_refs = step_parse::extract_refs(entities.at(el_id).args);

            BRepLoop lp{fi, is_outer, {}};
            for (std::size_t oe_id : oe_refs) {
                const auto& oe = entities.at(oe_id);
                const std::size_t ec_id = step_parse::extract_refs(oe.args)[0];
                const bool fwd = (oe.args.find(".F.") == std::string::npos);
                const std::size_t ei = ensure_edge(ec_id);
                const auto& e = out.edges[ei];
                const std::size_t hi = out.half_edges.size();
                out.half_edges.push_back({ei, fwd, fwd ? e.v0 : e.v1, fwd ? e.v1 : e.v0, kInvalidIdx, kInvalidIdx, kInvalidIdx, kInvalidIdx, fi});
                lp.half_edges.push_back(hi);
                face_pts.push_back(out.vertices[e.v0].pos);
                face_pts.push_back(out.vertices[e.v1].pos);
            }
            const std::size_t li = out.loops.size();
            out.loops.push_back(std::move(lp));
            f.loops.push_back(li);
        }

        // Reconstruct analytic surface
        const auto& sent = entities.at(surf_id);
        const auto srefs = step_parse::extract_refs(sent.args);
        const auto snums = step_parse::extract_numbers(sent.args);
        const auto ax = get_axis2(srefs[0]);

        if (sent.type == "PLANE") {
            f.surface = Plane3D{ax.origin, same_sense ? ax.z : -ax.z};
        } else if (sent.type == "CYLINDRICAL_SURFACE") {
            const double rad = snums.back();
            double hmin = 1e18, hmax = -1e18;
            for (const auto& p : face_pts) {
                const double h = (p - ax.origin).dot(ax.z);
                hmin = std::min(hmin, h);
                hmax = std::max(hmax, h);
            }
            // Detect whether this cylinder is a full 360 bore or partial fillet arc
            double a_start = 0.0, a_sweep = kTau;
            for (std::size_t hi : out.loops[f.loops[0]].half_edges) {
                const auto& he = out.half_edges[hi];
                if (const auto* arc = std::get_if<Arc3D>(&out.edges[he.edge].curve)) {
                    const Vec3 ax_y = ax.z.cross(ax.x).norm();
                    const Vec3 d0 = out.vertices[out.edges[he.edge].v0].pos - ax.origin;
                    a_start = std::atan2(d0.dot(ax_y), d0.dot(ax.x));
                    const bool same_ax = (arc->axis.dot(ax.z) > 0.0);
                    a_sweep = same_ax ? arc->sweep_angle : -arc->sweep_angle;
                    break;
                }
            }
            f.surface = Cylinder3D{ax.origin, ax.z, ax.x, rad, !same_sense, a_start, a_sweep, hmin, hmax};
        } else if (sent.type == "CONICAL_SURFACE") {
            const double r0 = snums[snums.size() - 2];
            const double semi = snums[snums.size() - 1];
            double hmin = 1e18, hmax = -1e18;
            for (const auto& p : face_pts) {
                const double h = (p - ax.origin).dot(ax.z);
                hmin = std::min(hmin, h);
                hmax = std::max(hmax, h);
            }
            const double height = std::max(1e-6, hmax - hmin);
            const double r_bot = r0 + hmin * std::tan(semi);
            const double r_top = r0 + hmax * std::tan(semi);
            f.surface = Cone3D{ax.origin + ax.z * hmin, ax.z, ax.x, r_bot, r_top, height, !same_sense};
        }
        out.faces.push_back(std::move(f));
    }

    // Mark seam edges (edges used twice by the SAME face)
    std::map<std::size_t, std::vector<std::size_t>> edge_faces;
    for (const auto& he : out.half_edges) edge_faces[he.edge].push_back(he.face);
    for (const auto& [ei, fs] : edge_faces) {
        if (fs.size() == 2 && fs[0] == fs[1]) out.edges[ei].is_seam = true;
    }

    // Infer genus from Euler-Poincare: V - E + F = 2 - 2g + r => 2g = 2 + r - (V - E + F)
    std::size_t inner_loops = 0;
    for (const auto& lp : out.loops) if (!lp.is_outer) ++inner_loops;
    const long long chi = static_cast<long long>(out.vertices.size()) - static_cast<long long>(out.edges.size()) + static_cast<long long>(out.faces.size());
    const long long two_g = 2LL + static_cast<long long>(inner_loops) - chi;
    if (two_g >= 0 && (two_g % 2 == 0)) out.genus = static_cast<std::size_t>(two_g / 2);

    out.finalize_half_edges();
    return out;
}

// ---------------------------------------------------------------------------
// Manufacturing ISO/IEC 25422 3MF Exporter (Genuine ZIP + XML, Zero External Deps)
// ---------------------------------------------------------------------------
namespace zip_util {

inline std::uint32_t crc32_ieee(const std::uint8_t* data, std::size_t len) {
    std::uint32_t crc = 0xFFFFFFFFu;
    for (std::size_t i = 0; i < len; ++i) {
        crc ^= data[i];
        for (int b = 0; b < 8; ++b) {
            crc = (crc & 1u) ? ((crc >> 1u) ^ 0xEDB88320u) : (crc >> 1u);
        }
    }
    return ~crc;
}

inline void push_u16(std::vector<std::uint8_t>& buf, std::uint16_t v) {
    buf.push_back(static_cast<std::uint8_t>(v & 0xFFu));
    buf.push_back(static_cast<std::uint8_t>((v >> 8u) & 0xFFu));
}

inline void push_u32(std::vector<std::uint8_t>& buf, std::uint32_t v) {
    buf.push_back(static_cast<std::uint8_t>(v & 0xFFu));
    buf.push_back(static_cast<std::uint8_t>((v >> 8u) & 0xFFu));
    buf.push_back(static_cast<std::uint8_t>((v >> 16u) & 0xFFu));
    buf.push_back(static_cast<std::uint8_t>((v >> 24u) & 0xFFu));
}

inline std::vector<std::uint8_t> build_store_zip(const std::vector<std::pair<std::string, std::string>>& files) {
    std::vector<std::uint8_t> out;
    struct CdEntry { std::string name; std::uint32_t crc, size, offset; };
    std::vector<CdEntry> cd;

    for (const auto& [name, content] : files) {
        const auto offset = static_cast<std::uint32_t>(out.size());
        const auto sz = static_cast<std::uint32_t>(content.size());
        const auto crc = crc32_ieee(reinterpret_cast<const std::uint8_t*>(content.data()), content.size());

        push_u32(out, 0x04034B50u); // Local file header signature
        push_u16(out, 20);          // Version needed
        push_u16(out, 0);           // Flags
        push_u16(out, 0);           // Method = STORE
        push_u16(out, 0); push_u16(out, 0); // Mod time/date
        push_u32(out, crc);
        push_u32(out, sz);
        push_u32(out, sz);
        push_u16(out, static_cast<std::uint16_t>(name.size()));
        push_u16(out, 0);           // Extra length
        out.insert(out.end(), name.begin(), name.end());
        out.insert(out.end(), content.begin(), content.end());

        cd.push_back({name, crc, sz, offset});
    }

    const auto cd_start = static_cast<std::uint32_t>(out.size());
    for (const auto& e : cd) {
        push_u32(out, 0x02014B50u); // Central dir signature
        push_u16(out, 20); push_u16(out, 20);
        push_u16(out, 0);  push_u16(out, 0);
        push_u16(out, 0);  push_u16(out, 0);
        push_u32(out, e.crc);
        push_u32(out, e.size);
        push_u32(out, e.size);
        push_u16(out, static_cast<std::uint16_t>(e.name.size()));
        push_u16(out, 0); push_u16(out, 0);
        push_u16(out, 0); push_u16(out, 0);
        push_u32(out, 0);
        push_u32(out, e.offset);
        out.insert(out.end(), e.name.begin(), e.name.end());
    }
    const auto cd_size = static_cast<std::uint32_t>(out.size() - cd_start);

    push_u32(out, 0x06054B50u); // End of central directory
    push_u16(out, 0); push_u16(out, 0);
    push_u16(out, static_cast<std::uint16_t>(cd.size()));
    push_u16(out, static_cast<std::uint16_t>(cd.size()));
    push_u32(out, cd_size);
    push_u32(out, cd_start);
    push_u16(out, 0);
    return out;
}

inline std::uint16_t read_u16(const std::uint8_t* p) {
    return static_cast<std::uint16_t>(p[0]) | (static_cast<std::uint16_t>(p[1]) << 8u);
}

inline std::uint32_t read_u32(const std::uint8_t* p) {
    return static_cast<std::uint32_t>(p[0]) |
           (static_cast<std::uint32_t>(p[1]) << 8u) |
           (static_cast<std::uint32_t>(p[2]) << 16u) |
           (static_cast<std::uint32_t>(p[3]) << 24u);
}

inline bool is_zip_header(const std::string& raw) {
    return raw.size() >= 4 &&
           static_cast<std::uint8_t>(raw[0]) == 0x50u &&
           static_cast<std::uint8_t>(raw[1]) == 0x4Bu &&
           static_cast<std::uint8_t>(raw[2]) == 0x03u &&
           static_cast<std::uint8_t>(raw[3]) == 0x04u;
}

inline std::string extract_store_zip_entry(const std::string& raw, const std::string& target_name) {
    const auto* data = reinterpret_cast<const std::uint8_t*>(raw.data());
    const std::size_t n = raw.size();
    if (n < 22) throw std::runtime_error("Truncated ZIP archive");
    // Verify End-Of-Central-Directory (EOCD) record exists so truncated ZIP archives are always rejected
    bool has_eocd = false;
    const std::size_t search_start = (n > 65557) ? (n - 65557) : 0;
    for (std::size_t p = n - 22; ; --p) {
        if (read_u32(data + p) == 0x06054B50u) {
            const std::uint32_t cd_sz = read_u32(data + p + 12);
            const std::uint32_t cd_off = read_u32(data + p + 16);
            if (static_cast<std::size_t>(cd_off) + static_cast<std::size_t>(cd_sz) <= p) {
                has_eocd = true;
            }
            break;
        }
        if (p == search_start) break;
    }
    if (!has_eocd) throw std::runtime_error("Truncated or corrupted ZIP archive (missing central directory)");
    std::size_t off = 0;
    while (off + 30 <= n) {
        const std::uint32_t sig = read_u32(data + off);
        if (sig != 0x04034B50u) break;
        const std::uint16_t method = read_u16(data + off + 8);
        const std::uint32_t crc_expected = read_u32(data + off + 14);
        const std::uint32_t comp_sz = read_u32(data + off + 18);
        const std::uint16_t name_len = read_u16(data + off + 26);
        const std::uint16_t extra_len = read_u16(data + off + 28);
        const std::size_t name_off = off + 30;
        const std::size_t data_off = name_off + name_len + extra_len;
        if (data_off + comp_sz > n) throw std::runtime_error("Truncated ZIP entry");
        const std::string ename(raw.data() + name_off, name_len);
        if (ename == target_name) {
            if (method != 0) throw std::runtime_error("Only STORE ZIP entries supported in core");
            const std::uint32_t crc_got = crc32_ieee(data + data_off, comp_sz);
            if (crc_got != crc_expected) throw std::runtime_error("ZIP CRC-32 mismatch for " + target_name);
            return std::string(raw.data() + data_off, comp_sz);
        }
        off = data_off + comp_sz;
    }
    throw std::runtime_error("ZIP entry not found: " + target_name);
}

} // namespace zip_util

inline std::vector<std::uint8_t> export_3mf_bytes(const TessellatedBody& mesh, const std::string& part_name) {
    const std::string content_types =
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        "<Types xmlns=\"http://schemas.openxmlformats.org/package/2006/content-types\">\n"
        "  <Default Extension=\"rels\" ContentType=\"application/vnd.openxmlformats-package.relationships+xml\"/>\n"
        "  <Default Extension=\"model\" ContentType=\"application/vnd.ms-package.3dmanufacturing-3dmodel+xml\"/>\n"
        "</Types>\n";

    const std::string rels =
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">\n"
        "  <Relationship Target=\"/3D/3dmodel.model\" Id=\"rel0\" Type=\"http://schemas.microsoft.com/3dmanufacturing/2013/01/3dmodel\"/>\n"
        "</Relationships>\n";

    std::ostringstream model;
    model << std::fixed << std::setprecision(5);
    model << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
          << "<model unit=\"millimeter\" xml:lang=\"en-US\" xmlns=\"http://schemas.microsoft.com/3dmanufacturing/core/2015/02\">\n"
          << "  <metadata name=\"Application\">TactileCAD MVP 0.3</metadata>\n"
          << "  <metadata name=\"Title\">" << part_name << "</metadata>\n"
          << "  <resources>\n"
          << "    <object id=\"1\" name=\"" << part_name << "\" type=\"model\">\n"
          << "      <mesh>\n"
          << "        <vertices>\n";
    for (const auto& v : mesh.vertices) {
        model << "          <vertex x=\"" << v.position[0] << "\" y=\"" << v.position[1] << "\" z=\"" << v.position[2] << "\"/>\n";
    }
    model << "        </vertices>\n"
          << "        <triangles>\n";
    for (std::size_t i = 0; i + 2 < mesh.triangle_indices.size(); i += 3) {
        model << "          <triangle v1=\"" << mesh.triangle_indices[i]
              << "\" v2=\"" << mesh.triangle_indices[i + 1]
              << "\" v3=\"" << mesh.triangle_indices[i + 2] << "\"/>\n";
    }
    model << "        </triangles>\n"
          << "      </mesh>\n"
          << "    </object>\n"
          << "  </resources>\n"
          << "  <build>\n"
          << "    <item objectid=\"1\"/>\n"
          << "  </build>\n"
          << "</model>\n";

    return zip_util::build_store_zip({
        {"[Content_Types].xml", content_types},
        {"_rels/.rels", rels},
        {"3D/3dmodel.model", model.str()}
    });
}

// ---------------------------------------------------------------------------
// Manufacturing Binary STL Exporter (Exact IEEE-754 Little-Endian)
// ---------------------------------------------------------------------------
inline std::vector<std::uint8_t> export_stl_binary(const TessellatedBody& mesh, const std::string& header_label) {
    const auto tri_cnt = static_cast<std::uint32_t>(mesh.triangle_indices.size() / 3);
    std::vector<std::uint8_t> out(84 + static_cast<std::size_t>(tri_cnt) * 50, 0);
    const std::size_t hlen = std::min<std::size_t>(80, header_label.size());
    std::memcpy(out.data(), header_label.data(), hlen);
    std::memcpy(out.data() + 80, &tri_cnt, 4);

    std::size_t off = 84;
    for (std::size_t i = 0; i + 2 < mesh.triangle_indices.size(); i += 3) {
        const auto& a = mesh.vertices[mesh.triangle_indices[i]].position;
        const auto& b = mesh.vertices[mesh.triangle_indices[i + 1]].position;
        const auto& c = mesh.vertices[mesh.triangle_indices[i + 2]].position;
        const Vec3 v0{a[0], a[1], a[2]}, v1{b[0], b[1], b[2]}, v2{c[0], c[1], c[2]};
        const auto n = (v1 - v0).cross(v2 - v0).norm().to_f32();
        std::memcpy(out.data() + off, n.data(), 12);      off += 12;
        std::memcpy(out.data() + off, a.data(), 12);      off += 12;
        std::memcpy(out.data() + off, b.data(), 12);      off += 12;
        std::memcpy(out.data() + off, c.data(), 12);      off += 12;
        off += 2; // attribute byte count = 0
    }
    return out;
}

// ---------------------------------------------------------------------------
// 2D Engineering Blueprint Exporters (3-View AutoCAD R12 DXF & Dimensioned SVG)
// Third-Angle Orthographic Projection: Top (XY), Front (XZ), Right (YZ)
// ---------------------------------------------------------------------------
inline std::string export_dxf_2d(const TessellatedBody& mesh, const std::string& label = "TactileCAD", const PmiModel* pmi = nullptr) {
    double x0 = 1e18, y0 = 1e18, z0 = 1e18, x1 = -1e18, y1 = -1e18, z1 = -1e18;
    for (const auto& v : mesh.edge_line_vertices) {
        x0 = std::min<double>(x0, v.position[0]); x1 = std::max<double>(x1, v.position[0]);
        y0 = std::min<double>(y0, v.position[1]); y1 = std::max<double>(y1, v.position[1]);
        z0 = std::min<double>(z0, v.position[2]); z1 = std::max<double>(z1, v.position[2]);
    }
    if (x0 > x1) { x0 = y0 = z0 = 0.0; x1 = y1 = z1 = 50.0; }
    const double W = std::max(1.0, x1 - x0);
    const double D = std::max(1.0, y1 - y0);
    const double H = std::max(1.0, z1 - z0);
    const double gap = std::max(18.0, 0.25 * std::max({W, D, H}));

    std::ostringstream os;
    os << std::fixed << std::setprecision(4);
    os << "0\nSECTION\n2\nHEADER\n"
       << "9\n$ACADVER\n1\nAC1009\n"
       << "9\n$INSUNITS\n70\n4\n"
       << "999\nGenerated by TactileCAD 3-View Blueprint (" << label << ")\n"
       << "0\nENDSEC\n"
       << "0\nSECTION\n2\nENTITIES\n";

    auto emit_line = [&](const char* layer, double ax, double ay, double bx, double by) {
        if ((bx - ax) * (bx - ax) + (by - ay) * (by - ay) < 1e-8) return;
        os << "0\nLINE\n8\n" << layer << "\n"
           << "10\n" << ax << "\n20\n" << ay << "\n30\n0.0\n"
           << "11\n" << bx << "\n21\n" << by << "\n31\n0.0\n";
    };
    auto emit_text = [&](const char* layer, double x, double y, double h, const std::string& txt) {
        os << "0\nTEXT\n8\n" << layer << "\n"
           << "10\n" << x << "\n20\n" << y << "\n30\n0.0\n"
           << "40\n" << h << "\n1\n" << txt << "\n";
    };

    // 1. Front View (XZ) at origin [0..W, 0..H]
    // 2. Top View (XY) above Front at [0..W, H+gap .. H+gap+D]
    // 3. Right View (YZ) right of Front at [W+gap .. W+gap+D, 0..H]
    for (std::size_t i = 0; i + 1 < mesh.edge_line_vertices.size(); i += 2) {
        const auto& a = mesh.edge_line_vertices[i].position;
        const auto& b = mesh.edge_line_vertices[i + 1].position;
        // Front (XZ)
        emit_line("OUTLINE_FRONT", a[0] - x0, a[2] - z0, b[0] - x0, b[2] - z0);
        // Top (XY)
        emit_line("OUTLINE_TOP", a[0] - x0, H + gap + (a[1] - y0), b[0] - x0, H + gap + (b[1] - y0));
        // Right (YZ)
        emit_line("OUTLINE_RIGHT", W + gap + (a[1] - y0), a[2] - z0, W + gap + (b[1] - y0), b[2] - z0);
    }

    // Dimension witness lines & callouts
    const double th = std::max(2.2, 0.035 * W);
    emit_line("DIMENSIONS", 0.0, -6.0, W, -6.0);
    emit_line("DIMENSIONS", -6.0, 0.0, -6.0, H);
    emit_line("DIMENSIONS", -6.0, H + gap, -6.0, H + gap + D);
    {
        std::ostringstream t; t << std::fixed << std::setprecision(2) << "W=" << W << " mm";
        emit_text("DIMENSIONS", W * 0.35, -10.5, th, t.str());
    }
    {
        std::ostringstream t; t << std::fixed << std::setprecision(2) << "H=" << H << " mm";
        emit_text("DIMENSIONS", -18.0, H * 0.45, th, t.str());
    }
    {
        std::ostringstream t; t << std::fixed << std::setprecision(2) << "D=" << D << " mm";
        emit_text("DIMENSIONS", -18.0, H + gap + D * 0.45, th, t.str());
    }
    emit_text("TITLE", 0.0, H + gap + D + 5.0, th, label + " | 3-VIEW ORTHOGRAPHIC (MM)");
    if (pmi && !pmi->empty()) {
        double py = H + gap + D;
        const double px = W + gap + D + 14.0;
        emit_text("PMI_GDT", px, py, th * 0.9, "MBD / PMI / GD&T TABLE (ASME Y14.5 / ISO 1101)");
        py -= th * 1.6;
        for (const auto& d : pmi->datums) {
            emit_text("PMI_DATUMS", px, py, th * 0.78, "DATUM [" + d.label + "] -> " + d.host_face_tag);
            py -= th * 1.3;
        }
        for (const auto& f : pmi->fcfs) {
            emit_text("PMI_GDT", px, py, th * 0.78, f.name + ": " + f.format_fcf());
            py -= th * 1.3;
        }
        for (const auto& dm : pmi->dimensions) {
            emit_text("PMI_DIMS", px, py, th * 0.78, dm.name + ": " + dm.format_callout());
            py -= th * 1.3;
        }
        emit_text("PMI_NOTES", px, py - th * 0.4, th * 0.72,
                  "GEN TOL: ISO 2768-" + pmi->general.iso2768_linear + pmi->general.iso2768_geometric +
                  " | MAT: " + pmi->general.material);
    }
    os << "0\nENDSEC\n0\nEOF\n";
    return os.str();
}

inline std::string export_svg_2d(const TessellatedBody& mesh, const std::string& label = "TactileCAD", const PmiModel* pmi = nullptr) {
    double x0 = 1e18, y0 = 1e18, z0 = 1e18, x1 = -1e18, y1 = -1e18, z1 = -1e18;
    for (const auto& v : mesh.edge_line_vertices) {
        x0 = std::min<double>(x0, v.position[0]); x1 = std::max<double>(x1, v.position[0]);
        y0 = std::min<double>(y0, v.position[1]); y1 = std::max<double>(y1, v.position[1]);
        z0 = std::min<double>(z0, v.position[2]); z1 = std::max<double>(z1, v.position[2]);
    }
    if (x0 > x1) { x0 = y0 = z0 = 0.0; x1 = y1 = z1 = 50.0; }
    const double W = std::max(1.0, x1 - x0);
    const double D = std::max(1.0, y1 - y0);
    const double H = std::max(1.0, z1 - z0);
    const double gap = std::max(18.0, 0.25 * std::max({W, D, H}));
    const double pad = std::max(16.0, 0.20 * std::max({W, D, H}));

    // SVG Y grows downward:
    // Top view (XY):    x in [pad, pad+W],              y in [pad, pad+D]
    // Front view (XZ):  x in [pad, pad+W],              y in [pad+D+gap, pad+D+gap+H]
    // Right view (YZ):  x in [pad+W+gap, pad+W+gap+D],  y in [pad+D+gap, pad+D+gap+H]
    const double pmi_panel_w = (pmi && !pmi->empty()) ? std::max(72.0, W * 0.92) : 0.0;
    const double total_w = 2.0 * pad + W + gap + D + (pmi_panel_w > 0.0 ? (pmi_panel_w + 10.0) : 0.0);
    const double total_h = 2.0 * pad + D + gap + H + 12.0;
    const double fs = std::max(2.6, (2.0 * pad + W + gap + D) * 0.022);

    std::ostringstream os;
    os << std::fixed << std::setprecision(3);
    os << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
       << "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"" << total_w << "mm\" height=\"" << total_h
       << "mm\" viewBox=\"0 0 " << total_w << " " << total_h << "\">\n"
       << "  <title>" << label << " - 3-View HLR Engineering Blueprint (mm)</title>\n"
       << "  <rect x=\"0\" y=\"0\" width=\"" << total_w << "\" height=\"" << total_h << "\" fill=\"#f7f9fc\"/>\n"
       << "  <rect x=\"3\" y=\"3\" width=\"" << (total_w - 6.0) << "\" height=\"" << (total_h - 6.0)
       << "\" fill=\"none\" stroke=\"#94a3b8\" stroke-width=\"0.4\"/>\n";

    // Analytic orthographic triangle-ray hidden-line classifier (view 0=Top +Z, 1=Front -Y, 2=Right +X)
    auto is_point_occluded = [&](double px, double py, double pz, int view) -> bool {
        auto proj = [&](double vx, double vy, double vz, double& u, double& v, double& depth) {
            if (view == 0) { u = vx; v = vy; depth = vz; }       // Top: larger Z is closer
            else if (view == 1) { u = vx; v = vz; depth = -vy; } // Front: smaller Y is closer
            else { u = vy; v = vz; depth = vx; }                 // Right: larger X is closer
        };
        double pu, pv, pd;
        proj(px, py, pz, pu, pv, pd);
        const double eps = 0.08;
        for (std::size_t t = 0; t + 2 < mesh.triangle_indices.size(); t += 3) {
            const auto& v0 = mesh.vertices[mesh.triangle_indices[t]].position;
            const auto& v1 = mesh.vertices[mesh.triangle_indices[t + 1]].position;
            const auto& v2 = mesh.vertices[mesh.triangle_indices[t + 2]].position;
            double au, av, ad, bu, bv, bd, cu, cv, cd;
            proj(v0[0], v0[1], v0[2], au, av, ad);
            proj(v1[0], v1[1], v1[2], bu, bv, bd);
            proj(v2[0], v2[1], v2[2], cu, cv, cd);
            if (std::max({ad, bd, cd}) <= pd + eps) continue;
            const double min_u = std::min({au, bu, cu}), max_u = std::max({au, bu, cu});
            const double min_v = std::min({av, bv, cv}), max_v = std::max({av, bv, cv});
            if (pu < min_u - 1e-6 || pu > max_u + 1e-6 || pv < min_v - 1e-6 || pv > max_v + 1e-6) continue;
            const double denom = (bv - cv) * (au - cu) + (cu - bu) * (av - cv);
            if (std::abs(denom) < 1e-9) continue;
            const double w0 = ((bv - cv) * (pu - cu) + (cu - bu) * (pv - cv)) / denom;
            const double w1 = ((cv - av) * (pu - cu) + (au - cu) * (pv - cv)) / denom;
            const double w2 = 1.0 - w0 - w1;
            if (w0 >= -1e-4 && w1 >= -1e-4 && w2 >= -1e-4) {
                const double tri_depth = w0 * ad + w1 * bd + w2 * cd;
                if (tri_depth > pd + eps) return true;
            }
        }
        return false;
    };

    std::ostringstream vis_os, hid_os;
    vis_os << std::fixed << std::setprecision(3);
    hid_os << std::fixed << std::setprecision(3);
    auto emit_seg = [&](bool hidden, double ax, double ay, double bx, double by) {
        if ((bx - ax) * (bx - ax) + (by - ay) * (by - ay) < 1e-8) return;
        (hidden ? hid_os : vis_os) << "    <line x1=\"" << ax << "\" y1=\"" << ay << "\" x2=\"" << bx << "\" y2=\"" << by << "\"/>\n";
    };

    for (std::size_t i = 0; i + 1 < mesh.edge_line_vertices.size(); i += 2) {
        const auto& a = mesh.edge_line_vertices[i].position;
        const auto& b = mesh.edge_line_vertices[i + 1].position;
        const double mx = 0.5 * (a[0] + b[0]), my = 0.5 * (a[1] + b[1]), mz = 0.5 * (a[2] + b[2]);
        // Top View (XY)
        emit_seg(is_point_occluded(mx, my, mz, 0), pad + (a[0] - x0), pad + (y1 - a[1]), pad + (b[0] - x0), pad + (y1 - b[1]));
        // Front View (XZ)
        emit_seg(is_point_occluded(mx, my, mz, 1), pad + (a[0] - x0), pad + D + gap + (z1 - a[2]), pad + (b[0] - x0), pad + D + gap + (z1 - b[2]));
        // Right View (YZ)
        emit_seg(is_point_occluded(mx, my, mz, 2), pad + W + gap + (a[1] - y0), pad + D + gap + (z1 - a[2]), pad + W + gap + (b[1] - y0), pad + D + gap + (z1 - b[2]));
    }
    os << "  <g id=\"hidden-edges\" stroke=\"#64748b\" stroke-width=\"0.28\" stroke-dasharray=\"2.0 1.4\" stroke-linecap=\"round\" fill=\"none\">\n"
       << hid_os.str()
       << "  </g>\n"
       << "  <g id=\"visible-edges\" stroke=\"#123a63\" stroke-width=\"0.44\" stroke-linecap=\"round\" fill=\"none\">\n"
       << vis_os.str()
       << "  </g>\n"
       << "  <g stroke=\"#0c7a6b\" stroke-width=\"0.30\" stroke-dasharray=\"1.2 0.8\" fill=\"none\">\n"
       << "    <line x1=\"" << pad << "\" y1=\"" << (pad + D + gap + H + 5.0) << "\" x2=\"" << (pad + W) << "\" y2=\"" << (pad + D + gap + H + 5.0) << "\"/>\n"
       << "    <line x1=\"" << (pad - 5.0) << "\" y1=\"" << pad << "\" x2=\"" << (pad - 5.0) << "\" y2=\"" << (pad + D) << "\"/>\n"
       << "    <line x1=\"" << (pad - 5.0) << "\" y1=\"" << (pad + D + gap) << "\" x2=\"" << (pad - 5.0) << "\" y2=\"" << (pad + D + gap + H) << "\"/>\n"
       << "  </g>\n"
       << "  <g font-family=\"sans-serif\" font-size=\"" << fs << "\" fill=\"#0c7a6b\">\n"
       << "    <text x=\"" << (pad + W * 0.35) << "\" y=\"" << (pad - 2.5) << "\" fill=\"#4b5f74\">TOP VIEW</text>\n"
       << "    <text x=\"" << (pad + W * 0.32) << "\" y=\"" << (pad + D + gap - 2.5) << "\" fill=\"#4b5f74\">FRONT VIEW</text>\n"
       << "    <text x=\"" << (pad + W + gap + D * 0.15) << "\" y=\"" << (pad + D + gap - 2.5) << "\" fill=\"#4b5f74\">RIGHT VIEW</text>\n"
       << "    <text x=\"" << (pad + W * 0.34) << "\" y=\"" << (pad + D + gap + H + 9.5) << "\">W = " << W << " mm</text>\n"
       << "    <text x=\"" << (pad - 13.0) << "\" y=\"" << (pad + D * 0.52) << "\">D=" << D << "</text>\n"
       << "    <text x=\"" << (pad - 13.0) << "\" y=\"" << (pad + D + gap + H * 0.55) << "\">H=" << H << "</text>\n"
       << "    <text x=\"" << pad << "\" y=\"" << (total_h - 6.0) << "\" fill=\"#123a63\">" << label
       << " | 3rd-Angle Orthographic (" << W << " x " << D << " x " << H << " mm)</text>\n"
       << "  </g>\n";
    if (pmi && !pmi->empty()) {
        const double px = pad + W + gap + D + 8.0;
        const double pw = pmi_panel_w;
        os << "  <g id=\"pmi-gdt-table\" font-family=\"sans-serif\">\n"
           << "    <rect x=\"" << px << "\" y=\"" << pad << "\" width=\"" << pw << "\" height=\"" << (D + gap + H)
           << "\" rx=\"2.5\" fill=\"#ffffff\" stroke=\"#123a63\" stroke-width=\"0.4\"/>\n"
           << "    <rect x=\"" << px << "\" y=\"" << pad << "\" width=\"" << pw << "\" height=\"7.2\" rx=\"2.0\" fill=\"#123a63\"/>\n"
           << "    <text x=\"" << (px + 2.5) << "\" y=\"" << (pad + 5.0) << "\" font-size=\"" << (fs * 0.85)
           << "\" font-weight=\"bold\" fill=\"#ffffff\">MBD / PMI / GD&amp;T (ASME Y14.5 / ISO 1101)</text>\n";
        double cy = pad + 11.8;
        const double step = std::max(4.4, fs * 1.45);
        os << "    <text x=\"" << (px + 2.5) << "\" y=\"" << cy << "\" font-size=\"" << (fs * 0.72)
           << "\" font-weight=\"bold\" fill=\"#0c7a6b\">DATUMS (3-2-1 DRF)</text>\n";
        cy += step * 0.9;
        for (const auto& d : pmi->datums) {
            os << "    <rect x=\"" << (px + 2.5) << "\" y=\"" << (cy - 3.0) << "\" width=\"5.0\" height=\"4.0\" fill=\"#123a63\"/>\n"
               << "    <text x=\"" << (px + 5.0) << "\" y=\"" << (cy - 0.1) << "\" text-anchor=\"middle\" font-size=\"" << (fs * 0.68)
               << "\" font-weight=\"bold\" fill=\"#ffffff\">" << d.label << "</text>\n"
               << "    <text x=\"" << (px + 9.2) << "\" y=\"" << (cy - 0.1) << "\" font-size=\"" << (fs * 0.66)
               << "\" fill=\"#1e293b\">" << d.host_face_tag << (d.targets.empty() ? "" : " (3 Targets)") << "</text>\n";
            cy += step * 0.9;
        }
        cy += 1.2;
        os << "    <text x=\"" << (px + 2.5) << "\" y=\"" << cy << "\" font-size=\"" << (fs * 0.72)
           << "\" font-weight=\"bold\" fill=\"#0c7a6b\">FEATURE CONTROL FRAMES</text>\n";
        cy += step * 0.9;
        for (const auto& f : pmi->fcfs) {
            os << "    <rect x=\"" << (px + 2.5) << "\" y=\"" << (cy - 3.2) << "\" width=\"" << (pw - 5.0) << "\" height=\"4.2\" fill=\"#f1f5f9\" stroke=\"#123a63\" stroke-width=\"0.25\"/>\n"
               << "    <text x=\"" << (px + 4.0) << "\" y=\"" << (cy - 0.2) << "\" font-size=\"" << (fs * 0.62)
               << "\" fill=\"#0f172a\">" << f.name << ": " << f.format_fcf() << "</text>\n";
            cy += step * 0.95;
        }
        cy += 1.2;
        os << "    <text x=\"" << (px + 2.5) << "\" y=\"" << cy << "\" font-size=\"" << (fs * 0.72)
           << "\" font-weight=\"bold\" fill=\"#0c7a6b\">DIMENSIONS &amp; SURFACE</text>\n";
        cy += step * 0.9;
        for (const auto& dm : pmi->dimensions) {
            if (cy > pad + D + gap + H - 10.0) break;
            os << "    <text x=\"" << (px + 3.0) << "\" y=\"" << cy << "\" font-size=\"" << (fs * 0.62)
               << "\" fill=\"#1e293b\">" << dm.name << ": " << dm.format_callout() << "</text>\n";
            cy += step * 0.82;
        }
        for (const auto& sf : pmi->surface_finishes) {
            if (cy > pad + D + gap + H - 6.0) break;
            os << "    <text x=\"" << (px + 3.0) << "\" y=\"" << cy << "\" font-size=\"" << (fs * 0.60)
               << "\" fill=\"#475569\">Ra " << sf.ra_um << " um (" << sf.process << ") @ " << sf.host_face_tag << "</text>\n";
            cy += step * 0.8;
        }
        os << "    <text x=\"" << (px + 2.5) << "\" y=\"" << (pad + D + gap + H - 2.0) << "\" font-size=\"" << (fs * 0.56)
           << "\" fill=\"#475569\">ISO 2768-" << pmi->general.iso2768_linear << pmi->general.iso2768_geometric
           << " | Mat: " << pmi->general.material << "</text>\n"
           << "  </g>\n";
    }
    os << "</svg>\n";
    return os.str();
}

} // namespace tcad
