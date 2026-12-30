#pragma once

#include "tcad/math.hpp"
#include "tcad/touch.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

namespace tcad {

struct Rect {
    double x{0.0};
    double y{0.0};
    double w{0.0};
    double h{0.0};

    constexpr double right() const { return x + w; }
    constexpr double bottom() const { return y + h; }
    constexpr double area() const { return (w > 0.0 && h > 0.0) ? (w * h) : 0.0; }
    constexpr bool empty() const { return w <= 1e-6 || h <= 1e-6; }
    constexpr Vec2 center() const { return {x + 0.5 * w, y + 0.5 * h}; }

    constexpr Rect inset(double l, double t, double r, double b) const {
        return {x + l, y + t, std::max(0.0, w - l - r), std::max(0.0, h - t - b)};
    }

    constexpr Rect expand(double pad_x, double pad_y) const {
        return {x - pad_x, y - pad_y, w + 2.0 * pad_x, h + 2.0 * pad_y};
    }

    constexpr bool contains(const Rect& inner, double tol = 1e-3) const {
        if (inner.empty()) return true;
        return inner.x >= x - tol &&
               inner.y >= y - tol &&
               inner.right() <= right() + tol &&
               inner.bottom() <= bottom() + tol;
    }

    constexpr bool intersects(const Rect& o, double tol = 1e-3) const {
        if (empty() || o.empty()) return false;
        return (x < o.right() - tol) &&
               (right() > o.x + tol) &&
               (y < o.bottom() - tol) &&
               (bottom() > o.y + tol);
    }

    bool intersects_circle(double cx, double cy, double radius, double tol = 1e-3) const {
        if (empty() || radius <= 0.0) return false;
        const double qx = std::clamp(cx, x, right());
        const double qy = std::clamp(cy, y, bottom());
        const double dx = cx - qx;
        const double dy = cy - qy;
        return (dx * dx + dy * dy) < std::max(0.0, radius - tol) * std::max(0.0, radius - tol);
    }
};

struct EdgeInsets {
    double top{0.0};
    double right{0.0};
    double bottom{0.0};
    double left{0.0};
};

enum class Handedness : std::uint8_t {
    Right = 0,
    Left = 1,
};

enum class HingeOrientation : std::uint8_t {
    None = 0,
    Vertical = 1,   // Book-fold (left/right panes)
    Horizontal = 2, // Flex-mode (top viewport / bottom touch deck)
};

enum class BarOrientation : std::uint8_t {
    Horizontal = 0,
    Vertical = 1,
};

enum class NumpadGridMode : std::uint8_t {
    Portrait4x5 = 0,       // 4 cols x 5 rows (standard/tall screens)
    ShortLandscape6x3 = 1, // 6 cols x 3 rows (short landscape phones)
};

enum class HudElementKind : std::uint8_t {
    TopMinimalBar = 0,
    ContextActionBar = 1,
    InspectorSheet = 2,
    DimensionPill = 3,
    CadExpressionNumpad = 4,
    MagnifyingLoupe = 5,
};

struct ViewportEnv {
    double width_px{1280.0};
    double height_px{800.0};
    double dpi_x{264.0};
    double dpi_y{264.0};
    EdgeInsets safe_insets{};
    std::optional<Rect> fold_hinge_px{};
    InputModality modality{InputModality::Finger};
    Handedness handedness{Handedness::Right};
    double font_scale{1.0};
    double ui_margin_mm{1.5};

    double px_per_mm_x() const { return std::max(1.0, dpi_x) / 25.4; }
    double px_per_mm_y() const { return std::max(1.0, dpi_y) / 25.4; }
    double width_mm() const { return width_px / px_per_mm_x(); }
    double height_mm() const { return height_px / px_per_mm_y(); }
    double aspect() const { return width_px / std::max(1.0, height_px); }

    Rect viewport_rect() const { return {0.0, 0.0, width_px, height_px}; }
    Rect safe_rect() const {
        return viewport_rect().inset(safe_insets.left, safe_insets.top, safe_insets.right, safe_insets.bottom);
    }
};

struct HudQuery {
    CadState state{CadState::IdleNavigate};
    SelectionSignature selection{0, TopoKind::None, false};
    std::uint8_t inspector_detent{0}; // 0=hidden, 1=peek (28%), 2=expanded (60%)
    std::optional<Vec2> selection_anchor_px{};
    std::optional<Vec2> touch_point_px{};
};

struct HudElementLayout {
    HudElementKind kind{HudElementKind::TopMinimalBar};
    bool visible{false};
    float opacity{1.0f};
    Rect bounds{};
    BarOrientation orientation{BarOrientation::Horizontal};
    std::size_t visible_action_count{0};
    std::size_t overflow_action_count{0};
    std::vector<Rect> hit_targets{};
};

struct HudLayoutResult {
    Rect viewport_rect{};
    Rect safe_rect{};
    Rect chrome_bounds{};
    HingeOrientation hinge_orientation{HingeOrientation::None};
    Rect dominant_pane{};
    Rect auxiliary_pane{};
    bool short_landscape_rails{false};
    NumpadGridMode numpad_mode{NumpadGridMode::Portrait4x5};

    double min_target_mm{9.0};
    double finger_occlusion_radius_mm{5.5};
    double loupe_clearance_mm{0.0};
    double unobstructed_canvas_ratio{1.0};

