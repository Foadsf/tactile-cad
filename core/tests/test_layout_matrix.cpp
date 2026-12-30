#include "tcad/layout.hpp"

#include <cmath>
#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <string>
#include <vector>

using namespace tcad;

struct DevicePreset {
    std::string name;
    double w_px, h_px;
    double dpi_x, dpi_y;
    EdgeInsets insets;
    std::optional<Rect> hinge;
};

int main() {
    // 14 real-world extreme hardware geometries spanning 9:23.6 narrow covers to 32:9 ultrawides,
    // including notches/Dynamic Islands, short landscape phones, vertical book-fold hinges,
    // horizontal Flex-mode hinges, 1/3 iPad Slide Over, and 110..460 PPI displays.
    const std::vector<DevicePreset> devices = {
        {"iPhone_SE_4in_Portrait",       640, 1136, 326, 326, {40, 0, 0, 0}, std::nullopt},
        {"iPhone_SE_4in_Landscape",     1136,  640, 326, 326, {0, 0, 0, 0}, std::nullopt},
        {"iPhone_16Pro_Portrait_Notch", 1206, 2622, 460, 460, {177, 0, 102, 0}, std::nullopt},
        {"iPhone_16Pro_ShortLandscape", 2622, 1206, 460, 460, {0, 102, 63, 177}, std::nullopt},
        {"Xperia_21x9_Portrait",        1080, 2520, 449, 449, {96, 0, 72, 0}, std::nullopt},
        {"Xperia_21x9_ShortLandscape",  2520, 1080, 449, 449, {0, 72, 48, 96}, std::nullopt},
        {"ZFold_Cover_9x23_Narrow",      968, 2376, 410, 410, {110, 0, 68, 0}, std::nullopt},
        {"ZFold_Unfolded_VertHinge",    1856, 2160, 374, 374, {72, 0, 60, 0}, Rect{908, 0, 40, 2160}},
        {"ZFlip_FlexMode_HorizHinge",   1080, 2640, 425, 425, {88, 0, 64, 0}, Rect{0, 1295, 1080, 50}},
        {"iPadOS_SlideOver_1_3_Split",   640, 2048, 264, 264, {48, 0, 40, 0}, std::nullopt},
        {"iPad_Mini_8_3_Landscape",     2266, 1488, 326, 326, {48, 0, 40, 0}, std::nullopt},
        {"iPad_Pro_13_Portrait",        2064, 2752, 264, 264, {48, 0, 40, 0}, std::nullopt},
        {"Galaxy_Tab_S10_Ultra_16x10",  2960, 1848, 239, 239, {40, 0, 36, 0}, std::nullopt},
        {"Monitor_32x9_SuperUltrawide", 5120, 1440, 109, 109, {0, 0, 48, 0}, std::nullopt},
    };

    const std::vector<CadState> states = {
        CadState::IdleNavigate,
        CadState::LoupePrecisionPick,
        CadState::EntitySelected,
        CadState::DirectManipulate,
        CadState::SketchActive,
        CadState::NumericEditOverlay,
    };

    const std::vector<InputModality> modalities = {InputModality::Finger, InputModality::ActiveStylus};
    const std::vector<Handedness> hands = {Handedness::Right, Handedness::Left};
    const std::vector<double> font_scales = {1.0, 1.25, 1.5};

    std::size_t total_cases = 0;
    std::size_t passed_cases = 0;
    double min_idle_canvas = 1.0;
    double min_drag_canvas = 1.0;
    double min_finger_target_mm = 999.0;
    double min_loupe_clearance_mm = 999.0;

    for (const auto& dev : devices) {
        for (auto mod : modalities) {
            for (auto hand : hands) {
                for (double fs : font_scales) {
                    ViewportEnv env;
                    env.width_px = dev.w_px;
                    env.height_px = dev.h_px;
                    env.dpi_x = dev.dpi_x;
                    env.dpi_y = dev.dpi_y;
                    env.safe_insets = dev.insets;
                    env.fold_hinge_px = dev.hinge;
                    env.modality = mod;
                    env.handedness = hand;
                    env.font_scale = fs;

                    const Rect safe = env.safe_rect();
                    // 5 adversarial touch / selection anchors: center, top-bezel/notch edge,
                    // top-left corner, bottom-right thumb corner, and near-hinge/mid-left!
                    const std::vector<Vec2> anchors = {
                        safe.center(),
                        {safe.x + 0.50 * safe.w, safe.y + 0.04 * safe.h},  // forces top-bezel flip!
                        {safe.x + 0.06 * safe.w, safe.y + 0.06 * safe.h},
                        {safe.x + 0.94 * safe.w, safe.y + 0.92 * safe.h},
                        {safe.x + 0.48 * safe.w, safe.y + 0.52 * safe.h},  // right next to center hinge!
                    };

                    for (auto st : states) {
                        const std::vector<std::uint8_t> detents =
                            (st == CadState::IdleNavigate || st == CadState::EntitySelected)
                                ? std::vector<std::uint8_t>{0, 1, 2}
                                : std::vector<std::uint8_t>{0};

                        for (std::uint8_t det : detents) {
                            const std::size_t n_anchors =
                                (st == CadState::LoupePrecisionPick || st == CadState::DirectManipulate ||
                                 st == CadState::EntitySelected || st == CadState::NumericEditOverlay)
                                    ? anchors.size()
                                    : 1;

                            for (std::size_t ai = 0; ai < n_anchors; ++ai) {
                                HudQuery q;
                                q.state = st;
                                q.selection = (st == CadState::IdleNavigate)
                                    ? SelectionSignature{0, TopoKind::None, false}
                                    : SelectionSignature{1, TopoKind::Face, false};
                                q.inspector_detent = det;
                                q.selection_anchor_px = anchors[ai];
                                q.touch_point_px = anchors[ai];

                                const auto layout = solve_hud_layout(env, q);
                                const auto rep = verify_layout_invariants(env, q, layout);
                                ++total_cases;

                                if (!rep.valid) {
                                    std::cerr << "LAYOUT INVARIANT FAILURE!\n"
                                              << "  Device=" << dev.name
                                              << " mod=" << static_cast<int>(mod)
                                              << " hand=" << static_cast<int>(hand)
                                              << " font=" << fs
                                              << " state=" << static_cast<int>(st)
                                              << " detent=" << static_cast<int>(det)
                                              << " anchor_idx=" << ai
                                              << "\n  Reason: " << rep.message
                                              << " (canvas=" << rep.measured_canvas_ratio
                                              << ", worst_mm=" << rep.worst_target_mm
                                              << ", loupe_mm=" << layout.loupe_clearance_mm << ")\n";
                                    return 1;
                                }
                                ++passed_cases;

                                if (st == CadState::IdleNavigate && det == 0) {
                                    min_idle_canvas = std::min(min_idle_canvas, rep.measured_canvas_ratio);
                                }
                                if (st == CadState::DirectManipulate) {
                                    min_drag_canvas = std::min(min_drag_canvas, rep.measured_canvas_ratio);
                                }
                                if (mod == InputModality::Finger && rep.worst_target_mm < 500.0) {
                                    min_finger_target_mm = std::min(min_finger_target_mm, rep.worst_target_mm);
                                }
                                if (st == CadState::LoupePrecisionPick) {
                                    min_loupe_clearance_mm = std::min(min_loupe_clearance_mm, layout.loupe_clearance_mm);
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    // Explicit behavioral spot-checks for short-landscape rails, top-bezel loupe flip, and ultrawide clamp
    {
        ViewportEnv short_l;
        short_l.width_px = 2622; short_l.height_px = 1206; short_l.dpi_x = 460; short_l.dpi_y = 460;
        short_l.safe_insets = {0, 102, 63, 177};
        const auto l = solve_hud_layout(short_l, {CadState::NumericEditOverlay, {1, TopoKind::Face, false}, 0, Vec2{1300, 600}, Vec2{1300, 600}});
        if (!l.short_landscape_rails || l.numpad_mode != NumpadGridMode::ShortLandscape6x3) {
            std::cerr << "FAIL: Short landscape phone must use side rails + 6x3 compact numpad\n";
            return 1;
        }
    }
    {
        ViewportEnv notch_phone;
        notch_phone.width_px = 1206; notch_phone.height_px = 2622; notch_phone.dpi_x = 460; notch_phone.dpi_y = 460;
        notch_phone.safe_insets = {177, 0, 102, 0};
        // Touch right beneath the Dynamic Island -> loupe MUST flip below finger (+Y)!
        const Vec2 top_touch{603.0, 210.0};
        const auto l = solve_hud_layout(notch_phone, {CadState::LoupePrecisionPick, {0, TopoKind::None, false}, 0, top_touch, top_touch});
        if (!l.loupe.visible || l.loupe.bounds.center().y <= top_touch.y) {
            std::cerr << "FAIL: Loupe failed to flip downward near top notch bezel\n";
            return 1;
        }
    }
    {
        ViewportEnv uw;
        uw.width_px = 5120; uw.height_px = 1440; uw.dpi_x = 109; uw.dpi_y = 109;
        const auto l = solve_hud_layout(uw, {CadState::IdleNavigate, {0, TopoKind::None, false}, 0, std::nullopt, std::nullopt});
        if (l.chrome_bounds.w >= uw.width_px * 0.75) {
            std::cerr << "FAIL: 32:9 ultrawide chrome was not clamped to ergonomic working span\n";
            return 1;
        }
    }

    std::cout << std::fixed << std::setprecision(3);
    std::cout << "[PASS] Exhaustive Responsive HUD Layout Matrix: " << passed_cases << " / " << total_cases << " configurations PASSED (0 failures)\n";
    std::cout << "       Min IdleNavigate Open Canvas Ratio : " << (min_idle_canvas * 100.0) << "% (>= 85.000% required)\n";
    std::cout << "       Min DirectManipulate Canvas Ratio  : " << (min_drag_canvas * 100.0) << "% (>= 90.000% required)\n";
    std::cout << "       Min Physical Finger Hit Target     : " << min_finger_target_mm << " mm (>= 9.000 mm required)\n";
    std::cout << "       Min Magnifying Loupe Clearance     : " << min_loupe_clearance_mm << " mm (>= 22.000 mm required)\n";
    return 0;
}
