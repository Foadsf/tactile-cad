#pragma once

#include "tcad/brep.hpp"
#include "tcad/math.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <optional>
#include <variant>
#include <vector>

namespace tcad {

enum class InputModality : std::uint8_t { Finger = 0, ActiveStylus = 1, StylusHover = 2, Palm = 3 };

struct TouchSample {
    double x_dp{0.0}, y_dp{0.0}, pressure{0.0}, tilt_deg{0.0}, major_radius_mm{4.0};
    InputModality modality{InputModality::Finger};
    double timestamp_ms{0.0};
};

enum class LayoutProfile : std::uint8_t { PhonePortrait = 0, PhoneLandscape = 1, TabletCompact = 2, TabletExpanded = 3 };

struct LayoutSpec {
    LayoutProfile profile{LayoutProfile::TabletExpanded};
    double unobstructed_canvas_ratio{0.90};
    bool use_floating_cad_numpad{true};
    std::array<double, 3> bottom_sheet_detents{0.0, 0.28, 0.60};
    double loupe_vertical_offset_mm{25.0};
};

inline LayoutSpec resolve_layout(double width_dp, double height_dp) {
    const double aspect = width_dp / std::max(1.0, height_dp);
    const double min_dim = std::min(width_dp, height_dp);
    LayoutProfile prof = LayoutProfile::TabletExpanded;
    if (min_dim < 450.0) prof = (aspect < 0.85) ? LayoutProfile::PhonePortrait : LayoutProfile::PhoneLandscape;
    else if (min_dim < 700.0) prof = LayoutProfile::TabletCompact;
    double ratio = (prof == LayoutProfile::TabletExpanded) ? 0.90 : ((prof == LayoutProfile::TabletCompact) ? 0.86 : 0.88);
    return {prof, ratio, true, {0.0, 0.28, 0.60}, 25.0};
}

class PalmRejector {
    std::optional<double> last_stylus_ms_;
public:
    bool should_accept(const TouchSample& s) {
        if (s.modality == InputModality::Palm) return false;
        if (s.modality == InputModality::ActiveStylus || s.modality == InputModality::StylusHover) {
            last_stylus_ms_ = s.timestamp_ms;
            return true;
        }
        if (s.major_radius_mm > 14.0) return false;
        if (last_stylus_ms_ && std::abs(s.timestamp_ms - *last_stylus_ms_) < 250.0 && s.major_radius_mm > 9.5) return false;
        return true;
    }
    static constexpr double pick_radius_dp(InputModality m) {
        if (m == InputModality::ActiveStylus || m == InputModality::StylusHover) return 8.0;
        if (m == InputModality::Finger) return 21.0;
        return 0.0;
    }
};

enum class ContextAction : std::uint8_t {
    Sketch, AddPrimitive, ImportStep, SectionView, ExtrudePushPull,
    Fillet, Chamfer, ThroughHole, PlaneClip, OffsetEdge, Align, MeasureDistance, Delete
};

struct SelectionSignature { std::size_t count{0}; TopoKind primary_kind{TopoKind::None}; bool is_coplanar{false}; };

inline std::vector<ContextAction> filter_context_actions(const SelectionSignature& sig) {
    if (sig.count == 0) return {ContextAction::Sketch, ContextAction::AddPrimitive, ContextAction::ImportStep, ContextAction::SectionView};
    if (sig.count == 1 && sig.primary_kind == TopoKind::Edge) return {ContextAction::Fillet, ContextAction::Chamfer, ContextAction::OffsetEdge, ContextAction::Delete};
    if (sig.count == 1 && (sig.primary_kind == TopoKind::Face || sig.primary_kind == TopoKind::SketchProfile)) return {ContextAction::ExtrudePushPull, ContextAction::ThroughHole, ContextAction::PlaneClip, ContextAction::Sketch, ContextAction::Delete};
    if (sig.count == 2 && sig.primary_kind == TopoKind::Face && sig.is_coplanar) return {ContextAction::Align, ContextAction::MeasureDistance};
    return {ContextAction::MeasureDistance, ContextAction::Delete};
}

enum class CadState : std::uint8_t { IdleNavigate, LoupePrecisionPick, EntitySelected, DirectManipulate, SketchActive, NumericEditOverlay };
enum class CadEvent : std::uint8_t { TapHit, TapEmptyCanvas, FingerLongPress, FingerLift, GizmoDragStart, PointerUp, DimensionPillTap, ExpressionConfirmed, SketchOnFaceOrPlane, SketchClosed };
enum class HapticTick : std::uint8_t { None, SelectionLock, GridSnap, ConstraintSnap };

struct CadInteractionFSM {
    CadState state{CadState::IdleNavigate};
    float chrome_opacity{1.0f};

