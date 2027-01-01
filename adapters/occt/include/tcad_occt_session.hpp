#pragma once

#include "tcad/project_io.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace tcad {

struct OcctFaceInfo {
    std::uint32_t pick_id{0};
    std::string ref_id;
    bool is_planar{false};
    bool is_cylindrical{false};
    double origin[3]{0.0, 0.0, 0.0};
    double normal[3]{0.0, 0.0, 1.0};
    double u_dir[3]{1.0, 0.0, 0.0};
    double v_dir[3]{0.0, 1.0, 0.0};
    double u_span{0.0};
    double v_span{0.0};
    double centroid[3]{0.0, 0.0, 0.0};
    double area_mm2{0.0};
    double radius_mm{0.0};
    double axis_origin[3]{0.0, 0.0, 0.0};
    double axis_dir[3]{0.0, 0.0, 1.0};
};

struct OcctEdgeInfo {
    std::uint32_t pick_id{0};
    std::string ref_id;
    bool is_linear{false};
    bool is_circular{false};
    double p0[3]{0.0, 0.0, 0.0};
    double p1[3]{0.0, 0.0, 0.0};
    double midpoint[3]{0.0, 0.0, 0.0};
    double length_mm{0.0};
    double radius_mm{0.0};
    double center[3]{0.0, 0.0, 0.0};
};

struct OcctFeatureStatus {
    std::uint32_t feature_id{0};
    bool suppressed{false};
    bool ok{true};
    std::string message;
    std::string warning; // Non-fatal warning e.g. "2 of 4 copies missed the part" (T4)
};

struct OcctPreviewCopy {
    double center[3]{0.0, 0.0, 0.0};
    double radius_mm{4.0};
    bool hits_part{true};
    std::vector<std::array<float, 6>> wire_segs; // [x0,y0,z0, x1,y1,z1]
};

struct OcctEdgeSegment {
    float p0[3]{0.0f, 0.0f, 0.0f};
    float p1[3]{0.0f, 0.0f, 0.0f};
    std::uint32_t pick_id{0};
};

struct OcctDatumPlaneInfo {
    std::uint32_t feature_id{0};
    std::string ref_id;
    std::string name;
    double origin[3]{0.0, 0.0, 0.0};
    double normal[3]{0.0, 0.0, 1.0};
    double u_dir[3]{1.0, 0.0, 0.0};
    double v_dir[3]{0.0, 1.0, 0.0};
    double half_size_mm{40.0};
};

struct OcctBuildOutcome {
    bool has_shape{false};
    bool valid{false};
    bool any_feature_failed{false};
    std::string first_error;
    double volume_mm3{0.0};
    double area_mm2{0.0};
    int solid_count{0};
    int face_count{0};
    int cylindrical_face_count{0};
    int planar_face_count{0};
    int edge_count{0};
    double bbox_min[3]{0.0, 0.0, 0.0};
    double bbox_max[3]{0.0, 0.0, 0.0};

    std::vector<OcctFeatureStatus> feature_statuses;
    std::vector<OcctFaceInfo> faces;
    std::vector<OcctEdgeInfo> edges;
    std::vector<OcctDatumPlaneInfo> datum_planes;

    // Exact tessellation directly from the displayed OCCT TopoDS_Shape
    std::vector<GpuVertex> vertices;
    std::vector<std::uint32_t> indices;
    std::vector<OcctEdgeSegment> edge_segments;
};

struct OcctMeasureResult {
    bool valid{false};
    std::string summary;      // Plain-language headline e.g. "Center-to-Center: 30.000 mm"
    std::string details;      // Secondary details e.g. "Dia 10.000 mm | Min gap 20.000 mm"
    double primary_value{0.0};
    std::string primary_unit{"mm"};
    bool has_points{false};
    double pt_a[3]{0.0, 0.0, 0.0};
    double pt_b[3]{0.0, 0.0, 0.0};
};

// Stateful OpenCASCADE modelling kernel session.
// Holds the live displayed TopoDS_Shape, persistent topological reference map,
// and performs all tessellation, measurement, and STEP/STL/3MF exports from that single shape.
class OcctModelSession {
public:
    OcctModelSession();
    ~OcctModelSession();
    OcctModelSession(const OcctModelSession&) = delete;
    OcctModelSession& operator=(const OcctModelSession&) = delete;

    // Evaluates the parametric ProjectDocument sequentially.
    // On any feature failure, restores the last valid shape, marks that feature with a plain-language reason,
    // and never substitutes demo geometry.
    // Optional progress callback returns false to cancel a long rebuild.
    using ProgressCallback = std::function<bool(int done, int total, const std::string& label)>;
    void set_progress_callback(ProgressCallback cb);
    OcctBuildOutcome evaluate(const ProjectDocument& doc, double deflection_mm = 0.05);

    const OcctBuildOutcome& last_outcome() const;

    // Lookup helpers for current displayed shape
    std::optional<OcctFaceInfo> face_by_pick_id(std::uint32_t pick_id) const;
    std::optional<OcctEdgeInfo> edge_by_pick_id(std::uint32_t pick_id) const;
    std::optional<OcctFaceInfo> face_by_ref(const std::string& ref_id) const;
    std::optional<OcctEdgeInfo> edge_by_ref(const std::string& ref_id) const;
    std::optional<OcctDatumPlaneInfo> datum_plane_by_ref(const std::string& ref_id) const;
    std::string ref_for_pick_id(std::uint32_t pick_id) const;
    std::uint32_t pick_id_for_ref(const std::string& ref_id) const;
    std::uint32_t feature_id_for_ref(const std::string& ref_id) const;
    std::optional<std::pair<Vec3, Vec3>> feature_host_axes(std::uint32_t feature_id) const;
    std::vector<OcctPreviewCopy> preview_pattern_or_mirror(const FeatureNode& preview_fn) const;

    // Exact analytical measurement on the live OCCT shape (1 or 2 entities)
    OcctMeasureResult measure_single(const std::string& ref_a) const;
    OcctMeasureResult measure_pair(const std::string& ref_a, const std::string& ref_b) const;

    // Direct exports from the live OCCT shape / tessellation
    bool export_step(const std::string& step_path, std::string& err_out) const;
    std::string export_step_string(std::string& err_out) const;
    TessellatedBody current_tessellated_body() const;

    // Validate a STEP file before adding it as an ImportStep feature
    static bool validate_step_bytes(const std::string& step_bytes, double& out_vol_mm3, int& out_solids, std::string& err_out);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace tcad
