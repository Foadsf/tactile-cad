#include "document_session.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <unordered_map>

namespace tcad_studio {

namespace {

tcad::ProjectDocument make_example_doc(int idx) {
    tcad::ProjectDocument doc;
    doc.schema_version = "1.4";
    auto make_rect_sketch = [](double x, double y, double w, double h) {
        tcad::SketchData sk;
        sk.plane_mode = "XY";
        sketch_add_rect(sk, x, y, w, h, true, true);
        return sk;
    };
    auto make_circle_sketch = [](double cx, double cy, double r) {
        tcad::SketchData sk;
        sk.plane_mode = "XY";
        sketch_add_circle(sk, cx, cy, r, true, true);
        return sk;
    };
    auto make_poly_sketch = [](const std::vector<tcad::Vec2>& pts) {
        tcad::SketchData sk;
        sk.plane_mode = "XZ";
        for (std::size_t i = 0; i < pts.size(); ++i) {
            const auto& a = pts[i];
            const auto& b = pts[(i + 1) % pts.size()];
            sketch_add_line(sk, a.x, a.y, b.x, b.y, 0.05);
        }
        return sk;
    };

    if (idx == 0) {
        doc.name = "SensorHousing";
        tcad::FeatureNode base; base.id = 1; base.type = tcad::FeatureType::BaseExtrude; base.name = "Base Plate 80x50x18";
        base.profile_pts = {{0, 0}, {80, 0}, {80, 50}, {0, 50}}; base.height_or_depth = 18.0;
        base.has_sketch = true; base.sketch = make_rect_sketch(0, 0, 80, 50);
        doc.features.push_back(base);
        tcad::FeatureNode fil; fil.id = 2; fil.type = tcad::FeatureType::CornerFillet; fil.name = "Corner Fillets R6";
        fil.edge_filter_mode = "all_vertical";
        fil.radius = 6.0;
        fil.corner_radii = {{0, 6.0}, {1, 6.0}, {2, 6.0}, {3, 6.0}};
        doc.features.push_back(fil);
        tcad::FeatureNode h1; h1.id = 3; h1.type = tcad::FeatureType::ThroughHole; h1.name = "Mount Bore Left R4";
        h1.circle_center = {12.0, 25.0}; h1.radius = 4.0;
        h1.has_sketch = true; h1.sketch = make_circle_sketch(12.0, 25.0, 4.0);
        doc.features.push_back(h1);
        tcad::FeatureNode h2; h2.id = 4; h2.type = tcad::FeatureType::ThroughHole; h2.name = "Mount Bore Right R4";
        h2.circle_center = {68.0, 25.0}; h2.radius = 4.0;
        h2.has_sketch = true; h2.sketch = make_circle_sketch(68.0, 25.0, 4.0);
        doc.features.push_back(h2);
        tcad::FeatureNode pocket; pocket.id = 5; pocket.type = tcad::FeatureType::FacePocket; pocket.name = "PCB Cavity Pocket";
        pocket.host_face_tag = "CapTop"; pocket.profile_pts = {{24, 12}, {56, 12}, {56, 38}, {24, 38}};
        pocket.corner_radius = 3.0; pocket.height_or_depth = 8.0;
        pocket.has_sketch = true; pocket.sketch = make_rect_sketch(24, 12, 32, 26);
        doc.features.push_back(pocket);
        tcad::FeatureNode pin; pin.id = 6; pin.type = tcad::FeatureType::FaceBoss; pin.name = "PCB Standoff Pin";
        pin.host_face_tag = "PocketFloor:5"; pin.is_circle_profile = true;
        pin.circle_center = {40.0, 25.0}; pin.radius = 3.5; pin.height_or_depth = 5.0;
        pin.has_sketch = true; pin.sketch = make_circle_sketch(40.0, 25.0, 3.5);
        doc.features.push_back(pin);
    } else if (idx == 1) {
        doc.name = "TurnedFlange";
        tcad::FeatureNode rev; rev.id = 1; rev.type = tcad::FeatureType::BaseRevolve; rev.name = "Stepped Flange Revolve";
        rev.profile_pts = {{10, 0}, {32, 0}, {32, 6}, {22, 6}, {18, 22}, {10, 22}};
        rev.revolve_angle_deg = 360.0;
        rev.has_sketch = true; rev.sketch = make_poly_sketch(rev.profile_pts);
        doc.features.push_back(rev);
    } else {
        doc.name = "ShelledEnclosure";
        tcad::FeatureNode base; base.id = 1; base.type = tcad::FeatureType::BaseExtrude; base.name = "Box 60x40x20";
        base.profile_pts = {{0, 0}, {60, 0}, {60, 40}, {0, 40}}; base.height_or_depth = 20.0;
        base.has_sketch = true; base.sketch = make_rect_sketch(0, 0, 60, 40);
        doc.features.push_back(base);
        tcad::FeatureNode fil; fil.id = 2; fil.type = tcad::FeatureType::CornerFillet; fil.name = "Corner Fillets R6";
        fil.edge_filter_mode = "all_vertical";
        fil.radius = 6.0;
        fil.corner_radii = {{0, 6.0}, {1, 6.0}, {2, 6.0}, {3, 6.0}};
        doc.features.push_back(fil);
        tcad::FeatureNode sh; sh.id = 3; sh.type = tcad::FeatureType::Shell; sh.name = "Shell Wall 2.5mm";
        sh.wall_thickness = 2.5;
        doc.features.push_back(sh);
    }
    doc.rollback_count = doc.features.size();
    return doc;
}

tcad::SketchPointData* find_pt(tcad::SketchData& sk, std::uint32_t id) {
    for (auto& p : sk.points) if (p.id == id) return &p;
    return nullptr;
}

} // namespace

std::uint32_t sketch_next_point_id(const tcad::SketchData& sk) {
    std::uint32_t m = 0;
    for (const auto& p : sk.points) m = std::max(m, p.id);
    return m + 1;
}

std::uint32_t sketch_next_entity_id(const tcad::SketchData& sk) {
    std::uint32_t m = 0;
    for (const auto& e : sk.entities) m = std::max(m, e.id);
    return m + 1;
}

std::uint32_t sketch_add_rect(tcad::SketchData& sk, double x, double y, double w, double h, bool dim_size, bool dim_pos) {
    const std::uint32_t p0 = sketch_next_point_id(sk);
    sk.points.push_back({p0,     x,     y,     dim_pos});
    sk.points.push_back({p0 + 1, x + w, y,     false});
    sk.points.push_back({p0 + 2, x + w, y + h, false});
    sk.points.push_back({p0 + 3, x,     y + h, false});
    tcad::SketchEntityData ent;
    ent.id = sketch_next_entity_id(sk);
    ent.kind = "Rect";
    ent.p0 = p0; ent.p1 = p0 + 1; ent.p2 = p0 + 2; ent.p3 = p0 + 3;
    ent.has_dim_size = dim_size;
    ent.dim_size = w;
    ent.has_dim_height = dim_size;
    ent.dim_height = h;
    ent.has_dim_pos = dim_pos;
    ent.dim_x = x;
    ent.dim_y = y;
    sk.entities.push_back(ent);
    return ent.id;
}

std::uint32_t sketch_add_circle(tcad::SketchData& sk, double cx, double cy, double r, bool dim_size, bool dim_pos) {
    const std::uint32_t pc = sketch_next_point_id(sk);
    sk.points.push_back({pc, cx, cy, dim_pos});
    tcad::SketchEntityData ent;
    ent.id = sketch_next_entity_id(sk);
    ent.kind = "Circle";
    ent.p0 = pc;
    ent.radius = std::max(0.1, r);
    ent.has_dim_size = dim_size;
    ent.dim_size = 2.0 * ent.radius; // diameter
    ent.has_dim_pos = dim_pos;
    ent.dim_x = cx;
    ent.dim_y = cy;
    sk.entities.push_back(ent);
    return ent.id;
}

std::uint32_t sketch_add_line(tcad::SketchData& sk, double x0, double y0, double x1, double y1, double snap_tol_mm) {
    auto find_or_add = [&](double x, double y) -> std::uint32_t {
        std::uint32_t best_id = 0;
        double best_d = snap_tol_mm;
        for (const auto& p : sk.points) {
            const double d = std::hypot(p.x - x, p.y - y);
            if (d <= best_d) { best_d = d; best_id = p.id; }
        }
        if (best_id != 0) return best_id;
        const std::uint32_t nid = sketch_next_point_id(sk);
        sk.points.push_back({nid, x, y, false});
        return nid;
    };
    const std::uint32_t a = find_or_add(x0, y0);
    const std::uint32_t b = find_or_add(x1, y1);
    if (a == b) return 0;
    tcad::SketchEntityData ent;
    ent.id = sketch_next_entity_id(sk);
    ent.kind = "Line";
    ent.p0 = a;
    ent.p1 = b;
    sk.entities.push_back(ent);
    return ent.id;
}

bool sketch_update_rect(tcad::SketchData& sk, std::uint32_t ent_id, double x, double y, double w, double h, bool dim_size, bool dim_pos) {
    for (auto& e : sk.entities) {
        if (e.id == ent_id && e.kind == "Rect") {
            w = std::max(0.1, w);
            h = std::max(0.1, h);
            e.has_dim_size = dim_size;
            e.dim_size = w;
            e.has_dim_height = dim_size;
            e.dim_height = h;
            e.has_dim_pos = dim_pos;
            e.dim_x = x;
            e.dim_y = y;
            if (auto* p0 = find_pt(sk, e.p0)) { p0->x = x;     p0->y = y;     p0->fixed = dim_pos; }
            if (auto* p1 = find_pt(sk, e.p1)) { p1->x = x + w; p1->y = y; }
            if (auto* p2 = find_pt(sk, e.p2)) { p2->x = x + w; p2->y = y + h; }
            if (auto* p3 = find_pt(sk, e.p3)) { p3->x = x;     p3->y = y + h; }
            return true;
        }
    }
    return false;
}

bool sketch_update_circle(tcad::SketchData& sk, std::uint32_t ent_id, double cx, double cy, double diameter, bool dim_size, bool dim_pos) {
    for (auto& e : sk.entities) {
        if (e.id == ent_id && e.kind == "Circle") {
            const double r = std::max(0.1, diameter * 0.5);
            e.radius = r;
            e.has_dim_size = dim_size;
            e.dim_size = 2.0 * r;
            e.has_dim_pos = dim_pos;
            e.dim_x = cx;
            e.dim_y = cy;
            if (auto* p0 = find_pt(sk, e.p0)) { p0->x = cx; p0->y = cy; p0->fixed = dim_pos; }
            return true;
        }
    }
    return false;
}

bool sketch_delete_entity(tcad::SketchData& sk, std::uint32_t ent_id) {
    auto it = std::find_if(sk.entities.begin(), sk.entities.end(), [&](const auto& e) { return e.id == ent_id; });
    if (it == sk.entities.end()) return false;
    sk.entities.erase(it);
    // Prune unreferenced points
    std::vector<tcad::SketchPointData> kept;
    for (const auto& p : sk.points) {
        bool used = false;
        for (const auto& e : sk.entities) {
            if (e.p0 == p.id || e.p1 == p.id || e.p2 == p.id || e.p3 == p.id) { used = true; break; }
        }
        if (used) kept.push_back(p);
    }
    sk.points = std::move(kept);
    return true;
}

SketchSolveSummary solve_and_analyze_sketch(tcad::SketchData& sk) {
    SketchSolveSummary out;
    if (sk.points.empty() && sk.entities.empty()) {
        out.status = tcad::ConstraintStatus::FullyConstrained;
        out.dof = 0;
        out.dof_label = "Empty sketch";
        return out;
    }

    tcad::Sketch2D solver;
    std::unordered_map<std::uint32_t, tcad::PointId> pt_map;
    std::unordered_map<std::uint32_t, tcad::CircleId> circ_map;

    for (const auto& p : sk.points) {
        const auto pid = solver.add_point(p.x, p.y);
        pt_map[p.id] = pid;
        if (p.fixed) solver.add_constraint(tcad::Constraint2D::fixed(pid, p.x, p.y));
    }

    for (const auto& e : sk.entities) {
        if (e.kind == "Circle" && pt_map.count(e.p0)) {
            const auto cid = solver.add_circle(pt_map[e.p0], std::max(0.1, e.radius));
            circ_map[e.id] = cid;
            if (e.has_dim_size && e.dim_size > 0.0) {
                solver.add_constraint(tcad::Constraint2D::radius(cid, e.dim_size * 0.5));
            }
            if (e.has_dim_pos && !sk.points[pt_map[e.p0]].fixed) {
                solver.add_constraint(tcad::Constraint2D::fixed(pt_map[e.p0], e.dim_x, e.dim_y));
            }
        } else if (e.kind == "Rect" && pt_map.count(e.p0) && pt_map.count(e.p1) && pt_map.count(e.p2) && pt_map.count(e.p3)) {
            const auto i0 = pt_map[e.p0], i1 = pt_map[e.p1], i2 = pt_map[e.p2], i3 = pt_map[e.p3];
            solver.add_constraint(tcad::Constraint2D::horizontal(i0, i1));
            solver.add_constraint(tcad::Constraint2D::vertical(i1, i2));
            solver.add_constraint(tcad::Constraint2D::horizontal(i2, i3));
            solver.add_constraint(tcad::Constraint2D::vertical(i3, i0));
            if (e.has_dim_pos && !sk.points[i0].fixed) {
                solver.add_constraint(tcad::Constraint2D::fixed(i0, e.dim_x, e.dim_y));
            }
            if (e.has_dim_size && e.dim_size > 0.0) {
                solver.add_constraint(tcad::Constraint2D::distance(i0, i1, e.dim_size));
            }
            if (e.has_dim_height && e.dim_height > 0.0) {
                solver.add_constraint(tcad::Constraint2D::distance(i1, i2, e.dim_height));
            }
        } else if (e.kind == "Line" && pt_map.count(e.p0) && pt_map.count(e.p1)) {
            if (e.has_dim_size && e.dim_size > 0.0) {
                solver.add_constraint(tcad::Constraint2D::distance(pt_map[e.p0], pt_map[e.p1], e.dim_size));
            }
        }
    }

    for (const auto& c : sk.constraints) {
        if (c.kind == "Coincident" && pt_map.count(c.a) && pt_map.count(c.b))
            solver.add_constraint(tcad::Constraint2D::coincident(pt_map[c.a], pt_map[c.b]));
        else if (c.kind == "Horizontal" && pt_map.count(c.a) && pt_map.count(c.b))
            solver.add_constraint(tcad::Constraint2D::horizontal(pt_map[c.a], pt_map[c.b]));
        else if (c.kind == "Vertical" && pt_map.count(c.a) && pt_map.count(c.b))
            solver.add_constraint(tcad::Constraint2D::vertical(pt_map[c.a], pt_map[c.b]));
        else if (c.kind == "Distance" && pt_map.count(c.a) && pt_map.count(c.b) && c.value > 0.0)
            solver.add_constraint(tcad::Constraint2D::distance(pt_map[c.a], pt_map[c.b], c.value));
        else if (c.kind == "Parallel" && pt_map.count(c.a) && pt_map.count(c.b) && pt_map.count(c.c) && pt_map.count(c.d))
            solver.add_constraint(tcad::Constraint2D::parallel(pt_map[c.a], pt_map[c.b], pt_map[c.c], pt_map[c.d]));
        else if (c.kind == "Perpendicular" && pt_map.count(c.a) && pt_map.count(c.b) && pt_map.count(c.c) && pt_map.count(c.d))
            solver.add_constraint(tcad::Constraint2D::perpendicular(pt_map[c.a], pt_map[c.b], pt_map[c.c], pt_map[c.d]));
        else if (c.kind == "Equal" && pt_map.count(c.a) && pt_map.count(c.b) && pt_map.count(c.c) && pt_map.count(c.d))
            solver.add_constraint(tcad::Constraint2D::equal_length(pt_map[c.a], pt_map[c.b], pt_map[c.c], pt_map[c.d]));
        else if (c.kind == "Concentric" && circ_map.count(c.a) && circ_map.count(c.b))
            solver.add_constraint(tcad::Constraint2D::concentric(circ_map[c.a], circ_map[c.b]));
    }

    const tcad::SolveReport rep = solver.solve();
    out.status = rep.status;
    out.dof = rep.dof;

    // Write back solved coordinates if solver converged
    if (rep.status != tcad::ConstraintStatus::Unsolvable) {
        for (auto& p : sk.points) {
            const auto pid = pt_map[p.id];
            p.x = solver.points[pid].x;
            p.y = solver.points[pid].y;
        }
        for (auto& e : sk.entities) {
            if (e.kind == "Circle" && circ_map.count(e.id)) {
                e.radius = solver.circles[circ_map[e.id]].radius;
            }
        }
    }

    if (rep.status == tcad::ConstraintStatus::FullyConstrained) {
        out.dof_label = "Fully constrained (0 DOF)";
    } else if (rep.status == tcad::ConstraintStatus::UnderConstrained) {
        out.dof_label = std::to_string(rep.dof) + " DOF";
    } else if (rep.status == tcad::ConstraintStatus::OverConstrained) {
        out.dof_label = "Over-constrained (" + std::to_string(rep.redundant_count) + " redundant)";
    } else {
        out.dof_label = "Conflicting constraints";
    }

    // Detect closed loops and open endpoints
    std::unordered_map<std::uint32_t, tcad::Vec2> pcoords;
    for (const auto& p : sk.points) pcoords[p.id] = {p.x, p.y};

    struct Seg { std::uint32_t a, b; bool used{false}; };
    std::vector<Seg> segs;
    for (const auto& e : sk.entities) {
        if (e.kind == "Circle" || e.kind == "Rect") {
            ++out.closed_loop_count;
        } else if (e.kind == "Line" && pcoords.count(e.p0) && pcoords.count(e.p1) && e.p0 != e.p1) {
            segs.push_back({e.p0, e.p1, false});
        }
    }

    if (!segs.empty()) {
        // Merge coincident vertices within 0.05 mm
        std::vector<std::uint32_t> ids;
        for (const auto& s : segs) { ids.push_back(s.a); ids.push_back(s.b); }
        std::sort(ids.begin(), ids.end());
        ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
        std::unordered_map<std::uint32_t, std::uint32_t> canon;
        for (auto id : ids) {
            std::uint32_t rep_id = id;
            for (const auto& [k, v] : canon) {
                if (pcoords[id].dist(pcoords[v]) < 0.05) { rep_id = v; break; }
            }
            canon[id] = rep_id;
        }
        std::unordered_map<std::uint32_t, std::vector<std::size_t>> adj;
        for (std::size_t i = 0; i < segs.size(); ++i) {
            segs[i].a = canon[segs[i].a];
            segs[i].b = canon[segs[i].b];
            adj[segs[i].a].push_back(i);
            adj[segs[i].b].push_back(i);
        }
        for (const auto& [v, inc] : adj) {
            if (inc.size() % 2 != 0) {
                out.has_open_profile = true;
                out.open_endpoints.push_back(pcoords[v]);
            }
        }
        if (out.has_open_profile) {
            if (out.open_endpoints.size() >= 2) {
                out.gap_mm = out.open_endpoints[0].dist(out.open_endpoints[1]);
            }
            std::ostringstream os;
            os << std::fixed << std::setprecision(2)
               << "Open profile: gap " << out.gap_mm << " mm (close loop to extrude)";
            out.gap_message = os.str();
        } else {
            // Count closed cycles
            for (std::size_t i = 0; i < segs.size(); ++i) {
                if (segs[i].used) continue;
                std::uint32_t start = segs[i].a, cur = segs[i].b;
                segs[i].used = true;
                int steps = 1;
                while (cur != start && steps < 1000) {
                    bool moved = false;
                    for (auto si : adj[cur]) {
                        if (segs[si].used) continue;
                        segs[si].used = true;
                        cur = (segs[si].a == cur) ? segs[si].b : segs[si].a;
                        ++steps;
                        moved = true;
                        break;
                    }
                    if (!moved) break;
                }
                if (cur == start && steps >= 3) ++out.closed_loop_count;
            }
        }
    }

    return out;
}

DocumentSession::DocumentSession() {
    new_empty();
}

DocumentSession::~DocumentSession() = default;

void DocumentSession::new_empty() {
    doc_ = tcad::ProjectDocument{};
    doc_.schema_version = "1.3";
    doc_.name = "Untitled";
    doc_.rollback_count = 0;
    file_path_.clear();
    dirty_ = false;
    undo_stack_.clear();
    redo_stack_.clear();
    clear_autosave();
    rebuild();
}

void DocumentSession::load_example(int idx) {
    doc_ = make_example_doc(idx);
    file_path_.clear();
    dirty_ = false;
    undo_stack_.clear();
    redo_stack_.clear();
    clear_autosave();
    rebuild();
}

bool DocumentSession::open_tcad(const std::string& path, std::string& err_out) {
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs.is_open()) {
        err_out = "Could not open file: " + path;
        return false;
    }
    std::ostringstream oss;
    oss << ifs.rdbuf();
    const std::string raw = oss.str();
    if (raw.empty()) {
        err_out = "Cannot open file: the file is empty";
        return false;
    }
    try {
        tcad::ProjectDocument loaded = tcad::deserialize_project_tcad_any(raw);
        doc_ = std::move(loaded);
        doc_.rollback_count = std::min(doc_.rollback_count, doc_.features.size());
        if (doc_.rollback_count == 0 && !doc_.features.empty()) doc_.rollback_count = doc_.features.size();
        file_path_ = path;
        dirty_ = false;
        undo_stack_.clear();
        redo_stack_.clear();
        clear_autosave();
        rebuild();
        return true;
    } catch (const std::exception& ex) {
        const std::string raw_err = ex.what();
        if (raw_err.find("empty") != std::string::npos) {
            err_out = "Cannot open file: the file is empty.";
        } else if (raw_err.find("ZIP") != std::string::npos || raw_err.find("truncated") != std::string::npos || raw_err.find("EOCD") != std::string::npos) {
            err_out = "Cannot open file: the project archive is incomplete or damaged.";
        } else {
            err_out = "Cannot open file: this file is damaged or is not a valid TactileCAD project.";
        }
        return false;
    }
}

