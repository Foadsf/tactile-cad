#pragma once

#include "tcad/brep.hpp"
#include "tcad/features.hpp"
#include "tcad/interop.hpp"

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
        if (c == 't') { i_ += 4; return JsonVal{true}; }
        if (c == 'f') { i_ += 5; return JsonVal{false}; }
        if (c == 'n') { i_ += 4; return JsonVal{nullptr}; }
        return JsonVal{parse_num()};
    }
};

// ---------------------------------------------------------------------------
// Editable Parametric Project Document (.tcad v1.0)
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
};

struct FeatureNode {
    std::uint32_t id{1};
    FeatureType type{FeatureType::BaseExtrude};
    std::string name{"Feature"};
    bool suppressed{false};

    // Workplane (for BaseExtrude / BaseRevolve / CustomPlane)
    Vec3 wp_origin{0.0, 0.0, 0.0};
    Vec3 wp_normal{0.0, 0.0, 1.0};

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

    // Loft / Sweep / Pattern / Mirror parameters
    double top_scale{0.65};
    std::vector<Vec3> sweep_path_pts;
    std::uint32_t pattern_count{3};
    double pattern_spacing_mm{24.0};
    Vec3 pattern_axis{1.0, 0.0, 0.0};
    Vec3 pattern_origin{0.0, 0.0, 0.0};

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
    std::string schema_version{"1.1"};
    std::string name{"TactileCAD_Part"};
    std::string units{"mm"};
    std::vector<FeatureNode> features;
    std::vector<BodyInstance> bodies;
    std::vector<AssemblyMate> mates;
    /// Rollback cursor: evaluates features[0..rollback_count). If >= features.size(), evaluates all.
    std::size_t rollback_count{999999};

    FeatureNode* find_feature(std::uint32_t id) {
        for (auto& f : features) if (f.id == id) return &f;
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

    // Apply sequential 3D secondary features (Shell, FaceBoss, FacePocket, PlaneClip3D)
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
            // Evaluate Box/Cylinder/Cone primitive Fuse/Cut on CapTop in pure DCEL
            const std::size_t host_idx = resolve_host_face_index(solid, "CapTop");
            const bool is_cut = (op->bool_op == "Cut");
            const double r = std::max(1.0, op->radius);
            std::vector<ProfileSegment2D> prof = (op->prim_kind == "Box")
                ? make_rect_profile_2d(op->wp_origin.x - r, op->wp_origin.y - r, 2.0 * r, 2.0 * r, 0.0)
                : make_circle_profile_2d({op->wp_origin.x, op->wp_origin.y}, r);
            apply_face_boss_or_pocket(solid, op->id, host_idx, prof, op->height_or_depth, is_cut, chord_tol_mm);
        } else if (op->type == FeatureType::Loft) {
            // Pure DCEL fallback: extrude top-cap loft boss using profile_pts or centered rectangle
            const std::size_t host_idx = resolve_host_face_index(solid, "CapTop");
            std::vector<Vec2> pts = op->profile_pts;
            if (pts.size() < 3) {
                const double r = std::max(2.0, op->radius);
                pts = {{op->wp_origin.x - r, op->wp_origin.y - r},
                       {op->wp_origin.x + r, op->wp_origin.y - r},
                       {op->wp_origin.x + r, op->wp_origin.y + r},
                       {op->wp_origin.x - r, op->wp_origin.y + r}};
            }
            if (polygon_signed_area_2d(pts) < 0.0) std::reverse(pts.begin(), pts.end());
            apply_face_boss_or_pocket(solid, op->id, host_idx, fillet_polygon_corners(pts, {}, false), op->height_or_depth, false, chord_tol_mm);
        } else if (op->type == FeatureType::Sweep) {
            // Pure DCEL fallback: circular boss approximating pipe base on CapTop
            const std::size_t host_idx = resolve_host_face_index(solid, "CapTop");
            const double r = std::max(1.0, op->radius);
            const Vec2 c = op->sweep_path_pts.empty() ? Vec2{op->wp_origin.x, op->wp_origin.y}
                                                      : Vec2{op->sweep_path_pts.front().x, op->sweep_path_pts.front().y};
            apply_face_boss_or_pocket(solid, op->id, host_idx, make_circle_profile_2d(c, r), std::max(2.0, op->height_or_depth), false, chord_tol_mm);
        } else if (op->type == FeatureType::LinearPattern || op->type == FeatureType::CircularPattern || op->type == FeatureType::Mirror) {
            // Pattern/Mirror are evaluated analytically in OpenCASCADE; in DCEL fallback add patterned circular lugs on CapTop if safe
            const std::size_t host_idx = resolve_host_face_index(solid, "CapTop");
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
                        apply_face_boss_or_pocket(solid, op->id * 100u + k, host_idx,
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
    res.mesh_volume_mm3 = res.mesh.mesh_volume_mm3();
    res.mesh_surface_area_mm2 = res.mesh.mesh_surface_area_mm2();
    res.active_feature_count = active_cnt;
    res.solid = std::move(solid);
    return res;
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
          << "      \"pattern_spacing_mm\": " << f.pattern_spacing_mm << ",\n"
          << "      \"pattern_axis\": [" << f.pattern_axis.x << ", " << f.pattern_axis.y << ", " << f.pattern_axis.z << "],\n"
          << "      \"pattern_origin\": [" << f.pattern_origin.x << ", " << f.pattern_origin.y << ", " << f.pattern_origin.z << "],\n"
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
        o << "]\n    }" << (i + 1 < doc.features.size() ? "," : "") << "\n";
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
    o << "  ]\n}\n";
    return o.str();
}

inline ProjectDocument deserialize_project_tcad(const std::string& json_str) {
    JsonParser parser(json_str);
    const JsonVal root = parser.parse();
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
        if (fv.has("pattern_spacing_mm")) f.pattern_spacing_mm = fv.at("pattern_spacing_mm").as_num();
        if (fv.has("pattern_axis")) f.pattern_axis = read_v3(fv.at("pattern_axis"));
        if (fv.has("pattern_origin")) f.pattern_origin = read_v3(fv.at("pattern_origin"));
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
    if (zip_util::is_zip_header(raw_bytes)) {
        return deserialize_project_tcad(zip_util::extract_store_zip_entry(raw_bytes, "project.json"));
    }
    return deserialize_project_tcad(raw_bytes);
}

} // namespace tcad
