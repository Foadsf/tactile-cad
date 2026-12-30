#pragma once

#include "tcad/brep.hpp"
#include "tcad/math.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <iomanip>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace tcad {

// ===========================================================================
// Canonical MBD / PMI / GD&T Engine (ASME Y14.5-2018 & ISO 1101 / 5459 / 2692
// / 286 / 1302 / 13715 / 16792 / 2768 / 10303-242 AP242 Semantic PMI)
// ===========================================================================

enum class GdtCharacteristic : std::uint8_t {
    // Form (no datum references permitted)
    Straightness = 0,
    Flatness = 1,
    Circularity = 2,
    Cylindricity = 3,
    // Profile (datum references optional)
    ProfileOfLine = 4,
    ProfileOfSurface = 5,
    // Orientation (datum reference required)
    Perpendicularity = 6,
    Angularity = 7,
    Parallelism = 8,
    // Location (datum reference required)
    Position = 9,
    Concentricity = 10,
    Coaxiality = 11,
    Symmetry = 12,
    // Runout (datum axis required)
    CircularRunout = 13,
    TotalRunout = 14,
};

enum class GdtCategory : std::uint8_t {
    Form = 0,
    Profile = 1,
    Orientation = 2,
    Location = 3,
    Runout = 4,
};

enum class MaterialModifier : std::uint8_t {
    RFS = 0, // Regardless of Feature Size / RMB
    MMC = 1, // Maximum Material Condition (M) / MMB
    LMC = 2, // Least Material Condition (L) / LMB
};

enum class ZoneShape : std::uint8_t {
    None = 0,              // Planar / parallel-plane / non-cylindrical zone
    Diameter = 1,          // Cylindrical zone (dia symbol)
    SphericalDiameter = 2, // Spherical zone (S dia)
};

enum class DatumTargetKind : std::uint8_t {
    None = 0,
    Point = 1,
    Line = 2,
    Circle = 3,
    Rectangle = 4,
    Area = 5,
};

enum class PmiDimKind : std::uint8_t {
    Linear = 0,
    Diameter = 1,
    Radius = 2,
    Angular = 3,
    HoleCallout = 4,
    Depth = 5,
    Chamfer = 6,
};

enum class PmiDimTolMode : std::uint8_t {
    PlusMinus = 0,
    Limits = 1,
    Basic = 2,     // Boxed Theoretically Exact Dimension (TED)
    Reference = 3, // Parenthesized reference dimension
    IsoFit = 4,    // ISO 286 tolerance class (e.g. H7, g6, H7/g6)
};

enum class GdtStandard : std::uint8_t {
    AsmeY14_5_2018 = 0,
    Iso1101_2017 = 1,
};

inline GdtCategory gdt_category(GdtCharacteristic c) {
    switch (c) {
        case GdtCharacteristic::Straightness:
        case GdtCharacteristic::Flatness:
        case GdtCharacteristic::Circularity:
        case GdtCharacteristic::Cylindricity:
            return GdtCategory::Form;
        case GdtCharacteristic::ProfileOfLine:
        case GdtCharacteristic::ProfileOfSurface:
            return GdtCategory::Profile;
        case GdtCharacteristic::Perpendicularity:
        case GdtCharacteristic::Angularity:
        case GdtCharacteristic::Parallelism:
            return GdtCategory::Orientation;
        case GdtCharacteristic::Position:
        case GdtCharacteristic::Concentricity:
        case GdtCharacteristic::Coaxiality:
        case GdtCharacteristic::Symmetry:
            return GdtCategory::Location;
        case GdtCharacteristic::CircularRunout:
        case GdtCharacteristic::TotalRunout:
            return GdtCategory::Runout;
    }
    return GdtCategory::Form;
}

inline const char* gdt_char_name(GdtCharacteristic c) {
    switch (c) {
        case GdtCharacteristic::Straightness:     return "Straightness";
        case GdtCharacteristic::Flatness:         return "Flatness";
        case GdtCharacteristic::Circularity:      return "Circularity";
        case GdtCharacteristic::Cylindricity:     return "Cylindricity";
        case GdtCharacteristic::ProfileOfLine:    return "ProfileOfLine";
        case GdtCharacteristic::ProfileOfSurface: return "ProfileOfSurface";
        case GdtCharacteristic::Perpendicularity: return "Perpendicularity";
        case GdtCharacteristic::Angularity:       return "Angularity";
        case GdtCharacteristic::Parallelism:      return "Parallelism";
        case GdtCharacteristic::Position:         return "Position";
        case GdtCharacteristic::Concentricity:    return "Concentricity";
        case GdtCharacteristic::Coaxiality:       return "Coaxiality";
        case GdtCharacteristic::Symmetry:         return "Symmetry";
        case GdtCharacteristic::CircularRunout:   return "CircularRunout";
        case GdtCharacteristic::TotalRunout:      return "TotalRunout";
    }
    return "Flatness";
}

inline GdtCharacteristic str_to_gdt_char(const std::string& s) {
    if (s == "Straightness") return GdtCharacteristic::Straightness;
    if (s == "Flatness") return GdtCharacteristic::Flatness;
    if (s == "Circularity" || s == "Roundness") return GdtCharacteristic::Circularity;
    if (s == "Cylindricity") return GdtCharacteristic::Cylindricity;
    if (s == "ProfileOfLine") return GdtCharacteristic::ProfileOfLine;
    if (s == "ProfileOfSurface") return GdtCharacteristic::ProfileOfSurface;
    if (s == "Perpendicularity") return GdtCharacteristic::Perpendicularity;
    if (s == "Angularity") return GdtCharacteristic::Angularity;
    if (s == "Parallelism") return GdtCharacteristic::Parallelism;
    if (s == "Position") return GdtCharacteristic::Position;
    if (s == "Concentricity") return GdtCharacteristic::Concentricity;
    if (s == "Coaxiality") return GdtCharacteristic::Coaxiality;
    if (s == "Symmetry") return GdtCharacteristic::Symmetry;
    if (s == "CircularRunout") return GdtCharacteristic::CircularRunout;
    if (s == "TotalRunout") return GdtCharacteristic::TotalRunout;
    return GdtCharacteristic::Flatness;
}

inline const char* gdt_char_glyph(GdtCharacteristic c) {
    switch (c) {
        case GdtCharacteristic::Straightness:     return "\xE2\x8F\xA4"; // U+23E4
        case GdtCharacteristic::Flatness:         return "\xE2\x8F\xA5"; // U+23E5
        case GdtCharacteristic::Circularity:      return "\xE2\x97\x8B"; // U+25CB
        case GdtCharacteristic::Cylindricity:     return "\xE2\x8C\xAD"; // U+232D
        case GdtCharacteristic::ProfileOfLine:    return "\xE2\x8C\x92"; // U+2312
        case GdtCharacteristic::ProfileOfSurface: return "\xE2\x8C\x93"; // U+2313
        case GdtCharacteristic::Perpendicularity: return "\xE2\x8A\xA5"; // U+22A5
        case GdtCharacteristic::Angularity:       return "\xE2\x88\xA0"; // U+2220
        case GdtCharacteristic::Parallelism:      return "\xE2\x88\xA5"; // U+2225
        case GdtCharacteristic::Position:         return "\xE2\x8C\x96"; // U+2316
        case GdtCharacteristic::Concentricity:    return "\xE2\x97\x8E"; // U+25CE
        case GdtCharacteristic::Coaxiality:       return "\xE2\x97\x8E"; // U+25CE
        case GdtCharacteristic::Symmetry:         return "\xE2\x8C\xAF"; // U+232F
        case GdtCharacteristic::CircularRunout:   return "\xE2\x86\x97"; // U+2197
        case GdtCharacteristic::TotalRunout:      return "\xE2\x8C\xB0"; // U+2330
    }
    return "?";
}

inline const char* gdt_char_step_entity(GdtCharacteristic c) {
    switch (c) {
        case GdtCharacteristic::Straightness:     return "STRAIGHTNESS_TOLERANCE";
        case GdtCharacteristic::Flatness:         return "FLATNESS_TOLERANCE";
        case GdtCharacteristic::Circularity:      return "ROUNDNESS_TOLERANCE";
        case GdtCharacteristic::Cylindricity:     return "CYLINDRICITY_TOLERANCE";
        case GdtCharacteristic::ProfileOfLine:    return "LINE_PROFILE_TOLERANCE";
        case GdtCharacteristic::ProfileOfSurface: return "SURFACE_PROFILE_TOLERANCE";
        case GdtCharacteristic::Perpendicularity: return "PERPENDICULARITY_TOLERANCE";
        case GdtCharacteristic::Angularity:       return "ANGULARITY_TOLERANCE";
        case GdtCharacteristic::Parallelism:      return "PARALLELISM_TOLERANCE";
        case GdtCharacteristic::Position:         return "POSITION_TOLERANCE";
        case GdtCharacteristic::Concentricity:    return "CONCENTRICITY_TOLERANCE";
        case GdtCharacteristic::Coaxiality:       return "COAXIALITY_TOLERANCE";
        case GdtCharacteristic::Symmetry:         return "SYMMETRY_TOLERANCE";
        case GdtCharacteristic::CircularRunout:   return "CIRCULAR_RUNOUT_TOLERANCE";
        case GdtCharacteristic::TotalRunout:      return "TOTAL_RUNOUT_TOLERANCE";
    }
    return "FLATNESS_TOLERANCE";
}

inline const char* mat_mod_name(MaterialModifier m) {
    switch (m) {
        case MaterialModifier::RFS: return "RFS";
        case MaterialModifier::MMC: return "MMC";
        case MaterialModifier::LMC: return "LMC";
    }
    return "RFS";
}

inline MaterialModifier str_to_mat_mod(const std::string& s) {
    if (s == "MMC" || s == "M" || s == "MMB") return MaterialModifier::MMC;
    if (s == "LMC" || s == "L" || s == "LMB") return MaterialModifier::LMC;
    return MaterialModifier::RFS;
}

inline const char* mat_mod_glyph(MaterialModifier m) {
    switch (m) {
        case MaterialModifier::MMC: return "\xE2\x93\x82"; // U+24C2 circled M
        case MaterialModifier::LMC: return "\xE2\x93\x81"; // U+24C1 circled L
        case MaterialModifier::RFS: return "";
    }
    return "";
}

inline const char* zone_shape_name(ZoneShape z) {
    switch (z) {
        case ZoneShape::None: return "None";
        case ZoneShape::Diameter: return "Diameter";
        case ZoneShape::SphericalDiameter: return "SphericalDiameter";
    }
    return "None";
}

inline ZoneShape str_to_zone_shape(const std::string& s) {
    if (s == "Diameter" || s == "Cylindrical" || s == "Dia") return ZoneShape::Diameter;
    if (s == "SphericalDiameter" || s == "Spherical") return ZoneShape::SphericalDiameter;
    return ZoneShape::None;
}

inline const char* dim_kind_name(PmiDimKind k) {
    switch (k) {
        case PmiDimKind::Linear:      return "Linear";
        case PmiDimKind::Diameter:    return "Diameter";
        case PmiDimKind::Radius:      return "Radius";
        case PmiDimKind::Angular:     return "Angular";
        case PmiDimKind::HoleCallout: return "HoleCallout";
        case PmiDimKind::Depth:       return "Depth";
        case PmiDimKind::Chamfer:     return "Chamfer";
    }
    return "Linear";
}

