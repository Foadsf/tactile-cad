#pragma once

#include "tcad/project_io.hpp"
#include "tcad/solver.hpp"

#ifdef TCAD_HAS_OCCT
#include "tcad_occt_session.hpp"
#endif

#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace tcad_studio {

struct SketchSolveSummary {
    tcad::ConstraintStatus status{tcad::ConstraintStatus::UnderConstrained};
    std::size_t dof{0};
    int closed_loop_count{0};
    bool has_open_profile{false};
    std::vector<tcad::Vec2> open_endpoints;
    double gap_mm{0.0};
    std::string gap_message;
    std::string dof_label; // Plain language e.g. "3 DOF", "Fully constrained (0 DOF)", "Over-constrained"
};

// Runs the real C++20 Sketch2D solver on SketchData, writes back solved geometry,
// and detects closed loops vs open gaps.
SketchSolveSummary solve_and_analyze_sketch(tcad::SketchData& sk);

// Helpers to build/modify SketchData entities cleanly
std::uint32_t sketch_next_point_id(const tcad::SketchData& sk);
std::uint32_t sketch_next_entity_id(const tcad::SketchData& sk);
std::uint32_t sketch_add_rect(tcad::SketchData& sk, double x, double y, double w, double h, bool dim_size, bool dim_pos);
std::uint32_t sketch_add_circle(tcad::SketchData& sk, double cx, double cy, double r, bool dim_size, bool dim_pos);
std::uint32_t sketch_add_line(tcad::SketchData& sk, double x0, double y0, double x1, double y1, double snap_tol_mm = 1.2);
bool sketch_update_rect(tcad::SketchData& sk, std::uint32_t ent_id, double x, double y, double w, double h, bool dim_size, bool dim_pos);
bool sketch_update_circle(tcad::SketchData& sk, std::uint32_t ent_id, double cx, double cy, double diameter, bool dim_size, bool dim_pos);
bool sketch_delete_entity(tcad::SketchData& sk, std::uint32_t ent_id);

// Windowless parametric CAD Document & Kernel Session (Decision 7: testable without a window).
class DocumentSession {
public:
    DocumentSession();
    ~DocumentSession();

    // Document lifecycle
    void new_empty();
    void load_example(int idx); // 0=Sensor Housing, 1=Turned Flange, 2=Shelled Enclosure
    bool open_tcad(const std::string& path, std::string& err_out);
    bool save_tcad(const std::string& path, std::string& err_out);
    bool import_step(const std::string& path, std::string& err_out);
    bool export_step(const std::string& path, std::string& err_out) const;
    bool export_stl(const std::string& path, std::string& err_out) const;
    bool export_3mf(const std::string& path, std::string& err_out) const;

    // Autosave & recovery
    void set_autosave_dir(const std::string& dir);
    std::string autosave_file_path() const;
    bool has_autosave() const;
    bool write_autosave() const;
    void clear_autosave() const;
    bool recover_autosave(std::string& err_out);

    // Feature commands
    std::uint32_t add_sketch_extrude(const tcad::SketchData& sk, const std::string& op, double depth_mm, const std::string& name);
    bool edit_feature_value(std::uint32_t fid, double new_val, std::string& err_out);
    bool edit_feature_sketch(std::uint32_t fid, const tcad::SketchData& updated_sk, std::string& err_out);
    std::uint32_t add_fillet_or_chamfer(const std::vector<std::string>& edge_refs, double radius_mm, bool as_chamfer);
    std::uint32_t add_push_pull(const std::string& face_ref, double offset_mm);
    std::uint32_t add_shell(const std::vector<std::string>& face_refs, double wall_mm);
    bool delete_feature(std::uint32_t fid);
    bool toggle_suppress(std::uint32_t fid);
    bool rename_feature(std::uint32_t fid, const std::string& new_name);
    void set_rollback(std::size_t count);

    // Undo / Redo
    bool can_undo() const { return !undo_stack_.empty(); }
    bool can_redo() const { return !redo_stack_.empty(); }
    bool undo();
    bool redo();

    // State inspection
    const tcad::ProjectDocument& doc() const { return doc_; }
    tcad::ProjectDocument& doc_mut() { return doc_; }
    bool is_empty() const { return doc_.features.empty(); }
    bool is_dirty() const { return dirty_; }
    const std::string& file_path() const { return file_path_; }
    std::string display_name() const;
    void set_dirty(bool d) { dirty_ = d; }

    void rebuild(double deflection_mm = 0.04);

#ifdef TCAD_HAS_OCCT
    const tcad::OcctBuildOutcome& outcome() const { return occt_.last_outcome(); }
    const tcad::OcctModelSession& occt() const { return occt_; }
    tcad::OcctMeasureResult measure_single(const std::string& ref_a) const { return occt_.measure_single(ref_a); }
    tcad::OcctMeasureResult measure_pair(const std::string& ref_a, const std::string& ref_b) const { return occt_.measure_pair(ref_a, ref_b); }
#endif

private:
    void push_undo();
    std::uint32_t next_feature_id() const;

    tcad::ProjectDocument doc_;
    std::string file_path_;
    std::string autosave_dir_;
    bool dirty_{false};
    std::vector<std::string> undo_stack_;
    std::vector<std::string> redo_stack_;
#ifdef TCAD_HAS_OCCT
    tcad::OcctModelSession occt_;
#endif
};

} // namespace tcad_studio