    HudElementLayout top_bar{HudElementKind::TopMinimalBar};
    HudElementLayout context_bar{HudElementKind::ContextActionBar};
    HudElementLayout inspector{HudElementKind::InspectorSheet};
    HudElementLayout dimension_pill{HudElementKind::DimensionPill};
    HudElementLayout numpad{HudElementKind::CadExpressionNumpad};
    HudElementLayout loupe{HudElementKind::MagnifyingLoupe};

    std::vector<const HudElementLayout*> visible_elements() const {
        std::vector<const HudElementLayout*> out;
        for (const auto* el : {&top_bar, &context_bar, &inspector, &dimension_pill, &numpad, &loupe}) {
            if (el->visible && !el->bounds.empty()) out.push_back(el);
        }
        return out;
    }
};

struct LayoutInvariantReport {
    bool valid{false};
    std::string message;
    bool safe_area_ok{false};
    bool zero_overlap_ok{false};
    bool hinge_clear_ok{false};
    bool occlusion_clear_ok{false};
    bool min_target_ok{false};
    bool canvas_ratio_ok{false};
    bool loupe_clearance_ok{false};
    double worst_target_mm{999.0};
    double measured_canvas_ratio{0.0};
};

namespace detail {

inline std::vector<Rect> compute_hinge_free_panes(
    const ViewportEnv& env,
    const Rect& safe,
    HingeOrientation& out_orient,
    Rect& out_dom,
    Rect& out_aux,
    Rect& out_chrome_bounds)
{
    const double px_mm_x = env.px_per_mm_x();
    const double safe_w_mm = safe.w / px_mm_x;
    const double safe_aspect = safe.w / std::max(1.0, safe.h);

    if (env.fold_hinge_px && safe.intersects(*env.fold_hinge_px)) {
        const Rect& h = *env.fold_hinge_px;
        if (h.h >= h.w) {
            out_orient = HingeOrientation::Vertical;
            const Rect left_p{safe.x, safe.y, std::max(0.0, h.x - safe.x), safe.h};
            const Rect right_p{h.right(), safe.y, std::max(0.0, safe.right() - h.right()), safe.h};
            out_dom = (env.handedness == Handedness::Right) ? right_p : left_p;
            out_aux = (env.handedness == Handedness::Right) ? left_p : right_p;
            out_chrome_bounds = safe;
            std::vector<Rect> panes;
            if (!out_dom.empty()) panes.push_back(out_dom);
            if (!out_aux.empty()) panes.push_back(out_aux);
            return panes;
        } else {
            out_orient = HingeOrientation::Horizontal;
            const Rect top_p{safe.x, safe.y, safe.w, std::max(0.0, h.y - safe.y)};
            const Rect bot_p{safe.x, h.bottom(), safe.w, std::max(0.0, safe.bottom() - h.bottom())};
            out_dom = bot_p;
            out_aux = bot_p; // Flex mode: keep upper screen pure 3D viewport!
            out_chrome_bounds = safe;
            std::vector<Rect> panes;
            if (!bot_p.empty()) panes.push_back(bot_p);
            if (!top_p.empty()) panes.push_back(top_p);
            return panes;
        }
    }

    out_orient = HingeOrientation::None;
    // Ultrawide ergonomic span clamping (keeps floating rails within comfortable reach on 21:9 & 32:9)
    if (safe_aspect > 2.2 && safe_w_mm > 220.0) {
        const double max_w = std::min(safe.w, std::max(210.0 * px_mm_x, safe.h * 2.0));
        const double cx = safe.x + 0.5 * safe.w;
        out_chrome_bounds = {cx - 0.5 * max_w, safe.y, max_w, safe.h};
    } else {
        out_chrome_bounds = safe;
    }
    out_dom = out_chrome_bounds;
    out_aux = out_chrome_bounds;
    return {safe};
}

inline bool is_rect_clear(
    const Rect& cand,
    const std::vector<Rect>& allowed_panes,
    const std::vector<Rect>& obstacles,
    double obstacle_pad_x,
    double obstacle_pad_y,
    const std::optional<Vec2>& finger_pt,
    double finger_rad_px)
{
    bool inside_any_pane = false;
    for (const auto& p : allowed_panes) {
        if (p.contains(cand)) { inside_any_pane = true; break; }
    }
    if (!inside_any_pane) return false;
    for (const auto& obs : obstacles) {
        if (cand.intersects(obs.expand(obstacle_pad_x, obstacle_pad_y))) return false;
    }
    if (finger_pt && finger_rad_px > 0.0) {
        if (cand.intersects_circle(finger_pt->x, finger_pt->y, finger_rad_px)) return false;
    }
    return true;
}

/// Deterministic 2D collision-free popover solver (DimensionPill / Numpad).
/// Tests prioritized anchor-adjacent slots first, then dense pane grid fallback.
inline std::optional<Rect> place_popover_collision_free(
    double w,
    double h,
    const Vec2& anchor,
    double gap_x,
    double gap_y,
    const std::vector<Rect>& allowed_panes,
    const std::vector<Rect>& obstacles,
    const std::optional<Vec2>& finger_pt,
    double finger_rad_px,
    Handedness handedness)
{
    const double nd_sign = (handedness == Handedness::Right) ? -1.0 : 1.0; // non-dominant side avoids hand shadow
    const double d_sign = -nd_sign;

    // Prioritized candidate placements around anchor
    std::vector<Rect> cands = {
        {anchor.x - 0.5 * w, anchor.y - h - gap_y, w, h},                           // directly above
        {anchor.x + nd_sign * (0.5 * w + gap_x) - 0.5 * w, anchor.y - h - gap_y, w, h}, // upper non-dominant
        {anchor.x + (nd_sign < 0 ? -w - gap_x : gap_x), anchor.y - 0.5 * h, w, h},  // non-dominant side
        {anchor.x + (d_sign < 0 ? -w - gap_x : gap_x), anchor.y - 0.5 * h, w, h},   // dominant side
        {anchor.x - 0.5 * w, anchor.y + gap_y, w, h},                               // directly below
    };

    // Add clamped versions of those candidates inside every allowed pane + structured 5x5 pane sweep
    for (const auto& p : allowed_panes) {
        if (p.w + 1e-3 < w || p.h + 1e-3 < h) continue;
        const double max_x = std::max(p.x, p.right() - w);
        const double max_y = std::max(p.y, p.bottom() - h);
        for (std::size_t i = 0; i < 5; ++i) {
            cands.push_back({std::clamp(cands[i].x, p.x, max_x), std::clamp(cands[i].y, p.y, max_y), w, h});
        }
        // Corner & edge-center deterministic candidates
        constexpr std::array<double, 5> fracs = {0.0, 0.25, 0.5, 0.75, 1.0};
        for (double fy : fracs) {
            for (double fx : fracs) {
                cands.push_back({p.x + fx * (max_x - p.x), p.y + fy * (max_y - p.y), w, h});
            }
        }
    }

    // Two-pass scoring: pass 0 enforces breathing gap around obstacles, pass 1 allows exact 0-px clearance
    for (int pass = 0; pass < 2; ++pass) {
        const double pad_x = (pass == 0) ? (0.4 * gap_x) : 0.0;
        const double pad_y = (pass == 0) ? (0.4 * gap_y) : 0.0;
        std::optional<Rect> best;
        double best_score = std::numeric_limits<double>::infinity();

        for (std::size_t i = 0; i < cands.size(); ++i) {
            const Rect& c = cands[i];
            if (!is_rect_clear(c, allowed_panes, obstacles, pad_x, pad_y, finger_pt, finger_rad_px)) continue;
            const Vec2 cc = c.center();
            const double dist = cc.dist(anchor);
            // Slight preference for placing above anchor & on non-dominant side
            const double dir_bonus = (cc.y < anchor.y ? -0.15 * h : 0.0)
                                   + ((cc.x - anchor.x) * nd_sign > 0.0 ? -0.08 * w : 0.0);
            const double score = dist + dir_bonus;
            if (score < best_score) {
                best_score = score;
                best = c;
            }
        }
        if (best) return best;
    }
    return std::nullopt;
}

/// Builds evenly spaced physical-minimum hit-target rects inside a horizontal or vertical bar.
inline std::vector<Rect> build_bar_targets(
    const Rect& bar,
    BarOrientation orient,
    std::size_t count,
    double btn_w,
    double btn_h,
    double gap_x,
    double gap_y,
    double pad_x,
    double pad_y)
{
    std::vector<Rect> out;
    out.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        if (orient == BarOrientation::Horizontal) {
            out.push_back({bar.x + pad_x + static_cast<double>(i) * (btn_w + gap_x), bar.y + pad_y, btn_w, btn_h});
        } else {
            out.push_back({bar.x + pad_x, bar.y + pad_y + static_cast<double>(i) * (btn_h + gap_y), btn_w, btn_h});
        }
    }
    return out;
}

} // namespace detail