bool DocumentSession::save_tcad(const std::string& path, std::string& err_out) {
    try {
        std::string cached_step;
        std::string mesh_json;
#ifdef TCAD_HAS_OCCT
        if (occt_.last_outcome().has_shape) {
            std::string serr;
            cached_step = occt_.export_step_string(serr);
            std::ostringstream mc;
            mc << std::fixed << std::setprecision(4)
               << "{\"vertices\":" << occt_.last_outcome().vertices.size()
               << ",\"triangles\":" << (occt_.last_outcome().indices.size() / 3)
               << ",\"volume_mm3\":" << occt_.last_outcome().volume_mm3
               << ",\"area_mm2\":" << occt_.last_outcome().area_mm2 << "}";
            mesh_json = mc.str();
        }
#endif
        const std::filesystem::path p(path);
        if (doc_.name == "Untitled" || doc_.name.empty()) {
            doc_.name = p.stem().string();
        }
        const auto bytes = tcad::export_tcad_zip_bytes(doc_, cached_step, mesh_json);
        std::ofstream ofs(path, std::ios::binary);
        if (!ofs.is_open()) {
            err_out = "Could not write file: " + path;
            return false;
        }
        ofs.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        if (!ofs.good()) {
            err_out = "Failed while writing file: " + path;
            return false;
        }
        file_path_ = path;
        dirty_ = false;
        clear_autosave();
        return true;
    } catch (const std::exception& ex) {
        err_out = std::string("Save failed: ") + ex.what();
        return false;
    }
}