    HapticTick dispatch(CadEvent ev) {
        CadState next = state; HapticTick tick = HapticTick::None;
        if (state == CadState::IdleNavigate && ev == CadEvent::TapHit) { next = CadState::EntitySelected; tick = HapticTick::SelectionLock; }
        else if (state == CadState::IdleNavigate && ev == CadEvent::FingerLongPress) { next = CadState::LoupePrecisionPick; tick = HapticTick::SelectionLock; }
        else if (state == CadState::LoupePrecisionPick && ev == CadEvent::FingerLift) { next = CadState::EntitySelected; tick = HapticTick::SelectionLock; }
        else if (state == CadState::EntitySelected && ev == CadEvent::GizmoDragStart) { next = CadState::DirectManipulate; }
        else if (state == CadState::DirectManipulate && ev == CadEvent::PointerUp) { next = CadState::EntitySelected; tick = HapticTick::GridSnap; }
        else if (state == CadState::EntitySelected && ev == CadEvent::DimensionPillTap) { next = CadState::NumericEditOverlay; }
        else if (state == CadState::NumericEditOverlay && ev == CadEvent::ExpressionConfirmed) { next = CadState::EntitySelected; tick = HapticTick::ConstraintSnap; }
        else if (state == CadState::EntitySelected && ev == CadEvent::SketchOnFaceOrPlane) { next = CadState::SketchActive; tick = HapticTick::SelectionLock; }
        else if (state == CadState::SketchActive && ev == CadEvent::SketchClosed) { next = CadState::IdleNavigate; }
        else if (state == CadState::EntitySelected && ev == CadEvent::TapEmptyCanvas) { next = CadState::IdleNavigate; }
        state = next;
        chrome_opacity = (next == CadState::DirectManipulate) ? 0.0f : 1.0f;
        return tick;
    }
};

inline std::uint8_t topo_priority(TopoKind k) {
    switch (k) {
        case TopoKind::Vertex: return 5;
        case TopoKind::Edge: return 4;
        case TopoKind::SketchProfile: return 3;
        case TopoKind::Face: return 2;
        case TopoKind::SolidBody: return 1;
        case TopoKind::None: return 0;
    }
    return 0;
}

inline std::optional<std::pair<TopoKind, std::uint32_t>> resolve_pick_patch(
    const std::uint32_t* patch, std::size_t width, std::size_t height, float pick_radius_px)
{
    const float cx = 0.5f * static_cast<float>(width - 1), cy = 0.5f * static_cast<float>(height - 1);
    const float r2_max = pick_radius_px * pick_radius_px;
    bool has_best = false; std::uint8_t bp = 0; float bd2 = 0.0f; TopoKind bk = TopoKind::None; std::uint32_t bid = 0;
    for (std::size_t y = 0; y < height; ++y) {
        for (std::size_t x = 0; x < width; ++x) {
            const std::uint32_t raw = patch[y * width + x];
            if (raw == 0) continue;
            const float dx = static_cast<float>(x) - cx, dy = static_cast<float>(y) - cy;
            const float d2 = dx * dx + dy * dy;
            if (d2 > r2_max) continue;
            const auto [kind, id] = unpack_pick_id(raw);
            const std::uint8_t prio = topo_priority(kind);
            if (prio == 0) continue;
            if (!has_best || prio > bp || (prio == bp && d2 < bd2)) {
                has_best = true; bp = prio; bd2 = d2; bk = kind; bid = id;
            }
        }
    }
    if (!has_best) return std::nullopt;
    return std::make_pair(bk, bid);
}

struct StrokeLine { Vec2 start, end; };
struct StrokeCircle { Vec2 center; double radius{0.0}; };
struct StrokeArc { Vec2 center; double radius{0.0}, start_angle{0.0}, sweep_angle{0.0}; };
struct StrokePolyline { std::vector<Vec2> points; };
using RegularizedStroke = std::variant<StrokeLine, StrokeCircle, StrokeArc, StrokePolyline>;

inline double point_segment_dist(const Vec2& p, const Vec2& a, const Vec2& b) {
    const Vec2 ab = b - a;
    const double l2 = ab.len_sq();
    if (l2 < 1e-15) return p.dist(a);
    return p.dist(a + ab * std::clamp((p - a).dot(ab) / l2, 0.0, 1.0));
}

inline std::vector<Vec2> rdp_simplify(const std::vector<Vec2>& pts, double eps) {
    if (pts.size() <= 2) return pts;
    double max_d = -1.0; std::size_t idx = 0;
    for (std::size_t i = 1; i + 1 < pts.size(); ++i) {
        const double d = point_segment_dist(pts[i], pts.front(), pts.back());
        if (d > max_d) { max_d = d; idx = i; }
    }
    if (max_d > eps) {
        auto left = rdp_simplify({pts.begin(), pts.begin() + static_cast<std::ptrdiff_t>(idx + 1)}, eps);
        auto right = rdp_simplify({pts.begin() + static_cast<std::ptrdiff_t>(idx), pts.end()}, eps);
        left.pop_back();
        left.insert(left.end(), right.begin(), right.end());
        return left;
    }
    return {pts.front(), pts.back()};
}

struct CircleFitResult { Vec2 center; double radius{0.0}, rel_rms{1.0}; };

inline std::optional<CircleFitResult> fit_circle_kasa(const std::vector<Vec2>& pts) {
    const double n = static_cast<double>(pts.size());
    if (pts.size() < 4) return std::nullopt;
    double mx = 0.0, my = 0.0;
    for (const auto& p : pts) { mx += p.x; my += p.y; }
    mx /= n; my /= n;
    Matrix ata(3, 3, 0.0); std::vector<double> atb(3, 0.0);
    for (const auto& p : pts) {
        const double x = p.x - mx, y = p.y - my, rhs = x * x + y * y;
        const double row[3] = {x, y, 1.0};
        for (std::size_t r = 0; r < 3; ++r) {
            atb[r] += row[r] * rhs;
            for (std::size_t c = 0; c < 3; ++c) ata(r, c) += row[r] * row[c];
        }
    }
    auto sol = solve_lu(ata, atb);
    if (!sol) return std::nullopt;
    const double cx = 0.5 * (*sol)[0], cy = 0.5 * (*sol)[1], r2 = (*sol)[2] + cx * cx + cy * cy;
    if (r2 <= 1e-12) return std::nullopt;
    const double r = std::sqrt(r2);
    const Vec2 center{cx + mx, cy + my};
    double mse = 0.0;
    for (const auto& p : pts) { const double e = p.dist(center) - r; mse += e * e; }
    return CircleFitResult{center, r, std::sqrt(mse / n) / r};
}

inline RegularizedStroke regularize_stroke(const std::vector<Vec2>& raw) {
    if (raw.size() < 2) return StrokePolyline{raw};
    double min_x = raw[0].x, max_x = raw[0].x, min_y = raw[0].y, max_y = raw[0].y;
    for (const auto& p : raw) {
        min_x = std::min(min_x, p.x); max_x = std::max(max_x, p.x);
        min_y = std::min(min_y, p.y); max_y = std::max(max_y, p.y);
    }
    const double diag = std::max(1e-9, std::hypot(max_x - min_x, max_y - min_y));
    const Vec2 &first = raw.front(), &last = raw.back();

    if (raw.size() >= 8 && first.dist(last) < 0.25 * diag) {
        if (auto fit = fit_circle_kasa(raw); fit && fit->radius > 1e-3 && fit->rel_rms < 0.12) {
            return StrokeCircle{fit->center, fit->radius};
        }
    }
    const double chord = first.dist(last);
    if (chord > 1e-6) {
        double max_dev = 0.0;
        for (const auto& p : raw) max_dev = std::max(max_dev, point_segment_dist(p, first, last));
        if (max_dev / chord < 0.055) return StrokeLine{first, last};
    }
    if (raw.size() >= 8) {
        if (auto fit = fit_circle_kasa(raw); fit && fit->radius > 1e-3 && fit->rel_rms < 0.06 && fit->radius < 8.0 * diag) {
            double total_sweep = 0.0, prev_sgn = 0.0; bool mono = true;
            for (std::size_t i = 0; i + 1 < raw.size(); ++i) {
                const double a0 = std::atan2(raw[i].y - fit->center.y, raw[i].x - fit->center.x);
                const double a1 = std::atan2(raw[i + 1].y - fit->center.y, raw[i + 1].x - fit->center.x);
                double da = a1 - a0;
                while (da <= -kPi) da += kTau;
                while (da > kPi) da -= kTau;
                if (std::abs(da) > 1e-4) {
                    const double sgn = (da > 0.0) ? 1.0 : -1.0;
                    if (prev_sgn != 0.0 && sgn != prev_sgn) { mono = false; break; }
                    prev_sgn = sgn;
                }
                total_sweep += da;
            }
            if (mono && std::abs(total_sweep) >= 0.45 && std::abs(total_sweep) < 5.8) {
                return StrokeArc{fit->center, fit->radius, std::atan2(first.y - fit->center.y, first.x - fit->center.x), total_sweep};
            }
        }
    }
    return StrokePolyline{rdp_simplify(raw, 0.02 * diag)};
}

} // namespace tcad
