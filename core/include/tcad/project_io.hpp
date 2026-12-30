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
};

struct FeatureNode {
    std::uint32_t id{1};
    FeatureType type{FeatureType::BaseExtrude};
    std::string name{"Feature"};
    bool suppressed{false};

    // Workplane (for BaseExtrude / BaseRevolve)
    Vec3 wp_origin{0.0, 0.0, 0.0};
    Vec3 wp_normal{0.0, 0.0, 1.0};

    // Profile polygon (2D xy for extrude/boss/pocket, or (r,z) for revolve)
    std::vector<Vec2> profile_pts;
    bool is_circle_profile{false};
    Vec2 circle_center{0.0, 0.0};
    double radius{5.0};

    // Scalar parameters
    double height_or_depth{10.0};
    double wall_thickness{2.5};
    double corner_radius{0.0};
    bool as_chamfer{false};
    std::vector<std::pair<std::size_t, double>> corner_radii;

    // Target host face selector (for FaceBoss / FacePocket: "CapTop", "CapBottom", "SidePlane:0", "PocketFloor:N", "BossCap:N")
    std::string host_face_tag{"CapTop"};

    // Primitive boolean parameters ("Box" | "Cylinder" | "Cone", "Fuse" | "Cut" | "Intersect")
    std::string prim_kind{"Cylinder"};
    std::string bool_op{"Fuse"};

    // 3D half-space plane clip parameters
    Vec3 clip_origin{0.0, 0.0, 0.0};
    Vec3 clip_normal{1.0, 0.0, 1.0};
};

struct ProjectDocument {
    std::string schema_version{"1.0"};
    std::string name{"TactileCAD_Part"};
    std::string units{"mm"};
    std::vector<FeatureNode> features;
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
          << "      \"clip_origin\": [" << f.clip_origin.x << ", " << f.clip_origin.y << ", " << f.clip_origin.z << "],\n"
          << "      \"clip_normal\": [" << f.clip_normal.x << ", " << f.clip_normal.y << ", " << f.clip_normal.z << "],\n"
          << "      \"profile_pts\": [";
        for (std::size_t k = 0; k < f.profile_pts.size(); ++k) {
            o << (k ? ", " : "") << "[" << f.profile_pts[k].x << ", " << f.profile_pts[k].y << "]";
        }
        o << "],\n      \"corner_radii\": [";
        for (std::size_t k = 0; k < f.corner_radii.size(); ++k) {
            o << (k ? ", " : "") << "[" << f.corner_radii[k].first << ", " << f.corner_radii[k].second << "]";
        }
        o << "]\n    }" << (i + 1 < doc.features.size() ? "," : "") << "\n";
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
        if (fv.has("clip_origin")) f.clip_origin = read_v3(fv.at("clip_origin"));
        if (fv.has("clip_normal")) f.clip_normal = read_v3(fv.at("clip_normal"));
        if (fv.has("profile_pts")) {
            for (const auto& pv : fv.at("profile_pts").as_arr()) f.profile_pts.push_back(read_v2(pv));
        }
        if (fv.has("corner_radii")) {
            for (const auto& rv : fv.at("corner_radii").as_arr()) {
                const auto& a = rv.as_arr();
                f.corner_radii.emplace_back(static_cast<std::size_t>(a[0].as_num()), a[1].as_num());
            }
        }
        doc.features.push_back(std::move(f));
    }
    return doc;
}

} // namespace tcad
