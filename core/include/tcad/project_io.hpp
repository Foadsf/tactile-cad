#pragma once

#include "tcad/brep.hpp"
#include "tcad/features.hpp"
#include "tcad/interop.hpp"
#include "tcad/pmi.hpp"

#include <cctype>
#include <cmath>
#include <cstdint>
#include <iomanip>
#include <map>
#include <sstream>
#include <stdexcept>
#include <string>
#include <variant>
#include <vector>

namespace tcad {

// ---------------------------------------------------------------------------
// Zero-Dependency RFC-8259 JSON AST + Parser (for .tcad project persistence)
// ---------------------------------------------------------------------------
struct JsonVal;
using JsonArray = std::vector<JsonVal>;
using JsonObject = std::map<std::string, JsonVal>;

struct JsonVal {
    std::variant<std::nullptr_t, bool, double, std::string, JsonArray, JsonObject> v{nullptr};

    bool is_obj() const { return std::holds_alternative<JsonObject>(v); }
    bool is_arr() const { return std::holds_alternative<JsonArray>(v); }
    const JsonObject& as_obj() const { return std::get<JsonObject>(v); }
    const JsonArray& as_arr() const { return std::get<JsonArray>(v); }
    const std::string& as_str() const { return std::get<std::string>(v); }
    double as_num() const { return std::get<double>(v); }
    bool as_bool() const { return std::get<bool>(v); }

    const JsonVal& at(const std::string& k) const { return as_obj().at(k); }
    bool has(const std::string& k) const { return is_obj() && as_obj().find(k) != as_obj().end(); }
};

class JsonParser {
    const std::string& s_;
    std::size_t i_{0};

    void ws() { while (i_ < s_.size() && std::isspace(static_cast<unsigned char>(s_[i_]))) ++i_; }
    char peek() { ws(); return i_ < s_.size() ? s_[i_] : '\0'; }
    void expect(char ch) {
        if (peek() != ch) throw std::runtime_error(std::string("JSON expected '") + ch + "'");
        ++i_;
    }

    std::string parse_str() {
        expect('"');
        std::string out;
        while (i_ < s_.size()) {
            char c = s_[i_++];
            if (c == '"') return out;
            if (c == '\\' && i_ < s_.size()) {
                char e = s_[i_++];
                if (e == 'n') out.push_back('\n');
                else if (e == 't') out.push_back('\t');
                else if (e == 'r') out.push_back('\r');
                else out.push_back(e);
            } else {
                out.push_back(c);
            }
        }
        throw std::runtime_error("Unterminated JSON string");
    }

    double parse_num() {
        ws();
        char* endp = nullptr;
        const double val = std::strtod(s_.c_str() + i_, &endp);
        if (!endp || endp == s_.c_str() + i_) throw std::runtime_error("Invalid JSON number");
        i_ = static_cast<std::size_t>(endp - s_.c_str());
        return val;
    }

public:
    explicit JsonParser(const std::string& s) : s_(s) {}

    JsonVal parse() {
        const char c = peek();
        if (c == '{') {
            ++i_;
            JsonObject obj;
            if (peek() != '}') {
                for (;;) {
                    std::string key = parse_str();
                    expect(':');
                    obj[std::move(key)] = parse();
                    if (peek() == ',') { ++i_; continue; }
                    break;
                }
            }
            expect('}');
            return JsonVal{std::move(obj)};
        }
        if (c == '[') {
            ++i_;
            JsonArray arr;
            if (peek() != ']') {
                for (;;) {
                    arr.push_back(parse());
                    if (peek() == ',') { ++i_; continue; }
                    break;
                }
            }
            expect(']');
            return JsonVal{std::move(arr)};
        }
        if (c == '"') return JsonVal{parse_str()};
        if (c == 't') {
            if (i_ + 4 <= s_.size() && s_.compare(i_, 4, "true") == 0) { i_ += 4; return JsonVal{true}; }
            throw std::runtime_error("Invalid JSON literal");
        }
        if (c == 'f') {
            if (i_ + 5 <= s_.size() && s_.compare(i_, 5, "false") == 0) { i_ += 5; return JsonVal{false}; }
            throw std::runtime_error("Invalid JSON literal");
        }
        if (c == 'n') {
            if (i_ + 4 <= s_.size() && s_.compare(i_, 4, "null") == 0) { i_ += 4; return JsonVal{nullptr}; }
            throw std::runtime_error("Invalid JSON literal");
        }
        return JsonVal{parse_num()};
    }

    void expect_eof() {
        ws();
        if (i_ != s_.size()) throw std::runtime_error("Unexpected trailing characters in JSON");
    }
};

inline std::string json_escape_str(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (unsigned char c : s) {
        if (c == '"') out += "\\\"";
        else if (c == '\\') out += "\\\\";
        else if (c == '\n') out += "\\n";
        else if (c == '\r') out += "\\r";
        else if (c == '\t') out += "\\t";
        else if (c < 0x20) continue;
        else out.push_back(static_cast<char>(c));
    }
    return out;
}

// ---------------------------------------------------------------------------
// Parametric 2D Sketch Data (serializable inside FeatureNode)
// ---------------------------------------------------------------------------
struct SketchPointData {
    std::uint32_t id{1};
    double x{0.0};
    double y{0.0};
    bool fixed{false};
};

struct SketchEntityData {
    std::uint32_t id{1};
    std::string kind{"Line"}; // "Line" | "Circle" | "Rect" | "Arc" | "Slot"
    std::uint32_t p0{0}, p1{0}, p2{0}, p3{0};
    double radius{5.0};
    bool construction{false};
    bool has_dim_size{false};
    double dim_size{0.0};
    bool has_dim_height{false};
    double dim_height{0.0};
    bool has_dim_pos{false};
    double dim_x{0.0};
    double dim_y{0.0};
};

struct SketchConstraintData {
    std::uint32_t id{0};
    std::string kind{"Coincident"};
    std::uint32_t a{0}, b{0}, c{0}, d{0};
    std::uint32_t ent0{0}, ent1{0}, ent2{0};
    double value{0.0};
};

struct SketchData {
    std::string plane_mode{"XY"}; // "XY" | "XZ" | "YZ" | "Face" | "DatumPlane"
    std::string host_face_ref;
    std::vector<SketchPointData> points;
    std::vector<SketchEntityData> entities;
    std::vector<SketchConstraintData> constraints;
};

// ---------------------------------------------------------------------------
// Editable Parametric Project Document (.tcad v1.4)
// ---------------------------------------------------------------------------
enum class FeatureType {
    BaseExtrude,
    BaseRevolve,
    CornerFillet,
    ThroughHole,
    FaceBoss,
    FacePocket,
    Shell,
    PlaneClip3D,
    PrimitiveBoolean,
    Loft,
    Sweep,
    LinearPattern,
    CircularPattern,
    Mirror,
    SketchExtrude,
    FaceOffset,
    ImportStep,
    SketchRevolve,
    DatumPlane,
};

struct FeatureNode {
    std::uint32_t id{1};
    FeatureType type{FeatureType::BaseExtrude};
    std::string name{"Feature"};
    bool suppressed{false};

    // Workplane (for BaseExtrude / BaseRevolve / CustomPlane)
    Vec3 wp_origin{0.0, 0.0, 0.0};
    Vec3 wp_normal{0.0, 0.0, 1.0};

    // Parametric 2D sketch (for SketchExtrude / BaseExtrude)
    bool has_sketch{false};
    SketchData sketch;
    std::string extrude_op{"Boss"}; // "Boss" | "CutBlind" | "CutThrough"
    bool flip_direction{false};

    // Persistent topological entity references (Fillet, Chamfer, Shell, FaceOffset)
    std::vector<std::string> target_refs;
    double offset_mm{0.0};

    // Embedded STEP import feature payload
    std::string step_filename;
    std::string step_data;

    // Profile polygon (2D xy for extrude/boss/pocket, or (r,z) for revolve)
    std::vector<Vec2> profile_pts;
    std::vector<Vec2> profile_pts_top; // Optional upper section for Loft
    bool is_circle_profile{false};
    Vec2 circle_center{0.0, 0.0};
    double radius{5.0};

    // Scalar parameters
    double height_or_depth{10.0};
    double wall_thickness{2.5};
    double corner_radius{0.0};
    bool as_chamfer{false};
    std::vector<std::pair<std::size_t, double>> corner_radii;

    // Selective 3D edge fillet/chamfer ("all_vertical" | "top_rim" | "selected_edge")
    std::string edge_filter_mode{"all_vertical"};
    std::vector<Vec3> selected_edge_midpoints;

    // Loft / Sweep / Pattern / Mirror / Revolve parameters
    double top_scale{0.65};
    std::vector<Vec3> sweep_path_pts;
    std::uint32_t pattern_count{3};
    std::uint32_t pattern_count_y{1};
    double pattern_spacing_mm{24.0};
    double pattern_spacing_y_mm{20.0};
    Vec3 pattern_axis{1.0, 0.0, 0.0};
    Vec3 pattern_axis_y{0.0, 1.0, 0.0};
    Vec3 pattern_origin{0.0, 0.0, 0.0};
    std::uint32_t pattern_target_id{0};
    std::vector<std::uint32_t> pattern_target_ids;
    std::string pattern_dir_ref;
    std::string pattern_dir2_ref;
    bool pattern_flip_x{false};
    bool pattern_flip_y{false};
    std::string pattern_axis_ref;
    bool pattern_axis_flip{false};
    double revolve_angle_deg{360.0};
    std::string revolve_axis{"Y"}; // "X" | "Y" | "Z" | "Line:<ent_id>"
    std::string mirror_plane_mode{"YZ"}; // "MidX" | "MidY" | "MidZ" | "XY" | "XZ" | "YZ" | "Face" | "DatumPlane"
    bool mirror_body{false};

    // Target host face selector (for FaceBoss / FacePocket: "CapTop", "CapBottom", "SidePlane:0", "PocketFloor:N", "BossCap:N", "CustomPlane")
    std::string host_face_tag{"CapTop"};