bool DocumentSession::import_step(const std::string& path, std::string& err_out) {
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs.is_open()) {
        err_out = "Could not open STEP file: " + path;
        return false;
    }
    std::ostringstream oss;
    oss << ifs.rdbuf();
    const std::string step_bytes = oss.str();
#ifdef TCAD_HAS_OCCT
    double vol = 0.0;
    int solids = 0;
    if (!tcad::OcctModelSession::validate_step_bytes(step_bytes, vol, solids, err_out)) {
        return false;
    }
#endif
    push_undo();
    const std::filesystem::path p(path);
    tcad::FeatureNode fn;
    fn.id = next_feature_id();
    fn.type = tcad::FeatureType::ImportStep;
    fn.name = "Import " + p.filename().string();
    fn.step_filename = p.filename().string();
    fn.step_data = step_bytes;
    doc_.features.push_back(std::move(fn));
    doc_.rollback_count = doc_.features.size();
    if (doc_.name == "Untitled") doc_.name = p.stem().string();
    dirty_ = true;
    rebuild();
    return true;
}

bool DocumentSession::export_step(const std::string& path, std::string& err_out) const {
#ifdef TCAD_HAS_OCCT
    return occt_.export_step(path, err_out);
#else
    err_out = "STEP export requires OpenCASCADE";
    return false;
#endif
}