inline PmiDimKind str_to_dim_kind(const std::string& s) {
    if (s == "Diameter") return PmiDimKind::Diameter;
    if (s == "Radius") return PmiDimKind::Radius;
    if (s == "Angular") return PmiDimKind::Angular;
    if (s == "HoleCallout") return PmiDimKind::HoleCallout;
    if (s == "Depth") return PmiDimKind::Depth;
    if (s == "Chamfer") return PmiDimKind::Chamfer;
    return PmiDimKind::Linear;
}

inline const char* dim_tol_mode_name(PmiDimTolMode m) {
    switch (m) {
        case PmiDimTolMode::PlusMinus: return "PlusMinus";
        case PmiDimTolMode::Limits:    return "Limits";
        case PmiDimTolMode::Basic:     return "Basic";
        case PmiDimTolMode::Reference: return "Reference";
        case PmiDimTolMode::IsoFit:    return "IsoFit";
    }
    return "PlusMinus";
}

inline PmiDimTolMode str_to_dim_tol_mode(const std::string& s) {
    if (s == "Limits") return PmiDimTolMode::Limits;
    if (s == "Basic") return PmiDimTolMode::Basic;
    if (s == "Reference") return PmiDimTolMode::Reference;
    if (s == "IsoFit") return PmiDimTolMode::IsoFit;
    return PmiDimTolMode::PlusMinus;
}

struct GdtModifierFlags {
    bool projected{false};
    double projected_height_mm{0.0};
    bool free_state{false};
    bool tangent_plane{false};
    bool statistical{false};
    bool unequal_bilateral{false};
    double uz_mm{0.0}; // Material-outward zone shift (ASME (U) / ISO UZ)
    bool all_around{false};
    bool all_over{false};
    bool common_zone{false}; // ISO CZ
    bool independency{false}; // ISO (I) / ASME (I)
    bool envelope{false};     // ISO (E)
};

struct DatumTarget {
    std::string label{"A1"};
    DatumTargetKind kind{DatumTargetKind::Circle};
    Vec3 position{0.0, 0.0, 0.0};
    Vec3 normal{0.0, 0.0, 1.0};
    double size_a_mm{6.0}; // Diameter for Circle, length for Line/Rect
    double size_b_mm{0.0}; // Width for Rect
};

struct DatumFeature {
    std::uint32_t id{1};
    std::string label{"A"};        // Single letter A..Z or compound "A-B"
    std::string host_face_tag{"CapBottom"};
    std::uint32_t feature_id{1};
    bool is_feature_of_size{false};
    bool is_internal_fos{false};
    double nominal_size_mm{0.0};
    double tol_plus_mm{0.0};
    double tol_minus_mm{0.0};
    Vec3 anchor_pt{40.0, 25.0, 0.0};
    Vec3 anchor_normal{0.0, 0.0, -1.0};
    Vec3 text_offset{0.0, -12.0, -8.0};
    std::vector<DatumTarget> targets;
};

struct DatumRef {
    std::string label{"A"}; // May be compound e.g. "A-B"
    MaterialModifier boundary_mod{MaterialModifier::RFS}; // RMB / MMB / LMB
    bool has_custom_dof{false};
    std::array<bool, 6> dof_lock{false, false, false, false, false, false}; // Tx,Ty,Tz,Rx,Ry,Rz
};

struct FeatureControlFrame {
    std::uint32_t id{1};
    std::string name{"FCF"};
    GdtCharacteristic characteristic{GdtCharacteristic::Flatness};
    ZoneShape zone_shape{ZoneShape::None};
    double tolerance_mm{0.05};
    MaterialModifier mat_mod{MaterialModifier::RFS};
    GdtModifierFlags modifiers;
    std::vector<DatumRef> datums; // Up to 3 (Primary, Secondary, Tertiary)

    // Optional Composite / Two-Segment FCF (PLTZF upper + FRTZF lower)
    bool has_lower_segment{false};
    double lower_tolerance_mm{0.0};
    MaterialModifier lower_mat_mod{MaterialModifier::RFS};
    std::vector<DatumRef> lower_datums;

    // Persistent Topological Anchor & Feature-of-Size Linkage
    std::string host_face_tag{"CapTop"};
    std::uint32_t feature_id{1};
    bool is_feature_of_size{false};
    bool is_internal_fos{false};
    double nominal_size_mm{0.0};
    double tol_plus_mm{0.0};
    double tol_minus_mm{0.0};
    double actual_size_mm{0.0}; // 0 -> evaluate at nominal/MMC
    Vec3 anchor_pt{40.0, 25.0, 18.0};
    Vec3 anchor_normal{0.0, 0.0, 1.0};
    Vec3 text_offset{14.0, 10.0, 12.0};
    std::string annotation_plane{"XY"};

    std::string format_fcf() const {
        std::ostringstream o;
        o << std::fixed << std::setprecision(2);
        o << "[" << gdt_char_glyph(characteristic) << " | ";
        if (zone_shape == ZoneShape::Diameter) o << "\xE2\x8C\x80";
        else if (zone_shape == ZoneShape::SphericalDiameter) o << "S\xE2\x8C\x80";
        o << tolerance_mm;
        if (mat_mod != MaterialModifier::RFS) o << " " << mat_mod_glyph(mat_mod);
        if (modifiers.projected) o << " \xE2\x93\x85" << modifiers.projected_height_mm;
        if (modifiers.free_state) o << " \xE2\x92\xBB";
        if (modifiers.tangent_plane) o << " \xE2\x93\x89";
        if (modifiers.unequal_bilateral) o << " \xE2\x93\x8A" << modifiers.uz_mm;
        if (modifiers.common_zone) o << " CZ";
        if (modifiers.statistical) o << " ST";
        for (const auto& d : datums) {
            o << " | " << d.label;
            if (d.boundary_mod != MaterialModifier::RFS) o << " " << mat_mod_glyph(d.boundary_mod);
        }
        o << "]";
        if (has_lower_segment) {
            o << " / [" << gdt_char_glyph(characteristic) << " | ";
            if (zone_shape == ZoneShape::Diameter) o << "\xE2\x8C\x80";
            o << lower_tolerance_mm;
            if (lower_mat_mod != MaterialModifier::RFS) o << " " << mat_mod_glyph(lower_mat_mod);
            for (const auto& d : lower_datums) {
                o << " | " << d.label;
                if (d.boundary_mod != MaterialModifier::RFS) o << " " << mat_mod_glyph(d.boundary_mod);
            }
            o << "]";
        }
        return o.str();
    }
};

struct PmiDimension {
    std::uint32_t id{1};
    std::string name{"Dim"};
    PmiDimKind kind{PmiDimKind::Linear};
    PmiDimTolMode tol_mode{PmiDimTolMode::PlusMinus};
    double nominal_mm{10.0};
    double tol_plus_mm{0.10};
    double tol_minus_mm{-0.10}; // Signed: e.g. -0.05 for +0.05/-0.05, or +0.00 for H7 (+0.015/0.000)
    std::string iso_fit_class;  // e.g. "H7", "g6", "H7/g6"
    std::uint32_t count_x{1};
    bool thru{false};
    double depth_mm{0.0};
    double cbore_dia_mm{0.0};
    double cbore_depth_mm{0.0};
    double csink_dia_mm{0.0};
    double csink_angle_deg{90.0};
    std::string thread_spec;    // e.g. "M6x1-6H"
    std::string host_face_tag{"CapTop"};
    std::uint32_t feature_id{1};
    Vec3 anchor_pt{40.0, 25.0, 18.0};
    Vec3 anchor_normal{0.0, 0.0, 1.0};
    Vec3 text_offset{0.0, 14.0, 10.0};

    std::string format_callout() const {
        std::ostringstream o;
        o << std::fixed << std::setprecision(2);
        if (count_x > 1) o << count_x << "X ";
        if (kind == PmiDimKind::Diameter || kind == PmiDimKind::HoleCallout) o << "\xE2\x8C\x80";
        else if (kind == PmiDimKind::Radius) o << "R";
        if (tol_mode == PmiDimTolMode::Basic) {
            o << "[" << nominal_mm << "]";
        } else if (tol_mode == PmiDimTolMode::Reference) {
            o << "(" << nominal_mm << ")";
        } else if (tol_mode == PmiDimTolMode::IsoFit && !iso_fit_class.empty()) {
            o << nominal_mm << " " << iso_fit_class;
        } else if (tol_mode == PmiDimTolMode::Limits) {
            o << (nominal_mm + tol_plus_mm) << "/" << (nominal_mm + tol_minus_mm);
        } else {
            o << nominal_mm;
            if (std::abs(tol_plus_mm + tol_minus_mm) < 1e-6) {
                o << " \xC2\xB1" << std::abs(tol_plus_mm);
            } else {
                o << " +" << tol_plus_mm << "/" << tol_minus_mm;
            }
        }
        if (kind == PmiDimKind::HoleCallout) {
            if (thru) o << " THRU";
            else if (depth_mm > 0.0) o << " \xE2\x86\xA7" << depth_mm;
            if (cbore_dia_mm > 0.0) o << " \xE2\x8C\xB4\xE2\x8C\x80" << cbore_dia_mm << " \xE2\x86\xA7" << cbore_depth_mm;
            if (csink_dia_mm > 0.0) o << " \xE2\x8C\xB5\xE2\x8C\x80" << csink_dia_mm << "x" << csink_angle_deg << "\xC2\xB0";
            if (!thread_spec.empty()) o << " " << thread_spec;
        }
        return o.str();
    }
};

struct SurfaceFinishPmi {
    std::uint32_t id{1};
    std::string host_face_tag{"CapTop"};
    std::uint32_t feature_id{1};
    double ra_um{1.6};
    double rz_um{6.3};
    std::string process{"Machined"}; // "Machined" | "Ground" | "Lapped" | "Unmachined"
    std::string lay{"="};            // "=", "perp", "X", "M", "C", "R"
    Vec3 anchor_pt{40.0, 25.0, 18.0};
    Vec3 anchor_normal{0.0, 0.0, 1.0};
    Vec3 text_offset{-14.0, 8.0, 10.0};
};

struct EdgeConditionPmi {
    std::uint32_t id{1};
    std::string host_edge_tag{"OuterEdges"};
    double min_mm{-0.3}; // ISO 13715: negative = undercut/chamfer/burr-free, positive = burr/overhang
    double max_mm{-0.1};
    std::string note{"Break sharp edges 0.1-0.3 mm (ISO 13715)"};
};

struct GeneralToleranceSpec {
    GdtStandard standard{GdtStandard::AsmeY14_5_2018};
    std::string iso2768_linear{"m"};    // f, m, c, v
    std::string iso2768_geometric{"K"}; // H, K, L
    double general_profile_mm{0.20};    // ISO 22081 / ASME Y14.5 all-over profile note
    double default_ra_um{3.2};
    std::string material{"Al 6061-T6"};
    std::vector<std::string> general_notes{
        "1. INTERPRET GD&T PER ASME Y14.5-2018 / ISO 1101.",
        "2. UNLESS OTHERWISE SPECIFIED: GENERAL TOLERANCE ISO 2768-mK, ALL-OVER PROFILE 0.20 A|B|C.",
        "3. BREAK ALL SHARP EDGES 0.1-0.3 MM PER ISO 13715."
    };
};

struct MbdSavedView {
    std::uint32_t id{1};
    std::string name{"All PMI"};
    double yaw_deg{38.0};
    double pitch_deg{28.0};
    double zoom{1.0};
    bool section_enabled{false};
    double section_z_mm{11.5};
    bool show_datums{true};
    bool show_fcfs{true};
    bool show_dimensions{true};
    bool show_surface_finish{true};
    std::vector<std::uint32_t> visible_fcf_ids; // empty -> show all when show_fcfs is true
};