    // Primitive boolean parameters ("Box" | "Cylinder" | "Cone", "Fuse" | "Cut" | "Intersect")
    std::string prim_kind{"Cylinder"};
    std::string bool_op{"Fuse"};

    // 3D half-space plane clip parameters
    Vec3 clip_origin{0.0, 0.0, 0.0};
    Vec3 clip_normal{1.0, 0.0, 1.0};
};

struct BodyInstance {
    std::uint32_t id{1};
    std::string name{"Body"};
    std::string prim_kind{"Box"}; // "Box" | "Cylinder" | "Cone"
    Vec3 position{0.0, 0.0, 0.0};
    Vec3 size_or_r_h{20.0, 20.0, 10.0}; // Box: (w,d,h), Cylinder/Cone: (r_bot, r_top, h)
    bool grounded{false};
};

struct AssemblyMate {
    std::uint32_t id{1};
    std::string kind{"Coincident"}; // "Coincident" | "Concentric" | "Distance" | "Revolute" | "Slider"
    std::uint32_t body_a{0};        // 0 = primary part body, >=1 = BodyInstance id
    std::uint32_t body_b{1};
    Vec3 anchor_a{0.0, 0.0, 0.0};
    Vec3 anchor_b{0.0, 0.0, 0.0};
    Vec3 axis{0.0, 0.0, 1.0};
    double offset_mm{0.0};
};

struct ProjectDocument {
    std::string schema_version{"1.2"};
    std::string name{"TactileCAD_Part"};
    std::string units{"mm"};
    std::vector<FeatureNode> features;
    std::vector<BodyInstance> bodies;
    std::vector<AssemblyMate> mates;
    PmiModel pmi;
    /// Rollback cursor: evaluates features[0..rollback_count). If >= features.size(), evaluates all.
    std::size_t rollback_count{999999};

    FeatureNode* find_feature(std::uint32_t id) {
        for (auto& f : features) if (f.id == id) return &f;
        return nullptr;
    }

    const FeatureNode* find_feature(std::uint32_t id) const {
        for (const auto& f : features) if (f.id == id) return &f;
        return nullptr;
    }

    bool toggle_suppress(std::uint32_t id) {
        if (auto* f = find_feature(id)) { f->suppressed = !f->suppressed; return true; }
        return false;
    }