bool DocumentSession::export_stl(const std::string& path, std::string& err_out) const {
#ifdef TCAD_HAS_OCCT
    if (!occt_.last_outcome().has_shape) { err_out = "Nothing to export: part is empty"; return false; }
    const auto tb = occt_.current_tessellated_body();
    const auto bytes = tcad::export_stl_binary(tb, doc_.name);
    std::ofstream ofs(path, std::ios::binary);
    if (!ofs.is_open()) { err_out = "Could not write STL file"; return false; }
    ofs.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    return ofs.good();
#else
    err_out = "STL export requires OpenCASCADE";
    return false;
#endif
}

bool DocumentSession::export_3mf(const std::string& path, std::string& err_out) const {
#ifdef TCAD_HAS_OCCT
    if (!occt_.last_outcome().has_shape) { err_out = "Nothing to export: part is empty"; return false; }
    const auto tb = occt_.current_tessellated_body();
    const auto bytes = tcad::export_3mf_bytes(tb, doc_.name);
    std::ofstream ofs(path, std::ios::binary);
    if (!ofs.is_open()) { err_out = "Could not write 3MF file"; return false; }
    ofs.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    return ofs.good();
#else
    err_out = "3MF export requires OpenCASCADE";
    return false;
#endif
}

void DocumentSession::set_autosave_dir(const std::string& dir) {
    autosave_dir_ = dir;
}

