#include "tactile_cad.h"
#include "tcad/interop.hpp"
#include "tcad/layout.hpp"
#include "tcad/project_io.hpp"

#include <fstream>
#include <iomanip>
#include <iostream>
#include <map>
#include <sstream>
#include <string>

using namespace tcad;

static std::string read_file(const std::string& path) {
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs) throw std::runtime_error("Failed to open input file: " + path);
    std::ostringstream oss;
    oss << ifs.rdbuf();
    return oss.str();
}

static void write_text(const std::string& path, const std::string& data) {
    std::ofstream ofs(path, std::ios::binary);
    if (!ofs) throw std::runtime_error("Failed to write file: " + path);
    ofs.write(data.data(), static_cast<std::streamsize>(data.size()));
}

static void write_bytes(const std::string& path, const std::vector<std::uint8_t>& data) {
    std::ofstream ofs(path, std::ios::binary);
    if (!ofs) throw std::runtime_error("Failed to write file: " + path);
    ofs.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
}

static std::string mesh_body_to_json(
    const TessellatedBody& mesh,
    const std::string& name,
    std::size_t active_features,
    const ManifoldReport& manifold)
{
    struct FaceAcc { double sx{0}, sy{0}, sz{0}, nx{0}, ny{0}, nz{0}; std::size_t n{0}; };
    std::map<std::uint32_t, FaceAcc> faces_acc;
    for (const auto& v : mesh.vertices) {
        if ((v.pick_id >> 28u) != 4u) continue;
        auto& a = faces_acc[v.pick_id];
        a.sx += v.position[0]; a.sy += v.position[1]; a.sz += v.position[2];
        a.nx += v.normal[0];   a.ny += v.normal[1];   a.nz += v.normal[2];
        a.n++;
    }

    std::ostringstream os;
    os << std::fixed << std::setprecision(4);
    os << "{\"name\":\"" << name << "\","
       << "\"active_features\":" << active_features << ","
       << "\"manifold_valid\":" << (manifold.valid ? "true" : "false") << ","
       << "\"vertices_topo\":" << manifold.vertices << ","
       << "\"edges_topo\":" << manifold.edges << ","
       << "\"faces_topo\":" << manifold.faces << ","
       << "\"genus\":" << manifold.genus << ","
       << "\"volume_mm3\":" << mesh.mesh_volume_mm3() << ","
       << "\"surface_area_mm2\":" << mesh.mesh_surface_area_mm2() << ","
       << "\"positions\":[";
    for (std::size_t i = 0; i < mesh.vertices.size(); ++i) {
        if (i) os << ",";
        const auto& v = mesh.vertices[i];
        os << v.position[0] << "," << v.position[1] << "," << v.position[2];
    }
    os << "],\"normals\":[";
    for (std::size_t i = 0; i < mesh.vertices.size(); ++i) {
        if (i) os << ",";
        const auto& v = mesh.vertices[i];
        os << v.normal[0] << "," << v.normal[1] << "," << v.normal[2];
    }
    os << "],\"pick_ids\":[";
    for (std::size_t i = 0; i < mesh.vertices.size(); ++i) {
        if (i) os << ",";
        os << mesh.vertices[i].pick_id;
    }
    os << "],\"indices\":[";
    for (std::size_t i = 0; i < mesh.triangle_indices.size(); ++i) {
        if (i) os << ",";
        os << mesh.triangle_indices[i];
    }
    os << "],\"edge_positions\":[";
    for (std::size_t i = 0; i < mesh.edge_line_vertices.size(); ++i) {
        if (i) os << ",";
        const auto& e = mesh.edge_line_vertices[i];
        os << e.position[0] << "," << e.position[1] << "," << e.position[2];
    }
    os << "],\"edge_pick_ids\":[";
    for (std::size_t i = 0; i < mesh.edge_line_vertices.size(); ++i) {
        if (i) os << ",";
        const std::uint32_t eid = mesh.edge_line_vertices[i].pick_id;
        os << (eid != 0u ? eid : pack_pick_id(TopoKind::Edge, static_cast<std::uint32_t>((i / 2) + 1)));
    }
    os << "],\"face_planes\":[";
    bool first_f = true;
    for (const auto& [pid, a] : faces_acc) {
        if (a.n == 0) continue;
        const Vec3 nrm = Vec3{a.nx, a.ny, a.nz}.norm();
        if (!first_f) os << ",";
        first_f = false;
        os << "{\"pick_id\":" << pid
           << ",\"centroid\":[" << (a.sx / a.n) << "," << (a.sy / a.n) << "," << (a.sz / a.n) << "]"
           << ",\"normal\":[" << nrm.x << "," << nrm.y << "," << nrm.z << "]}";
    }
    os << "]}\n";
    return os.str();
}