/// Deterministic, constraint-driven responsive CAD HUD Layout Solver.
/// Guarantees safe-area containment, zero HUD overlap, zero hinge straddling,
/// physical >= 9.0 mm finger hit targets, >= 22 mm loupe clearance, and >= 85% open canvas in IdleNavigate.
inline HudLayoutResult solve_hud_layout(const ViewportEnv& env, const HudQuery& query) {
    HudLayoutResult res;
    res.viewport_rect = env.viewport_rect();
    res.safe_rect = env.safe_rect();
    if (res.safe_rect.empty()) return res;

    const double px_mm_x = env.px_per_mm_x();
    const double px_mm_y = env.px_per_mm_y();
    const double font_s = std::clamp(env.font_scale, 1.0, 1.5);

    res.min_target_mm = (env.modality == InputModality::Finger) ? 9.0 : 6.5;
    res.finger_occlusion_radius_mm = (env.modality == InputModality::Finger) ? 5.5 : 1.5;

    // Physical button size respects both ergonomic minimum AND accessibility font scale
    const double btn_mm = std::max(res.min_target_mm, (env.modality == InputModality::Finger ? 6.8 : 5.4) * font_s);
    const double btn_w = btn_mm * px_mm_x;
    const double btn_h = btn_mm * px_mm_y;
    const double gap_x = 1.0 * px_mm_x;
    const double gap_y = 1.0 * px_mm_y;
    const double pad_x = 0.9 * px_mm_x;
    const double pad_y = 0.9 * px_mm_y;
    const double marg_x = std::min(env.ui_margin_mm * px_mm_x, 0.04 * res.safe_rect.w);
    const double marg_y = std::min(env.ui_margin_mm * px_mm_y, 0.04 * res.safe_rect.h);

    const auto allowed_panes = detail::compute_hinge_free_panes(
        env, res.safe_rect, res.hinge_orientation, res.dominant_pane, res.auxiliary_pane, res.chrome_bounds);

    const Rect dom_work = res.dominant_pane.inset(marg_x, marg_y, marg_x, marg_y);
    const Rect aux_work = res.auxiliary_pane.inset(marg_x, marg_y, marg_x, marg_y);
    const double dom_w_mm = dom_work.w / px_mm_x;
    const double dom_h_mm = dom_work.h / px_mm_y;
    const double safe_h_mm = res.safe_rect.h / px_mm_y;
    const double safe_aspect = res.safe_rect.w / std::max(1.0, res.safe_rect.h);

    // Short landscape phones (e.g. 844x390 dp, 1136x640 px): vacate top/bottom, switch to left/right thumb rails!
    res.short_landscape_rails =
        (res.hinge_orientation == HingeOrientation::None) &&
        (safe_h_mm < 72.0) &&
        (safe_aspect > 1.35);

    std::vector<Rect> obstacles;
    const double viewport_area = std::max(1.0, res.viewport_rect.area());
    // In IdleNavigate with inspector closed, reserve >= 85.5% pure canvas
    const double idle_area_budget = 0.145 * viewport_area;
    double used_hud_area = 0.0;

    // -----------------------------------------------------------------------
    // 1. TopMinimalBar (Hidden during DirectManipulate for maximum clarity)
    // -----------------------------------------------------------------------
    if (query.state != CadState::DirectManipulate) {
        const bool vertical_rail = res.short_landscape_rails;
        const std::size_t desired_top = (dom_w_mm < 75.0 || safe_h_mm < 72.0) ? 2 : 3;

        auto max_fit = [&](double span, double item, double gap, double pad) -> std::size_t {
            const double avail = span - 2.0 * pad;
            if (avail + 1e-6 < item) return 0;
            return 1 + static_cast<std::size_t>(std::floor((avail - item) / (item + gap)));
        };

        std::size_t count = desired_top;
        if (vertical_rail) {
            count = std::min(count, max_fit(aux_work.h, btn_h, gap_y, pad_y));
        } else {
            count = std::min(count, max_fit(aux_work.w, btn_w, gap_x, pad_x));
        }
        count = std::max<std::size_t>(1, count);

        const double bw = vertical_rail
            ? (btn_w + 2.0 * pad_x)
            : (static_cast<double>(count) * btn_w + static_cast<double>(count - 1) * gap_x + 2.0 * pad_x);
        const double bh = vertical_rail
            ? (static_cast<double>(count) * btn_h + static_cast<double>(count - 1) * gap_y + 2.0 * pad_y)
            : (btn_h + 2.0 * pad_y);

        Rect bar_rect{};
        if (vertical_rail) {
            // Non-dominant side margin (left for right-handed, right for left-handed)
            const double bx = (env.handedness == Handedness::Right) ? aux_work.x : (aux_work.right() - bw);
            const double by = aux_work.y + 0.5 * (aux_work.h - bh);
            bar_rect = {bx, by, bw, bh};
        } else {
            // Top corner on non-dominant side of auxiliary pane (never straddles hinge!)
            const double bx = (env.handedness == Handedness::Right) ? aux_work.x : (aux_work.right() - bw);
            const double by = aux_work.y;
            bar_rect = {bx, by, bw, bh};
        }

        if (res.auxiliary_pane.contains(bar_rect)) {
            res.top_bar.visible = true;
            res.top_bar.bounds = bar_rect;
            res.top_bar.orientation = vertical_rail ? BarOrientation::Vertical : BarOrientation::Horizontal;
            res.top_bar.visible_action_count = count;
            res.top_bar.hit_targets = detail::build_bar_targets(
                bar_rect, res.top_bar.orientation, count, btn_w, btn_h, gap_x, gap_y, pad_x, pad_y);
            obstacles.push_back(bar_rect);
            used_hud_area += bar_rect.area();
        }
    }

    // -----------------------------------------------------------------------
    // 2. ContextActionBar (Hick's Law <= 7 actions; auto-hidden during drag, loupe, or numpad)
    // -----------------------------------------------------------------------
    const bool show_context =
        (query.state == CadState::IdleNavigate ||
         query.state == CadState::EntitySelected ||
         query.state == CadState::SketchActive);

    if (show_context) {
        const auto actions = filter_context_actions(query.selection);
        const std::size_t req_n = std::min<std::size_t>(7, std::max<std::size_t>(1, actions.size()));
        const bool vertical_rail = res.short_landscape_rails;

        auto max_fit = [&](double span, double item, double gap, double pad) -> std::size_t {
            const double avail = span - 2.0 * pad;
            if (avail + 1e-6 < item) return 0;
            return 1 + static_cast<std::size_t>(std::floor((avail - item) / (item + gap)));
        };

        std::size_t cap_span = vertical_rail
            ? max_fit(dom_work.h, btn_h, gap_y, pad_y)
            : max_fit(dom_work.w, btn_w, gap_x, pad_x);
        cap_span = std::max<std::size_t>(1, cap_span);

        // Also respect Viewport Supremacy (>= 85.5% open canvas) in IdleNavigate when inspector is closed!
        std::size_t cap_area = req_n;
        if (query.state == CadState::IdleNavigate && query.inspector_detent == 0) {
            const double rem_area = std::max(0.0, idle_area_budget - used_hud_area);
            cap_area = 1;
            for (std::size_t k = req_n; k >= 1; --k) {
                const double cw = vertical_rail
                    ? (btn_w + 2.0 * pad_x)
                    : (static_cast<double>(k) * btn_w + static_cast<double>(k - 1) * gap_x + 2.0 * pad_x);
                const double ch = vertical_rail
                    ? (static_cast<double>(k) * btn_h + static_cast<double>(k - 1) * gap_y + 2.0 * pad_y)
                    : (btn_h + 2.0 * pad_y);
                if (cw * ch <= rem_area) { cap_area = k; break; }
            }
        }

        const std::size_t total_slots = std::min({req_n, cap_span, cap_area});
        const bool has_overflow = (total_slots < req_n);
        const std::size_t direct_actions = has_overflow ? (total_slots > 1 ? total_slots - 1 : 0) : total_slots;
        const std::size_t overflow_cnt = req_n - direct_actions;

        const double cw = vertical_rail
            ? (btn_w + 2.0 * pad_x)
            : (static_cast<double>(total_slots) * btn_w + static_cast<double>(total_slots - 1) * gap_x + 2.0 * pad_x);
        const double ch = vertical_rail
            ? (static_cast<double>(total_slots) * btn_h + static_cast<double>(total_slots - 1) * gap_y + 2.0 * pad_y)
            : (btn_h + 2.0 * pad_y);

        Rect ctx_rect{};
        if (vertical_rail) {
            // Dominant hand's thumb margin (right for right-handed, left for left-handed)
            const double cx = (env.handedness == Handedness::Right) ? (dom_work.right() - cw) : dom_work.x;
            const double cy = dom_work.y + 0.5 * (dom_work.h - ch);
            ctx_rect = {cx, cy, cw, ch};
        } else {
            // Bottom thumb-arc centered inside dominant pane
            const double cx = dom_work.x + 0.5 * (dom_work.w - cw);
            const double cy = dom_work.bottom() - ch;
            ctx_rect = {cx, cy, cw, ch};
        }

        // Verify strictly inside pane and non-overlapping TopMinimalBar
        bool clear = res.dominant_pane.contains(ctx_rect);
        for (const auto& obs : obstacles) if (ctx_rect.intersects(obs)) clear = false;
        if (clear) {
            res.context_bar.visible = true;
            res.context_bar.bounds = ctx_rect;
            res.context_bar.orientation = vertical_rail ? BarOrientation::Vertical : BarOrientation::Horizontal;
            res.context_bar.visible_action_count = direct_actions;
            res.context_bar.overflow_action_count = overflow_cnt;
            res.context_bar.hit_targets = detail::build_bar_targets(
                ctx_rect, res.context_bar.orientation, total_slots, btn_w, btn_h, gap_x, gap_y, pad_x, pad_y);
            obstacles.push_back(ctx_rect);
            used_hud_area += ctx_rect.area();
        }
    }

    // -----------------------------------------------------------------------
    // 3. InspectorSheet (Detents: 0=hidden, 1=peek 28%, 2=expanded 60%)
    // -----------------------------------------------------------------------
    const bool show_inspector =
        (query.inspector_detent > 0) &&
        (query.state == CadState::IdleNavigate || query.state == CadState::EntitySelected || query.state == CadState::SketchActive);

    if (show_inspector) {
        const double detent_frac = (query.inspector_detent == 1) ? 0.28 : 0.56;
        const bool portrait_bottom_sheet =
            (res.hinge_orientation == HingeOrientation::Horizontal) ||
            (safe_aspect < 1.0 && res.hinge_orientation == HingeOrientation::None);

        Rect insp_rect{};
        if (portrait_bottom_sheet) {
            const double top_limit = res.top_bar.visible ? (res.top_bar.bounds.bottom() + gap_y) : dom_work.y;
            const double bot_limit = res.context_bar.visible ? (res.context_bar.bounds.y - gap_y) : dom_work.bottom();
            const double avail_h = std::max(0.0, bot_limit - top_limit);
            const double target_h = std::min(avail_h, std::max(btn_h + 2.0 * pad_y, detent_frac * dom_work.h));
            if (target_h >= btn_h) {
                insp_rect = {dom_work.x, bot_limit - target_h, dom_work.w, target_h};
            }
        } else {
            // Side floating panel inside auxiliary pane (non-dominant side)
            const double max_side_w = std::max(2.0 * btn_w, 0.45 * aux_work.w);
            const double desired_w = std::min(max_side_w, (query.inspector_detent == 1 ? 42.0 : 58.0) * px_mm_x);
            double ix = (env.handedness == Handedness::Right) ? aux_work.x : (aux_work.right() - desired_w);
            double iy = aux_work.y;
            double ih = aux_work.h;
            if (res.top_bar.visible && res.auxiliary_pane.contains(res.top_bar.bounds)) {
                if (res.top_bar.orientation == BarOrientation::Vertical) {
                    // Place strictly beside the vertical TopMinimalBar toward screen center
                    ix = (env.handedness == Handedness::Right)
                        ? (res.top_bar.bounds.right() + gap_x)
                        : (res.top_bar.bounds.x - gap_x - desired_w);
                } else {
                    iy = res.top_bar.bounds.bottom() + gap_y;
                    ih = std::max(0.0, aux_work.bottom() - iy);
                }
            }
            // Also avoid ContextActionBar if sharing the same pane
            if (res.context_bar.visible && res.context_bar.orientation == BarOrientation::Horizontal &&
                res.auxiliary_pane.contains(res.context_bar.bounds)) {
                const double max_bot = res.context_bar.bounds.y - gap_y;
                ih = std::min(ih, std::max(0.0, max_bot - iy));
            }
            const double iw = std::min(desired_w, std::max(0.0, (env.handedness == Handedness::Right)
                ? (aux_work.right() - ix) : (ix + desired_w - aux_work.x)));
            if (iw >= 2.0 * btn_w && ih >= 2.0 * btn_h) {
                insp_rect = {ix, iy, iw, ih};
            }
        }

        bool ok = !insp_rect.empty() && res.safe_rect.contains(insp_rect);
        if (env.fold_hinge_px && insp_rect.intersects(*env.fold_hinge_px)) ok = false;
        for (const auto& obs : obstacles) if (insp_rect.intersects(obs)) ok = false;
        if (ok) {
            res.inspector.visible = true;
            res.inspector.bounds = insp_rect;
            // Include close/collapse header handle target (>= min_target_mm)
            res.inspector.hit_targets = {{insp_rect.right() - pad_x - btn_w, insp_rect.y + pad_y, btn_w, btn_h}};
            obstacles.push_back(insp_rect);
            used_hud_area += insp_rect.area();
        }
    }

    const double finger_rad_px = res.finger_occlusion_radius_mm * std::max(px_mm_x, px_mm_y);
    const std::optional<Vec2> active_finger =
        (query.state == CadState::DirectManipulate || query.state == CadState::LoupePrecisionPick)
            ? query.touch_point_px
            : std::nullopt;

    // -----------------------------------------------------------------------
    // 4. Floating CAD Expression Numpad (NumericEditOverlay - bypasses OS QWERTY!)
    //    Placed BEFORE DimensionPill so the smaller pill never bisects a compact
    //    screen. Automatically switches 4x4 (portrait) <-> 6x3 (short landscape)
    //    while strictly preserving >= 9.0 mm physical finger hit targets!
    // -----------------------------------------------------------------------
    if (query.state == CadState::NumericEditOverlay) {
        const double k_w = res.min_target_mm * px_mm_x;
        const double k_h = res.min_target_mm * px_mm_y;
        const double kg_x = 0.6 * px_mm_x;
        const double kg_y = 0.6 * px_mm_y;
        const double kp_x = 0.8 * px_mm_x;
        const double kp_y = 0.8 * px_mm_y;

        // Portrait 4 cols x 4 keypad rows (live expression shown in DimensionPill)
        const double p_w = 4.0 * k_w + 3.0 * kg_x + 2.0 * kp_x;
        const double p_h = 4.0 * k_h + 3.0 * kg_y + 2.0 * kp_y;

        // Compact Short-Landscape 6 cols x 3 rows
        const double l_w = 6.0 * k_w + 5.0 * kg_x + 2.0 * kp_x;
        const double l_h = 3.0 * k_h + 2.0 * kg_y + 2.0 * kp_y;

        const bool prefer_landscape = (dom_h_mm < 62.0) && (dom_w_mm >= 60.0);
        // Anchor numpad near bottom thumb-arc of dominant pane on portrait, or beside anchor on larger screens
        const Vec2 raw_anchor = query.selection_anchor_px.value_or(res.dominant_pane.center());
        const Vec2 numpad_anchor = (dom_w_mm < 75.0 && !prefer_landscape)
            ? Vec2{dom_work.center().x, dom_work.bottom() - 0.5 * p_h}
            : raw_anchor;

        auto try_place_numpad = [&](NumpadGridMode mode, double nw, double nh, std::size_t cols, std::size_t rows) -> bool {
            if (auto placed = detail::place_popover_collision_free(
                    nw, nh, numpad_anchor, 1.2 * px_mm_x, 1.2 * px_mm_y,
                    allowed_panes, obstacles, active_finger, finger_rad_px, env.handedness)) {
                res.numpad_mode = mode;
                res.numpad.visible = true;
                res.numpad.bounds = *placed;
                res.numpad.hit_targets.clear();
                res.numpad.hit_targets.reserve(cols * rows);
                for (std::size_t r = 0; r < rows; ++r) {
                    for (std::size_t c = 0; c < cols; ++c) {
                        res.numpad.hit_targets.push_back({
                            placed->x + kp_x + static_cast<double>(c) * (k_w + kg_x),
                            placed->y + kp_y + static_cast<double>(r) * (k_h + kg_y),
                            k_w, k_h
                        });
                    }
                }
                obstacles.push_back(*placed);
                used_hud_area += placed->area();
                return true;
            }
            return false;
        };

        bool ok = false;
        if (prefer_landscape) {
            ok = try_place_numpad(NumpadGridMode::ShortLandscape6x3, l_w, l_h, 6, 3);
            if (!ok) ok = try_place_numpad(NumpadGridMode::Portrait4x5, p_w, p_h, 4, 4);
        } else {
            ok = try_place_numpad(NumpadGridMode::Portrait4x5, p_w, p_h, 4, 4);
            if (!ok) ok = try_place_numpad(NumpadGridMode::ShortLandscape6x3, l_w, l_h, 6, 3);
        }
        (void)ok;
    }

    // -----------------------------------------------------------------------
    // 5. Floating DimensionPill (EntitySelected / DirectManipulate / NumericEditOverlay)
    // -----------------------------------------------------------------------
    const bool show_dim =
        (query.state == CadState::EntitySelected ||
         query.state == CadState::DirectManipulate ||
         query.state == CadState::NumericEditOverlay);

    if (show_dim) {
        const Vec2 anchor = (query.state == CadState::NumericEditOverlay && res.numpad.visible)
            ? Vec2{res.numpad.bounds.center().x, res.numpad.bounds.y}
            : query.selection_anchor_px.value_or(res.dominant_pane.center());
        const double pill_w = std::min(dom_work.w * 0.65, std::max(2.2 * btn_w, 22.0 * px_mm_x * std::sqrt(font_s)));
        const double pill_h = std::max(btn_h, 9.0 * px_mm_y);

        if (auto placed = detail::place_popover_collision_free(
                pill_w, pill_h, anchor, 1.5 * px_mm_x, 1.8 * px_mm_y,
                allowed_panes, obstacles, active_finger, finger_rad_px, env.handedness)) {
            res.dimension_pill.visible = true;
            res.dimension_pill.bounds = *placed;
            res.dimension_pill.hit_targets = {*placed};
            obstacles.push_back(*placed);
            used_hud_area += placed->area();
        }
    }

    // -----------------------------------------------------------------------
    // 6. Offset 2.5x Magnifying Loupe (LoupePrecisionPick)
    //    Enforces center-to-finger clearance >= 22.0 mm AND dynamically flips
    //    away from top bezel/notch, fold hinge, HUD chrome, and fingertip disc!
    // -----------------------------------------------------------------------
    if (query.state == CadState::LoupePrecisionPick) {
        const Vec2 touch = query.touch_point_px.value_or(res.dominant_pane.center());
        const double min_pane_mm = std::min(res.safe_rect.w / px_mm_x, res.safe_rect.h / px_mm_y);
        const double loupe_d_mm = std::clamp(22.0, 16.0, std::max(16.0, min_pane_mm * 0.42));
        const double lw = loupe_d_mm * px_mm_x;
        const double lh = loupe_d_mm * px_mm_y;

        const double nd_dir = (env.handedness == Handedness::Right) ? -1.0 : 1.0;
        // Ordered directional angles (radians, screen +Y down): -pi/2 is directly ABOVE finger!
        const std::vector<double> pref_angles = {
            -0.5 * kPi,                                      // directly above
            -0.5 * kPi + nd_dir * 0.25 * kPi,               // upper non-dominant diagonal
            -0.5 * kPi - nd_dir * 0.25 * kPi,               // upper dominant diagonal
            (nd_dir < 0.0) ? kPi : 0.0,                      // non-dominant side
            (nd_dir < 0.0) ? 0.0 : kPi,                      // dominant side
            0.5 * kPi - nd_dir * 0.25 * kPi,                // lower non-dominant diagonal
            0.5 * kPi,                                       // directly below (top-bezel flip!)
            0.5 * kPi + nd_dir * 0.25 * kPi,                // lower dominant diagonal
        };

        auto test_loupe = [&](double cx, double cy) -> std::optional<std::pair<Rect, double>> {
            const Rect r{cx - 0.5 * lw, cy - 0.5 * lh, lw, lh};
            if (!detail::is_rect_clear(r, allowed_panes, obstacles, 0.0, 0.0, touch, finger_rad_px)) {
                return std::nullopt;
            }
            const double dx_mm = (cx - touch.x) / px_mm_x;
            const double dy_mm = (cy - touch.y) / px_mm_y;
            const double dist_mm = std::hypot(dx_mm, dy_mm);
            if (dist_mm < 22.0 - 1e-4) return std::nullopt;
            return std::make_pair(r, dist_mm);
        };

        std::optional<std::pair<Rect, double>> chosen;
        for (double rad_mm : {23.0, 25.0, 28.0, 32.0, 38.0}) {
            // Try preferred ergonomic angles first
            for (double ang : pref_angles) {
                const double cx = touch.x + rad_mm * std::cos(ang) * px_mm_x;
                const double cy = touch.y + rad_mm * std::sin(ang) * px_mm_y;
                if (auto ok = test_loupe(cx, cy)) { chosen = ok; break; }
            }
            if (chosen) break;
            // Fine 24-angle ring sweep
            for (int i = 0; i < 24; ++i) {
                const double ang = -0.5 * kPi + kTau * (static_cast<double>(i) / 24.0);
                const double cx = touch.x + rad_mm * std::cos(ang) * px_mm_x;
                const double cy = touch.y + rad_mm * std::sin(ang) * px_mm_y;
                if (auto ok = test_loupe(cx, cy)) { chosen = ok; break; }
            }
            if (chosen) break;
        }
        // Fallback: systematic scan inside all hinge-free panes for nearest valid point >= 22mm away
        if (!chosen) {
            double best_d = std::numeric_limits<double>::infinity();
            for (const auto& p : allowed_panes) {
                if (p.w < lw || p.h < lh) continue;
                for (int gy = 0; gy <= 8; ++gy) {
                    for (int gx = 0; gx <= 8; ++gx) {
                        const double cx = p.x + 0.5 * lw + (p.w - lw) * (static_cast<double>(gx) / 8.0);
                        const double cy = p.y + 0.5 * lh + (p.h - lh) * (static_cast<double>(gy) / 8.0);
                        if (auto ok = test_loupe(cx, cy); ok && ok->second < best_d) {
                            best_d = ok->second;
                            chosen = ok;
                        }
                    }
                }
            }
        }

        if (chosen) {
            res.loupe.visible = true;
            res.loupe.bounds = chosen->first;
            res.loupe_clearance_mm = chosen->second;
            obstacles.push_back(chosen->first);
            used_hud_area += chosen->first.area();
        }
    }

    res.unobstructed_canvas_ratio = std::clamp(1.0 - (used_hud_area / viewport_area), 0.0, 1.0);
    return res;
}