struct PmiModel {
    GeneralToleranceSpec general;
    std::vector<DatumFeature> datums;
    std::vector<FeatureControlFrame> fcfs;
    std::vector<PmiDimension> dimensions;
    std::vector<SurfaceFinishPmi> surface_finishes;
    std::vector<EdgeConditionPmi> edge_conditions;
    std::vector<MbdSavedView> saved_views;

    bool empty() const {
        return datums.empty() && fcfs.empty() && dimensions.empty() && surface_finishes.empty();
    }
};

// ===========================================================================
// 1. ISO 286-2 Exact Limits & Fits Calculator
// ===========================================================================
struct Iso286DeviationResult {
    bool valid{false};
    bool is_hole{true};
    std::string code;
    double nominal_mm{0.0};
    int it_grade{7};
    double it_tol_mm{0.0};
    double upper_dev_mm{0.0}; // ES (hole) or es (shaft)
    double lower_dev_mm{0.0}; // EI (hole) or ei (shaft)
    double max_limit_mm{0.0};
    double min_limit_mm{0.0};
};

struct Iso286FitPairResult {
    bool valid{false};
    std::string fit_spec;
    Iso286DeviationResult hole;
    Iso286DeviationResult shaft;
    double min_clearance_mm{0.0}; // >0 clearance, <0 interference
    double max_clearance_mm{0.0};
    std::string fit_type{"Clearance"}; // "Clearance" | "Transition" | "Interference"
};

inline double iso286_geom_mean_mm(double nominal_mm) {
    struct Band { double lo, hi; };
    static constexpr Band kBands[] = {
        {1.0, 3.0}, {3.0, 6.0}, {6.0, 10.0}, {10.0, 18.0}, {18.0, 30.0},
        {30.0, 50.0}, {50.0, 80.0}, {80.0, 120.0}, {120.0, 180.0},
        {180.0, 250.0}, {250.0, 315.0}, {315.0, 400.0}, {400.0, 500.0}
    };
    const double d = std::clamp(nominal_mm, 1.0, 500.0);
    for (const auto& b : kBands) {
        if (d <= b.hi) return std::sqrt(b.lo * b.hi);
    }
    return std::sqrt(400.0 * 500.0);
}

inline double iso286_it_um(double nominal_mm, int grade) {
    const double D = iso286_geom_mean_mm(nominal_mm);
    const double i = 0.45 * std::cbrt(D) + 0.001 * D; // ISO 286-1 standard tolerance factor (um)
    static constexpr double kMult[13] = {
        0.0, 0.0, 0.0, 0.0, 0.0,
        7.0, 10.0, 16.0, 25.0, 40.0, 64.0, 100.0, 160.0 // IT5..IT12
    };
    const int g = std::clamp(grade, 5, 12);
    return std::round(kMult[g] * i);
}

inline Iso286DeviationResult compute_iso286_single(double nominal_mm, const std::string& code) {
    Iso286DeviationResult r;
    r.code = code;
    r.nominal_mm = nominal_mm;
    if (nominal_mm <= 0.0 || code.size() < 2) return r;

    std::size_t idx = 0;
    while (idx < code.size() && std::isalpha(static_cast<unsigned char>(code[idx]))) ++idx;
    if (idx == 0 || idx >= code.size()) return r;
    const std::string letter = code.substr(0, idx);
    const int grade = std::atoi(code.substr(idx).c_str());
    if (grade < 5 || grade > 12) return r;

    r.is_hole = std::isupper(static_cast<unsigned char>(letter[0])) != 0;
    r.it_grade = grade;
    const double D = iso286_geom_mean_mm(nominal_mm);
    const double it_um = iso286_it_um(nominal_mm, grade);
    const double it_mm = it_um * 1e-3;
    r.it_tol_mm = it_mm;

    std::string low = letter;
    for (auto& ch : low) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));

    // ISO 286-1 fundamental deviation formulas for shafts (um)
    double es_um = 0.0;
    double ei_um = 0.0;
    if (low == "h") {
        es_um = 0.0;
        ei_um = -it_um;
    } else if (low == "g") {
        es_um = -std::round(2.5 * std::pow(D, 0.34));
        ei_um = es_um - it_um;
    } else if (low == "f") {
        es_um = -std::round(5.5 * std::pow(D, 0.41));
        ei_um = es_um - it_um;
    } else if (low == "e") {
        es_um = -std::round(11.0 * std::pow(D, 0.41));
        ei_um = es_um - it_um;
    } else if (low == "d") {
        es_um = -std::round(16.0 * std::pow(D, 0.44));
        ei_um = es_um - it_um;
    } else if (low == "js") {
        es_um = 0.5 * it_um;
        ei_um = -0.5 * it_um;
    } else if (low == "k") {
        ei_um = std::round(0.6 * std::cbrt(D));
        es_um = ei_um + it_um;
    } else if (low == "m") {
        const double it7 = iso286_it_um(nominal_mm, 7);
        const double it6 = iso286_it_um(nominal_mm, 6);
        ei_um = it7 - it6;
        es_um = ei_um + it_um;
    } else if (low == "n") {
        ei_um = std::round(5.0 * std::pow(D, 0.34));
        es_um = ei_um + it_um;
    } else if (low == "p") {
        const double it7 = iso286_it_um(nominal_mm, 7);
        ei_um = it7 + std::round(std::pow(D, 0.34));
        es_um = ei_um + it_um;
    } else if (low == "s") {
        const double it8 = iso286_it_um(nominal_mm, 8);
        ei_um = it8 + std::round(0.4 * D);
        es_um = ei_um + it_um;
    } else {
        return r;
    }

    if (r.is_hole) {
        // ISO 286 hole symmetry rule: EI = -es, ES = -ei (general rule)
        r.lower_dev_mm = -es_um * 1e-3;
        r.upper_dev_mm = -ei_um * 1e-3;
    } else {
        r.upper_dev_mm = es_um * 1e-3;
        r.lower_dev_mm = ei_um * 1e-3;
    }
    r.max_limit_mm = nominal_mm + r.upper_dev_mm;
    r.min_limit_mm = nominal_mm + r.lower_dev_mm;
    r.valid = true;
    return r;
}

inline Iso286FitPairResult compute_iso286_fit_pair(double nominal_mm, const std::string& fit_spec) {
    Iso286FitPairResult out;
    out.fit_spec = fit_spec;
    const auto slash = fit_spec.find('/');
    if (slash == std::string::npos) {
        const auto single = compute_iso286_single(nominal_mm, fit_spec);
        if (!single.valid) return out;
        if (single.is_hole) out.hole = single; else out.shaft = single;
        out.valid = true;
        out.fit_type = single.is_hole ? "HoleClass" : "ShaftClass";
        return out;
    }
    out.hole = compute_iso286_single(nominal_mm, fit_spec.substr(0, slash));
    out.shaft = compute_iso286_single(nominal_mm, fit_spec.substr(slash + 1));
    if (!out.hole.valid || !out.shaft.valid) return out;
    out.min_clearance_mm = out.hole.min_limit_mm - out.shaft.max_limit_mm;
    out.max_clearance_mm = out.hole.max_limit_mm - out.shaft.min_limit_mm;
    if (out.min_clearance_mm >= -1e-9) out.fit_type = "Clearance";
    else if (out.max_clearance_mm <= 1e-9) out.fit_type = "Interference";
    else out.fit_type = "Transition";
    out.valid = true;
    return out;
}

// ===========================================================================
// 2. Virtual Condition (VC), Resultant Condition (RC), Inner/Outer Boundary,
//    and Bonus Tolerance (ASME Y14.5-2018 / Cogorno 3e / Fischer 2e)
// ===========================================================================
struct FosBoundaryResult {
    bool valid{false};
    bool is_internal{true};
    MaterialModifier mat_mod{MaterialModifier::RFS};
    double mmc_mm{0.0};
    double lmc_mm{0.0};
    double virtual_condition_mm{0.0};
    double resultant_condition_mm{0.0};
    double inner_boundary_mm{0.0};
    double outer_boundary_mm{0.0};
    double max_bonus_mm{0.0};
    double actual_size_mm{0.0};
    double actual_bonus_mm{0.0};
    double total_gdt_tol_mm{0.0};
};

inline FosBoundaryResult evaluate_fos_boundaries(
    bool is_internal,
    double nominal_mm,
    double tol_plus_mm,
    double tol_minus_mm,
    double gdt_tol_mm,
    MaterialModifier mat_mod,
    double actual_size_mm = 0.0)
{
    FosBoundaryResult r;
    r.is_internal = is_internal;
    r.mat_mod = mat_mod;
    if (nominal_mm <= 0.0) return r;

    const double upper = nominal_mm + tol_plus_mm;
    const double lower = nominal_mm + tol_minus_mm;
    if (upper < lower - 1e-9) return r;
    const double size_tol = std::max(0.0, upper - lower);

    // Internal feature (hole): MMC = smallest hole (lower), LMC = largest hole (upper)
    // External feature (pin):  MMC = largest pin (upper),   LMC = smallest pin (lower)
    r.mmc_mm = is_internal ? lower : upper;
    r.lmc_mm = is_internal ? upper : lower;
    r.actual_size_mm = (actual_size_mm > 0.0) ? std::clamp(actual_size_mm, lower, upper) : nominal_mm;

    if (mat_mod == MaterialModifier::MMC) {
        r.max_bonus_mm = size_tol;
        r.actual_bonus_mm = std::abs(r.actual_size_mm - r.mmc_mm);
        if (is_internal) {
            r.virtual_condition_mm   = r.mmc_mm - gdt_tol_mm;
            r.resultant_condition_mm = r.lmc_mm + gdt_tol_mm + size_tol;
            r.inner_boundary_mm      = r.virtual_condition_mm;
            r.outer_boundary_mm      = r.resultant_condition_mm;
        } else {
            r.virtual_condition_mm   = r.mmc_mm + gdt_tol_mm;
            r.resultant_condition_mm = r.lmc_mm - gdt_tol_mm - size_tol;
            r.inner_boundary_mm      = r.resultant_condition_mm;
            r.outer_boundary_mm      = r.virtual_condition_mm;
        }
    } else if (mat_mod == MaterialModifier::LMC) {
        r.max_bonus_mm = size_tol;
        r.actual_bonus_mm = std::abs(r.actual_size_mm - r.lmc_mm);
        if (is_internal) {
            r.virtual_condition_mm   = r.lmc_mm + gdt_tol_mm;
            r.resultant_condition_mm = r.mmc_mm - gdt_tol_mm - size_tol;
            r.inner_boundary_mm      = r.resultant_condition_mm;
            r.outer_boundary_mm      = r.virtual_condition_mm;
        } else {
            r.virtual_condition_mm   = r.lmc_mm - gdt_tol_mm;
            r.resultant_condition_mm = r.mmc_mm + gdt_tol_mm + size_tol;
            r.inner_boundary_mm      = r.virtual_condition_mm;
            r.outer_boundary_mm      = r.resultant_condition_mm;
        }
    } else {
        // RFS: zero bonus tolerance
        r.max_bonus_mm = 0.0;
        r.actual_bonus_mm = 0.0;
        r.virtual_condition_mm = is_internal ? (r.mmc_mm - gdt_tol_mm) : (r.mmc_mm + gdt_tol_mm);
        r.resultant_condition_mm = is_internal ? (r.lmc_mm + gdt_tol_mm) : (r.lmc_mm - gdt_tol_mm);
        r.inner_boundary_mm = lower - gdt_tol_mm;
        r.outer_boundary_mm = upper + gdt_tol_mm;
    }
    r.total_gdt_tol_mm = gdt_tol_mm + r.actual_bonus_mm;
    r.valid = true;
    return r;
}