std::string DocumentSession::autosave_file_path() const {
    if (autosave_dir_.empty()) return {};
    return (std::filesystem::path(autosave_dir_) / "recovery.tcad").string();
}

bool DocumentSession::has_autosave() const {
    const std::string p = autosave_file_path();
    return !p.empty() && std::filesystem::exists(p) && std::filesystem::file_size(p) > 0;
}

bool DocumentSession::write_autosave() const {
    const std::string p = autosave_file_path();
    if (p.empty() || !dirty_ || doc_.features.empty()) return false;
    try {
        std::filesystem::create_directories(std::filesystem::path(p).parent_path());
        const auto bytes = tcad::export_tcad_zip_bytes(doc_);
        const std::string tmp = p + ".tmp";
        {
            std::ofstream ofs(tmp, std::ios::binary);
            if (!ofs.is_open()) return false;
            ofs.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        }
        std::error_code ec;
        std::filesystem::rename(tmp, p, ec);
        if (ec) {
            std::filesystem::remove(p, ec);
            std::filesystem::rename(tmp, p, ec);
        }
        return !ec;
    } catch (const std::exception&) {
        return false;
    }
}

void DocumentSession::clear_autosave() const {
    const std::string p = autosave_file_path();
    if (!p.empty()) {
        std::error_code ec;
        std::filesystem::remove(p, ec);
    }
}

