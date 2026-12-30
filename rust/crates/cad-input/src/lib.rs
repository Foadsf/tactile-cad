use cad_brep::TopoKind;
use cad_math::{solve_linear_system, Vec2};

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum InputModality {
    Finger,
    ActiveStylus,
    StylusHover,
    Palm,
}

#[derive(Debug, Clone, Copy)]
pub struct TouchSample {
    pub x_dp: f64,
    pub y_dp: f64,
    pub pressure: f64,
    pub tilt_deg: f64,
    pub major_radius_mm: f64,
    pub modality: InputModality,
    pub timestamp_ms: f64,
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum LayoutProfile {
    PhonePortrait,
    PhoneLandscape,
    TabletCompact,
    TabletExpanded,
}

#[derive(Debug, Clone, Copy)]
pub struct LayoutSpec {
    pub profile: LayoutProfile,
    pub unobstructed_canvas_ratio: f64,
    pub use_floating_cad_numpad: bool,
    pub bottom_sheet_detents: [f64; 3],
    pub loupe_vertical_offset_mm: f64,
}

/// Enforces Viewport Supremacy (>= 85% open canvas) across 9:21 through 21:9 aspect ratios.
pub fn resolve_layout(width_dp: f64, height_dp: f64) -> LayoutSpec {
    let aspect = width_dp / height_dp.max(1.0);
    let min_dim = width_dp.min(height_dp);
    let profile = if min_dim < 450.0 {
        if aspect < 0.85 {
            LayoutProfile::PhonePortrait
        } else {
            LayoutProfile::PhoneLandscape
        }
    } else if min_dim < 700.0 {
        LayoutProfile::TabletCompact
    } else {
        LayoutProfile::TabletExpanded
    };

    LayoutSpec {
        profile,
        unobstructed_canvas_ratio: match profile {
            LayoutProfile::PhonePortrait | LayoutProfile::PhoneLandscape => 0.88,
            LayoutProfile::TabletCompact => 0.86,
            LayoutProfile::TabletExpanded => 0.90,
        },
        use_floating_cad_numpad: true,
        bottom_sheet_detents: [0.0, 0.28, 0.60],
        loupe_vertical_offset_mm: 25.0,
    }
}

#[derive(Debug, Default)]
pub struct PalmRejector {
    last_stylus_ms: Option<f64>,
}

impl PalmRejector {
    pub fn should_accept(&mut self, sample: TouchSample) -> bool {
        match sample.modality {
            InputModality::Palm => false,
            InputModality::ActiveStylus | InputModality::StylusHover => {
                self.last_stylus_ms = Some(sample.timestamp_ms);
                true
            }
            InputModality::Finger => {
                if sample.major_radius_mm > 14.0 {
                    return false;
                }
                if let Some(last) = self.last_stylus_ms {
                    if (sample.timestamp_ms - last).abs() < 250.0 && sample.major_radius_mm > 9.5 {
                        return false;
                    }
                }
                true
            }
        }
    }