// ===========================================================================
// 3. 1D/3D Worst-Case, RSS, and Adjusted RSS (1.5x) Tolerance Stackup Engine
//    (Fischer 2e: Mechanical Tolerance Stackup and Analysis)
// ===========================================================================
struct StackupContributor {
    std::string label;
    double direction_sign{1.0}; // +1 or -1 (or general sensitivity derivative s_i)
    double nominal_mm{0.0};
    double tol_plus_mm{0.05};
    double tol_minus_mm{-0.05}; // Signed
    double gdt_half_tol_mm{0.0}; // Optional equal-bilateral GD&T half-band (pos/2 + bonus/2)
};

struct StackupReport {
    double nominal_mm{0.0};
    double mean_mm{0.0};
    double worst_case_tol_mm{0.0};
    double rss_tol_mm{0.0};
    double adjusted_rss_tol_mm{0.0}; // Fischer 1.5 * RSS
    double wc_min_mm{0.0};
    double wc_max_mm{0.0};
    double rss_min_mm{0.0};
    double rss_max_mm{0.0};
    double adj_rss_min_mm{0.0};
    double adj_rss_max_mm{0.0};
    double cpk_3sigma{0.0};
    std::vector<double> variance_pct;
};

inline StackupReport evaluate_tolerance_stackup(
    const std::vector<StackupContributor>& chain,
    double spec_min_mm = 0.0,
    double spec_max_mm = 0.0)
{
    StackupReport rep;
    double sum_var = 0.0;
    std::vector<double> term_var;
    term_var.reserve(chain.size());
    for (const auto& c : chain) {
        const double mean_shift = 0.5 * (c.tol_plus_mm + c.tol_minus_mm);
        const double half_band = 0.5 * std::abs(c.tol_plus_mm - c.tol_minus_mm) + std::abs(c.gdt_half_tol_mm);
        rep.nominal_mm += c.direction_sign * c.nominal_mm;
        rep.mean_mm += c.direction_sign * (c.nominal_mm + mean_shift);
        const double eff = std::abs(c.direction_sign) * half_band;
        rep.worst_case_tol_mm += eff;
        const double v = eff * eff;
        term_var.push_back(v);
        sum_var += v;
    }
    rep.rss_tol_mm = std::sqrt(sum_var);
    rep.adjusted_rss_tol_mm = 1.5 * rep.rss_tol_mm;
    rep.wc_min_mm = rep.mean_mm - rep.worst_case_tol_mm;
    rep.wc_max_mm = rep.mean_mm + rep.worst_case_tol_mm;
    rep.rss_min_mm = rep.mean_mm - rep.rss_tol_mm;
    rep.rss_max_mm = rep.mean_mm + rep.rss_tol_mm;
    rep.adj_rss_min_mm = rep.mean_mm - rep.adjusted_rss_tol_mm;
    rep.adj_rss_max_mm = rep.mean_mm + rep.adjusted_rss_tol_mm;
    for (double v : term_var) {
        rep.variance_pct.push_back(sum_var > 1e-12 ? (100.0 * v / sum_var) : 0.0);
    }
    if (spec_max_mm > spec_min_mm && rep.rss_tol_mm > 1e-9) {
        const double sigma = rep.rss_tol_mm / 3.0;
        const double cpk_hi = (spec_max_mm - rep.mean_mm) / (3.0 * sigma);
        const double cpk_lo = (rep.mean_mm - spec_min_mm) / (3.0 * sigma);
        rep.cpk_3sigma = std::min(cpk_hi, cpk_lo);
    }
    return rep;
}

// ===========================================================================
// 4. Semantic ASME Y14.5-2018 / ISO 1101 / ISO 5459 GD&T Rule Validator
//    + 3-2-1 Datum Reference Frame DOF Analyzer
// ===========================================================================
struct PmiDiagnostic {
    std::string severity{"error"}; // "error" | "warning"
    std::string code;
    std::uint32_t item_id{0};
    std::string message;
};

struct DrfAnalysis {
    std::string drf_string;
    int constrained_dofs{0}; // 0..6
    std::array<bool, 6> dofs{false, false, false, false, false, false}; // Tx,Ty,Tz,Rx,Ry,Rz
    bool orthogonal_ok{true};
};

struct PmiValidationReport {
    bool valid{true};
    int error_count{0};
    int warning_count{0};
    int fcf_count{0};
    int datum_count{0};
    int dim_count{0};
    std::vector<PmiDiagnostic> diagnostics;
    std::vector<DrfAnalysis> drf_analyses;
};

inline DrfAnalysis analyze_drf_321(
    const std::vector<DatumRef>& refs,
    const std::map<std::string, const DatumFeature*>& datum_map)
{
    DrfAnalysis out;
    std::vector<Vec3> normals;
    for (std::size_t i = 0; i < refs.size(); ++i) {
        if (i) out.drf_string += "|";
        out.drf_string += refs[i].label;
        auto it = datum_map.find(refs[i].label);
        if (it == datum_map.end()) continue;
        const DatumFeature* df = it->second;
        const Vec3 n = df->anchor_normal.norm();
        if (refs[i].has_custom_dof) {
            for (int k = 0; k < 6; ++k) if (refs[i].dof_lock[k]) out.dofs[k] = true;
            continue;
        }
        // Check orthogonality against previously locked datum normals
        for (const auto& prev_n : normals) {
            if (std::abs(prev_n.dot(n)) > 0.995) out.orthogonal_ok = false;
        }
        normals.push_back(n);

        // Standard 3-2-1 kinematic constraint progression:
        // Primary planar datum locks 1 translation + 2 rotations (3 DOF);
        // Primary cylindrical/axis datum locks 2 translations + 2 rotations (4 DOF).
        if (i == 0) {
            if (df->is_feature_of_size) {
                // Axis datum locks 4 DOFs (2 trans perpendicular to axis + 2 rot)
                out.dofs = {true, true, false, true, true, false};
            } else {
                // Primary plane (3-point) locks Tz, Rx, Ry (or corresponding axis)
                if (std::abs(n.z) >= std::abs(n.x) && std::abs(n.z) >= std::abs(n.y)) {
                    out.dofs[2] = true; out.dofs[3] = true; out.dofs[4] = true;
                } else if (std::abs(n.y) >= std::abs(n.x)) {
                    out.dofs[1] = true; out.dofs[3] = true; out.dofs[5] = true;
                } else {
                    out.dofs[0] = true; out.dofs[4] = true; out.dofs[5] = true;
                }
            }
        } else if (i == 1) {
            // Secondary datum locks up to 2 additional DOFs (e.g. Ty + Rz, or Tx + Ty for cylinder)
            if (df->is_feature_of_size) {
                out.dofs[0] = true; out.dofs[1] = true;
            } else {
                if (std::abs(n.y) >= std::abs(n.x) && std::abs(n.y) >= std::abs(n.z)) {
                    out.dofs[1] = true; out.dofs[5] = true;
                } else if (std::abs(n.x) >= std::abs(n.z)) {
                    out.dofs[0] = true; out.dofs[5] = true;
                } else {
                    out.dofs[2] = true; out.dofs[3] = true;
                }
            }
        } else if (i == 2) {
            // Tertiary datum locks remaining 1 DOF
            if (std::abs(n.x) >= std::abs(n.y) && std::abs(n.x) >= std::abs(n.z)) out.dofs[0] = true;
            else if (std::abs(n.y) >= std::abs(n.z)) out.dofs[1] = true;
            else out.dofs[2] = true;
            out.dofs[5] = true;
        }
    }
    for (bool b : out.dofs) if (b) ++out.constrained_dofs;
    return out;
}

inline PmiValidationReport validate_pmi_model(const PmiModel& model) {
    PmiValidationReport rep;
    rep.fcf_count = static_cast<int>(model.fcfs.size());
    rep.datum_count = static_cast<int>(model.datums.size());
    rep.dim_count = static_cast<int>(model.dimensions.size());

    auto add_err = [&](const std::string& code, std::uint32_t id, const std::string& msg) {
        rep.diagnostics.push_back({"error", code, id, msg});
        ++rep.error_count;
        rep.valid = false;
    };
    auto add_warn = [&](const std::string& code, std::uint32_t id, const std::string& msg) {
        rep.diagnostics.push_back({"warning", code, id, msg});
        ++rep.warning_count;
    };

    std::map<std::string, const DatumFeature*> datum_map;
    for (const auto& d : model.datums) {
        if (d.label.empty()) {
            add_err("GDT_E01", d.id, "Datum label cannot be empty.");
            continue;
        }
        if (datum_map.count(d.label)) {
            add_err("GDT_E02", d.id, "Duplicate datum label '" + d.label + "'.");
        }
        datum_map[d.label] = &d;
        // Validate forbidden ISO/ASME datum letters I, O, Q
        if (d.label == "I" || d.label == "O" || d.label == "Q") {
            add_warn("GDT_W01", d.id, "ASME Y14.5 discourages datum letters I, O, and Q ('" + d.label + "').");
        }
    }

    for (const auto& f : model.fcfs) {
        const auto cat = gdt_category(f.characteristic);
        if (f.tolerance_mm <= 0.0) {
            add_err("GDT_E03", f.id, "Tolerance value must be strictly positive.");
        }
        // Rule 1: Form tolerances MUST NOT reference any datum
        if (cat == GdtCategory::Form && !f.datums.empty()) {
            add_err("GDT_E04", f.id, std::string(gdt_char_name(f.characteristic)) + " is a Form tolerance and cannot reference a datum.");
        }
        // Rule 2: Orientation, Location, and Runout MUST reference at least one datum
        if ((cat == GdtCategory::Orientation || cat == GdtCategory::Location || cat == GdtCategory::Runout) && f.datums.empty()) {
            add_err("GDT_E05", f.id, std::string(gdt_char_name(f.characteristic)) + " requires at least one datum reference.");
        }
        // Rule 3: MMC / LMC modifiers are only legal on Features of Size (FOS)
        if ((f.mat_mod == MaterialModifier::MMC || f.mat_mod == MaterialModifier::LMC) && !f.is_feature_of_size) {
            add_err("GDT_E06", f.id, "Material condition modifier (M)/(L) requires a Feature of Size (FOS).");
        }
        // Rule 4: Runout cannot use MMC or LMC (RFS only per ASME Y14.5 & ISO 1101)
        if (cat == GdtCategory::Runout && f.mat_mod != MaterialModifier::RFS) {
            add_err("GDT_E07", f.id, "Runout tolerances apply RFS only; (M)/(L) modifiers are illegal.");
        }
        // Rule 5: Flatness / Circularity / Cylindricity / Runout cannot have a cylindrical diameter zone modifier
        if ((f.characteristic == GdtCharacteristic::Flatness ||
             f.characteristic == GdtCharacteristic::Circularity ||
             f.characteristic == GdtCharacteristic::Cylindricity ||
             cat == GdtCategory::Runout) &&
            f.zone_shape != ZoneShape::None)
        {
            add_err("GDT_E08", f.id, std::string(gdt_char_name(f.characteristic)) + " cannot specify a diameter zone modifier.");
        }
        // Rule 6: Unequal bilateral (U) / UZ check
        if (f.modifiers.unequal_bilateral && cat != GdtCategory::Profile) {
            add_err("GDT_E09", f.id, "Unequal bilateral modifier (U)/UZ is only valid for Profile tolerances.");
        }
        if (f.modifiers.unequal_bilateral && (f.modifiers.uz_mm < 0.0 || f.modifiers.uz_mm > f.tolerance_mm + 1e-9)) {
            add_err("GDT_E10", f.id, "Unequal bilateral value must lie within [0, tolerance].");
        }
        // Rule 7: Projected tolerance zone height > 0
        if (f.modifiers.projected && f.modifiers.projected_height_mm <= 0.0) {
            add_err("GDT_E11", f.id, "Projected tolerance zone (P) requires positive projected height.");
        }
        // Rule 8: DRF validation (unique, defined, orthogonal)
        if (!f.datums.empty()) {
            std::set<std::string> seen;
            for (const auto& dr : f.datums) {
                if (seen.count(dr.label)) {
                    add_err("GDT_E12", f.id, "Datum '" + dr.label + "' repeated inside the same DRF.");
                }
                seen.insert(dr.label);
                // Allow compound "A-B" if both constituents exist
                const auto dash = dr.label.find('-');
                if (dash == std::string::npos) {
                    if (!datum_map.count(dr.label)) {
                        add_err("GDT_E13", f.id, "Undefined datum reference '" + dr.label + "'.");
                    } else if ((dr.boundary_mod == MaterialModifier::MMC || dr.boundary_mod == MaterialModifier::LMC) &&
                               !datum_map[dr.label]->is_feature_of_size)
                    {
                        add_err("GDT_E14", f.id, "Datum boundary modifier (M)/(L) on non-FOS planar datum '" + dr.label + "'.");
                    }
                } else {
                    const std::string a = dr.label.substr(0, dash);
                    const std::string b = dr.label.substr(dash + 1);
                    if (!datum_map.count(a) || !datum_map.count(b)) {
                        add_err("GDT_E13", f.id, "Compound datum '" + dr.label + "' references an undefined datum.");
                    }
                }
            }
            const auto drf = analyze_drf_321(f.datums, datum_map);
            if (!drf.orthogonal_ok) {
                add_err("GDT_E15", f.id, "Parallel datum normals in DRF '" + drf.drf_string + "' (rank-deficient datum frame).");
            }
            rep.drf_analyses.push_back(drf);
        }
        // Rule 9: Composite FCF checks (ASME Y14.5-2018 Clause 10.4.4)
        if (f.has_lower_segment) {
            if (f.lower_tolerance_mm <= 0.0 || f.lower_tolerance_mm >= f.tolerance_mm) {
                add_err("GDT_E16", f.id, "Composite FCF lower segment tolerance must be strictly smaller than upper segment.");
            }
            if (f.lower_datums.size() > f.datums.size()) {
                add_err("GDT_E17", f.id, "Composite FCF lower segment cannot reference more datums than upper segment.");
            } else {
                for (std::size_t k = 0; k < f.lower_datums.size(); ++k) {
                    if (f.lower_datums[k].label != f.datums[k].label) {
                        add_err("GDT_E18", f.id, "Composite FCF lower datums must repeat upper datums in the same precedence order.");
                    }
                }
            }
        }
    }
    return rep;
}