bool DocumentSession::recover_autosave(std::string& err_out) {
    const std::string p = autosave_file_path();
    if (p.empty() || !std::filesystem::exists(p)) {
        err_out = "No autosave recovery file found";
        return false;
    }
    if (!open_tcad(p, err_out)) return false;
    file_path_.clear(); // Recovered file still needs Save As
    dirty_ = true;
    return true;
}

std::uint32_t DocumentSession::add_sketch_extrude(
    const tcad::SketchData& sk, const std::string& op, double depth_mm, const std::string& name)
{
    push_undo();
    tcad::FeatureNode fn;
    fn.id = next_feature_id();
    fn.type = tcad::FeatureType::SketchExtrude;
    fn.name = name;
    fn.has_sketch = true;
    fn.sketch = sk;
    fn.extrude_op = op;
    fn.height_or_depth = depth_mm;
    doc_.features.push_back(std::move(fn));
    doc_.rollback_count = doc_.features.size();
    dirty_ = true;
    rebuild();
    return doc_.features.back().id;
}

bool DocumentSession::edit_feature_value(std::uint32_t fid, double new_val, std::string& err_out) {
    auto* f = doc_.find_feature(fid);
    if (!f) { err_out = "Feature not found"; return false; }
    push_undo();
    if (f->type == tcad::FeatureType::BaseExtrude || f->type == tcad::FeatureType::SketchExtrude ||
        f->type == tcad::FeatureType::FaceBoss || f->type == tcad::FeatureType::FacePocket) {
        f->height_or_depth = new_val;
    } else if (f->type == tcad::FeatureType::CornerFillet) {
        f->radius = new_val;
        for (auto& [idx, r] : f->corner_radii) r = new_val;
    } else if (f->type == tcad::FeatureType::Shell) {
        f->wall_thickness = new_val;
    } else if (f->type == tcad::FeatureType::FaceOffset) {
        f->offset_mm = new_val;
    } else if (f->type == tcad::FeatureType::ThroughHole) {
        f->radius = std::max(0.1, new_val * 0.5);
        if (f->has_sketch && !f->sketch.entities.empty() && f->sketch.entities[0].kind == "Circle") {
            sketch_update_circle(f->sketch, f->sketch.entities[0].id, f->circle_center.x, f->circle_center.y, new_val, true, true);
        }
    } else if (f->type == tcad::FeatureType::BaseRevolve || f->type == tcad::FeatureType::SketchRevolve) {
        f->revolve_angle_deg = std::clamp(new_val, 1.0, 360.0);
    } else if (f->type == tcad::FeatureType::CircularPattern) {
        f->pattern_count = static_cast<std::uint32_t>(std::max(1.0, std::round(new_val)));
    } else if (f->type == tcad::FeatureType::DatumPlane) {
        f->offset_mm = new_val;
    } else {
        err_out = "Feature does not have an editable numeric parameter";
        return false;
    }
    dirty_ = true;
    rebuild();
    return true;
}