/// Mathematical invariant verifier for any solved HudLayoutResult.
inline LayoutInvariantReport verify_layout_invariants(
    const ViewportEnv& env,
    const HudQuery& query,
    const HudLayoutResult& layout)
{
    LayoutInvariantReport rep;
    rep.safe_area_ok = true;
    rep.zero_overlap_ok = true;
    rep.hinge_clear_ok = true;
    rep.occlusion_clear_ok = true;
    rep.min_target_ok = true;
    rep.canvas_ratio_ok = true;
    rep.loupe_clearance_ok = true;

    const auto els = layout.visible_elements();
    const double px_mm_x = env.px_per_mm_x();
    const double px_mm_y = env.px_per_mm_y();

    // 1. Safe-area containment & 3. Fold-hinge clearance
    for (const auto* el : els) {
        if (!layout.safe_rect.contains(el->bounds)) {
            rep.safe_area_ok = false;
            rep.message = "HUD element escaped safe_rect";
        }
        if (env.fold_hinge_px && el->bounds.intersects(*env.fold_hinge_px)) {
            rep.hinge_clear_ok = false;
            rep.message = "HUD element straddles fold_hinge_px";
        }
        // 5. Physical ergonomic hit-target floor
        for (const auto& t : el->hit_targets) {
            const double tw_mm = t.w / px_mm_x;
            const double th_mm = t.h / px_mm_y;
            rep.worst_target_mm = std::min({rep.worst_target_mm, tw_mm, th_mm});
            if (tw_mm < layout.min_target_mm - 1e-3 || th_mm < layout.min_target_mm - 1e-3) {
                rep.min_target_ok = false;
                rep.message = "Interactive target below physical min_target_mm";
            }
            if (!el->bounds.contains(t)) {
                rep.safe_area_ok = false;
                rep.message = "Hit target escaped parent HUD bounds";
            }
        }
    }

    // 2. Pairwise zero overlap across all visible HUD elements
    double sum_area = 0.0;
    for (std::size_t i = 0; i < els.size(); ++i) {
        sum_area += els[i]->bounds.area();
        for (std::size_t j = i + 1; j < els.size(); ++j) {
            if (els[i]->bounds.intersects(els[j]->bounds)) {
                rep.zero_overlap_ok = false;
                rep.message = "Pairwise overlap between visible HUD elements";
            }
        }
    }

    // 4. Fingertip occlusion & Loupe >= 22 mm clearance
    const double finger_rad_px = layout.finger_occlusion_radius_mm * std::max(px_mm_x, px_mm_y);
    if (query.state == CadState::LoupePrecisionPick) {
        if (!layout.loupe.visible || layout.loupe_clearance_mm < 22.0 - 1e-3) {
            rep.loupe_clearance_ok = false;
            rep.message = "MagnifyingLoupe missing or clearance < 22.0 mm";
        }
        if (query.touch_point_px && layout.loupe.visible &&
            layout.loupe.bounds.intersects_circle(query.touch_point_px->x, query.touch_point_px->y, finger_rad_px)) {
            rep.occlusion_clear_ok = false;
            rep.message = "MagnifyingLoupe intersects fingertip occlusion disc";
        }
    }
    if (query.state == CadState::DirectManipulate && query.touch_point_px && layout.dimension_pill.visible) {
        if (layout.dimension_pill.bounds.intersects_circle(query.touch_point_px->x, query.touch_point_px->y, finger_rad_px)) {
            rep.occlusion_clear_ok = false;
            rep.message = "DimensionPill intersects fingertip occlusion disc";
        }
    }
    if (query.state == CadState::NumericEditOverlay && !layout.numpad.visible) {
        rep.zero_overlap_ok = false;
        rep.message = "CadExpressionNumpad failed to place collision-free";
    }

    // 6. Viewport Supremacy ratio (computed directly from disjoint HUD union area)
    rep.measured_canvas_ratio = 1.0 - (sum_area / std::max(1.0, layout.viewport_rect.area()));
    if (query.state == CadState::IdleNavigate && query.inspector_detent == 0 && rep.measured_canvas_ratio < 0.85 - 1e-6) {
        rep.canvas_ratio_ok = false;
        rep.message = "IdleNavigate unobstructed canvas ratio < 85%";
    }
    if (query.state == CadState::DirectManipulate && rep.measured_canvas_ratio < 0.90 - 1e-6) {
        rep.canvas_ratio_ok = false;
        rep.message = "DirectManipulate unobstructed canvas ratio < 90%";
    }

    rep.valid = rep.safe_area_ok && rep.zero_overlap_ok && rep.hinge_clear_ok &&
                rep.occlusion_clear_ok && rep.min_target_ok && rep.canvas_ratio_ok &&
                rep.loupe_clearance_ok;
    if (rep.valid) rep.message = "OK";
    return rep;
}

} // namespace tcad