// ===========================================================================
// 5. Live B-Rep Mesh Geometric Conformance Evaluator
// ===========================================================================
struct PmiConformanceItem {
    std::uint32_t fcf_id{0};
    std::string label;
    double measured_dev_mm{0.0};
    double allowable_tol_mm{0.0};
    double bonus_mm{0.0};
    bool pass{true};
    std::size_t sampled_vertices{0};
};

inline std::vector<PmiConformanceItem> evaluate_pmi_conformance(
    const PmiModel& model,
    const TessellatedBody& mesh)
{
    std::vector<PmiConformanceItem> out;
    std::map<std::string, const DatumFeature*> dmap;
    for (const auto& d : model.datums) dmap[d.label] = &d;

    for (const auto& f : model.fcfs) {
        PmiConformanceItem item;
        item.fcf_id = f.id;
        item.label = f.name + " " + f.format_fcf();
        double bonus = 0.0;
        if (f.is_feature_of_size && f.nominal_size_mm > 0.0) {
            const auto fb = evaluate_fos_boundaries(
                f.is_internal_fos, f.nominal_size_mm, f.tol_plus_mm, f.tol_minus_mm,
                f.tolerance_mm, f.mat_mod, f.actual_size_mm);
            if (fb.valid) bonus = fb.actual_bonus_mm;
        }
        item.bonus_mm = bonus;
        item.allowable_tol_mm = f.tolerance_mm + bonus;

        const Vec3 fn = f.anchor_normal.norm();
        // Gather mesh vertices belonging to the anchored surface (planar normal match near anchor_pt,
        // or cylindrical vertices within radius of anchor axis for hole/boss features)
        std::vector<Vec3> pts;
        if (f.is_feature_of_size && f.nominal_size_mm > 0.0) {
            const double r_nom = 0.5 * f.nominal_size_mm;
            for (const auto& v : mesh.vertices) {
                const Vec3 n{v.normal[0], v.normal[1], v.normal[2]};
                if (std::abs(n.dot(fn)) > 0.25) continue; // Only cylindrical wall vertices, not flat caps
                const Vec3 p{v.position[0], v.position[1], v.position[2]};
                const Vec3 rel = p - f.anchor_pt;
                const Vec3 radial = rel - fn * rel.dot(fn);
                const double r = radial.len();
                if (std::abs(r - r_nom) < std::max(0.35, 0.12 * r_nom)) {
                    pts.push_back(p);
                }
            }
        } else {
            for (const auto& v : mesh.vertices) {
                const Vec3 n{v.normal[0], v.normal[1], v.normal[2]};
                const Vec3 p{v.position[0], v.position[1], v.position[2]};
                if (n.dot(fn) > 0.985 && std::abs((p - f.anchor_pt).dot(fn)) < 0.75) {
                    pts.push_back(p);
                }
            }
        }
        item.sampled_vertices = pts.size();

        if (!pts.empty()) {
            if (f.characteristic == GdtCharacteristic::Flatness ||
                f.characteristic == GdtCharacteristic::Parallelism ||
                f.characteristic == GdtCharacteristic::Perpendicularity ||
                f.characteristic == GdtCharacteristic::ProfileOfSurface)
            {
                Vec3 ref_n = fn;
                if ((f.characteristic == GdtCharacteristic::Parallelism) && !f.datums.empty() && dmap.count(f.datums[0].label)) {
                    ref_n = dmap[f.datums[0].label]->anchor_normal.norm();
                }
                double lo = 1e18, hi = -1e18;
                for (const auto& p : pts) {
                    const double d = (p - f.anchor_pt).dot(ref_n);
                    lo = std::min(lo, d);
                    hi = std::max(hi, d);
                }
                item.measured_dev_mm = hi - lo;
            } else if (f.characteristic == GdtCharacteristic::Cylindricity ||
                       f.characteristic == GdtCharacteristic::Circularity ||
                       f.characteristic == GdtCharacteristic::CircularRunout ||
                       f.characteristic == GdtCharacteristic::TotalRunout)
            {
                double r_lo = 1e18, r_hi = -1e18;
                for (const auto& p : pts) {
                    const Vec3 rel = p - f.anchor_pt;
                    const double r = (rel - fn * rel.dot(fn)).len();
                    r_lo = std::min(r_lo, r);
                    r_hi = std::max(r_hi, r);
                }
                item.measured_dev_mm = r_hi - r_lo;
            } else if (f.characteristic == GdtCharacteristic::Position ||
                       f.characteristic == GdtCharacteristic::Concentricity ||
                       f.characteristic == GdtCharacteristic::Coaxiality)
            {
                // Deduplicate seam vertices before computing radial axis centroid -> 2 * radial_error
                std::vector<Vec3> uniq;
                uniq.reserve(pts.size());
                for (const auto& p : pts) {
                    bool dup = false;
                    for (const auto& q : uniq) {
                        if ((p - q).len_sq() < 1e-8) { dup = true; break; }
                    }
                    if (!dup) uniq.push_back(p);
                }
                Vec3 c{0.0, 0.0, 0.0};
                for (const auto& p : uniq) c = c + p;
                c = c * (1.0 / static_cast<double>(uniq.size()));
                const Vec3 rel = c - f.anchor_pt;
                const double radial_err = (rel - fn * rel.dot(fn)).len();
                item.measured_dev_mm = 2.0 * radial_err;
            }
        }
        item.pass = (item.measured_dev_mm <= item.allowable_tol_mm + 1e-6);
        out.push_back(std::move(item));
    }
    return out;
}