bool DocumentSession::edit_feature_sketch(std::uint32_t fid, const tcad::SketchData& updated_sk, std::string& err_out) {
    auto* f = doc_.find_feature(fid);
    if (!f || !f->has_sketch) { err_out = "Feature does not have an editable sketch"; return false; }
    push_undo();
    f->sketch = updated_sk;
    // Sync legacy feature fields when editing example features (R11 & K8)
    if (!updated_sk.entities.empty()) {
        const auto& e0 = updated_sk.entities[0];
        auto get_pt = [&](std::uint32_t pid) -> tcad::Vec2 {
            for (const auto& p : updated_sk.points) if (p.id == pid) return {p.x, p.y};
            return {0.0, 0.0};
        };
        if (f->type == tcad::FeatureType::ThroughHole && e0.kind == "Circle") {
            f->circle_center = get_pt(e0.p0);
            f->radius = std::max(0.1, e0.radius);
        } else if (f->type == tcad::FeatureType::FaceBoss && f->is_circle_profile && e0.kind == "Circle") {
            f->circle_center = get_pt(e0.p0);
            f->radius = std::max(0.1, e0.radius);
        } else if ((f->type == tcad::FeatureType::FacePocket || f->type == tcad::FeatureType::BaseExtrude) && e0.kind == "Rect") {
            f->profile_pts = {get_pt(e0.p0), get_pt(e0.p1), get_pt(e0.p2), get_pt(e0.p3)};
        } else if (f->type == tcad::FeatureType::BaseRevolve && !updated_sk.points.empty()) {
            f->profile_pts.clear();
            for (const auto& p : updated_sk.points) f->profile_pts.push_back({p.x, p.y});
        }
    }
    dirty_ = true;
    rebuild();
    return true;
}

