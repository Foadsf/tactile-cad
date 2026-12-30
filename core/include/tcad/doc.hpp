#pragma once

#include "tcad/brep.hpp"
#include "tcad/solver.hpp"

#include <atomic>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <variant>
#include <vector>

namespace tcad {

struct OpCreateSketch { std::uint32_t sketch_id{0}; Workplane3D workplane{Workplane3D::xy()}; Sketch2D sketch; std::vector<std::size_t> profile_loop; };
struct OpExtrude { std::uint32_t feature_id{0}, sketch_id{0}; double height_mm{10.0}; };
struct OpDirectPushFace { TopoKey target_face{}; double delta_height_mm{0.0}; };
struct OpFilletCorners { std::uint32_t feature_id{0}; std::vector<std::pair<std::size_t, double>> corner_radii; bool as_chamfer{false}; };
struct OpAddThroughHole { std::uint32_t feature_id{0}; ThroughHoleSpec hole; };
struct OpClipHalfspace { std::uint32_t feature_id{0}; Vec3 plane_origin, plane_normal_outward; };

using CadOp = std::variant<OpCreateSketch, OpExtrude, OpDirectPushFace, OpFilletCorners, OpAddThroughHole, OpClipHalfspace>;

struct SceneSnapshot {
    std::uint64_t generation{0};
    double chord_tol_mm{0.05};
    std::vector<Solid> solids;
    std::vector<TessellatedBody> meshes;
};

class DocumentEngine {
    std::vector<CadOp> op_log_;
    std::size_t cursor_{0};
    std::atomic<std::uint64_t> generation_{0};
    mutable std::mutex snap_mtx_;
    std::shared_ptr<const SceneSnapshot> published_{std::make_shared<SceneSnapshot>()};

public:
    std::shared_ptr<const SceneSnapshot> push_op(CadOp op, double chord_tol_mm = 0.05) {
        op_log_.resize(cursor_);
        op_log_.push_back(std::move(op));
        ++cursor_;
        return rebuild(chord_tol_mm);
    }

    std::shared_ptr<const SceneSnapshot> undo(double chord_tol_mm = 0.05) {
        if (cursor_ > 0) --cursor_;
        return rebuild(chord_tol_mm);
    }

    std::shared_ptr<const SceneSnapshot> redo(double chord_tol_mm = 0.05) {
        if (cursor_ < op_log_.size()) ++cursor_;
        return rebuild(chord_tol_mm);
    }

    std::shared_ptr<const SceneSnapshot> latest_snapshot() const {
        std::lock_guard<std::mutex> lk(snap_mtx_);
        return published_;
    }

    std::shared_ptr<const SceneSnapshot> rebuild(double chord_tol_mm = 0.05) {
        const std::uint64_t my_gen = generation_.fetch_add(1, std::memory_order_acq_rel) + 1;
        struct ResolvedSketch { Workplane3D wp; std::vector<Vec2> poly; };
        std::map<std::uint32_t, ResolvedSketch> sketches;
        struct Recipe {
            std::uint32_t feature_id{0}, sketch_id{0};
            double height_mm{10.0};
            std::vector<std::pair<std::size_t, double>> fillets;
            bool as_chamfer{false};
            std::vector<ThroughHoleSpec> holes;
            std::vector<std::pair<Vec3, Vec3>> clips;
        };
        std::vector<Recipe> recipes;

        for (std::size_t i = 0; i < cursor_; ++i) {
            const auto& op = op_log_[i];
            if (const auto* s = std::get_if<OpCreateSketch>(&op)) {
                Sketch2D solved = s->sketch; (void)solved.solve(80);
                std::vector<Vec2> pts; pts.reserve(s->profile_loop.size());
                for (std::size_t pi : s->profile_loop) pts.push_back(solved.points[pi]);
                if (polygon_signed_area_2d(pts) < 0.0) std::reverse(pts.begin(), pts.end());
                sketches[s->sketch_id] = {s->workplane, std::move(pts)};
            } else if (const auto* ex = std::get_if<OpExtrude>(&op)) {
                recipes.push_back({ex->feature_id, ex->sketch_id, ex->height_mm, {}, false, {}, {}});
            } else if (const auto* dp = std::get_if<OpDirectPushFace>(&op)) {
                for (auto& r : recipes) if (r.feature_id == dp->target_face.feature_id) {
                    if (dp->target_face.origin == OriginKind::CapTop) r.height_mm = std::max(0.5, r.height_mm + dp->delta_height_mm);
                    else if (dp->target_face.origin == OriginKind::CapBottom) r.height_mm = std::max(0.5, r.height_mm - dp->delta_height_mm);
                }
            } else if (const auto* fl = std::get_if<OpFilletCorners>(&op)) {
                for (auto& r : recipes) if (r.feature_id == fl->feature_id) { r.fillets = fl->corner_radii; r.as_chamfer = fl->as_chamfer; }
            } else if (const auto* hl = std::get_if<OpAddThroughHole>(&op)) {
                for (auto& r : recipes) if (r.feature_id == hl->feature_id) r.holes.push_back(hl->hole);
            } else if (const auto* cl = std::get_if<OpClipHalfspace>(&op)) {
                for (auto& r : recipes) if (r.feature_id == cl->feature_id) r.clips.emplace_back(cl->plane_origin, cl->plane_normal_outward);
            }
        }

        auto snap = std::make_shared<SceneSnapshot>();
        snap->generation = my_gen; snap->chord_tol_mm = chord_tol_mm;
        for (const auto& r : recipes) {
            if (generation_.load(std::memory_order_acquire) != my_gen) return latest_snapshot();
            const auto it = sketches.find(r.sketch_id);
            if (it == sketches.end()) throw std::runtime_error("Missing sketch");
            const auto segs = fillet_polygon_corners(it->second.poly, r.fillets, r.as_chamfer);
            Solid solid = extrude_profile_on_workplane(r.feature_id, it->second.wp, segs, r.holes, r.height_mm);
            for (const auto& [po, pn] : r.clips) solid = clip_polyhedral_solid_by_halfspace(solid, r.feature_id, po, pn);
            TessellatedBody mesh = tessellate_solid(solid, chord_tol_mm);
            snap->solids.push_back(std::move(solid));
            snap->meshes.push_back(std::move(mesh));
        }
        if (generation_.load(std::memory_order_acquire) == my_gen) {
            std::lock_guard<std::mutex> lk(snap_mtx_);
            published_ = snap;
        }
        return snap;
    }

    std::string export_primary_step(const std::string& part_name) const {
        auto snap = latest_snapshot();
        if (snap->solids.empty()) return {};
        return export_step_ap242(snap->solids.front(), part_name);
    }
};

} // namespace tcad