// ===========================================================================
// 6. Comprehensive Default MBD/PMI Definitions for Built-in Engineering Parts
// ===========================================================================
inline PmiModel make_default_pmi_sensor_housing() {
    PmiModel m;
    m.general.material = "Al 6061-T6";
    m.general.iso2768_linear = "m";
    m.general.iso2768_geometric = "K";

    // Full 3-2-1 Datum Reference Frame: A (Bottom seating face), B (Front datum wall), C (Left datum wall)
    DatumFeature da;
    da.id = 1; da.label = "A"; da.host_face_tag = "CapBottom"; da.feature_id = 1;
    da.anchor_pt = {40.0, 25.0, 0.0}; da.anchor_normal = {0.0, 0.0, -1.0}; da.text_offset = {0.0, -14.0, -10.0};
    da.targets = {
        {"A1", DatumTargetKind::Circle, {12.0, 10.0, 0.0}, {0.0, 0.0, -1.0}, 6.0, 0.0},
        {"A2", DatumTargetKind::Circle, {68.0, 10.0, 0.0}, {0.0, 0.0, -1.0}, 6.0, 0.0},
        {"A3", DatumTargetKind::Circle, {40.0, 42.0, 0.0}, {0.0, 0.0, -1.0}, 6.0, 0.0},
    };
    DatumFeature db;
    db.id = 2; db.label = "B"; db.host_face_tag = "SidePlane:0"; db.feature_id = 1;
    db.anchor_pt = {40.0, 0.0, 9.0}; db.anchor_normal = {0.0, -1.0, 0.0}; db.text_offset = {0.0, -14.0, 4.0};
    DatumFeature dc;
    dc.id = 3; dc.label = "C"; dc.host_face_tag = "SidePlane:3"; dc.feature_id = 1;
    dc.anchor_pt = {0.0, 25.0, 9.0}; dc.anchor_normal = {-1.0, 0.0, 0.0}; dc.text_offset = {-16.0, 0.0, 4.0};
    m.datums = {da, db, dc};

    // FCF #1: Primary Datum A Flatness 0.05
    FeatureControlFrame f1;
    f1.id = 1; f1.name = "Base Flatness"; f1.characteristic = GdtCharacteristic::Flatness;
    f1.zone_shape = ZoneShape::None; f1.tolerance_mm = 0.05;
    f1.host_face_tag = "CapBottom"; f1.feature_id = 1;
    f1.anchor_pt = {40.0, 25.0, 0.0}; f1.anchor_normal = {0.0, 0.0, -1.0}; f1.text_offset = {18.0, -10.0, -10.0};

    // FCF #2: Datum B Perpendicularity 0.05 | A
    FeatureControlFrame f2;
    f2.id = 2; f2.name = "Front Wall Perp"; f2.characteristic = GdtCharacteristic::Perpendicularity;
    f2.zone_shape = ZoneShape::None; f2.tolerance_mm = 0.05;
    f2.datums = {{"A", MaterialModifier::RFS}};
    f2.host_face_tag = "SidePlane:0"; f2.feature_id = 1;
    f2.anchor_pt = {40.0, 0.0, 9.0}; f2.anchor_normal = {0.0, -1.0, 0.0}; f2.text_offset = {14.0, -14.0, 6.0};

    // FCF #3: Top Sealing Face Parallelism 0.08 | A
    FeatureControlFrame f3;
    f3.id = 3; f3.name = "Top Cap Parallelism"; f3.characteristic = GdtCharacteristic::Parallelism;
    f3.zone_shape = ZoneShape::None; f3.tolerance_mm = 0.08;
    f3.datums = {{"A", MaterialModifier::RFS}};
    f3.host_face_tag = "CapTop"; f3.feature_id = 1;
    f3.anchor_pt = {62.0, 38.0, 18.0}; f3.anchor_normal = {0.0, 0.0, 1.0}; f3.text_offset = {14.0, 12.0, 12.0};

    // FCF #4: 2X Mounting Bores True Position (Composite FCF) dia 0.15 (M) | A | B | C  /  dia 0.05 (M) | A
    FeatureControlFrame f4;
    f4.id = 4; f4.name = "2X Mount Bore Position"; f4.characteristic = GdtCharacteristic::Position;
    f4.zone_shape = ZoneShape::Diameter; f4.tolerance_mm = 0.15; f4.mat_mod = MaterialModifier::MMC;
    f4.datums = {{"A", MaterialModifier::RFS}, {"B", MaterialModifier::RFS}, {"C", MaterialModifier::RFS}};
    f4.has_lower_segment = true; f4.lower_tolerance_mm = 0.05; f4.lower_mat_mod = MaterialModifier::MMC;
    f4.lower_datums = {{"A", MaterialModifier::RFS}};
    f4.host_face_tag = "Hole:3"; f4.feature_id = 3;
    f4.is_feature_of_size = true; f4.is_internal_fos = true;
    f4.nominal_size_mm = 8.0; f4.tol_plus_mm = 0.015; f4.tol_minus_mm = 0.0; f4.actual_size_mm = 8.008;
    f4.anchor_pt = {12.0, 25.0, 18.0}; f4.anchor_normal = {0.0, 0.0, 1.0}; f4.text_offset = {-20.0, 14.0, 14.0};

    // FCF #5: Standoff Pin Cylindricity 0.03
    FeatureControlFrame f5;
    f5.id = 5; f5.name = "PCB Pin Cylindricity"; f5.characteristic = GdtCharacteristic::Cylindricity;
    f5.zone_shape = ZoneShape::None; f5.tolerance_mm = 0.03;
    f5.host_face_tag = "BossCap:6"; f5.feature_id = 6;
    f5.is_feature_of_size = true; f5.is_internal_fos = false;
    f5.nominal_size_mm = 7.0; f5.tol_plus_mm = -0.005; f5.tol_minus_mm = -0.014; f5.actual_size_mm = 6.990;
    f5.anchor_pt = {40.0, 25.0, 15.0}; f5.anchor_normal = {0.0, 0.0, 1.0}; f5.text_offset = {0.0, 18.0, 16.0};

    // FCF #6: Pocket Cavity Surface Profile 0.12 | A | B | C
    FeatureControlFrame f6;
    f6.id = 6; f6.name = "PCB Cavity Profile"; f6.characteristic = GdtCharacteristic::ProfileOfSurface;
    f6.zone_shape = ZoneShape::None; f6.tolerance_mm = 0.12;
    f6.modifiers.all_around = true;
    f6.datums = {{"A", MaterialModifier::RFS}, {"B", MaterialModifier::RFS}, {"C", MaterialModifier::RFS}};
    f6.host_face_tag = "PocketFloor:5"; f6.feature_id = 5;
    f6.anchor_pt = {40.0, 12.0, 10.0}; f6.anchor_normal = {0.0, 0.0, 1.0}; f6.text_offset = {18.0, -14.0, 14.0};

    m.fcfs = {f1, f2, f3, f4, f5, f6};

    // Dimensional PMI & Hole Callouts
    PmiDimension d1;
    d1.id = 1; d1.name = "Overall Length"; d1.kind = PmiDimKind::Linear; d1.tol_mode = PmiDimTolMode::PlusMinus;
    d1.nominal_mm = 80.0; d1.tol_plus_mm = 0.10; d1.tol_minus_mm = -0.10;
    d1.host_face_tag = "CapTop"; d1.anchor_pt = {40.0, 50.0, 18.0}; d1.text_offset = {0.0, 12.0, 6.0};

    PmiDimension d2;
    d2.id = 2; d2.name = "Housing Height"; d2.kind = PmiDimKind::Linear; d2.tol_mode = PmiDimTolMode::PlusMinus;
    d2.nominal_mm = 18.0; d2.tol_plus_mm = 0.05; d2.tol_minus_mm = -0.05;
    d2.host_face_tag = "SidePlane:1"; d2.anchor_pt = {80.0, 25.0, 9.0}; d2.text_offset = {14.0, 0.0, 4.0};

    PmiDimension d3;
    d3.id = 3; d3.name = "Mount Bore Callout"; d3.kind = PmiDimKind::HoleCallout; d3.tol_mode = PmiDimTolMode::IsoFit;
    d3.nominal_mm = 8.0; d3.tol_plus_mm = 0.015; d3.tol_minus_mm = 0.0; d3.iso_fit_class = "H7";
    d3.count_x = 2; d3.thru = true;
    d3.host_face_tag = "Hole:4"; d3.feature_id = 4; d3.anchor_pt = {68.0, 25.0, 18.0}; d3.text_offset = {16.0, 12.0, 12.0};

    PmiDimension d4;
    d4.id = 4; d4.name = "Bore Pitch Basic"; d4.kind = PmiDimKind::Linear; d4.tol_mode = PmiDimTolMode::Basic;
    d4.nominal_mm = 56.0; d4.tol_plus_mm = 0.0; d4.tol_minus_mm = 0.0;
    d4.host_face_tag = "CapTop"; d4.anchor_pt = {40.0, 25.0, 18.0}; d4.text_offset = {0.0, -14.0, 10.0};

    PmiDimension d5;
    d5.id = 5; d5.name = "Standoff Pin Fit"; d5.kind = PmiDimKind::Diameter; d5.tol_mode = PmiDimTolMode::IsoFit;
    d5.nominal_mm = 7.0; d5.tol_plus_mm = -0.005; d5.tol_minus_mm = -0.014; d5.iso_fit_class = "g6";
    d5.host_face_tag = "BossCap:6"; d5.feature_id = 6; d5.anchor_pt = {40.0, 25.0, 15.0}; d5.text_offset = {-16.0, -12.0, 12.0};

    m.dimensions = {d1, d2, d3, d4, d5};

    // Surface Texture & Edge Conditions
    SurfaceFinishPmi sf1;
    sf1.id = 1; sf1.host_face_tag = "CapTop"; sf1.ra_um = 1.6; sf1.rz_um = 6.3; sf1.process = "Machined"; sf1.lay = "=";
    sf1.anchor_pt = {20.0, 42.0, 18.0}; sf1.anchor_normal = {0.0, 0.0, 1.0}; sf1.text_offset = {-10.0, 10.0, 10.0};

    SurfaceFinishPmi sf2;
    sf2.id = 2; sf2.host_face_tag = "CapBottom"; sf2.ra_um = 0.8; sf2.rz_um = 3.2; sf2.process = "Ground"; sf2.lay = "X";
    sf2.anchor_pt = {60.0, 10.0, 0.0}; sf2.anchor_normal = {0.0, 0.0, -1.0}; sf2.text_offset = {10.0, -10.0, -8.0};
    m.surface_finishes = {sf1, sf2};
    m.edge_conditions = {{1, "OuterEdges", -0.3, -0.1, "Break sharp edges 0.1-0.3 mm (ISO 13715)"}};

    // ISO 16792 MBD Saved Views
    m.saved_views = {
        {1, "All PMI",        38.0, 28.0, 1.0, false, 11.5, true, true, true, true, {}},
        {2, "Datums A|B|C",   32.0, 18.0, 1.05, false, 11.5, true, true, false, false, {1, 2, 3}},
        {3, "Critical Holes",  0.0, 88.0, 1.15, false, 11.5, true, true, true, false, {4, 5}},
        {4, "Section & Surf", 45.0, 24.0, 1.05, true,  12.0, false, true, false, true, {3, 6}},
        {5, "Clean Model",    38.0, 28.0, 1.0, false, 11.5, false, false, false, false, {}},
    };
    return m;
}

inline PmiModel make_default_pmi_turned_flange() {
    PmiModel m;
    m.general.material = "SS 316L";
    DatumFeature da;
    da.id = 1; da.label = "A"; da.host_face_tag = "CapBottom"; da.feature_id = 1;
    da.anchor_pt = {0.0, 0.0, 0.0}; da.anchor_normal = {0.0, 0.0, -1.0}; da.text_offset = {22.0, 0.0, -8.0};
    DatumFeature db;
    db.id = 2; db.label = "B"; db.host_face_tag = "BoreAxis"; db.feature_id = 1;
    db.is_feature_of_size = true; db.is_internal_fos = true; db.nominal_size_mm = 20.0; db.tol_plus_mm = 0.021; db.tol_minus_mm = 0.0;
    db.anchor_pt = {0.0, 0.0, 11.0}; db.anchor_normal = {0.0, 0.0, 1.0}; db.text_offset = {-20.0, 10.0, 12.0};
    m.datums = {da, db};

    FeatureControlFrame f1;
    f1.id = 1; f1.name = "Bore Cylindricity"; f1.characteristic = GdtCharacteristic::Cylindricity;
    f1.tolerance_mm = 0.015; f1.host_face_tag = "BoreAxis"; f1.is_feature_of_size = true; f1.is_internal_fos = true;
    f1.nominal_size_mm = 20.0; f1.tol_plus_mm = 0.021; f1.tol_minus_mm = 0.0;
    f1.anchor_pt = {10.0, 0.0, 22.0}; f1.anchor_normal = {0.0, 0.0, 1.0}; f1.text_offset = {14.0, 12.0, 10.0};

    FeatureControlFrame f2;
    f2.id = 2; f2.name = "OD Total Runout"; f2.characteristic = GdtCharacteristic::TotalRunout;
    f2.tolerance_mm = 0.04; f2.datums = {{"B", MaterialModifier::RFS}, {"A", MaterialModifier::RFS}};
    f2.host_face_tag = "OuterOD"; f2.anchor_pt = {32.0, 0.0, 3.0}; f2.anchor_normal = {1.0, 0.0, 0.0}; f2.text_offset = {16.0, 0.0, 12.0};

    FeatureControlFrame f3;
    f3.id = 3; f3.name = "Neck Coaxiality"; f3.characteristic = GdtCharacteristic::Coaxiality;
    f3.zone_shape = ZoneShape::Diameter; f3.tolerance_mm = 0.03; f3.datums = {{"B", MaterialModifier::RFS}};
    f3.host_face_tag = "NeckOD"; f3.anchor_pt = {18.0, 0.0, 22.0}; f3.anchor_normal = {0.0, 0.0, 1.0}; f3.text_offset = {-16.0, -14.0, 12.0};

    m.fcfs = {f1, f2, f3};

    PmiDimension d1;
    d1.id = 1; d1.name = "Bore Diameter"; d1.kind = PmiDimKind::Diameter; d1.tol_mode = PmiDimTolMode::IsoFit;
    d1.nominal_mm = 20.0; d1.tol_plus_mm = 0.021; d1.tol_minus_mm = 0.0; d1.iso_fit_class = "H7";
    d1.host_face_tag = "BoreAxis"; d1.anchor_pt = {0.0, 10.0, 22.0}; d1.text_offset = {0.0, 16.0, 10.0};
    m.dimensions = {d1};
    m.surface_finishes = {{1, "CapBottom", 1, 0.8, 3.2, "Turned", "C", {22.0, 0.0, 0.0}, {0.0, 0.0, -1.0}, {10.0, -10.0, -8.0}}};
    m.saved_views = {
        {1, "All PMI",     38.0, 28.0, 1.0, false, 11.0, true, true, true, true, {}},
        {2, "Runout/Axis", 20.0, 15.0, 1.1, false, 11.0, true, true, true, false, {}},
        {3, "Clean Model", 38.0, 28.0, 1.0, false, 11.0, false, false, false, false, {}},
    };
    return m;
}