std::uint32_t DocumentSession::add_fillet_or_chamfer(
    const std::vector<std::string>& edge_refs, double radius_mm, bool as_chamfer)
{
    push_undo();
    tcad::FeatureNode fn;
    fn.id = next_feature_id();
    fn.type = tcad::FeatureType::CornerFillet;
    std::ostringstream nm;
    nm << (as_chamfer ? "Chamfer C" : "Fillet R") << std::fixed << std::setprecision(1) << radius_mm;
    fn.name = nm.str();
    fn.as_chamfer = as_chamfer;
    fn.radius = radius_mm;
    fn.edge_filter_mode = "selected_edge";
    fn.target_refs = edge_refs;
    doc_.features.push_back(std::move(fn));
    doc_.rollback_count = doc_.features.size();
    dirty_ = true;
    rebuild();
    return doc_.features.back().id;
}

std::uint32_t DocumentSession::add_push_pull(const std::string& face_ref, double offset_mm) {
    push_undo();
    tcad::FeatureNode fn;
    fn.id = next_feature_id();
    fn.type = tcad::FeatureType::FaceOffset;
    std::ostringstream nm;
    nm << "Push/Pull " << (offset_mm >= 0.0 ? "+" : "") << std::fixed << std::setprecision(1) << offset_mm << " mm";
    fn.name = nm.str();
    fn.target_refs = {face_ref};
    fn.offset_mm = offset_mm;
    doc_.features.push_back(std::move(fn));
    doc_.rollback_count = doc_.features.size();
    dirty_ = true;
    rebuild();
    return doc_.features.back().id;
}

std::uint32_t DocumentSession::add_shell(const std::vector<std::string>& face_refs, double wall_mm) {
    push_undo();
    tcad::FeatureNode fn;
    fn.id = next_feature_id();
    fn.type = tcad::FeatureType::Shell;
    std::ostringstream nm;
    nm << "Shell " << std::fixed << std::setprecision(1) << wall_mm << " mm";
    fn.name = nm.str();
    fn.target_refs = face_refs;
    fn.wall_thickness = wall_mm;
    doc_.features.push_back(std::move(fn));
    doc_.rollback_count = doc_.features.size();
    dirty_ = true;
    rebuild();
    return doc_.features.back().id;
}

bool DocumentSession::delete_feature(std::uint32_t fid) {
    if (!doc_.find_feature(fid)) return false;
    push_undo();
    doc_.delete_feature(fid);
    doc_.rollback_count = doc_.features.size();
    dirty_ = true;
    rebuild();
    return true;
}

bool DocumentSession::toggle_suppress(std::uint32_t fid) {
    if (!doc_.find_feature(fid)) return false;
    push_undo();
    doc_.toggle_suppress(fid);
    dirty_ = true;
    rebuild();
    return true;
}

bool DocumentSession::rename_feature(std::uint32_t fid, const std::string& new_name) {
    auto* f = doc_.find_feature(fid);
    if (!f || new_name.empty()) return false;
    push_undo();
    f->name = new_name;
    dirty_ = true;
    return true;
}

void DocumentSession::set_rollback(std::size_t count) {
    doc_.rollback_count = std::min(count, doc_.features.size());
    rebuild();
}

bool DocumentSession::undo() {
    if (undo_stack_.empty()) return false;
    redo_stack_.push_back(tcad::serialize_project_tcad(doc_));
    doc_ = tcad::deserialize_project_tcad(undo_stack_.back());
    undo_stack_.pop_back();
    dirty_ = true;
    rebuild();
    return true;
}

bool DocumentSession::redo() {
    if (redo_stack_.empty()) return false;
    undo_stack_.push_back(tcad::serialize_project_tcad(doc_));
    doc_ = tcad::deserialize_project_tcad(redo_stack_.back());
    redo_stack_.pop_back();
    dirty_ = true;
    rebuild();
    return true;
}

std::string DocumentSession::display_name() const {
    if (!file_path_.empty()) {
        return std::filesystem::path(file_path_).filename().string();
    }
    return doc_.name.empty() ? "Untitled" : doc_.name;
}

void DocumentSession::rebuild(double deflection_mm) {
#ifdef TCAD_HAS_OCCT
    occt_.evaluate(doc_, deflection_mm);
#else
    (void)deflection_mm;
#endif
}

void DocumentSession::push_undo() {
    undo_stack_.push_back(tcad::serialize_project_tcad(doc_));
    if (undo_stack_.size() > 64) undo_stack_.erase(undo_stack_.begin());
    redo_stack_.clear();
}

std::uint32_t DocumentSession::next_feature_id() const {
    std::uint32_t m = 0;
    for (const auto& f : doc_.features) m = std::max(m, f.id);
    return m + 1;
}

} // namespace tcad_studio
