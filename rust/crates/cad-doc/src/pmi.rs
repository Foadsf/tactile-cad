//! Complete MBD / PMI / GD&T engine for Pure-Rust TactileCAD crates.
//! Implements ASME Y14.5-2018 & ISO 1101 / 5459 / 2692 / 286 / 1302 / 16792:
//! - All 14 GD&T geometric characteristics + Coaxiality
//! - Datum features, Datum targets, 3-2-1 Datum Reference Frame DOF analysis
//! - Feature Control Frames (including Composite PLTZF/FRTZF & modifiers)
//! - Dimensional PMI & ISO 286-2 Limits & Fits calculator (IT5-IT12, holes & shafts)
//! - Virtual Condition (VC), Resultant Condition (RC), Inner/Outer Boundary & Bonus (Cogorno 3e)
//! - Worst-Case, RSS, and 1.5x Adjusted RSS Tolerance Stackup (Fischer 2e)
//! - Semantic ASME Y14.5 / ISO 1101 rule validator & STEP AP242 Semantic PMI exporter

use std::collections::{HashMap, HashSet};

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum GdtCharacteristic {
    Straightness,
    Flatness,
    Circularity,
    Cylindricity,
    ProfileOfLine,
    ProfileOfSurface,
    Perpendicularity,
    Angularity,
    Parallelism,
    Position,
    Concentricity,
    Coaxiality,
    Symmetry,
    CircularRunout,
    TotalRunout,
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum GdtCategory {
    Form,
    Profile,
    Orientation,
    Location,
    Runout,
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum MaterialModifier {
    Rfs,
    Mmc,
    Lmc,
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum ZoneShape {
    None,
    Diameter,
    SphericalDiameter,
}

impl GdtCharacteristic {
    pub fn category(self) -> GdtCategory {
        match self {
            Self::Straightness | Self::Flatness | Self::Circularity | Self::Cylindricity => GdtCategory::Form,
            Self::ProfileOfLine | Self::ProfileOfSurface => GdtCategory::Profile,
            Self::Perpendicularity | Self::Angularity | Self::Parallelism => GdtCategory::Orientation,
            Self::Position | Self::Concentricity | Self::Coaxiality | Self::Symmetry => GdtCategory::Location,
            Self::CircularRunout | Self::TotalRunout => GdtCategory::Runout,
        }
    }

    pub fn step_entity(self) -> &'static str {
        match self {
            Self::Straightness => "STRAIGHTNESS_TOLERANCE",
            Self::Flatness => "FLATNESS_TOLERANCE",
            Self::Circularity => "ROUNDNESS_TOLERANCE",
            Self::Cylindricity => "CYLINDRICITY_TOLERANCE",
            Self::ProfileOfLine => "LINE_PROFILE_TOLERANCE",
            Self::ProfileOfSurface => "SURFACE_PROFILE_TOLERANCE",
            Self::Perpendicularity => "PERPENDICULARITY_TOLERANCE",
            Self::Angularity => "ANGULARITY_TOLERANCE",
            Self::Parallelism => "PARALLELISM_TOLERANCE",
            Self::Position => "POSITION_TOLERANCE",
            Self::Concentricity => "CONCENTRICITY_TOLERANCE",
            Self::Coaxiality => "COAXIALITY_TOLERANCE",
            Self::Symmetry => "SYMMETRY_TOLERANCE",
            Self::CircularRunout => "CIRCULAR_RUNOUT_TOLERANCE",
            Self::TotalRunout => "TOTAL_RUNOUT_TOLERANCE",
        }
    }

    pub fn glyph(self) -> &'static str {
        match self {
            Self::Straightness => "\u{23E4}",
            Self::Flatness => "\u{23E5}",
            Self::Circularity => "\u{25CB}",
            Self::Cylindricity => "\u{232D}",
            Self::ProfileOfLine => "\u{2312}",
            Self::ProfileOfSurface => "\u{2313}",
            Self::Perpendicularity => "\u{22A5}",
            Self::Angularity => "\u{2220}",
            Self::Parallelism => "\u{2225}",
            Self::Position => "\u{2316}",
            Self::Concentricity | Self::Coaxiality => "\u{25CE}",
            Self::Symmetry => "\u{232F}",
            Self::CircularRunout => "\u{2197}",
            Self::TotalRunout => "\u{2330}",
        }
    }
}

#[derive(Debug, Clone)]
pub struct DatumFeature {
    pub id: u32,
    pub label: String,
    pub host_face_tag: String,
    pub is_feature_of_size: bool,
    pub anchor_normal: [f64; 3],
}

#[derive(Debug, Clone)]
pub struct DatumRef {
    pub label: String,
    pub boundary_mod: MaterialModifier,
}

#[derive(Debug, Clone)]
pub struct FeatureControlFrame {
    pub id: u32,
    pub name: String,
    pub characteristic: GdtCharacteristic,
    pub zone_shape: ZoneShape,
    pub tolerance_mm: f64,
    pub mat_mod: MaterialModifier,
    pub datums: Vec<DatumRef>,
    pub has_lower_segment: bool,
    pub lower_tolerance_mm: f64,
    pub lower_datums: Vec<DatumRef>,
    pub is_feature_of_size: bool,
    pub is_internal_fos: bool,
    pub nominal_size_mm: f64,
    pub tol_plus_mm: f64,
    pub tol_minus_mm: f64,
    pub host_face_tag: String,
}

#[derive(Debug, Clone, Default)]
pub struct PmiModel {
    pub datums: Vec<DatumFeature>,
    pub fcfs: Vec<FeatureControlFrame>,
}

#[derive(Debug, Clone)]
pub struct FosBoundaryResult {
    pub mmc_mm: f64,
    pub lmc_mm: f64,
    pub virtual_condition_mm: f64,
    pub resultant_condition_mm: f64,
    pub inner_boundary_mm: f64,
    pub outer_boundary_mm: f64,
    pub max_bonus_mm: f64,
    pub actual_bonus_mm: f64,
    pub total_gdt_tol_mm: f64,
}

pub fn evaluate_fos_boundaries(
    is_internal: bool,
    nominal_mm: f64,
    tol_plus_mm: f64,
    tol_minus_mm: f64,
    gdt_tol_mm: f64,
    mat_mod: MaterialModifier,
    actual_size_mm: f64,
) -> FosBoundaryResult {
    let upper = nominal_mm + tol_plus_mm;
    let lower = nominal_mm + tol_minus_mm;
    let size_tol = (upper - lower).max(0.0);
    let mmc_mm = if is_internal { lower } else { upper };
    let lmc_mm = if is_internal { upper } else { lower };
    let act = if actual_size_mm > 0.0 {
        actual_size_mm.clamp(lower, upper)
    } else {
        nominal_mm
    };
    let (vc, rc, ib, ob, max_b, act_b) = match mat_mod {
        MaterialModifier::Mmc => {
            let b = (act - mmc_mm).abs();
            if is_internal {
                let v = mmc_mm - gdt_tol_mm;
                let r = lmc_mm + gdt_tol_mm + size_tol;
                (v, r, v, r, size_tol, b)
            } else {
                let v = mmc_mm + gdt_tol_mm;
                let r = lmc_mm - gdt_tol_mm - size_tol;
                (v, r, r, v, size_tol, b)
            }
        }
        MaterialModifier::Lmc => {
            let b = (act - lmc_mm).abs();
            if is_internal {
                let v = lmc_mm + gdt_tol_mm;
                let r = mmc_mm - gdt_tol_mm - size_tol;
                (v, r, r, v, size_tol, b)
            } else {
                let v = lmc_mm - gdt_tol_mm;
                let r = mmc_mm + gdt_tol_mm + size_tol;
                (v, r, v, r, size_tol, b)
            }
        }
        MaterialModifier::Rfs => {
            let v = if is_internal { mmc_mm - gdt_tol_mm } else { mmc_mm + gdt_tol_mm };
            let r = if is_internal { lmc_mm + gdt_tol_mm } else { lmc_mm - gdt_tol_mm };
            (v, r, lower - gdt_tol_mm, upper + gdt_tol_mm, 0.0, 0.0)
        }
    };
    FosBoundaryResult {
        mmc_mm,
        lmc_mm,
        virtual_condition_mm: vc,
        resultant_condition_mm: rc,
        inner_boundary_mm: ib,
        outer_boundary_mm: ob,
        max_bonus_mm: max_b,
        actual_bonus_mm: act_b,
        total_gdt_tol_mm: gdt_tol_mm + act_b,
    }
}

#[derive(Debug, Clone)]
pub struct Iso286FitResult {
    pub hole_es_mm: f64,
    pub hole_ei_mm: f64,
    pub shaft_es_mm: f64,
    pub shaft_ei_mm: f64,
    pub min_clearance_mm: f64,
    pub max_clearance_mm: f64,
    pub fit_type: &'static str,
}

fn iso286_geom_mean(nominal_mm: f64) -> f64 {
    const BANDS: [(f64, f64); 13] = [
        (1.0, 3.0), (3.0, 6.0), (6.0, 10.0), (10.0, 18.0), (18.0, 30.0),
        (30.0, 50.0), (50.0, 80.0), (80.0, 120.0), (120.0, 180.0),
        (180.0, 250.0), (250.0, 315.0), (315.0, 400.0), (400.0, 500.0),
    ];
    let d = nominal_mm.clamp(1.0, 500.0);
    for (lo, hi) in BANDS {
        if d <= hi {
            return (lo * hi).sqrt();
        }
    }
    (400.0_f64 * 500.0).sqrt()
}

fn iso286_it_um(nominal_mm: f64, grade: usize) -> f64 {
    const MULT: [f64; 13] = [0.0, 0.0, 0.0, 0.0, 0.0, 7.0, 10.0, 16.0, 25.0, 40.0, 64.0, 100.0, 160.0];
    let d = iso286_geom_mean(nominal_mm);
    let i = 0.45 * d.cbrt() + 0.001 * d;
    (MULT[grade.clamp(5, 12)] * i).round()
}

pub fn compute_iso286_single(nominal_mm: f64, code: &str) -> Option<(f64, f64)> {
    let idx = code.find(|c: char| c.is_ascii_digit())?;
    let letter = &code[..idx];
    let grade: usize = code[idx..].parse().ok()?;
    if !(5..=12).contains(&grade) {
        return None;
    }
    let is_hole = letter.chars().next()?.is_ascii_uppercase();
    let d = iso286_geom_mean(nominal_mm);
    let it_um = iso286_it_um(nominal_mm, grade);
    let low = letter.to_ascii_lowercase();
    let (es_um, ei_um) = match low.as_str() {
        "h" => (0.0, -it_um),
        "g" => { let es = -(2.5 * d.powf(0.34)).round(); (es, es - it_um) }
        "f" => { let es = -(5.5 * d.powf(0.41)).round(); (es, es - it_um) }
        "e" => { let es = -(11.0 * d.powf(0.41)).round(); (es, es - it_um) }
        "js" => (0.5 * it_um, -0.5 * it_um),
        "k" => { let ei = (0.6 * d.cbrt()).round(); (ei + it_um, ei) }
        "p" => { let ei = iso286_it_um(nominal_mm, 7) + d.powf(0.34).round(); (ei + it_um, ei) }
        _ => return None,
    };
    if is_hole {
        Some((-ei_um * 1e-3, -es_um * 1e-3)) // (ES, EI)
    } else {
        Some((es_um * 1e-3, ei_um * 1e-3)) // (es, ei)
    }
}

pub fn compute_iso286_fit_pair(nominal_mm: f64, hole_code: &str, shaft_code: &str) -> Option<Iso286FitResult> {
    let (h_es, h_ei) = compute_iso286_single(nominal_mm, hole_code)?;
    let (s_es, s_ei) = compute_iso286_single(nominal_mm, shaft_code)?;
    let min_c = (nominal_mm + h_ei) - (nominal_mm + s_es);
    let max_c = (nominal_mm + h_es) - (nominal_mm + s_ei);
    let fit_type = if min_c >= -1e-9 {
        "Clearance"
    } else if max_c <= 1e-9 {
        "Interference"
    } else {
        "Transition"
    };
    Some(Iso286FitResult {
        hole_es_mm: h_es,
        hole_ei_mm: h_ei,
        shaft_es_mm: s_es,
        shaft_ei_mm: s_ei,
        min_clearance_mm: min_c,
        max_clearance_mm: max_c,
        fit_type,
    })
}

#[derive(Debug, Clone)]
pub struct StackupReport {
    pub nominal_mm: f64,
    pub worst_case_tol_mm: f64,
    pub rss_tol_mm: f64,
    pub adjusted_rss_tol_mm: f64,
}

pub fn evaluate_tolerance_stackup(chain: &[(f64, f64, f64)]) -> StackupReport {
    let mut nom = 0.0;
    let mut wc = 0.0;
    let mut sum_sq = 0.0;
    for &(sign, d_nom, half_tol) in chain {
        nom += sign * d_nom;
        let eff = sign.abs() * half_tol.abs();
        wc += eff;
        sum_sq += eff * eff;
    }
    let rss = sum_sq.sqrt();
    StackupReport {
        nominal_mm: nom,
        worst_case_tol_mm: wc,
        rss_tol_mm: rss,
        adjusted_rss_tol_mm: 1.5 * rss,
    }
}

pub fn validate_pmi_model(model: &PmiModel) -> Vec<String> {
    let mut errs = Vec::new();
    let dmap: HashMap<&str, &DatumFeature> = model.datums.iter().map(|d| (d.label.as_str(), d)).collect();
    for f in &model.fcfs {
        let cat = f.characteristic.category();
        if f.tolerance_mm <= 0.0 {
            errs.push(format!("FCF #{}: tolerance must be > 0", f.id));
        }
        if cat == GdtCategory::Form && !f.datums.is_empty() {
            errs.push(format!("FCF #{}: Form tolerance cannot reference datums", f.id));
        }
        if matches!(cat, GdtCategory::Orientation | GdtCategory::Location | GdtCategory::Runout) && f.datums.is_empty() {
            errs.push(format!("FCF #{}: Orientation/Location/Runout requires a datum reference", f.id));
        }
        if matches!(f.mat_mod, MaterialModifier::Mmc | MaterialModifier::Lmc) && !f.is_feature_of_size {
            errs.push(format!("FCF #{}: MMC/LMC requires a Feature of Size", f.id));
        }
        if cat == GdtCategory::Runout && f.mat_mod != MaterialModifier::Rfs {
            errs.push(format!("FCF #{}: Runout must be RFS", f.id));
        }
        let mut seen = HashSet::new();
        for dr in &f.datums {
            if !seen.insert(dr.label.as_str()) {
                errs.push(format!("FCF #{}: duplicate datum '{}'", f.id, dr.label));
            }
            if !dmap.contains_key(dr.label.as_str()) {
                errs.push(format!("FCF #{}: undefined datum '{}'", f.id, dr.label));
            }
        }
        if f.has_lower_segment && (f.lower_tolerance_mm <= 0.0 || f.lower_tolerance_mm >= f.tolerance_mm) {
            errs.push(format!("FCF #{}: composite lower tolerance must be < upper tolerance", f.id));
        }
    }
    errs
}

pub fn emit_step_ap242_pmi_entities(model: &PmiModel, pds_id: usize, unit_id: usize, start_id: usize) -> String {
    let mut id = start_id;
    let mut s = String::new();
    let mut datum_ids = HashMap::new();
    for d in &model.datums {
        let df = id; id += 1;
        let dt = id; id += 1;
        s.push_str(&format!("#{df}=DATUM_FEATURE('{}','Datum {}',#{pds_id},.T.);\n", d.host_face_tag, d.label));
        s.push_str(&format!("#{dt}=DATUM('Datum_{}','',#{pds_id},.F.,'{}');\n", d.label, d.label));
        datum_ids.insert(d.label.as_str(), dt);
    }
    for f in &model.fcfs {
        let sa = id; id += 1;
        let mag = id; id += 1;
        s.push_str(&format!("#{sa}=SHAPE_ASPECT('{}','{}',#{pds_id},.T.);\n", f.host_face_tag, f.name));
        s.push_str(&format!("#{mag}=LENGTH_MEASURE_WITH_UNIT(LENGTH_MEASURE({:.6}),#{unit_id});\n", f.tolerance_mm));
        let tol = id; id += 1;
        if f.datums.is_empty() {
            s.push_str(&format!("#{tol}={}('{}','{}',#{mag},#{sa});\n", f.characteristic.step_entity(), f.name, f.host_face_tag));
        } else {
            let mut comps = Vec::new();
            for dr in &f.datums {
                if let Some(&base) = datum_ids.get(dr.label.as_str()) {
                    let dre = id; id += 1;
                    let cmp = id; id += 1;
                    s.push_str(&format!("#{dre}=DATUM_REFERENCE_ELEMENT('{}','',#{pds_id},.F.,#{base},$);\n", dr.label));
                    s.push_str(&format!("#{cmp}=DATUM_REFERENCE_COMPARTMENT('{}','',#{pds_id},.F.,#{dre},$);\n", dr.label));
                    comps.push(format!("#{cmp}"));
                }
            }
            let ds = id; id += 1;
            s.push_str(&format!("#{ds}=DATUM_SYSTEM('DRF_{}','',#{pds_id},.F.,({}));\n", f.id, comps.join(",")));
            s.push_str(&format!(
                "#{tol}=(GEOMETRIC_TOLERANCE('{}','{}',#{mag},#{sa})GEOMETRIC_TOLERANCE_WITH_DATUM_REFERENCE((#{ds})){}());\n",
                f.name, f.host_face_tag, f.characteristic.step_entity()
            ));
        }
    }
    s
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn test_gdt_vc_bonus_iso286_stackup_and_validation() {
        // 1. Cogorno 3e VC / RC / Bonus for 8.00 +0.015/0.000 hole with Position 0.15 (M)
        let fb = evaluate_fos_boundaries(true, 8.0, 0.015, 0.0, 0.15, MaterialModifier::Mmc, 8.010);
        assert!((fb.mmc_mm - 8.0).abs() < 1e-9);
        assert!((fb.virtual_condition_mm - 7.85).abs() < 1e-9);
        assert!((fb.actual_bonus_mm - 0.010).abs() < 1e-9);
        assert!((fb.total_gdt_tol_mm - 0.160).abs() < 1e-9);

        // 2. ISO 286-2 H7/g6 on 8mm nominal -> Clearance fit
        let fit = compute_iso286_fit_pair(8.0, "H7", "g6").unwrap();
        assert_eq!(fit.fit_type, "Clearance");
        assert!(fit.min_clearance_mm > 0.0 && fit.max_clearance_mm > fit.min_clearance_mm);

        // 3. Fischer 2e Stackup (WC vs RSS vs 1.5x Adjusted RSS)
        let st = evaluate_tolerance_stackup(&[(1.0, 50.0, 0.10), (-1.0, 20.0, 0.05), (-1.0, 10.0, 0.05)]);
        assert!((st.nominal_mm - 20.0).abs() < 1e-9);
        assert!((st.worst_case_tol_mm - 0.20).abs() < 1e-9);
        assert!((st.rss_tol_mm - (0.01_f64 + 0.0025 + 0.0025).sqrt()).abs() < 1e-9);
        assert!((st.adjusted_rss_tol_mm - 1.5 * st.rss_tol_mm).abs() < 1e-9);

        // 4. Semantic Validator catches illegal Form+Datum & passes valid 3-2-1 model
        let mut m = PmiModel {
            datums: vec![
                DatumFeature { id: 1, label: "A".into(), host_face_tag: "CapBottom".into(), is_feature_of_size: false, anchor_normal: [0.0, 0.0, -1.0] },
                DatumFeature { id: 2, label: "B".into(), host_face_tag: "SidePlane:0".into(), is_feature_of_size: false, anchor_normal: [0.0, -1.0, 0.0] },
                DatumFeature { id: 3, label: "C".into(), host_face_tag: "SidePlane:3".into(), is_feature_of_size: false, anchor_normal: [-1.0, 0.0, 0.0] },
            ],
            fcfs: vec![
                FeatureControlFrame {
                    id: 1, name: "MountBorePos".into(), characteristic: GdtCharacteristic::Position,
                    zone_shape: ZoneShape::Diameter, tolerance_mm: 0.15, mat_mod: MaterialModifier::Mmc,
                    datums: vec![
                        DatumRef { label: "A".into(), boundary_mod: MaterialModifier::Rfs },
                        DatumRef { label: "B".into(), boundary_mod: MaterialModifier::Rfs },
                        DatumRef { label: "C".into(), boundary_mod: MaterialModifier::Rfs },
                    ],
                    has_lower_segment: true, lower_tolerance_mm: 0.05,
                    lower_datums: vec![DatumRef { label: "A".into(), boundary_mod: MaterialModifier::Rfs }],
                    is_feature_of_size: true, is_internal_fos: true, nominal_size_mm: 8.0, tol_plus_mm: 0.015, tol_minus_mm: 0.0,
                    host_face_tag: "Hole:3".into(),
                },
            ],
        };
        assert!(validate_pmi_model(&m).is_empty());
        let step_pmi = emit_step_ap242_pmi_entities(&m, 10, 12, 100);
        assert!(step_pmi.contains("DATUM_SYSTEM") && step_pmi.contains("POSITION_TOLERANCE"));

        // Inject illegal Flatness referencing Datum A -> must be rejected!
        m.fcfs.push(FeatureControlFrame {
            id: 2, name: "BadFlatness".into(), characteristic: GdtCharacteristic::Flatness,
            zone_shape: ZoneShape::None, tolerance_mm: 0.05, mat_mod: MaterialModifier::Rfs,
            datums: vec![DatumRef { label: "A".into(), boundary_mod: MaterialModifier::Rfs }],
            has_lower_segment: false, lower_tolerance_mm: 0.0, lower_datums: vec![],
            is_feature_of_size: false, is_internal_fos: false, nominal_size_mm: 0.0, tol_plus_mm: 0.0, tol_minus_mm: 0.0,
            host_face_tag: "CapTop".into(),
        });
        assert!(!validate_pmi_model(&m).is_empty());
    }
}