static std::string mesh_to_json(const ProjectBuildResult& built, const ProjectDocument& doc) {
    return mesh_body_to_json(built.mesh, doc.name, built.active_feature_count, built.manifold);
}

static ProjectDocument make_demo_housing() {
    ProjectDocument doc;
    doc.name = "SensorHousing_MVP";

    FeatureNode base;
    base.id = 1; base.type = FeatureType::BaseExtrude; base.name = "Base Plate 80x50x18";
    base.profile_pts = {{0, 0}, {80, 0}, {80, 50}, {0, 50}};
    base.height_or_depth = 18.0;
    doc.features.push_back(base);

    FeatureNode fil;
    fil.id = 2; fil.type = FeatureType::CornerFillet; fil.name = "Corner Fillets R6";
    fil.corner_radii = {{0, 6.0}, {1, 6.0}, {2, 6.0}, {3, 6.0}};
    doc.features.push_back(fil);

    FeatureNode h1;
    h1.id = 3; h1.type = FeatureType::ThroughHole; h1.name = "Mount Bore Left R4";
    h1.circle_center = {12.0, 25.0}; h1.radius = 4.0;
    doc.features.push_back(h1);

    FeatureNode h2;
    h2.id = 4; h2.type = FeatureType::ThroughHole; h2.name = "Mount Bore Right R4";
    h2.circle_center = {68.0, 25.0}; h2.radius = 4.0;
    doc.features.push_back(h2);

    FeatureNode pocket;
    pocket.id = 5; pocket.type = FeatureType::FacePocket; pocket.name = "PCB Cavity Pocket";
    pocket.host_face_tag = "CapTop";
    pocket.profile_pts = {{24, 12}, {56, 12}, {56, 38}, {24, 38}};
    pocket.corner_radius = 3.0;
    pocket.height_or_depth = 8.0;
    doc.features.push_back(pocket);

    FeatureNode pin;
    pin.id = 6; pin.type = FeatureType::FaceBoss; pin.name = "PCB Standoff Pin";
    pin.host_face_tag = "PocketFloor:5";
    pin.is_circle_profile = true;
    pin.circle_center = {40.0, 25.0}; pin.radius = 3.5;
    pin.height_or_depth = 5.0;
    doc.features.push_back(pin);
    doc.pmi = make_default_pmi_sensor_housing();

    return doc;
}

static ProjectDocument make_demo_flange() {
    ProjectDocument doc;
    doc.name = "TurnedFlange_MVP";

    FeatureNode rev;
    rev.id = 1; rev.type = FeatureType::BaseRevolve; rev.name = "Stepped Flange Revolve";
    rev.profile_pts = {
        {10.0, 0.0}, {32.0, 0.0}, {32.0, 6.0},
        {22.0, 6.0}, {18.0, 22.0}, {10.0, 22.0}
    };
    doc.features.push_back(rev);
    doc.pmi = make_default_pmi_turned_flange();
    return doc;
}

static ProjectDocument make_demo_enclosure() {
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
    doc.pmi = make_default_pmi_shelled_enclosure();

    return doc;
}

static void print_rect_json(std::ostream& os, const tcad_rect_t& r) {
    os << "{\"x\":" << r.x << ",\"y\":" << r.y << ",\"w\":" << r.w << ",\"h\":" << r.h << "}";
}