    bool delete_feature(std::uint32_t id) {
        for (std::size_t i = 0; i < features.size(); ++i) {
            if (features[i].id == id) {
                features.erase(features.begin() + static_cast<std::ptrdiff_t>(i));
                return true;
            }
        }
        return false;
    }
};

struct ProjectBuildResult {
    Solid solid;
    std::vector<std::pair<std::string, Solid>> extra_solids;
    TessellatedBody mesh;
    ManifoldReport manifold;
    double mesh_volume_mm3{0.0};
    double mesh_surface_area_mm2{0.0};
    std::size_t active_feature_count{0};
};

inline std::size_t resolve_host_face_index(const Solid& solid, const std::string& tag) {
    if (tag == "CapTop") {
        for (std::size_t i = 0; i < solid.faces.size(); ++i)
            if (solid.faces[i].key.origin == OriginKind::CapTop) return i;
    }
    if (tag == "CapBottom") {
        for (std::size_t i = 0; i < solid.faces.size(); ++i)
            if (solid.faces[i].key.origin == OriginKind::CapBottom) return i;
    }
    const auto colon = tag.find(':');
    if (colon != std::string::npos) {
        const std::string kind_s = tag.substr(0, colon);
        const auto idx = static_cast<std::uint32_t>(std::stoul(tag.substr(colon + 1)));
        OriginKind want = OriginKind::SidePlane;
        bool match_feature_id = false;
        if (kind_s == "SidePlane") want = OriginKind::SidePlane;
        else if (kind_s == "BossCap") { want = OriginKind::BossCap; match_feature_id = true; }
        else if (kind_s == "PocketFloor") { want = OriginKind::PocketFloor; match_feature_id = true; }
        for (std::size_t i = 0; i < solid.faces.size(); ++i) {
            if (solid.faces[i].key.origin == want) {
                if (match_feature_id && solid.faces[i].key.feature_id == idx) return i;
                if (!match_feature_id && solid.faces[i].key.index == idx) return i;
            }
        }
    }
    throw std::runtime_error("Host face tag not found: " + tag);
}

namespace detail {

inline void append_tri_and_normal(TessellatedBody& mesh, const Vec3& a, const Vec3& b, const Vec3& c, std::uint32_t pick_id) {
    const Vec3 n = (b - a).cross(c - a).norm();
    const std::uint32_t base = static_cast<std::uint32_t>(mesh.vertices.size());
    mesh.vertices.push_back({{static_cast<float>(a.x), static_cast<float>(a.y), static_cast<float>(a.z)},
                             {static_cast<float>(n.x), static_cast<float>(n.y), static_cast<float>(n.z)}, pick_id});
    mesh.vertices.push_back({{static_cast<float>(b.x), static_cast<float>(b.y), static_cast<float>(b.z)},
                             {static_cast<float>(n.x), static_cast<float>(n.y), static_cast<float>(n.z)}, pick_id});
    mesh.vertices.push_back({{static_cast<float>(c.x), static_cast<float>(c.y), static_cast<float>(c.z)},
                             {static_cast<float>(n.x), static_cast<float>(n.y), static_cast<float>(n.z)}, pick_id});
    mesh.triangle_indices.push_back(base);
    mesh.triangle_indices.push_back(base + 1);
    mesh.triangle_indices.push_back(base + 2);
}

inline void append_edge_seg(TessellatedBody& mesh, const Vec3& a, const Vec3& b, std::uint32_t edge_pick_id) {
    mesh.edge_line_vertices.push_back({{static_cast<float>(a.x), static_cast<float>(a.y), static_cast<float>(a.z)}, edge_pick_id});
    mesh.edge_line_vertices.push_back({{static_cast<float>(b.x), static_cast<float>(b.y), static_cast<float>(b.z)}, edge_pick_id});
}

inline void append_box_mesh(TessellatedBody& mesh, const Vec3& pos, const Vec3& sz, std::uint32_t face_pick_id, std::uint32_t edge_pick_id) {
    const double x0 = pos.x, y0 = pos.y, z0 = pos.z;
    const double x1 = pos.x + std::max(0.5, sz.x), y1 = pos.y + std::max(0.5, sz.y), z1 = pos.z + std::max(0.5, sz.z);
    const Vec3 p[8] = {
        {x0, y0, z0}, {x1, y0, z0}, {x1, y1, z0}, {x0, y1, z0},
        {x0, y0, z1}, {x1, y0, z1}, {x1, y1, z1}, {x0, y1, z1}
    };
    const int quads[6][4] = {
        {0, 3, 2, 1}, {4, 5, 6, 7},
        {0, 1, 5, 4}, {1, 2, 6, 5},
        {2, 3, 7, 6}, {3, 0, 4, 7}
    };
    for (const auto& q : quads) {
        append_tri_and_normal(mesh, p[q[0]], p[q[1]], p[q[2]], face_pick_id);
        append_tri_and_normal(mesh, p[q[0]], p[q[2]], p[q[3]], face_pick_id);
    }
    const int edges[12][2] = {
        {0,1},{1,2},{2,3},{3,0},{4,5},{5,6},{6,7},{7,4},{0,4},{1,5},{2,6},{3,7}
    };
    for (const auto& e : edges) append_edge_seg(mesh, p[e[0]], p[e[1]], edge_pick_id);
}

inline void append_frustum_mesh(TessellatedBody& mesh, const Vec3& base_center, double r_bot, double r_top, double h,
                                std::uint32_t face_pick_id, std::uint32_t edge_pick_id, int segs = 28) {
    const double rb = std::max(0.5, r_bot);
    const double rt = std::max(0.25, r_top);
    const double hh = std::max(0.5, h);
    const Vec3 c0 = base_center;
    const Vec3 c1{base_center.x, base_center.y, base_center.z + hh};
    std::vector<Vec3> b_ring(static_cast<std::size_t>(segs)), t_ring(static_cast<std::size_t>(segs));
    for (int i = 0; i < segs; ++i) {
        const double a = (2.0 * 3.14159265358979323846 * i) / static_cast<double>(segs);
        const double ca = std::cos(a), sa = std::sin(a);
        b_ring[static_cast<std::size_t>(i)] = {c0.x + rb * ca, c0.y + rb * sa, c0.z};
        t_ring[static_cast<std::size_t>(i)] = {c1.x + rt * ca, c1.y + rt * sa, c1.z};
    }
    for (int i = 0; i < segs; ++i) {
        const int j = (i + 1) % segs;
        const auto ui = static_cast<std::size_t>(i), uj = static_cast<std::size_t>(j);
        append_tri_and_normal(mesh, b_ring[ui], b_ring[uj], t_ring[uj], face_pick_id);
        append_tri_and_normal(mesh, b_ring[ui], t_ring[uj], t_ring[ui], face_pick_id);
        append_tri_and_normal(mesh, c0, b_ring[uj], b_ring[ui], face_pick_id);
        append_tri_and_normal(mesh, c1, t_ring[ui], t_ring[uj], face_pick_id);
        append_edge_seg(mesh, b_ring[ui], b_ring[uj], edge_pick_id);
        append_edge_seg(mesh, t_ring[ui], t_ring[uj], edge_pick_id);
    }
}

inline void append_tube_sweep_mesh(TessellatedBody& mesh, const std::vector<Vec3>& path, double radius,
                                   std::uint32_t face_pick_id, std::uint32_t edge_pick_id, int segs = 16) {
    if (path.size() < 2) return;
    const double r = std::max(0.4, radius);
    std::vector<std::vector<Vec3>> rings;
    rings.reserve(path.size());
    for (std::size_t k = 0; k < path.size(); ++k) {
        Vec3 tang = (k + 1 < path.size()) ? (path[k + 1] - path[k]) : (path[k] - path[k - 1]);
        if (k > 0 && k + 1 < path.size()) tang = (path[k + 1] - path[k - 1]);
        if (tang.len() < 1e-9) tang = {0.0, 0.0, 1.0};
        tang = tang.norm();
        const Vec3 ref = (std::abs(tang.z) < 0.9) ? Vec3{0.0, 0.0, 1.0} : Vec3{1.0, 0.0, 0.0};
        const Vec3 u = tang.cross(ref).norm();
        const Vec3 v = tang.cross(u).norm();
        std::vector<Vec3> ring(static_cast<std::size_t>(segs));
        for (int i = 0; i < segs; ++i) {
            const double a = (2.0 * 3.14159265358979323846 * i) / static_cast<double>(segs);
            ring[static_cast<std::size_t>(i)] = path[k] + u * (r * std::cos(a)) + v * (r * std::sin(a));
        }
        rings.push_back(std::move(ring));
    }
    for (std::size_t k = 0; k + 1 < rings.size(); ++k) {
        for (int i = 0; i < segs; ++i) {
            const int j = (i + 1) % segs;
            const auto ui = static_cast<std::size_t>(i), uj = static_cast<std::size_t>(j);
            append_tri_and_normal(mesh, rings[k][ui], rings[k][uj], rings[k + 1][uj], face_pick_id);
            append_tri_and_normal(mesh, rings[k][ui], rings[k + 1][uj], rings[k + 1][ui], face_pick_id);
        }
        append_edge_seg(mesh, path[k], path[k + 1], edge_pick_id);
    }
    for (int i = 0; i < segs; ++i) {
        const int j = (i + 1) % segs;
        const auto ui = static_cast<std::size_t>(i), uj = static_cast<std::size_t>(j);
        append_tri_and_normal(mesh, path.front(), rings.front()[uj], rings.front()[ui], face_pick_id);
        append_tri_and_normal(mesh, path.back(), rings.back()[ui], rings.back()[uj], face_pick_id);
        append_edge_seg(mesh, rings.front()[ui], rings.front()[uj], edge_pick_id);
        append_edge_seg(mesh, rings.back()[ui], rings.back()[uj], edge_pick_id);
    }
}

inline void append_mirror_mesh(TessellatedBody& mesh, const Vec3& origin, const Vec3& axis) {
    const Vec3 n = (axis.len() > 1e-9) ? axis.norm() : Vec3{1.0, 0.0, 0.0};
    auto reflect_pt = [&](const std::array<float, 3>& p) -> std::array<float, 3> {
        const Vec3 v{p[0] - origin.x, p[1] - origin.y, p[2] - origin.z};
        const double d = v.dot(n);
        const Vec3 r{p[0] - 2.0 * d * n.x, p[1] - 2.0 * d * n.y, p[2] - 2.0 * d * n.z};
        return {static_cast<float>(r.x), static_cast<float>(r.y), static_cast<float>(r.z)};
    };
    auto reflect_dir = [&](const std::array<float, 3>& dir) -> std::array<float, 3> {
        const Vec3 v{dir[0], dir[1], dir[2]};
        const double d = v.dot(n);
        const Vec3 r{v.x - 2.0 * d * n.x, v.y - 2.0 * d * n.y, v.z - 2.0 * d * n.z};
        return {static_cast<float>(r.x), static_cast<float>(r.y), static_cast<float>(r.z)};
    };
    const std::uint32_t v_base = static_cast<std::uint32_t>(mesh.vertices.size());
    const std::size_t orig_idx_n = mesh.triangle_indices.size();
    const std::size_t orig_edge_n = mesh.edge_line_vertices.size();
    mesh.vertices.reserve(v_base * 2);
    for (std::uint32_t i = 0; i < v_base; ++i) {
        auto v = mesh.vertices[i];
        v.position = reflect_pt(v.position);
        v.normal = reflect_dir(v.normal);
        mesh.vertices.push_back(v);
    }
    mesh.triangle_indices.reserve(orig_idx_n * 2);
    for (std::size_t i = 0; i + 2 < orig_idx_n; i += 3) {
        // Flip winding under reflection so outward orientation & positive volume are preserved
        mesh.triangle_indices.push_back(v_base + mesh.triangle_indices[i]);
        mesh.triangle_indices.push_back(v_base + mesh.triangle_indices[i + 2]);
        mesh.triangle_indices.push_back(v_base + mesh.triangle_indices[i + 1]);
    }
    mesh.edge_line_vertices.reserve(orig_edge_n * 2);
    for (std::size_t i = 0; i < orig_edge_n; ++i) {
        auto ev = mesh.edge_line_vertices[i];
        ev.position = reflect_pt(ev.position);
        mesh.edge_line_vertices.push_back(ev);
    }
}

} // namespace detail

/// Evaluates a ProjectDocument deterministically up to `rollback_count`, skipping suppressed nodes.
inline ProjectBuildResult build_project(const ProjectDocument& doc, double chord_tol_mm = 0.04) {
    const std::size_t limit = std::min(doc.rollback_count, doc.features.size());
    if (limit == 0) throw std::runtime_error("Project has no active features");

    // Pre-scan base extrude + corner fillets + through-holes so base solid is built parametrically cleanly
    const FeatureNode* base_node = nullptr;
    std::vector<std::pair<std::size_t, double>> active_fillets;
    bool active_chamfer = false;
    std::vector<ThroughHoleSpec> active_holes;
    std::vector<const FeatureNode*> post_ops;
    std::size_t active_cnt = 0;

    for (std::size_t i = 0; i < limit; ++i) {
        const auto& fn = doc.features[i];
        if (fn.suppressed) continue;
        ++active_cnt;
        if (fn.type == FeatureType::BaseExtrude || fn.type == FeatureType::BaseRevolve) {
            base_node = &fn;
        } else if (fn.type == FeatureType::CornerFillet) {
            active_fillets = fn.corner_radii;
            active_chamfer = fn.as_chamfer;
        } else if (fn.type == FeatureType::ThroughHole) {
            active_holes.push_back({fn.id, fn.circle_center, fn.radius});
        } else {
            post_ops.push_back(&fn);
        }
    }

    if (!base_node) throw std::runtime_error("Project requires an active BaseExtrude or BaseRevolve feature");

    Solid solid;
    std::vector<Vec2> base_poly_ccw;
    const Workplane3D base_wp = Workplane3D::from_origin_normal(base_node->wp_origin, base_node->wp_normal);

    if (base_node->type == FeatureType::BaseExtrude) {
        base_poly_ccw = base_node->profile_pts;
        if (polygon_signed_area_2d(base_poly_ccw) < 0.0) std::reverse(base_poly_ccw.begin(), base_poly_ccw.end());
        const auto segs = fillet_polygon_corners(base_poly_ccw, active_fillets, active_chamfer);
        solid = extrude_profile_on_workplane(base_node->id, base_wp, segs, active_holes, base_node->height_or_depth);
    } else {
        solid = revolve_profile_on_workplane(base_node->id, base_wp, base_node->profile_pts, chord_tol_mm);
    }

    // Apply sequential 3D secondary features (Shell, FaceBoss, FacePocket, PlaneClip3D, PrimitiveBoolean, Patterns)
    std::vector<const FeatureNode*> analytic_mesh_ops;
    for (const auto* op : post_ops) {
        if (op->type == FeatureType::Shell) {
            apply_shell_top_open(solid, op->id, base_poly_ccw, active_fillets, op->wall_thickness, chord_tol_mm);
        } else if (op->type == FeatureType::FaceBoss || op->type == FeatureType::FacePocket) {
            const std::size_t host_idx = resolve_host_face_index(solid, op->host_face_tag);
            std::vector<ProfileSegment2D> prof;
            if (op->is_circle_profile) {
                prof = make_circle_profile_2d(op->circle_center, op->radius);
            } else {
                auto pts = op->profile_pts;
                if (polygon_signed_area_2d(pts) < 0.0) std::reverse(pts.begin(), pts.end());
                std::vector<std::pair<std::size_t, double>> cr;
                if (op->corner_radius > 1e-6) {
                    for (std::size_t k = 0; k < pts.size(); ++k) cr.emplace_back(k, op->corner_radius);
                }
                prof = fillet_polygon_corners(pts, cr, false);
            }
            apply_face_boss_or_pocket(solid, op->id, host_idx, prof, op->height_or_depth, op->type == FeatureType::FacePocket, chord_tol_mm);
        } else if (op->type == FeatureType::PlaneClip3D) {
            solid = clip_polyhedral_solid_by_halfspace(solid, op->id, op->clip_origin, op->clip_normal);
        } else if (op->type == FeatureType::PrimitiveBoolean) {
            const std::size_t host_idx = resolve_host_face_index(solid, "CapTop");
            const bool is_cut = (op->bool_op == "Cut");
            const double r = std::max(1.0, op->radius);
            if (!is_cut && op->prim_kind == "Cone") {
                analytic_mesh_ops.push_back(op);
            } else {
                std::vector<ProfileSegment2D> prof = (op->prim_kind == "Box")
                    ? make_rect_profile_2d(op->wp_origin.x - r, op->wp_origin.y - r, 2.0 * r, 2.0 * r, 0.0)
                    : make_circle_profile_2d({op->wp_origin.x, op->wp_origin.y}, r);
                apply_face_boss_or_pocket(solid, op->id, host_idx, prof, op->height_or_depth, is_cut, chord_tol_mm);
            }
        } else if (op->type == FeatureType::Loft || op->type == FeatureType::Sweep || op->type == FeatureType::Mirror) {
            analytic_mesh_ops.push_back(op);
        } else if (op->type == FeatureType::LinearPattern || op->type == FeatureType::CircularPattern) {
            if (op->type == FeatureType::CircularPattern && op->pattern_count >= 2 && op->radius >= 1.5) {
                const double orbit_r = std::max(6.0, op->pattern_spacing_mm);
                const std::uint32_t cnt = std::min<std::uint32_t>(op->pattern_count, 8u);
                for (std::uint32_t k = 0; k < cnt; ++k) {
                    const double ang = (2.0 * 3.14159265358979323846 * k) / static_cast<double>(cnt);
                    const Vec2 c{op->pattern_origin.x + orbit_r * std::cos(ang),
                                 op->pattern_origin.y + orbit_r * std::sin(ang)};
                    try {
                        apply_face_boss_or_pocket(solid, op->id * 100u + k, resolve_host_face_index(solid, "CapTop"),
                                                  make_circle_profile_2d(c, std::min(op->radius, 3.0)),
                                                  std::max(2.0, op->height_or_depth), false, chord_tol_mm);
                    } catch (...) {}
                }
            } else if (op->type == FeatureType::LinearPattern && op->pattern_count >= 2 && op->radius >= 1.5) {
                const Vec3 ax = op->pattern_axis.norm();
                const std::uint32_t cnt = std::min<std::uint32_t>(op->pattern_count, 6u);
                for (std::uint32_t k = 0; k < cnt; ++k) {
                    const Vec2 c{op->pattern_origin.x + ax.x * op->pattern_spacing_mm * k,
                                 op->pattern_origin.y + ax.y * op->pattern_spacing_mm * k};
                    try {
                        apply_face_boss_or_pocket(solid, op->id * 100u + k, resolve_host_face_index(solid, "CapTop"),
                                                  make_circle_profile_2d(c, std::min(op->radius, 3.0)),
                                                  std::max(2.0, op->height_or_depth), false, chord_tol_mm);
                    } catch (...) {}
                }
            }
        }
    }

    ProjectBuildResult res;
    res.manifold = solid.verify_manifold();
    res.mesh = tessellate_solid(solid, chord_tol_mm);

    // Evaluate analytic Loft, Pipe Sweep, Cone Boss, and Mirror directly in core C++20 (Android/macOS/Web/Desktop parity!)
    for (const auto* op : analytic_mesh_ops) {
        const std::uint32_t f_pick = (4u << 28) | (500u + op->id);
        const std::uint32_t e_pick = (2u << 28) | (500u + op->id);
        if (op->type == FeatureType::Loft) {
            const double rb = std::max(2.0, op->radius);
            const double rt = std::max(0.8, rb * std::clamp(op->top_scale, 0.15, 2.0));
            const double hh = std::max(1.0, op->height_or_depth);
            detail::append_frustum_mesh(res.mesh, op->wp_origin, rb, rt, hh, f_pick, e_pick);
            try {
                const Workplane3D lwp = Workplane3D::from_origin_normal(op->wp_origin, {0.0, 0.0, 1.0});
                const std::vector<Vec2> prof = {{0.2, 0.0}, {rb, 0.0}, {rt, hh}, {0.2, hh}};
                res.extra_solids.emplace_back(op->name.empty() ? "Loft" : op->name,
                                              revolve_profile_on_workplane(500u + op->id, lwp, prof, chord_tol_mm));
            } catch (...) {}
        } else if (op->type == FeatureType::PrimitiveBoolean && op->prim_kind == "Cone") {
            const double rb = std::max(1.5, op->radius);
            const double hh = std::max(1.0, op->height_or_depth);
            detail::append_frustum_mesh(res.mesh, op->wp_origin, rb, 0.35, hh, f_pick, e_pick);
            try {
                const Workplane3D cwp = Workplane3D::from_origin_normal(op->wp_origin, {0.0, 0.0, 1.0});
                const std::vector<Vec2> prof = {{0.2, 0.0}, {rb, 0.0}, {0.35, hh}, {0.2, hh}};
                res.extra_solids.emplace_back(op->name.empty() ? "Cone" : op->name,
                                              revolve_profile_on_workplane(500u + op->id, cwp, prof, chord_tol_mm));
            } catch (...) {}
        } else if (op->type == FeatureType::Sweep) {
            std::vector<Vec3> path = op->sweep_path_pts;
            if (path.size() < 2) {
                path = {op->wp_origin,
                        {op->wp_origin.x, op->wp_origin.y, op->wp_origin.z + std::max(4.0, op->height_or_depth)},
                        {op->wp_origin.x + 12.0, op->wp_origin.y, op->wp_origin.z + std::max(4.0, op->height_or_depth) + 4.0}};
            }
            detail::append_tube_sweep_mesh(res.mesh, path, std::max(0.8, op->radius), f_pick, e_pick);
        } else if (op->type == FeatureType::Mirror) {
            detail::append_mirror_mesh(res.mesh, op->pattern_origin, op->pattern_axis);
        }
    }

    // Evaluate Multi-Body Assembly instances + AssemblyMate offsets directly in core C++20 (mesh + analytic STEP B-Rep!)
    for (const auto& b : doc.bodies) {
        Vec3 pos = b.position;
        for (const auto& m : doc.mates) {
            if (m.body_b == b.id) {
                const Vec3 ax = (m.axis.len() > 1e-9) ? m.axis.norm() : Vec3{0.0, 0.0, 1.0};
                if (m.kind == "Coincident" || m.kind == "Distance") {
                    pos = m.anchor_a + ax * m.offset_mm;
                } else if (m.kind == "Concentric") {
                    pos = {m.anchor_a.x, m.anchor_a.y, pos.z};
                }
            }
        }
        const std::uint32_t f_pick = (4u << 28) | (1000u + b.id);
        const std::uint32_t e_pick = (2u << 28) | (1000u + b.id);
        const std::string bname = b.name.empty() ? ("Body_" + std::to_string(b.id)) : b.name;
        if (b.prim_kind == "Cylinder") {
            const double r = std::max(0.5, b.size_or_r_h.x), h = std::max(0.5, b.size_or_r_h.z);
            detail::append_frustum_mesh(res.mesh, pos, r, r, h, f_pick, e_pick);
            try {
                const Workplane3D bwp = Workplane3D::from_origin_normal(pos, {0.0, 0.0, 1.0});
                res.extra_solids.emplace_back(bname, extrude_profile_on_workplane(1000u + b.id, bwp, make_circle_profile_2d({0.0, 0.0}, r), {}, h));
            } catch (...) {}
        } else if (b.prim_kind == "Cone") {
            const double rb = std::max(0.5, b.size_or_r_h.x), rt = std::max(0.25, b.size_or_r_h.y), h = std::max(0.5, b.size_or_r_h.z);
            detail::append_frustum_mesh(res.mesh, pos, rb, rt, h, f_pick, e_pick);
            try {
                const Workplane3D bwp = Workplane3D::from_origin_normal(pos, {0.0, 0.0, 1.0});
                const std::vector<Vec2> prof = {{0.2, 0.0}, {rb, 0.0}, {rt, h}, {0.2, h}};
                res.extra_solids.emplace_back(bname, revolve_profile_on_workplane(1000u + b.id, bwp, prof, chord_tol_mm));
            } catch (...) {}
        } else {
            const double sx = std::max(0.5, b.size_or_r_h.x), sy = std::max(0.5, b.size_or_r_h.y), sz = std::max(0.5, b.size_or_r_h.z);
            detail::append_box_mesh(res.mesh, pos, b.size_or_r_h, f_pick, e_pick);
            try {
                const Workplane3D bwp = Workplane3D::from_origin_normal(pos, {0.0, 0.0, 1.0});
                res.extra_solids.emplace_back(bname, extrude_profile_on_workplane(1000u + b.id, bwp, make_rect_profile_2d(0.0, 0.0, sx, sy, 0.0), {}, sz));
            } catch (...) {}
        }
    }

    res.mesh_volume_mm3 = res.mesh.mesh_volume_mm3();
    res.mesh_surface_area_mm2 = res.mesh.mesh_surface_area_mm2();
    res.active_feature_count = active_cnt;
    res.solid = std::move(solid);
    return res;
}

/// Exports the primary solid plus all analytic extra_solids (Loft, Cone, Multi-Body instances)
/// as a single ISO 10303-42 AP242 multi-MANIFOLD_SOLID_BREP STEP file.
inline std::string export_project_step_ap242(const ProjectBuildResult& built, const std::string& part_name, const PmiModel* pmi = nullptr) {
    std::vector<std::pair<std::string, Solid>> all;
    all.reserve(1 + built.extra_solids.size());
    all.emplace_back(part_name, built.solid);
    for (const auto& es : built.extra_solids) all.push_back(es);
    return export_step_ap242_multi(all, part_name, pmi);
}

inline std::string feature_type_to_str(FeatureType t) {
    switch (t) {
        case FeatureType::BaseExtrude: return "BaseExtrude";
        case FeatureType::BaseRevolve: return "BaseRevolve";
        case FeatureType::CornerFillet: return "CornerFillet";
        case FeatureType::ThroughHole: return "ThroughHole";
        case FeatureType::FaceBoss: return "FaceBoss";
        case FeatureType::FacePocket: return "FacePocket";
        case FeatureType::Shell: return "Shell";
        case FeatureType::PlaneClip3D: return "PlaneClip3D";
        case FeatureType::PrimitiveBoolean: return "PrimitiveBoolean";
        case FeatureType::Loft: return "Loft";
        case FeatureType::Sweep: return "Sweep";
        case FeatureType::LinearPattern: return "LinearPattern";
        case FeatureType::CircularPattern: return "CircularPattern";
        case FeatureType::Mirror: return "Mirror";
        case FeatureType::SketchExtrude: return "SketchExtrude";
        case FeatureType::FaceOffset: return "FaceOffset";
        case FeatureType::ImportStep: return "ImportStep";
        case FeatureType::SketchRevolve: return "SketchRevolve";
        case FeatureType::DatumPlane: return "DatumPlane";
    }
    return "BaseExtrude";
}

inline FeatureType str_to_feature_type(const std::string& s) {
    if (s == "BaseExtrude") return FeatureType::BaseExtrude;
    if (s == "BaseRevolve") return FeatureType::BaseRevolve;
    if (s == "CornerFillet") return FeatureType::CornerFillet;
    if (s == "ThroughHole") return FeatureType::ThroughHole;
    if (s == "FaceBoss") return FeatureType::FaceBoss;
    if (s == "FacePocket") return FeatureType::FacePocket;
    if (s == "Shell") return FeatureType::Shell;
    if (s == "PlaneClip3D") return FeatureType::PlaneClip3D;
    if (s == "PrimitiveBoolean") return FeatureType::PrimitiveBoolean;
    if (s == "Loft") return FeatureType::Loft;
    if (s == "Sweep") return FeatureType::Sweep;
    if (s == "LinearPattern") return FeatureType::LinearPattern;
    if (s == "CircularPattern") return FeatureType::CircularPattern;
    if (s == "Mirror") return FeatureType::Mirror;
    if (s == "SketchExtrude") return FeatureType::SketchExtrude;
    if (s == "FaceOffset") return FeatureType::FaceOffset;
    if (s == "ImportStep") return FeatureType::ImportStep;
    if (s == "SketchRevolve") return FeatureType::SketchRevolve;
    if (s == "DatumPlane") return FeatureType::DatumPlane;
    throw std::runtime_error("Unknown feature type: " + s);
}

inline std::string serialize_project_tcad(const ProjectDocument& doc) {
    std::ostringstream o;
    o << std::fixed << std::setprecision(6);
    o << "{\n"
      << "  \"schema_version\": \"" << doc.schema_version << "\",\n"
      << "  \"name\": \"" << doc.name << "\",\n"
      << "  \"units\": \"" << doc.units << "\",\n"
      << "  \"rollback_count\": " << std::min(doc.rollback_count, doc.features.size()) << ",\n"
      << "  \"features\": [\n";
    for (std::size_t i = 0; i < doc.features.size(); ++i) {
        const auto& f = doc.features[i];
        o << "    {\n"
          << "      \"id\": " << f.id << ",\n"
          << "      \"type\": \"" << feature_type_to_str(f.type) << "\",\n"
          << "      \"name\": \"" << f.name << "\",\n"
          << "      \"suppressed\": " << (f.suppressed ? "true" : "false") << ",\n"
          << "      \"wp_origin\": [" << f.wp_origin.x << ", " << f.wp_origin.y << ", " << f.wp_origin.z << "],\n"
          << "      \"wp_normal\": [" << f.wp_normal.x << ", " << f.wp_normal.y << ", " << f.wp_normal.z << "],\n"
          << "      \"is_circle_profile\": " << (f.is_circle_profile ? "true" : "false") << ",\n"
          << "      \"circle_center\": [" << f.circle_center.x << ", " << f.circle_center.y << "],\n"
          << "      \"radius\": " << f.radius << ",\n"
          << "      \"height_or_depth\": " << f.height_or_depth << ",\n"
          << "      \"wall_thickness\": " << f.wall_thickness << ",\n"
          << "      \"corner_radius\": " << f.corner_radius << ",\n"
          << "      \"as_chamfer\": " << (f.as_chamfer ? "true" : "false") << ",\n"
          << "      \"host_face_tag\": \"" << f.host_face_tag << "\",\n"
          << "      \"prim_kind\": \"" << f.prim_kind << "\",\n"
          << "      \"bool_op\": \"" << f.bool_op << "\",\n"
          << "      \"edge_filter_mode\": \"" << f.edge_filter_mode << "\",\n"
          << "      \"top_scale\": " << f.top_scale << ",\n"
          << "      \"pattern_count\": " << f.pattern_count << ",\n"
          << "      \"pattern_count_y\": " << f.pattern_count_y << ",\n"
          << "      \"pattern_spacing_mm\": " << f.pattern_spacing_mm << ",\n"
          << "      \"pattern_spacing_y_mm\": " << f.pattern_spacing_y_mm << ",\n"
          << "      \"pattern_axis\": [" << f.pattern_axis.x << ", " << f.pattern_axis.y << ", " << f.pattern_axis.z << "],\n"
          << "      \"pattern_axis_y\": [" << f.pattern_axis_y.x << ", " << f.pattern_axis_y.y << ", " << f.pattern_axis_y.z << "],\n"
          << "      \"pattern_origin\": [" << f.pattern_origin.x << ", " << f.pattern_origin.y << ", " << f.pattern_origin.z << "],\n"
          << "      \"pattern_target_id\": " << f.pattern_target_id << ",\n"
          << "      \"pattern_target_ids\": [";
        for (std::size_t k = 0; k < f.pattern_target_ids.size(); ++k) {
            o << (k ? ", " : "") << f.pattern_target_ids[k];
        }
        o << "],\n"
          << "      \"pattern_dir_ref\": \"" << json_escape_str(f.pattern_dir_ref) << "\",\n"
          << "      \"pattern_dir2_ref\": \"" << json_escape_str(f.pattern_dir2_ref) << "\",\n"
          << "      \"pattern_flip_x\": " << (f.pattern_flip_x ? "true" : "false") << ",\n"
          << "      \"pattern_flip_y\": " << (f.pattern_flip_y ? "true" : "false") << ",\n"
          << "      \"pattern_axis_ref\": \"" << json_escape_str(f.pattern_axis_ref) << "\",\n"
          << "      \"pattern_axis_flip\": " << (f.pattern_axis_flip ? "true" : "false") << ",\n"
          << "      \"revolve_angle_deg\": " << f.revolve_angle_deg << ",\n"
          << "      \"revolve_axis\": \"" << json_escape_str(f.revolve_axis) << "\",\n"
          << "      \"mirror_plane_mode\": \"" << json_escape_str(f.mirror_plane_mode) << "\",\n"
          << "      \"mirror_body\": " << (f.mirror_body ? "true" : "false") << ",\n"
          << "      \"clip_origin\": [" << f.clip_origin.x << ", " << f.clip_origin.y << ", " << f.clip_origin.z << "],\n"
          << "      \"clip_normal\": [" << f.clip_normal.x << ", " << f.clip_normal.y << ", " << f.clip_normal.z << "],\n"
          << "      \"profile_pts\": [";
        for (std::size_t k = 0; k < f.profile_pts.size(); ++k) {
            o << (k ? ", " : "") << "[" << f.profile_pts[k].x << ", " << f.profile_pts[k].y << "]";
        }
        o << "],\n      \"profile_pts_top\": [";
        for (std::size_t k = 0; k < f.profile_pts_top.size(); ++k) {
            o << (k ? ", " : "") << "[" << f.profile_pts_top[k].x << ", " << f.profile_pts_top[k].y << "]";
        }
        o << "],\n      \"selected_edge_midpoints\": [";
        for (std::size_t k = 0; k < f.selected_edge_midpoints.size(); ++k) {
            o << (k ? ", " : "") << "[" << f.selected_edge_midpoints[k].x << ", " << f.selected_edge_midpoints[k].y << ", " << f.selected_edge_midpoints[k].z << "]";
        }
        o << "],\n      \"sweep_path_pts\": [";
        for (std::size_t k = 0; k < f.sweep_path_pts.size(); ++k) {
            o << (k ? ", " : "") << "[" << f.sweep_path_pts[k].x << ", " << f.sweep_path_pts[k].y << ", " << f.sweep_path_pts[k].z << "]";
        }
        o << "],\n      \"corner_radii\": [";
        for (std::size_t k = 0; k < f.corner_radii.size(); ++k) {
            o << (k ? ", " : "") << "[" << f.corner_radii[k].first << ", " << f.corner_radii[k].second << "]";
        }
        o << "],\n      \"extrude_op\": \"" << json_escape_str(f.extrude_op) << "\",\n"
          << "      \"flip_direction\": " << (f.flip_direction ? "true" : "false") << ",\n"
          << "      \"offset_mm\": " << f.offset_mm << ",\n"
          << "      \"has_sketch\": " << (f.has_sketch ? "true" : "false") << ",\n"
          << "      \"target_refs\": [";
        for (std::size_t k = 0; k < f.target_refs.size(); ++k) {
            o << (k ? ", " : "") << "\"" << json_escape_str(f.target_refs[k]) << "\"";
        }
        o << "]";
        if (f.has_sketch) {
            o << ",\n      \"sketch\": {\n"
              << "        \"plane_mode\": \"" << json_escape_str(f.sketch.plane_mode) << "\",\n"
              << "        \"host_face_ref\": \"" << json_escape_str(f.sketch.host_face_ref) << "\",\n"
              << "        \"points\": [";
            for (std::size_t k = 0; k < f.sketch.points.size(); ++k) {
                const auto& pt = f.sketch.points[k];
                o << (k ? ", " : "") << "{\"id\":" << pt.id << ",\"x\":" << pt.x << ",\"y\":" << pt.y
                  << ",\"fixed\":" << (pt.fixed ? "true" : "false") << "}";
            }
            o << "],\n        \"entities\": [";
            for (std::size_t k = 0; k < f.sketch.entities.size(); ++k) {
                const auto& en = f.sketch.entities[k];
                o << (k ? ", " : "") << "{\"id\":" << en.id << ",\"kind\":\"" << json_escape_str(en.kind)
                  << "\",\"p0\":" << en.p0 << ",\"p1\":" << en.p1 << ",\"p2\":" << en.p2 << ",\"p3\":" << en.p3
                  << ",\"radius\":" << en.radius
                  << ",\"construction\":" << (en.construction ? "true" : "false")
                  << ",\"has_dim_size\":" << (en.has_dim_size ? "true" : "false") << ",\"dim_size\":" << en.dim_size
                  << ",\"has_dim_height\":" << (en.has_dim_height ? "true" : "false") << ",\"dim_height\":" << en.dim_height
                  << ",\"has_dim_pos\":" << (en.has_dim_pos ? "true" : "false") << ",\"dim_x\":" << en.dim_x << ",\"dim_y\":" << en.dim_y << "}";
            }
            o << "],\n        \"constraints\": [";
            for (std::size_t k = 0; k < f.sketch.constraints.size(); ++k) {
                const auto& cn = f.sketch.constraints[k];
                o << (k ? ", " : "") << "{\"id\":" << cn.id << ",\"kind\":\"" << json_escape_str(cn.kind)
                  << "\",\"a\":" << cn.a << ",\"b\":" << cn.b << ",\"c\":" << cn.c << ",\"d\":" << cn.d
                  << ",\"ent0\":" << cn.ent0 << ",\"ent1\":" << cn.ent1 << ",\"ent2\":" << cn.ent2
                  << ",\"value\":" << cn.value << "}";
            }
            o << "]\n      }";
        }
        if (!f.step_filename.empty()) {
            o << ",\n      \"step_filename\": \"" << json_escape_str(f.step_filename) << "\"";
        }
        if (!f.step_data.empty()) {
            o << ",\n      \"step_data\": \"" << json_escape_str(f.step_data) << "\"";
        }
        o << "\n    }" << (i + 1 < doc.features.size() ? "," : "") << "\n";
    }
    o << "  ],\n  \"bodies\": [\n";
    for (std::size_t i = 0; i < doc.bodies.size(); ++i) {
        const auto& b = doc.bodies[i];
        o << "    {\"id\": " << b.id << ", \"name\": \"" << b.name << "\", \"prim_kind\": \"" << b.prim_kind
          << "\", \"position\": [" << b.position.x << ", " << b.position.y << ", " << b.position.z
          << "], \"size\": [" << b.size_or_r_h.x << ", " << b.size_or_r_h.y << ", " << b.size_or_r_h.z
          << "], \"grounded\": " << (b.grounded ? "true" : "false") << "}"
          << (i + 1 < doc.bodies.size() ? "," : "") << "\n";
    }
    o << "  ],\n  \"mates\": [\n";
    for (std::size_t i = 0; i < doc.mates.size(); ++i) {
        const auto& m = doc.mates[i];
        o << "    {\"id\": " << m.id << ", \"kind\": \"" << m.kind << "\", \"body_a\": " << m.body_a
          << ", \"body_b\": " << m.body_b
          << ", \"anchor_a\": [" << m.anchor_a.x << ", " << m.anchor_a.y << ", " << m.anchor_a.z << "]"
          << ", \"anchor_b\": [" << m.anchor_b.x << ", " << m.anchor_b.y << ", " << m.anchor_b.z << "]"
          << ", \"axis\": [" << m.axis.x << ", " << m.axis.y << ", " << m.axis.z << "]"
          << ", \"offset_mm\": " << m.offset_mm << "}"
          << (i + 1 < doc.mates.size() ? "," : "") << "\n";
    }
    o << "  ],\n  \"pmi\": " << serialize_pmi_json(doc.pmi) << "\n}\n";
    return o.str();
}

inline ProjectDocument deserialize_project_tcad(const std::string& json_str) {
    if (json_str.empty()) throw std::runtime_error("Project file is empty");
    JsonParser parser(json_str);
    const JsonVal root = parser.parse();
    parser.expect_eof();
    if (!root.is_obj()) throw std::runtime_error("Project file root must be a JSON object");
    if (!root.has("features") || !root.at("features").is_arr())
        throw std::runtime_error("Project file is missing required 'features' list");
    ProjectDocument doc;
    if (root.has("schema_version")) doc.schema_version = root.at("schema_version").as_str();
    if (root.has("name")) doc.name = root.at("name").as_str();
    if (root.has("units")) doc.units = root.at("units").as_str();
    if (root.has("rollback_count")) doc.rollback_count = static_cast<std::size_t>(root.at("rollback_count").as_num());

    auto read_v3 = [](const JsonVal& v) {
        const auto& a = v.as_arr();
        return Vec3{a[0].as_num(), a[1].as_num(), a[2].as_num()};
    };
    auto read_v2 = [](const JsonVal& v) {
        const auto& a = v.as_arr();
        return Vec2{a[0].as_num(), a[1].as_num()};
    };

    for (const auto& fv : root.at("features").as_arr()) {
        FeatureNode f;
        f.id = static_cast<std::uint32_t>(fv.at("id").as_num());
        f.type = str_to_feature_type(fv.at("type").as_str());
        if (fv.has("name")) f.name = fv.at("name").as_str();
        if (fv.has("suppressed")) f.suppressed = fv.at("suppressed").as_bool();
        if (fv.has("wp_origin")) f.wp_origin = read_v3(fv.at("wp_origin"));
        if (fv.has("wp_normal")) f.wp_normal = read_v3(fv.at("wp_normal"));
        if (fv.has("is_circle_profile")) f.is_circle_profile = fv.at("is_circle_profile").as_bool();
        if (fv.has("circle_center")) f.circle_center = read_v2(fv.at("circle_center"));
        if (fv.has("radius")) f.radius = fv.at("radius").as_num();
        if (fv.has("height_or_depth")) f.height_or_depth = fv.at("height_or_depth").as_num();
        if (fv.has("wall_thickness")) f.wall_thickness = fv.at("wall_thickness").as_num();
        if (fv.has("corner_radius")) f.corner_radius = fv.at("corner_radius").as_num();
        if (fv.has("as_chamfer")) f.as_chamfer = fv.at("as_chamfer").as_bool();
        if (fv.has("host_face_tag")) f.host_face_tag = fv.at("host_face_tag").as_str();
        if (fv.has("prim_kind")) f.prim_kind = fv.at("prim_kind").as_str();
        if (fv.has("bool_op")) f.bool_op = fv.at("bool_op").as_str();
        if (fv.has("edge_filter_mode")) f.edge_filter_mode = fv.at("edge_filter_mode").as_str();
        if (fv.has("top_scale")) f.top_scale = fv.at("top_scale").as_num();
        if (fv.has("pattern_count")) f.pattern_count = static_cast<std::uint32_t>(std::max(1.0, fv.at("pattern_count").as_num()));
        if (fv.has("pattern_count_y")) f.pattern_count_y = static_cast<std::uint32_t>(std::max(1.0, fv.at("pattern_count_y").as_num()));
        if (fv.has("pattern_spacing_mm")) f.pattern_spacing_mm = fv.at("pattern_spacing_mm").as_num();
        if (fv.has("pattern_spacing_y_mm")) f.pattern_spacing_y_mm = fv.at("pattern_spacing_y_mm").as_num();
        if (fv.has("pattern_axis")) f.pattern_axis = read_v3(fv.at("pattern_axis"));
        if (fv.has("pattern_axis_y")) f.pattern_axis_y = read_v3(fv.at("pattern_axis_y"));
        if (fv.has("pattern_origin")) f.pattern_origin = read_v3(fv.at("pattern_origin"));
        if (fv.has("pattern_target_id")) f.pattern_target_id = static_cast<std::uint32_t>(fv.at("pattern_target_id").as_num());
        if (fv.has("pattern_target_ids") && fv.at("pattern_target_ids").is_arr()) {
            for (const auto& iv : fv.at("pattern_target_ids").as_arr()) {
                f.pattern_target_ids.push_back(static_cast<std::uint32_t>(iv.as_num()));
            }
        }
        if (fv.has("pattern_dir_ref")) f.pattern_dir_ref = fv.at("pattern_dir_ref").as_str();
        if (fv.has("pattern_dir2_ref")) f.pattern_dir2_ref = fv.at("pattern_dir2_ref").as_str();
        if (fv.has("pattern_flip_x")) f.pattern_flip_x = fv.at("pattern_flip_x").as_bool();
        if (fv.has("pattern_flip_y")) f.pattern_flip_y = fv.at("pattern_flip_y").as_bool();
        if (fv.has("pattern_axis_ref")) f.pattern_axis_ref = fv.at("pattern_axis_ref").as_str();
        if (fv.has("pattern_axis_flip")) f.pattern_axis_flip = fv.at("pattern_axis_flip").as_bool();
        if (fv.has("revolve_angle_deg")) f.revolve_angle_deg = fv.at("revolve_angle_deg").as_num();
        if (fv.has("revolve_axis")) f.revolve_axis = fv.at("revolve_axis").as_str();
        if (fv.has("mirror_plane_mode")) f.mirror_plane_mode = fv.at("mirror_plane_mode").as_str();
        if (fv.has("mirror_body")) f.mirror_body = fv.at("mirror_body").as_bool();
        if (fv.has("clip_origin")) f.clip_origin = read_v3(fv.at("clip_origin"));
        if (fv.has("clip_normal")) f.clip_normal = read_v3(fv.at("clip_normal"));
        if (fv.has("profile_pts")) {
            for (const auto& pv : fv.at("profile_pts").as_arr()) f.profile_pts.push_back(read_v2(pv));
        }
        if (fv.has("profile_pts_top")) {
            for (const auto& pv : fv.at("profile_pts_top").as_arr()) f.profile_pts_top.push_back(read_v2(pv));
        }
        if (fv.has("selected_edge_midpoints")) {
            for (const auto& pv : fv.at("selected_edge_midpoints").as_arr()) f.selected_edge_midpoints.push_back(read_v3(pv));
        }
        if (fv.has("sweep_path_pts")) {
            for (const auto& pv : fv.at("sweep_path_pts").as_arr()) f.sweep_path_pts.push_back(read_v3(pv));
        }
        if (fv.has("corner_radii")) {
            for (const auto& rv : fv.at("corner_radii").as_arr()) {
                const auto& a = rv.as_arr();
                f.corner_radii.emplace_back(static_cast<std::size_t>(a[0].as_num()), a[1].as_num());
            }
        }
        if (fv.has("extrude_op")) f.extrude_op = fv.at("extrude_op").as_str();
        if (fv.has("flip_direction")) f.flip_direction = fv.at("flip_direction").as_bool();
        if (fv.has("offset_mm")) f.offset_mm = fv.at("offset_mm").as_num();
        if (fv.has("has_sketch")) f.has_sketch = fv.at("has_sketch").as_bool();
        if (fv.has("target_refs") && fv.at("target_refs").is_arr()) {
            for (const auto& tv : fv.at("target_refs").as_arr()) f.target_refs.push_back(tv.as_str());
        }
        if (fv.has("sketch") && fv.at("sketch").is_obj()) {
            const auto& sv = fv.at("sketch");
            if (sv.has("plane_mode")) f.sketch.plane_mode = sv.at("plane_mode").as_str();
            if (sv.has("host_face_ref")) f.sketch.host_face_ref = sv.at("host_face_ref").as_str();
            if (sv.has("points") && sv.at("points").is_arr()) {
                for (const auto& pv : sv.at("points").as_arr()) {
                    SketchPointData pt;
                    if (pv.has("id")) pt.id = static_cast<std::uint32_t>(pv.at("id").as_num());
                    if (pv.has("x")) pt.x = pv.at("x").as_num();
                    if (pv.has("y")) pt.y = pv.at("y").as_num();
                    if (pv.has("fixed")) pt.fixed = pv.at("fixed").as_bool();
                    f.sketch.points.push_back(pt);
                }
            }
            if (sv.has("entities") && sv.at("entities").is_arr()) {
                for (const auto& ev : sv.at("entities").as_arr()) {
                    SketchEntityData en;
                    if (ev.has("id")) en.id = static_cast<std::uint32_t>(ev.at("id").as_num());
                    if (ev.has("kind")) en.kind = ev.at("kind").as_str();
                    if (ev.has("p0")) en.p0 = static_cast<std::uint32_t>(ev.at("p0").as_num());
                    if (ev.has("p1")) en.p1 = static_cast<std::uint32_t>(ev.at("p1").as_num());
                    if (ev.has("p2")) en.p2 = static_cast<std::uint32_t>(ev.at("p2").as_num());
                    if (ev.has("p3")) en.p3 = static_cast<std::uint32_t>(ev.at("p3").as_num());
                    if (ev.has("radius")) en.radius = ev.at("radius").as_num();
                    if (ev.has("construction")) en.construction = ev.at("construction").as_bool();
                    if (ev.has("has_dim_size")) en.has_dim_size = ev.at("has_dim_size").as_bool();
                    if (ev.has("dim_size")) en.dim_size = ev.at("dim_size").as_num();
                    if (ev.has("has_dim_height")) en.has_dim_height = ev.at("has_dim_height").as_bool();
                    if (ev.has("dim_height")) en.dim_height = ev.at("dim_height").as_num();
                    if (ev.has("has_dim_pos")) en.has_dim_pos = ev.at("has_dim_pos").as_bool();
                    if (ev.has("dim_x")) en.dim_x = ev.at("dim_x").as_num();
                    if (ev.has("dim_y")) en.dim_y = ev.at("dim_y").as_num();
                    f.sketch.entities.push_back(std::move(en));
                }
            }
            if (sv.has("constraints") && sv.at("constraints").is_arr()) {
                for (const auto& cv : sv.at("constraints").as_arr()) {
                    SketchConstraintData cn;
                    if (cv.has("id")) cn.id = static_cast<std::uint32_t>(cv.at("id").as_num());
                    if (cv.has("kind")) cn.kind = cv.at("kind").as_str();
                    if (cv.has("a")) cn.a = static_cast<std::uint32_t>(cv.at("a").as_num());
                    if (cv.has("b")) cn.b = static_cast<std::uint32_t>(cv.at("b").as_num());
                    if (cv.has("c")) cn.c = static_cast<std::uint32_t>(cv.at("c").as_num());
                    if (cv.has("d")) cn.d = static_cast<std::uint32_t>(cv.at("d").as_num());
                    if (cv.has("ent0")) cn.ent0 = static_cast<std::uint32_t>(cv.at("ent0").as_num());
                    if (cv.has("ent1")) cn.ent1 = static_cast<std::uint32_t>(cv.at("ent1").as_num());
                    if (cv.has("ent2")) cn.ent2 = static_cast<std::uint32_t>(cv.at("ent2").as_num());
                    if (cv.has("value")) cn.value = cv.at("value").as_num();
                    f.sketch.constraints.push_back(std::move(cn));
                }
            }
        }
        if (fv.has("step_filename")) f.step_filename = fv.at("step_filename").as_str();
        if (fv.has("step_data")) f.step_data = fv.at("step_data").as_str();
        doc.features.push_back(std::move(f));
    }
    if (root.has("bodies") && root.at("bodies").is_arr()) {
        for (const auto& bv : root.at("bodies").as_arr()) {
            BodyInstance b;
            if (bv.has("id")) b.id = static_cast<std::uint32_t>(bv.at("id").as_num());
            if (bv.has("name")) b.name = bv.at("name").as_str();
            if (bv.has("prim_kind")) b.prim_kind = bv.at("prim_kind").as_str();
            if (bv.has("position")) b.position = read_v3(bv.at("position"));
            if (bv.has("size")) b.size_or_r_h = read_v3(bv.at("size"));
            if (bv.has("grounded")) b.grounded = bv.at("grounded").as_bool();
            doc.bodies.push_back(std::move(b));
        }
    }
    if (root.has("mates") && root.at("mates").is_arr()) {
        for (const auto& mv : root.at("mates").as_arr()) {
            AssemblyMate m;
            if (mv.has("id")) m.id = static_cast<std::uint32_t>(mv.at("id").as_num());
            if (mv.has("kind")) m.kind = mv.at("kind").as_str();
            if (mv.has("body_a")) m.body_a = static_cast<std::uint32_t>(mv.at("body_a").as_num());
            if (mv.has("body_b")) m.body_b = static_cast<std::uint32_t>(mv.at("body_b").as_num());
            if (mv.has("anchor_a")) m.anchor_a = read_v3(mv.at("anchor_a"));
            if (mv.has("anchor_b")) m.anchor_b = read_v3(mv.at("anchor_b"));
            if (mv.has("axis")) m.axis = read_v3(mv.at("axis"));
            if (mv.has("offset_mm")) m.offset_mm = mv.at("offset_mm").as_num();
            doc.mates.push_back(std::move(m));
        }
    }
    if (root.has("pmi") && root.at("pmi").is_obj()) {
        const auto& pv = root.at("pmi");
        if (pv.has("standard")) doc.pmi.general.standard = (pv.at("standard").as_str().find("ISO") != std::string::npos) ? GdtStandard::Iso1101_2017 : GdtStandard::AsmeY14_5_2018;
        if (pv.has("iso2768_linear")) doc.pmi.general.iso2768_linear = pv.at("iso2768_linear").as_str();
        if (pv.has("iso2768_geometric")) doc.pmi.general.iso2768_geometric = pv.at("iso2768_geometric").as_str();
        if (pv.has("general_profile_mm")) doc.pmi.general.general_profile_mm = pv.at("general_profile_mm").as_num();
        if (pv.has("default_ra_um")) doc.pmi.general.default_ra_um = pv.at("default_ra_um").as_num();
        if (pv.has("material")) doc.pmi.general.material = pv.at("material").as_str();
        if (pv.has("datums") && pv.at("datums").is_arr()) {
            for (const auto& dv : pv.at("datums").as_arr()) {
                DatumFeature d;
                if (dv.has("id")) d.id = static_cast<std::uint32_t>(dv.at("id").as_num());
                if (dv.has("label")) d.label = dv.at("label").as_str();
                if (dv.has("host_face_tag")) d.host_face_tag = dv.at("host_face_tag").as_str();
                if (dv.has("feature_id")) d.feature_id = static_cast<std::uint32_t>(dv.at("feature_id").as_num());
                if (dv.has("is_feature_of_size")) d.is_feature_of_size = dv.at("is_feature_of_size").as_bool();
                if (dv.has("is_internal_fos")) d.is_internal_fos = dv.at("is_internal_fos").as_bool();
                if (dv.has("nominal_size_mm")) d.nominal_size_mm = dv.at("nominal_size_mm").as_num();
                if (dv.has("tol_plus_mm")) d.tol_plus_mm = dv.at("tol_plus_mm").as_num();
                if (dv.has("tol_minus_mm")) d.tol_minus_mm = dv.at("tol_minus_mm").as_num();
                if (dv.has("anchor_pt")) d.anchor_pt = read_v3(dv.at("anchor_pt"));
                if (dv.has("anchor_normal")) d.anchor_normal = read_v3(dv.at("anchor_normal"));
                if (dv.has("text_offset")) d.text_offset = read_v3(dv.at("text_offset"));
                if (dv.has("targets") && dv.at("targets").is_arr()) {
                    for (const auto& tv : dv.at("targets").as_arr()) {
                        DatumTarget t;
                        if (tv.has("label")) t.label = tv.at("label").as_str();
                        if (tv.has("kind")) t.kind = static_cast<DatumTargetKind>(static_cast<int>(tv.at("kind").as_num()));
                        if (tv.has("pos")) t.position = read_v3(tv.at("pos"));
                        if (tv.has("size_a")) t.size_a_mm = tv.at("size_a").as_num();
                        if (tv.has("size_b")) t.size_b_mm = tv.at("size_b").as_num();
                        d.targets.push_back(std::move(t));
                    }
                }
                doc.pmi.datums.push_back(std::move(d));
            }
        }
        if (pv.has("fcfs") && pv.at("fcfs").is_arr()) {
            for (const auto& fv : pv.at("fcfs").as_arr()) {
                FeatureControlFrame f;
                if (fv.has("id")) f.id = static_cast<std::uint32_t>(fv.at("id").as_num());
                if (fv.has("name")) f.name = fv.at("name").as_str();
                if (fv.has("characteristic")) f.characteristic = str_to_gdt_char(fv.at("characteristic").as_str());
                if (fv.has("zone_shape")) f.zone_shape = str_to_zone_shape(fv.at("zone_shape").as_str());
                if (fv.has("tolerance_mm")) f.tolerance_mm = fv.at("tolerance_mm").as_num();
                if (fv.has("mat_mod")) f.mat_mod = str_to_mat_mod(fv.at("mat_mod").as_str());
                if (fv.has("projected")) f.modifiers.projected = fv.at("projected").as_bool();
                if (fv.has("projected_height_mm")) f.modifiers.projected_height_mm = fv.at("projected_height_mm").as_num();
                if (fv.has("free_state")) f.modifiers.free_state = fv.at("free_state").as_bool();
                if (fv.has("tangent_plane")) f.modifiers.tangent_plane = fv.at("tangent_plane").as_bool();
                if (fv.has("unequal_bilateral")) f.modifiers.unequal_bilateral = fv.at("unequal_bilateral").as_bool();
                if (fv.has("uz_mm")) f.modifiers.uz_mm = fv.at("uz_mm").as_num();
                if (fv.has("all_around")) f.modifiers.all_around = fv.at("all_around").as_bool();
                if (fv.has("common_zone")) f.modifiers.common_zone = fv.at("common_zone").as_bool();
                if (fv.has("has_lower_segment")) f.has_lower_segment = fv.at("has_lower_segment").as_bool();
                if (fv.has("lower_tolerance_mm")) f.lower_tolerance_mm = fv.at("lower_tolerance_mm").as_num();
                if (fv.has("lower_mat_mod")) f.lower_mat_mod = str_to_mat_mod(fv.at("lower_mat_mod").as_str());
                if (fv.has("datums") && fv.at("datums").is_arr()) {
                    for (const auto& drv : fv.at("datums").as_arr()) {
                        DatumRef dr;
                        if (drv.is_obj()) {
                            if (drv.has("label")) dr.label = drv.at("label").as_str();
                            if (drv.has("boundary_mod")) dr.boundary_mod = str_to_mat_mod(drv.at("boundary_mod").as_str());
                        } else {
                            dr.label = drv.as_str();
                        }
                        f.datums.push_back(std::move(dr));
                    }
                }
                if (fv.has("lower_datums") && fv.at("lower_datums").is_arr()) {
                    for (const auto& drv : fv.at("lower_datums").as_arr()) {
                        DatumRef dr;
                        if (drv.is_obj()) {
                            if (drv.has("label")) dr.label = drv.at("label").as_str();
                            if (drv.has("boundary_mod")) dr.boundary_mod = str_to_mat_mod(drv.at("boundary_mod").as_str());
                        } else {
                            dr.label = drv.as_str();
                        }
                        f.lower_datums.push_back(std::move(dr));
                    }
                }
                if (fv.has("host_face_tag")) f.host_face_tag = fv.at("host_face_tag").as_str();
                if (fv.has("feature_id")) f.feature_id = static_cast<std::uint32_t>(fv.at("feature_id").as_num());
                if (fv.has("is_feature_of_size")) f.is_feature_of_size = fv.at("is_feature_of_size").as_bool();
                if (fv.has("is_internal_fos")) f.is_internal_fos = fv.at("is_internal_fos").as_bool();
                if (fv.has("nominal_size_mm")) f.nominal_size_mm = fv.at("nominal_size_mm").as_num();
                if (fv.has("tol_plus_mm")) f.tol_plus_mm = fv.at("tol_plus_mm").as_num();
                if (fv.has("tol_minus_mm")) f.tol_minus_mm = fv.at("tol_minus_mm").as_num();
                if (fv.has("actual_size_mm")) f.actual_size_mm = fv.at("actual_size_mm").as_num();
                if (fv.has("anchor_pt")) f.anchor_pt = read_v3(fv.at("anchor_pt"));
                if (fv.has("anchor_normal")) f.anchor_normal = read_v3(fv.at("anchor_normal"));
                if (fv.has("text_offset")) f.text_offset = read_v3(fv.at("text_offset"));
                doc.pmi.fcfs.push_back(std::move(f));
            }
        }
        if (pv.has("dimensions") && pv.at("dimensions").is_arr()) {
            for (const auto& dv : pv.at("dimensions").as_arr()) {
                PmiDimension d;
                if (dv.has("id")) d.id = static_cast<std::uint32_t>(dv.at("id").as_num());
                if (dv.has("name")) d.name = dv.at("name").as_str();
                if (dv.has("kind")) d.kind = str_to_dim_kind(dv.at("kind").as_str());
                if (dv.has("tol_mode")) d.tol_mode = str_to_dim_tol_mode(dv.at("tol_mode").as_str());
                if (dv.has("nominal_mm")) d.nominal_mm = dv.at("nominal_mm").as_num();
                if (dv.has("tol_plus_mm")) d.tol_plus_mm = dv.at("tol_plus_mm").as_num();
                if (dv.has("tol_minus_mm")) d.tol_minus_mm = dv.at("tol_minus_mm").as_num();
                if (dv.has("iso_fit_class")) d.iso_fit_class = dv.at("iso_fit_class").as_str();
                if (dv.has("count_x")) d.count_x = static_cast<std::uint32_t>(dv.at("count_x").as_num());
                if (dv.has("thru")) d.thru = dv.at("thru").as_bool();
                if (dv.has("depth_mm")) d.depth_mm = dv.at("depth_mm").as_num();
                if (dv.has("cbore_dia_mm")) d.cbore_dia_mm = dv.at("cbore_dia_mm").as_num();
                if (dv.has("cbore_depth_mm")) d.cbore_depth_mm = dv.at("cbore_depth_mm").as_num();
                if (dv.has("csink_dia_mm")) d.csink_dia_mm = dv.at("csink_dia_mm").as_num();
                if (dv.has("csink_angle_deg")) d.csink_angle_deg = dv.at("csink_angle_deg").as_num();
                if (dv.has("thread_spec")) d.thread_spec = dv.at("thread_spec").as_str();
                if (dv.has("host_face_tag")) d.host_face_tag = dv.at("host_face_tag").as_str();
                if (dv.has("anchor_pt")) d.anchor_pt = read_v3(dv.at("anchor_pt"));
                if (dv.has("text_offset")) d.text_offset = read_v3(dv.at("text_offset"));
                doc.pmi.dimensions.push_back(std::move(d));
            }
        }
        if (pv.has("surface_finishes") && pv.at("surface_finishes").is_arr()) {
            for (const auto& sv : pv.at("surface_finishes").as_arr()) {
                SurfaceFinishPmi sf;
                if (sv.has("id")) sf.id = static_cast<std::uint32_t>(sv.at("id").as_num());
                if (sv.has("host_face_tag")) sf.host_face_tag = sv.at("host_face_tag").as_str();
                if (sv.has("ra_um")) sf.ra_um = sv.at("ra_um").as_num();
                if (sv.has("rz_um")) sf.rz_um = sv.at("rz_um").as_num();
                if (sv.has("process")) sf.process = sv.at("process").as_str();
                if (sv.has("lay")) sf.lay = sv.at("lay").as_str();
                if (sv.has("anchor_pt")) sf.anchor_pt = read_v3(sv.at("anchor_pt"));
                if (sv.has("text_offset")) sf.text_offset = read_v3(sv.at("text_offset"));
                doc.pmi.surface_finishes.push_back(std::move(sf));
            }
        }
        if (pv.has("saved_views") && pv.at("saved_views").is_arr()) {
            for (const auto& vv : pv.at("saved_views").as_arr()) {
                MbdSavedView v;
                if (vv.has("id")) v.id = static_cast<std::uint32_t>(vv.at("id").as_num());
                if (vv.has("name")) v.name = vv.at("name").as_str();
                if (vv.has("yaw_deg")) v.yaw_deg = vv.at("yaw_deg").as_num();
                if (vv.has("pitch_deg")) v.pitch_deg = vv.at("pitch_deg").as_num();
                if (vv.has("zoom")) v.zoom = vv.at("zoom").as_num();
                if (vv.has("section_enabled")) v.section_enabled = vv.at("section_enabled").as_bool();
                if (vv.has("section_z_mm")) v.section_z_mm = vv.at("section_z_mm").as_num();
                if (vv.has("show_datums")) v.show_datums = vv.at("show_datums").as_bool();
                if (vv.has("show_fcfs")) v.show_fcfs = vv.at("show_fcfs").as_bool();
                if (vv.has("show_dimensions")) v.show_dimensions = vv.at("show_dimensions").as_bool();
                if (vv.has("show_surface_finish")) v.show_surface_finish = vv.at("show_surface_finish").as_bool();
                if (vv.has("visible_fcf_ids") && vv.at("visible_fcf_ids").is_arr()) {
                    for (const auto& iv : vv.at("visible_fcf_ids").as_arr())
                        v.visible_fcf_ids.push_back(static_cast<std::uint32_t>(iv.as_num()));
                }
                doc.pmi.saved_views.push_back(std::move(v));
            }
        }
    }
    return doc;
}

/// Builds a cached ZIP `.tcad` container bundling `project.json`, `cache/model.step`, and `cache/mesh.json`.
inline std::vector<std::uint8_t> export_tcad_zip_bytes(
    const ProjectDocument& doc,
    const std::string& cached_step = "",
    const std::string& cached_mesh_json = "")
{
    std::vector<std::pair<std::string, std::string>> entries;
    entries.emplace_back("project.json", serialize_project_tcad(doc));
    if (!cached_step.empty()) entries.emplace_back("cache/model.step", cached_step);
    if (!cached_mesh_json.empty()) entries.emplace_back("cache/mesh.json", cached_mesh_json);
    return zip_util::build_store_zip(entries);
}

/// Opens either a cached ZIP `.tcad` container (`PK\x03\x04`) or a plain-JSON `.tcad` file transparently.
inline ProjectDocument deserialize_project_tcad_any(const std::string& raw_bytes) {
    if (raw_bytes.empty()) throw std::runtime_error("Project file is empty");
    if (zip_util::is_zip_header(raw_bytes)) {
        return deserialize_project_tcad(zip_util::extract_store_zip_entry(raw_bytes, "project.json"));
    }
    return deserialize_project_tcad(raw_bytes);
}

} // namespace tcad