inline PmiModel make_default_pmi_shelled_enclosure() {
    PmiModel m;
    m.general.material = "Al 6082-T6";
    DatumFeature da;
    da.id = 1; da.label = "A"; da.host_face_tag = "CapBottom";
    da.anchor_pt = {30.0, 20.0, 0.0}; da.anchor_normal = {0.0, 0.0, -1.0}; da.text_offset = {0.0, -12.0, -8.0};
    DatumFeature db;
    db.id = 2; db.label = "B"; db.host_face_tag = "SidePlane:0";
    db.anchor_pt = {30.0, 0.0, 10.0}; db.anchor_normal = {0.0, -1.0, 0.0}; db.text_offset = {0.0, -12.0, 6.0};
    DatumFeature dc;
    dc.id = 3; dc.label = "C"; dc.host_face_tag = "SidePlane:3";
    dc.anchor_pt = {0.0, 20.0, 10.0}; dc.anchor_normal = {-1.0, 0.0, 0.0}; dc.text_offset = {-14.0, 0.0, 6.0};
    m.datums = {da, db, dc};

    FeatureControlFrame f1;
    f1.id = 1; f1.name = "Rim Flatness"; f1.characteristic = GdtCharacteristic::Flatness; f1.tolerance_mm = 0.06;
    f1.host_face_tag = "CapTop"; f1.anchor_pt = {30.0, 40.0, 20.0}; f1.anchor_normal = {0.0, 0.0, 1.0}; f1.text_offset = {12.0, 12.0, 10.0};

    FeatureControlFrame f2;
    f2.id = 2; f2.name = "Shell Profile"; f2.characteristic = GdtCharacteristic::ProfileOfSurface; f2.tolerance_mm = 0.15;
    f2.modifiers.all_around = true; f2.modifiers.unequal_bilateral = true; f2.modifiers.uz_mm = 0.05;
    f2.datums = {{"A", MaterialModifier::RFS}, {"B", MaterialModifier::RFS}, {"C", MaterialModifier::RFS}};
    f2.host_face_tag = "SidePlane:1"; f2.anchor_pt = {60.0, 20.0, 10.0}; f2.anchor_normal = {1.0, 0.0, 0.0}; f2.text_offset = {16.0, 6.0, 8.0};

    m.fcfs = {f1, f2};
    PmiDimension d1;
    d1.id = 1; d1.name = "Wall Thickness"; d1.kind = PmiDimKind::Linear; d1.tol_mode = PmiDimTolMode::PlusMinus;
    d1.nominal_mm = 2.5; d1.tol_plus_mm = 0.08; d1.tol_minus_mm = -0.08;
    d1.host_face_tag = "CapTop"; d1.anchor_pt = {30.0, 1.25, 20.0}; d1.text_offset = {-12.0, -10.0, 10.0};
    m.dimensions = {d1};
    m.surface_finishes = {{1, "CapTop", 1, 1.6, 6.3, "Machined", "=", {50.0, 38.0, 20.0}, {0.0, 0.0, 1.0}, {10.0, 10.0, 10.0}}};
    m.saved_views = {
        {1, "All PMI",     38.0, 28.0, 1.0, false, 10.0, true, true, true, true, {}},
        {2, "Wall Section",42.0, 26.0, 1.05, true, 10.0, true, true, true, false, {}},
        {3, "Clean Model", 38.0, 28.0, 1.0, false, 10.0, false, false, false, false, {}},
    };
    return m;
}

// ===========================================================================
// 7. JSON Serialization of PMI / Validation / Stackup / ISO 286 Reports
// ===========================================================================
inline std::string pmi_escape_json(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (char c : s) {
        if (c == '"') out += "\\\"";
        else if (c == '\\') out += "\\\\";
        else if (c == '\n') out += "\\n";
        else out.push_back(c);
    }
    return out;
}

inline std::string serialize_pmi_json(const PmiModel& pmi) {
    std::ostringstream o;
    o << std::fixed << std::setprecision(4);
    o << "{\n"
      << "    \"standard\": \"" << (pmi.general.standard == GdtStandard::AsmeY14_5_2018 ? "ASME_Y14.5_2018" : "ISO_1101_2017") << "\",\n"
      << "    \"iso2768_linear\": \"" << pmi_escape_json(pmi.general.iso2768_linear) << "\",\n"
      << "    \"iso2768_geometric\": \"" << pmi_escape_json(pmi.general.iso2768_geometric) << "\",\n"
      << "    \"general_profile_mm\": " << pmi.general.general_profile_mm << ",\n"
      << "    \"default_ra_um\": " << pmi.general.default_ra_um << ",\n"
      << "    \"material\": \"" << pmi_escape_json(pmi.general.material) << "\",\n"
      << "    \"datums\": [\n";
    for (std::size_t i = 0; i < pmi.datums.size(); ++i) {
        const auto& d = pmi.datums[i];
        o << "      {\"id\": " << d.id << ", \"label\": \"" << pmi_escape_json(d.label)
          << "\", \"host_face_tag\": \"" << pmi_escape_json(d.host_face_tag)
          << "\", \"feature_id\": " << d.feature_id
          << ", \"is_feature_of_size\": " << (d.is_feature_of_size ? "true" : "false")
          << ", \"is_internal_fos\": " << (d.is_internal_fos ? "true" : "false")
          << ", \"nominal_size_mm\": " << d.nominal_size_mm
          << ", \"tol_plus_mm\": " << d.tol_plus_mm
          << ", \"tol_minus_mm\": " << d.tol_minus_mm
          << ", \"anchor_pt\": [" << d.anchor_pt.x << ", " << d.anchor_pt.y << ", " << d.anchor_pt.z << "]"
          << ", \"anchor_normal\": [" << d.anchor_normal.x << ", " << d.anchor_normal.y << ", " << d.anchor_normal.z << "]"
          << ", \"text_offset\": [" << d.text_offset.x << ", " << d.text_offset.y << ", " << d.text_offset.z << "]"
          << ", \"targets\": [";
        for (std::size_t k = 0; k < d.targets.size(); ++k) {
            const auto& t = d.targets[k];
            o << (k ? ", " : "") << "{\"label\": \"" << pmi_escape_json(t.label)
              << "\", \"kind\": " << static_cast<int>(t.kind)
              << ", \"pos\": [" << t.position.x << ", " << t.position.y << ", " << t.position.z << "]"
              << ", \"size_a\": " << t.size_a_mm << ", \"size_b\": " << t.size_b_mm << "}";
        }
        o << "]}" << (i + 1 < pmi.datums.size() ? "," : "") << "\n";
    }
    o << "    ],\n    \"fcfs\": [\n";
    for (std::size_t i = 0; i < pmi.fcfs.size(); ++i) {
        const auto& f = pmi.fcfs[i];
        o << "      {\"id\": " << f.id << ", \"name\": \"" << pmi_escape_json(f.name)
          << "\", \"characteristic\": \"" << gdt_char_name(f.characteristic)
          << "\", \"glyph\": \"" << pmi_escape_json(gdt_char_glyph(f.characteristic))
          << "\", \"formatted\": \"" << pmi_escape_json(f.format_fcf())
          << "\", \"zone_shape\": \"" << zone_shape_name(f.zone_shape)
          << "\", \"tolerance_mm\": " << f.tolerance_mm
          << ", \"mat_mod\": \"" << mat_mod_name(f.mat_mod)
          << "\", \"projected\": " << (f.modifiers.projected ? "true" : "false")
          << ", \"projected_height_mm\": " << f.modifiers.projected_height_mm
          << ", \"free_state\": " << (f.modifiers.free_state ? "true" : "false")
          << ", \"tangent_plane\": " << (f.modifiers.tangent_plane ? "true" : "false")
          << ", \"unequal_bilateral\": " << (f.modifiers.unequal_bilateral ? "true" : "false")
          << ", \"uz_mm\": " << f.modifiers.uz_mm
          << ", \"all_around\": " << (f.modifiers.all_around ? "true" : "false")
          << ", \"common_zone\": " << (f.modifiers.common_zone ? "true" : "false")
          << ", \"has_lower_segment\": " << (f.has_lower_segment ? "true" : "false")
          << ", \"lower_tolerance_mm\": " << f.lower_tolerance_mm
          << ", \"lower_mat_mod\": \"" << mat_mod_name(f.lower_mat_mod) << "\""
          << ", \"datums\": [";
        for (std::size_t k = 0; k < f.datums.size(); ++k) {
            o << (k ? ", " : "") << "{\"label\": \"" << pmi_escape_json(f.datums[k].label)
              << "\", \"boundary_mod\": \"" << mat_mod_name(f.datums[k].boundary_mod) << "\"}";
        }
        o << "], \"lower_datums\": [";
        for (std::size_t k = 0; k < f.lower_datums.size(); ++k) {
            o << (k ? ", " : "") << "{\"label\": \"" << pmi_escape_json(f.lower_datums[k].label)
              << "\", \"boundary_mod\": \"" << mat_mod_name(f.lower_datums[k].boundary_mod) << "\"}";
        }
        o << "], \"host_face_tag\": \"" << pmi_escape_json(f.host_face_tag)
          << "\", \"feature_id\": " << f.feature_id
          << ", \"is_feature_of_size\": " << (f.is_feature_of_size ? "true" : "false")
          << ", \"is_internal_fos\": " << (f.is_internal_fos ? "true" : "false")
          << ", \"nominal_size_mm\": " << f.nominal_size_mm
          << ", \"tol_plus_mm\": " << f.tol_plus_mm
          << ", \"tol_minus_mm\": " << f.tol_minus_mm
          << ", \"actual_size_mm\": " << f.actual_size_mm
          << ", \"anchor_pt\": [" << f.anchor_pt.x << ", " << f.anchor_pt.y << ", " << f.anchor_pt.z << "]"
          << ", \"anchor_normal\": [" << f.anchor_normal.x << ", " << f.anchor_normal.y << ", " << f.anchor_normal.z << "]"
          << ", \"text_offset\": [" << f.text_offset.x << ", " << f.text_offset.y << ", " << f.text_offset.z << "]}"
          << (i + 1 < pmi.fcfs.size() ? "," : "") << "\n";
    }
    o << "    ],\n    \"dimensions\": [\n";
    for (std::size_t i = 0; i < pmi.dimensions.size(); ++i) {
        const auto& d = pmi.dimensions[i];
        o << "      {\"id\": " << d.id << ", \"name\": \"" << pmi_escape_json(d.name)
          << "\", \"kind\": \"" << dim_kind_name(d.kind)
          << "\", \"tol_mode\": \"" << dim_tol_mode_name(d.tol_mode)
          << "\", \"callout\": \"" << pmi_escape_json(d.format_callout())
          << "\", \"nominal_mm\": " << d.nominal_mm
          << ", \"tol_plus_mm\": " << d.tol_plus_mm
          << ", \"tol_minus_mm\": " << d.tol_minus_mm
          << ", \"iso_fit_class\": \"" << pmi_escape_json(d.iso_fit_class)
          << "\", \"count_x\": " << d.count_x
          << ", \"thru\": " << (d.thru ? "true" : "false")
          << ", \"depth_mm\": " << d.depth_mm
          << ", \"cbore_dia_mm\": " << d.cbore_dia_mm
          << ", \"cbore_depth_mm\": " << d.cbore_depth_mm
          << ", \"csink_dia_mm\": " << d.csink_dia_mm
          << ", \"csink_angle_deg\": " << d.csink_angle_deg
          << ", \"thread_spec\": \"" << pmi_escape_json(d.thread_spec)
          << "\", \"host_face_tag\": \"" << pmi_escape_json(d.host_face_tag)
          << "\", \"anchor_pt\": [" << d.anchor_pt.x << ", " << d.anchor_pt.y << ", " << d.anchor_pt.z << "]"
          << ", \"text_offset\": [" << d.text_offset.x << ", " << d.text_offset.y << ", " << d.text_offset.z << "]}"
          << (i + 1 < pmi.dimensions.size() ? "," : "") << "\n";
    }
    o << "    ],\n    \"surface_finishes\": [\n";
    for (std::size_t i = 0; i < pmi.surface_finishes.size(); ++i) {
        const auto& sf = pmi.surface_finishes[i];
        o << "      {\"id\": " << sf.id << ", \"host_face_tag\": \"" << pmi_escape_json(sf.host_face_tag)
          << "\", \"ra_um\": " << sf.ra_um << ", \"rz_um\": " << sf.rz_um
          << ", \"process\": \"" << pmi_escape_json(sf.process)
          << "\", \"lay\": \"" << pmi_escape_json(sf.lay)
          << "\", \"anchor_pt\": [" << sf.anchor_pt.x << ", " << sf.anchor_pt.y << ", " << sf.anchor_pt.z << "]"
          << ", \"text_offset\": [" << sf.text_offset.x << ", " << sf.text_offset.y << ", " << sf.text_offset.z << "]}"
          << (i + 1 < pmi.surface_finishes.size() ? "," : "") << "\n";
    }
    o << "    ],\n    \"saved_views\": [\n";
    for (std::size_t i = 0; i < pmi.saved_views.size(); ++i) {
        const auto& v = pmi.saved_views[i];
        o << "      {\"id\": " << v.id << ", \"name\": \"" << pmi_escape_json(v.name)
          << "\", \"yaw_deg\": " << v.yaw_deg << ", \"pitch_deg\": " << v.pitch_deg
          << ", \"zoom\": " << v.zoom
          << ", \"section_enabled\": " << (v.section_enabled ? "true" : "false")
          << ", \"section_z_mm\": " << v.section_z_mm
          << ", \"show_datums\": " << (v.show_datums ? "true" : "false")
          << ", \"show_fcfs\": " << (v.show_fcfs ? "true" : "false")
          << ", \"show_dimensions\": " << (v.show_dimensions ? "true" : "false")
          << ", \"show_surface_finish\": " << (v.show_surface_finish ? "true" : "false")
          << ", \"visible_fcf_ids\": [";
        for (std::size_t k = 0; k < v.visible_fcf_ids.size(); ++k) o << (k ? "," : "") << v.visible_fcf_ids[k];
        o << "]}" << (i + 1 < pmi.saved_views.size() ? "," : "") << "\n";
    }
    o << "    ]\n  }";
    return o.str();
}