int main(int argc, char** argv) {
    try {
        if (argc < 2) {
            std::cerr << "Usage:\n"
                      << "  tcad-cli demo <out_dir>\n"
                      << "  tcad-cli build <in.tcad> [--step out.step] [--3mf out.3mf] [--stl out.stl] [--mesh-json out.json] [--tol 0.02]\n"
                      << "  tcad-cli import-step <in.step> [--3mf out.3mf] [--stl out.stl]\n"
                      << "  tcad-cli layout-solve --w 390 --h 844 [--dpi 160] [--state 0] [--detent 0] [--modality 0] [--hand 0] [--font 1.0]\n";
            return 1;
        }
        const std::string cmd = argv[1];

        if (cmd == "demo") {
            const std::string dir = (argc >= 3) ? argv[2] : ".";
            write_text(dir + "/sensor_housing.tcad", serialize_project_tcad(make_demo_housing()));
            write_text(dir + "/turned_flange.tcad", serialize_project_tcad(make_demo_flange()));
            write_text(dir + "/shelled_enclosure.tcad", serialize_project_tcad(make_demo_enclosure()));
            std::cout << "Generated demo .tcad files in " << dir << "\n";
            return 0;
        }

        if (cmd == "build") {
            if (argc < 3) throw std::runtime_error("Missing input .tcad path");
            const std::string in_path = argv[2];
            std::string step_out, tmf_out, stl_out, dxf_out, svg_out, mesh_json_out, tcad_zip_out;
            double tol = 0.02;
            for (int i = 3; i < argc; ++i) {
                const std::string arg = argv[i];
                if (arg == "--step" && i + 1 < argc) step_out = argv[++i];
                else if (arg == "--3mf" && i + 1 < argc) tmf_out = argv[++i];
                else if (arg == "--stl" && i + 1 < argc) stl_out = argv[++i];
                else if (arg == "--dxf" && i + 1 < argc) dxf_out = argv[++i];
                else if (arg == "--svg" && i + 1 < argc) svg_out = argv[++i];
                else if (arg == "--mesh-json" && i + 1 < argc) mesh_json_out = argv[++i];
                else if (arg == "--tcad-zip" && i + 1 < argc) tcad_zip_out = argv[++i];
                else if (arg == "--tol" && i + 1 < argc) tol = std::stod(argv[++i]);
            }
            const auto doc = deserialize_project_tcad_any(read_file(in_path));
            const auto built = build_project(doc, tol);
            std::cout << std::fixed << std::setprecision(3)
                      << "Built '" << doc.name << "' (" << built.active_feature_count << " active features)\n"
                      << "  DCEL Manifold : " << (built.manifold.valid ? "VALID" : built.manifold.message)
                      << " (V=" << built.manifold.vertices << ", E=" << built.manifold.edges
                      << ", F=" << built.manifold.faces << ", g=" << built.manifold.genus
                      << ", r=" << built.manifold.inner_loops << ")\n"
                      << "  Mesh Volume   : " << built.mesh_volume_mm3 << " mm^3\n"
                      << "  Surface Area  : " << built.mesh_surface_area_mm2 << " mm^2\n"
                      << "  Triangles     : " << (built.mesh.triangle_indices.size() / 3) << "\n";
            if (!built.manifold.valid) return 2;

            const PmiModel* pmi_ptr = doc.pmi.empty() ? nullptr : &doc.pmi;
            if (!step_out.empty()) {
                const auto step = export_project_step_ap242(built, doc.name, pmi_ptr);
                const auto v = validate_step_ap242(step);
                if (!v.valid) throw std::runtime_error("STEP validation failed: " + v.message);
                write_text(step_out, step);
                std::cout << "  Wrote STEP    : " << step_out << " (" << v.entity_count << " entities)\n";
            }
            if (!tmf_out.empty()) {
                const auto bytes = export_3mf_bytes(built.mesh, doc.name);
                write_bytes(tmf_out, bytes);
                std::cout << "  Wrote 3MF     : " << tmf_out << " (" << bytes.size() << " bytes)\n";
            }
            if (!stl_out.empty()) {
                const auto bytes = export_stl_binary(built.mesh, "TactileCAD MVP " + doc.name);
                write_bytes(stl_out, bytes);
                std::cout << "  Wrote STL     : " << stl_out << " (" << bytes.size() << " bytes)\n";
            }
            if (!dxf_out.empty()) {
                const auto dxf = export_dxf_2d(built.mesh, doc.name, pmi_ptr);
                write_text(dxf_out, dxf);
                std::cout << "  Wrote DXF     : " << dxf_out << " (" << dxf.size() << " bytes)\n";
            }
            if (!svg_out.empty()) {
                const auto svg = export_svg_2d(built.mesh, doc.name, pmi_ptr);
                write_text(svg_out, svg);
                std::cout << "  Wrote SVG     : " << svg_out << " (" << svg.size() << " bytes)\n";
            }
            if (!mesh_json_out.empty()) {
                write_text(mesh_json_out, mesh_to_json(built, doc));
                std::cout << "  Wrote MeshJSON: " << mesh_json_out << "\n";
            }
            if (!tcad_zip_out.empty()) {
                const auto step = export_project_step_ap242(built, doc.name, pmi_ptr);
                const auto mjson = mesh_to_json(built, doc);
                const auto zbytes = export_tcad_zip_bytes(doc, step, mjson);
                write_bytes(tcad_zip_out, zbytes);
                std::cout << "  Wrote TCAD-ZIP: " << tcad_zip_out << " (" << zbytes.size() << " bytes)\n";
            }
            return 0;
        }

        if (cmd == "solve-sketch-graph") {
            if (argc < 3) throw std::runtime_error("Missing sketch graph JSON path");
            const std::string raw = read_file(argv[2]);
            const size_t need = tcad_solve_sketch_graph_json(raw.c_str(), nullptr, 0);
            if (need == 0) throw std::runtime_error("DogLeg sketch graph solve failed");
            std::string out(need + 1, '\0');
            tcad_solve_sketch_graph_json(raw.c_str(), out.data(), out.size());
            std::cout << out.c_str() << "\n";
            return 0;
        }

        if (cmd == "import-step") {
            if (argc < 3) throw std::runtime_error("Missing input .step path");
            const std::string in_path = argv[2];
            std::string tmf_out, stl_out, mesh_json_out;
            for (int i = 3; i < argc; ++i) {
                const std::string arg = argv[i];
                if (arg == "--3mf" && i + 1 < argc) tmf_out = argv[++i];
                else if (arg == "--stl" && i + 1 < argc) stl_out = argv[++i];
                else if (arg == "--mesh-json" && i + 1 < argc) mesh_json_out = argv[++i];
            }
            const Solid s = import_step_ap242(read_file(in_path));
            const auto rep = s.verify_manifold();
            const auto mesh = tessellate_solid(s, 0.02);
            std::cout << std::fixed << std::setprecision(3)
                      << "Imported STEP '" << in_path << "'\n"
                      << "  DCEL Manifold : " << (rep.valid ? "VALID" : rep.message)
                      << " (V=" << rep.vertices << ", E=" << rep.edges << ", F=" << rep.faces
                      << ", g=" << rep.genus << ", r=" << rep.inner_loops << ")\n"
                      << "  Mesh Volume   : " << mesh.mesh_volume_mm3() << " mm^3\n";
            if (!rep.valid) return 2;
            if (!tmf_out.empty()) write_bytes(tmf_out, export_3mf_bytes(mesh, "ImportedSTEP"));
            if (!stl_out.empty()) write_bytes(stl_out, export_stl_binary(mesh, "ImportedSTEP"));
            if (!mesh_json_out.empty()) write_text(mesh_json_out, mesh_body_to_json(mesh, "ImportedSTEP", 1, rep));
            return 0;
        }

        if (cmd == "solve-sketch") {
            uint8_t is_circle = 0;
            double cx = 40.0, cy = 25.0, w_or_r = 20.0, h = 14.0;
            int32_t lock_origin = 1, lock_dims = 1, redundant = 0;
            for (int i = 2; i < argc; ++i) {
                const std::string a = argv[i];
                if (a == "--kind" && i + 1 < argc) is_circle = (std::string(argv[++i]) == "circle") ? 1u : 0u;
                else if (a == "--cx" && i + 1 < argc) cx = std::stod(argv[++i]);
                else if (a == "--cy" && i + 1 < argc) cy = std::stod(argv[++i]);
                else if (a == "--w" && i + 1 < argc) w_or_r = std::stod(argv[++i]);
                else if (a == "--r" && i + 1 < argc) w_or_r = std::stod(argv[++i]);
                else if (a == "--h" && i + 1 < argc) h = std::stod(argv[++i]);
                else if (a == "--free-origin") lock_origin = 0;
                else if (a == "--free-dims") lock_dims = 0;
                else if (a == "--redundant") redundant = 1;
            }
            tcad_sketch_solve_report_t rep{};
            if (tcad_solve_sketch_primitive(is_circle, cx, cy, w_or_r, h, lock_origin, lock_dims, redundant, &rep) != 0)
                throw std::runtime_error("DogLeg sketch solve failed");
            static const char* kStatusNames[] = {"FullyConstrained", "UnderConstrained", "OverConstrained", "Unsolvable"};
            static const char* kStatusColors[] = {"#0c7a6b", "#2563eb", "#dc2626", "#dc2626"};
            const int si = rep.status <= 3 ? static_cast<int>(rep.status) : 3;
            std::cout << std::fixed << std::setprecision(6)
                      << "{\"status\":\"" << kStatusNames[si] << "\","
                      << "\"status_code\":" << si << ","
                      << "\"color\":\"" << kStatusColors[si] << "\","
                      << "\"dof\":" << rep.dof << ","
                      << "\"rank\":" << rep.rank << ","
                      << "\"iterations\":" << rep.iterations << ","
                      << "\"redundant_count\":" << rep.redundant_count << ","
                      << "\"max_residual\":" << rep.max_residual << ","
                      << "\"cx\":" << rep.solved_cx << ","
                      << "\"cy\":" << rep.solved_cy << ","
                      << "\"w_or_r\":" << rep.solved_w_or_r << ","
                      << "\"h\":" << rep.solved_h << "}\n";
            return 0;
        }

        if (cmd == "layout-solve") {
            tcad_viewport_env_t env{};
            env.width_px = 390.0; env.height_px = 844.0;
            env.dpi_x = 160.0; env.dpi_y = 160.0;
            env.font_scale = 1.0;
            tcad_hud_query_t q{};
            q.state = 0; q.selection_count = 0; q.primary_topo_kind = 0; q.inspector_detent = 0;
            for (int i = 2; i < argc; ++i) {
                const std::string a = argv[i];
                if (a == "--w" && i + 1 < argc) env.width_px = std::stod(argv[++i]);
                else if (a == "--h" && i + 1 < argc) env.height_px = std::stod(argv[++i]);
                else if (a == "--dpi" && i + 1 < argc) { env.dpi_x = env.dpi_y = std::stod(argv[++i]); }
                else if (a == "--inset-top" && i + 1 < argc) env.inset_top = std::stod(argv[++i]);
                else if (a == "--inset-bottom" && i + 1 < argc) env.inset_bottom = std::stod(argv[++i]);
                else if (a == "--inset-left" && i + 1 < argc) env.inset_left = std::stod(argv[++i]);
                else if (a == "--inset-right" && i + 1 < argc) env.inset_right = std::stod(argv[++i]);
                else if (a == "--modality" && i + 1 < argc) env.modality = static_cast<uint8_t>(std::stoi(argv[++i]));
                else if (a == "--hand" && i + 1 < argc) env.handedness = static_cast<uint8_t>(std::stoi(argv[++i]));
                else if (a == "--font" && i + 1 < argc) env.font_scale = std::stod(argv[++i]);
                else if (a == "--state" && i + 1 < argc) q.state = static_cast<uint8_t>(std::stoi(argv[++i]));
                else if (a == "--detent" && i + 1 < argc) q.inspector_detent = static_cast<uint8_t>(std::stoi(argv[++i]));
                else if (a == "--sel-count" && i + 1 < argc) q.selection_count = static_cast<uint8_t>(std::stoi(argv[++i]));
                else if (a == "--topo" && i + 1 < argc) q.primary_topo_kind = static_cast<uint8_t>(std::stoi(argv[++i]));
                else if (a == "--hinge" && i + 4 < argc) {
                    env.has_fold_hinge = 1;
                    env.fold_hinge_px = {std::stod(argv[i+1]), std::stod(argv[i+2]), std::stod(argv[i+3]), std::stod(argv[i+4])};
                    i += 4;
                }
                else if (a == "--anchor" && i + 2 < argc) {
                    q.has_anchor = 1;
                    q.selection_anchor_px = {std::stod(argv[i+1]), std::stod(argv[i+2])};
                    i += 2;
                }
                else if (a == "--touch" && i + 2 < argc) {
                    q.has_touch = 1;
                    q.touch_point_px = {std::stod(argv[i+1]), std::stod(argv[i+2])};
                    i += 2;
                }
            }
            tcad_hud_layout_t out{};
            if (tcad_solve_hud_layout(&env, &q, &out) != 0) throw std::runtime_error("tcad_solve_hud_layout failed");
            std::cout << std::fixed << std::setprecision(3) << "{";
            std::cout << "\"invariants_valid\":" << (out.invariants_valid ? "true" : "false") << ",";
            std::cout << "\"unobstructed_canvas_ratio\":" << out.unobstructed_canvas_ratio << ",";
            std::cout << "\"loupe_clearance_mm\":" << out.loupe_clearance_mm << ",";
            std::cout << "\"worst_target_mm\":" << out.worst_target_mm << ",";
            std::cout << "\"short_landscape_rails\":" << (out.short_landscape_rails ? "true" : "false") << ",";
            std::cout << "\"numpad_grid_mode\":" << static_cast<int>(out.numpad_grid_mode) << ",";
            std::cout << "\"safe_rect\":"; print_rect_json(std::cout, out.safe_rect); std::cout << ",";
            std::cout << "\"top_bar\":"; print_rect_json(std::cout, out.top_bar); std::cout << ",\"top_bar_visible\":" << (out.top_bar_visible ? "true" : "false") << ",";
            std::cout << "\"context_bar\":"; print_rect_json(std::cout, out.context_bar); std::cout << ",\"context_bar_visible\":" << (out.context_bar_visible ? "true" : "false") << ",";
            std::cout << "\"inspector\":"; print_rect_json(std::cout, out.inspector); std::cout << ",\"inspector_visible\":" << (out.inspector_visible ? "true" : "false") << ",";
            std::cout << "\"dimension_pill\":"; print_rect_json(std::cout, out.dimension_pill); std::cout << ",\"dimension_pill_visible\":" << (out.dimension_pill_visible ? "true" : "false") << ",";
            std::cout << "\"numpad\":"; print_rect_json(std::cout, out.numpad); std::cout << ",\"numpad_visible\":" << (out.numpad_visible ? "true" : "false") << ",";
            std::cout << "\"loupe\":"; print_rect_json(std::cout, out.loupe); std::cout << ",\"loupe_visible\":" << (out.loupe_visible ? "true" : "false");
            std::cout << "}\n";
            return out.invariants_valid ? 0 : 2;
        }

        if (cmd == "pmi-audit") {
            if (argc < 3) throw std::runtime_error("Missing input .tcad path");
            const std::string raw = read_file(argv[2]);
            const size_t need = tcad_analyze_pmi_json(raw.c_str(), 0.04, nullptr, 0);
            if (need == 0) throw std::runtime_error("tcad_analyze_pmi_json failed");
            std::string out(need + 1, '\0');
            tcad_analyze_pmi_json(raw.c_str(), 0.04, out.data(), out.size());
            std::cout << out.c_str() << "\n";
            return 0;
        }

        if (cmd == "iso286") {
            if (argc < 4) throw std::runtime_error("Usage: tcad-cli iso286 <nominal_mm> <fit_spec>");
            const double nom = std::stod(argv[2]);
            const size_t need = tcad_compute_iso286_json(nom, argv[3], nullptr, 0);
            if (need == 0) throw std::runtime_error("tcad_compute_iso286_json failed");
            std::string out(need + 1, '\0');
            tcad_compute_iso286_json(nom, argv[3], out.data(), out.size());
            std::cout << out.c_str() << "\n";
            return 0;
        }

        throw std::runtime_error("Unknown command: " + cmd);
    } catch (const std::exception& ex) {
        std::cerr << "ERROR: " << ex.what() << "\n";
        return 1;
    }
}