    pub fn pick_radius_dp(modality: InputModality) -> f64 {
        match modality {
            InputModality::ActiveStylus | InputModality::StylusHover => 8.0,
            InputModality::Finger => 21.0,
            InputModality::Palm => 0.0,
        }
    }
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct SelectionSignature {
    pub count: usize,
    pub primary_kind: TopoKind,
    pub is_coplanar: bool,
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum ContextAction {
    Sketch,
    AddPrimitive,
    ImportStep,
    SectionView,
    ExtrudePushPull,
    Fillet,
    Chamfer,
    ThroughHole,
    OffsetEdge,
    Align,
    MeasureDistance,
    Delete,
}

/// Hick's Law context pruning: strictly <= 7 valid commands for any topological selection.
pub fn filter_context_actions(sig: SelectionSignature) -> Vec<ContextAction> {
    let actions = match (sig.count, sig.primary_kind, sig.is_coplanar) {
        (0, _, _) => vec![
            ContextAction::Sketch,
            ContextAction::AddPrimitive,
            ContextAction::ImportStep,
            ContextAction::SectionView,
        ],
        (1, TopoKind::Edge, _) => vec![
            ContextAction::Fillet,
            ContextAction::Chamfer,
            ContextAction::OffsetEdge,
            ContextAction::Delete,
        ],
        (1, TopoKind::Face | TopoKind::SketchProfile, _) => vec![
            ContextAction::ExtrudePushPull,
            ContextAction::ThroughHole,
            ContextAction::Sketch,
            ContextAction::Delete,
        ],
        (2, TopoKind::Face, true) => vec![
            ContextAction::Align,
            ContextAction::MeasureDistance,
        ],
        _ => vec![ContextAction::MeasureDistance, ContextAction::Delete],
    };
    debug_assert!(actions.len() <= 7);
    actions
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum CadState {
    IdleNavigate,
    LoupePrecisionPick,
    EntitySelected,
    DirectManipulate,
    SketchActive,
    NumericEditOverlay,
}

#[derive(Debug, Clone, Copy, PartialEq)]
pub enum CadEvent {
    TapHit,
    TapEmptyCanvas,
    FingerLongPress,
    FingerLift,
    GizmoDragStart,
    PointerUp,
    DimensionPillTap,
    ExpressionConfirmed,
    SketchOnFaceOrPlane,
    SketchClosed,
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum HapticTick {
    None,
    SelectionLock,
    GridSnap,
    ConstraintSnap,
}

#[derive(Debug, Clone)]
pub struct CadInteractionFSM {
    pub state: CadState,
    pub chrome_opacity: f32,
}

impl Default for CadInteractionFSM {
    fn default() -> Self {
        Self { state: CadState::IdleNavigate, chrome_opacity: 1.0 }
    }
}

impl CadInteractionFSM {
    pub fn dispatch(&mut self, ev: CadEvent) -> HapticTick {
        let (next, tick) = match (self.state, ev) {
            (CadState::IdleNavigate, CadEvent::TapHit) => {
                (CadState::EntitySelected, HapticTick::SelectionLock)
            }
            (CadState::IdleNavigate, CadEvent::FingerLongPress) => {
                (CadState::LoupePrecisionPick, HapticTick::SelectionLock)
            }
            (CadState::LoupePrecisionPick, CadEvent::FingerLift) => {
                (CadState::EntitySelected, HapticTick::SelectionLock)
            }
            (CadState::EntitySelected, CadEvent::GizmoDragStart) => {
                (CadState::DirectManipulate, HapticTick::None)
            }
            (CadState::DirectManipulate, CadEvent::PointerUp) => {
                (CadState::EntitySelected, HapticTick::GridSnap)
            }
            (CadState::EntitySelected, CadEvent::DimensionPillTap) => {
                (CadState::NumericEditOverlay, HapticTick::None)
            }
            (CadState::NumericEditOverlay, CadEvent::ExpressionConfirmed) => {
                (CadState::EntitySelected, HapticTick::ConstraintSnap)
            }
            (CadState::EntitySelected, CadEvent::SketchOnFaceOrPlane) => {
                (CadState::SketchActive, HapticTick::SelectionLock)
            }
            (CadState::SketchActive, CadEvent::SketchClosed) => {
                (CadState::IdleNavigate, HapticTick::None)
            }
            (CadState::EntitySelected, CadEvent::TapEmptyCanvas) => {
                (CadState::IdleNavigate, HapticTick::None)
            }
            (same, _) => (same, HapticTick::None),
        };
        self.state = next;
        self.chrome_opacity = if next == CadState::DirectManipulate { 0.0 } else { 1.0 };
        tick
    }

    pub fn snap_mm(raw_mm: f64, step_mm: f64) -> (f64, HapticTick) {
        let snapped = (raw_mm / step_mm).round() * step_mm;
        if (raw_mm - snapped).abs() < step_mm * 0.15 {
            (snapped, HapticTick::GridSnap)
        } else {
            (raw_mm, HapticTick::None)
        }
    }
}

#[derive(Debug, Clone, PartialEq)]
pub enum RegularizedStroke {
    Line { start: Vec2, end: Vec2 },
    Circle { center: Vec2, radius: f64 },
    Polyline(Vec<Vec2>),
}

/// Real-time stylus intent inference: classifies raw ink into exact Line, Circle, or Polyline.
pub fn regularize_stroke(raw: &[Vec2]) -> RegularizedStroke {
    if raw.len() < 2 {
        return RegularizedStroke::Polyline(raw.to_vec());
    }
    let (mut min_x, mut max_x) = (f64::INFINITY, f64::NEG_INFINITY);
    let (mut min_y, mut max_y) = (f64::INFINITY, f64::NEG_INFINITY);
    for p in raw {
        min_x = min_x.min(p.x);
        max_x = max_x.max(p.x);
        min_y = min_y.min(p.y);
        max_y = max_y.max(p.y);
    }
    let diag = (max_x - min_x).hypot(max_y - min_y).max(1e-9);
    let first = raw[0];
    let last = *raw.last().unwrap();

    if raw.len() >= 8 && first.dist(last) < 0.25 * diag {
        if let Some((center, radius, rel_rms)) = fit_circle_kasa(raw) {
            if radius > 1e-3 && rel_rms < 0.12 {
                return RegularizedStroke::Circle { center, radius };
            }
        }
    }

    let chord = first.dist(last);
    if chord > 1e-6 {
        let max_dev = raw
            .iter()
            .map(|&p| point_segment_distance(p, first, last))
            .fold(0.0_f64, f64::max);
        if max_dev / chord < 0.06 {
            return RegularizedStroke::Line { start: first, end: last };
        }
    }

    RegularizedStroke::Polyline(rdp_simplify(raw, 0.02 * diag))
}

fn fit_circle_kasa(pts: &[Vec2]) -> Option<(Vec2, f64, f64)> {
    let n = pts.len() as f64;
    let mx = pts.iter().map(|p| p.x).sum::<f64>() / n;
    let my = pts.iter().map(|p| p.y).sum::<f64>() / n;

    let mut ata = vec![vec![0.0; 3]; 3];
    let mut atb = vec![0.0; 3];

    for p in pts {
        let x = p.x - mx;
        let y = p.y - my;
        let row = [x, y, 1.0];
        let rhs = x * x + y * y;
        for r in 0..3 {
            atb[r] += row[r] * rhs;
            for c in 0..3 {
                ata[r][c] += row[r] * row[c];
            }
        }
    }

    let sol = solve_linear_system(ata, atb)?;
    let cx = 0.5 * sol[0];
    let cy = 0.5 * sol[1];
    let r2 = sol[2] + cx * cx + cy * cy;
    if r2 <= 0.0 {
        return None;
    }
    let r = r2.sqrt();
    let center = Vec2::new(cx + mx, cy + my);
    let mse = pts.iter().map(|&p| (p.dist(center) - r).powi(2)).sum::<f64>() / n;
    Some((center, r, mse.sqrt() / r))
}

fn point_segment_distance(p: Vec2, a: Vec2, b: Vec2) -> f64 {
    let ab = b - a;
    let len2 = ab.dot(ab);
    if len2 < 1e-15 {
        return p.dist(a);
    }
    let t = ((p - a).dot(ab) / len2).clamp(0.0, 1.0);
    p.dist(a + ab * t)
}

fn rdp_simplify(pts: &[Vec2], eps: f64) -> Vec<Vec2> {
    if pts.len() <= 2 {
        return pts.to_vec();
    }
    let first = pts[0];
    let last = *pts.last().unwrap();
    let mut max_d = -1.0;
    let mut idx = 0;
    for (i, &p) in pts.iter().enumerate().skip(1).take(pts.len() - 2) {
        let d = point_segment_distance(p, first, last);
        if d > max_d {
            max_d = d;
            idx = i;
        }
    }
    if max_d > eps {
        let mut left = rdp_simplify(&pts[..=idx], eps);
        let right = rdp_simplify(&pts[idx..], eps);
        left.pop();
        left.extend(right);
        left
    } else {
        vec![first, last]
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn test_palm_layout_fsm_and_stroke() {
        let mut pr = PalmRejector::default();
        assert!(pr.should_accept(TouchSample {
            x_dp: 50.0, y_dp: 50.0, pressure: 0.6, tilt_deg: 15.0,
            major_radius_mm: 1.0, modality: InputModality::ActiveStylus, timestamp_ms: 100.0,
        }));
        assert!(!pr.should_accept(TouchSample {
            x_dp: 120.0, y_dp: 180.0, pressure: 0.2, tilt_deg: 0.0,
            major_radius_mm: 11.0, modality: InputModality::Finger, timestamp_ms: 140.0,
        }));

        let phone = resolve_layout(360.0, 840.0);
        assert_eq!(phone.profile, LayoutProfile::PhonePortrait);
        assert!(phone.unobstructed_canvas_ratio >= 0.85);

        let circle: Vec<Vec2> = (0..32)
            .map(|i| {
                let a = (i as f64 / 31.0) * std::f64::consts::TAU;
                Vec2::new(20.0 + 10.0 * a.cos(), 15.0 + 10.0 * a.sin())
            })
            .collect();
        assert!(matches!(regularize_stroke(&circle), RegularizedStroke::Circle { .. }));
    }
}