// ===========================================================================
// 8. Pure C++20 ISO 10303-242 (AP242) Semantic PMI STEP Part 21 Block Emitter
//    Emits real ISO 10303-47 / AP242 entities linked to product_definition_shape:
//      DATUM, DATUM_FEATURE, DATUM_SYSTEM, DATUM_REFERENCE_COMPARTMENT,
//      GEOMETRIC_TOLERANCE_WITH_DATUM_REFERENCE, FLATNESS_TOLERANCE,
//      POSITION_TOLERANCE, CYLINDRICITY_TOLERANCE, SURFACE_PROFILE_TOLERANCE,
//      DIMENSIONAL_SIZE, PLUS_MINUS_TOLERANCE, TOLERANCE_VALUE,
//      CAMERA_MODEL_D3, DRAUGHTING_MODEL.
// ===========================================================================
inline std::string emit_step_ap242_semantic_pmi_block(
    const PmiModel& pmi,
    std::size_t pds_id,
    std::size_t unit_len_id,
    std::size_t geo_ctx_id,
    std::size_t& next_id)
{
    if (pmi.empty()) return "";
    auto alloc = [&]() { return next_id++; };
    std::ostringstream s;
    s << std::fixed << std::setprecision(6);

    // 1. Datums & Datum Features (ISO 10303-47 Clause 6.4)
    std::map<std::string, std::size_t> datum_entity_ids;
    for (const auto& d : pmi.datums) {
        const auto df_id = alloc();
        s << "#" << df_id << "=DATUM_FEATURE('" << d.host_face_tag << "','Datum " << d.label
          << "',#" << pds_id << ",.T.);\n";
        const auto dat_id = alloc();
        s << "#" << dat_id << "=DATUM('Datum_" << d.label << "','',#" << pds_id << ",.F.,'" << d.label << "');\n";
        const auto rel_id = alloc();
        s << "#" << rel_id << "=SHAPE_ASPECT_RELATIONSHIP('datum feature','',"
          << "#" << df_id << ",#" << dat_id << ");\n";
        datum_entity_ids[d.label] = dat_id;
    }

    // 2. Feature Control Frames -> Geometric Tolerances + Datum Systems
    for (const auto& f : pmi.fcfs) {
        const auto sa_id = alloc();
        s << "#" << sa_id << "=SHAPE_ASPECT('" << f.host_face_tag << "','" << f.name
          << "',#" << pds_id << ",.T.);\n";
        const auto mag_id = alloc();
        s << "#" << mag_id << "=LENGTH_MEASURE_WITH_UNIT(LENGTH_MEASURE(" << f.tolerance_mm << "),#" << unit_len_id << ");\n";

        std::size_t ds_id = 0;
        if (!f.datums.empty()) {
            std::vector<std::size_t> comp_ids;
            for (const auto& dr : f.datums) {
                const auto dr_elem = alloc();
                std::size_t base_id = datum_entity_ids.count(dr.label) ? datum_entity_ids[dr.label] : 0;
                if (base_id == 0 && !datum_entity_ids.empty()) base_id = datum_entity_ids.begin()->second;
                if (base_id == 0) continue;
                s << "#" << dr_elem << "=DATUM_REFERENCE_ELEMENT('" << dr.label << "','',#" << pds_id
                  << ",.F.,#" << base_id << ",$);\n";
                const auto comp = alloc();
                s << "#" << comp << "=DATUM_REFERENCE_COMPARTMENT('" << dr.label << "','"
                  << mat_mod_name(dr.boundary_mod) << "',#" << pds_id << ",.F.,#" << dr_elem << ",$);\n";
                comp_ids.push_back(comp);
            }
            if (!comp_ids.empty()) {
                ds_id = alloc();
                s << "#" << ds_id << "=DATUM_SYSTEM('DRF_" << f.id << "','',#" << pds_id << ",.F.,(";
                for (std::size_t k = 0; k < comp_ids.size(); ++k) s << (k ? "," : "") << "#" << comp_ids[k];
                s << "));\n";
            }
        }

        const auto tol_id = alloc();
        const char* ent = gdt_char_step_entity(f.characteristic);
        if (ds_id != 0) {
            // Complex entity instance combining specific tolerance subtype + datum reference + modifier
            s << "#" << tol_id << "=(GEOMETRIC_TOLERANCE('" << f.name << "','" << f.host_face_tag
              << "',#" << mag_id << ",#" << sa_id << ")"
              << "GEOMETRIC_TOLERANCE_WITH_DATUM_REFERENCE((#" << ds_id << "))"
              << ent << "()";
            if (f.mat_mod == MaterialModifier::MMC) {
                s << "GEOMETRIC_TOLERANCE_WITH_MODIFIERS((.MAXIMUM_MATERIAL_REQUIREMENT.))";
            } else if (f.mat_mod == MaterialModifier::LMC) {
                s << "GEOMETRIC_TOLERANCE_WITH_MODIFIERS((.LEAST_MATERIAL_REQUIREMENT.))";
            }
            s << ");\n";
        } else {
            s << "#" << tol_id << "=" << ent << "('" << f.name << "','" << f.host_face_tag
              << "',#" << mag_id << ",#" << sa_id << ");\n";
        }
    }

    // 3. Dimensional PMI -> DIMENSIONAL_SIZE + PLUS_MINUS_TOLERANCE + TOLERANCE_VALUE
    for (const auto& d : pmi.dimensions) {
        const auto sa_id = alloc();
        s << "#" << sa_id << "=SHAPE_ASPECT('" << d.host_face_tag << "','" << d.name
          << "',#" << pds_id << ",.T.);\n";
        const auto ds_id = alloc();
        s << "#" << ds_id << "=DIMENSIONAL_SIZE(#" << sa_id << ",'" << dim_kind_name(d.kind) << "');\n";
        const auto lo_id = alloc();
        s << "#" << lo_id << "=LENGTH_MEASURE_WITH_UNIT(LENGTH_MEASURE(" << d.tol_minus_mm << "),#" << unit_len_id << ");\n";
        const auto hi_id = alloc();
        s << "#" << hi_id << "=LENGTH_MEASURE_WITH_UNIT(LENGTH_MEASURE(" << d.tol_plus_mm << "),#" << unit_len_id << ");\n";
        const auto tv_id = alloc();
        s << "#" << tv_id << "=TOLERANCE_VALUE(#" << lo_id << ",#" << hi_id << ");\n";
        const auto pm_id = alloc();
        s << "#" << pm_id << "=PLUS_MINUS_TOLERANCE(#" << tv_id << ",#" << ds_id << ");\n";
    }

    // 4. MBD Saved Views -> CAMERA_MODEL_D3 + DRAUGHTING_MODEL (ISO 10303-46 / 242)
    std::vector<std::size_t> cam_ids;
    for (const auto& v : pmi.saved_views) {
        const double yaw = v.yaw_deg * 3.14159265358979323846 / 180.0;
        const double pit = v.pitch_deg * 3.14159265358979323846 / 180.0;
        const Vec3 dir{std::cos(pit) * std::cos(yaw), std::cos(pit) * std::sin(yaw), std::sin(pit)};
        const auto pt = alloc();
        s << "#" << pt << "=CARTESIAN_POINT('View_" << v.name << "',(" << (dir.x * 160.0) << "," << (dir.y * 160.0) << "," << (dir.z * 160.0) << "));\n";
        const auto dz = alloc();
        s << "#" << dz << "=DIRECTION('',(" << dir.x << "," << dir.y << "," << dir.z << "));\n";
        const auto dx = alloc();
        s << "#" << dx << "=DIRECTION('',(" << -std::sin(yaw) << "," << std::cos(yaw) << ",0.000000));\n";
        const auto ax = alloc();
        s << "#" << ax << "=AXIS2_PLACEMENT_3D('CamAx_" << v.name << "',#" << pt << ",#" << dz << ",#" << dx << ");\n";
        const auto vw = alloc();
        s << "#" << vw << "=VIEW_VOLUME(.PARALLEL.,#" << pt << ",10.000000,10.000000,.F.,1000.000000,.F.,.F.,PLANAR_BOX('',120.000000,90.000000,#" << ax << "));\n";
        const auto cm = alloc();
        s << "#" << cm << "=CAMERA_MODEL_D3('" << v.name << "',#" << ax << ",#" << vw << ");\n";
        cam_ids.push_back(cm);
    }
    if (!cam_ids.empty()) {
        const auto dm = alloc();
        s << "#" << dm << "=DRAUGHTING_MODEL('MBD_Saved_Views',(";
        for (std::size_t k = 0; k < cam_ids.size(); ++k) s << (k ? "," : "") << "#" << cam_ids[k];
        s << "),#" << geo_ctx_id << ");\n";
    }
    return s.str();
}

} // namespace tcad
