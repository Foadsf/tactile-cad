pub mod pmi;

use std::collections::HashMap;
use std::sync::atomic::{AtomicU64, Ordering};
use std::sync::{Arc, RwLock};

use cad_brep::{
    fillet_polygon_corners, GeometryKernel, OriginTag, Solid, TessellatedBody, ThroughHoleSpec,
    TopoKey,
};
use cad_math::Vec2;
use cad_solver::Sketch2D;

#[derive(Debug, Clone)]
pub enum CadOp {
    CreatePolygonSketch {
        sketch_id: u32,
        sketch: Sketch2D,
        profile_loop: Vec<usize>,
    },
    Extrude {
        feature_id: u32,
        sketch_id: u32,
        height_mm: f64,
    },
    DirectPushFace {
        target_face: TopoKey,
        delta_height_mm: f64,
    },
    FilletCorners {
        feature_id: u32,
        corner_radii: Vec<(usize, f64)>,
        as_chamfer: bool,
    },
    AddThroughHole {
        feature_id: u32,
        hole: ThroughHoleSpec,
    },
}

#[derive(Debug, Clone, Default)]
pub struct SceneSnapshot {
    pub generation: u64,
    pub chord_tol_mm: f64,
    pub solids: Vec<Solid>,
    pub meshes: Vec<TessellatedBody>,
}

pub struct DocumentEngine<K: GeometryKernel> {
    kernel: K,
    op_log: Vec<CadOp>,
    cursor: usize,
    generation: AtomicU64,
    published: RwLock<Arc<SceneSnapshot>>,
}

impl<K: GeometryKernel> DocumentEngine<K> {
    pub fn new(kernel: K) -> Self {
        Self {
            kernel,
            op_log: Vec::new(),
            cursor: 0,
            generation: AtomicU64::new(0),
            published: RwLock::new(Arc::new(SceneSnapshot::default())),
        }
    }

    pub fn push_op(&mut self, op: CadOp, chord_tol_mm: f64) -> Result<Arc<SceneSnapshot>, String> {
        self.op_log.truncate(self.cursor);
        self.op_log.push(op);
        self.cursor += 1;
        self.rebuild(chord_tol_mm)
    }

    pub fn undo(&mut self, chord_tol_mm: f64) -> Result<Arc<SceneSnapshot>, String> {
        if self.cursor > 0 {
            self.cursor -= 1;
        }
        self.rebuild(chord_tol_mm)
    }

    pub fn redo(&mut self, chord_tol_mm: f64) -> Result<Arc<SceneSnapshot>, String> {
        if self.cursor < self.op_log.len() {
            self.cursor += 1;
        }
        self.rebuild(chord_tol_mm)
    }

    pub fn latest_snapshot(&self) -> Arc<SceneSnapshot> {
        Arc::clone(&self.published.read().unwrap())
    }

    pub fn op_count(&self) -> usize {
        self.cursor
    }

    pub fn rebuild(&self, chord_tol_mm: f64) -> Result<Arc<SceneSnapshot>, String> {
        let my_gen = self.generation.fetch_add(1, Ordering::AcqRel) + 1;

        let mut sketches: HashMap<u32, Vec<Vec2>> = HashMap::new();
        struct PartState {
            feature_id: u32,
            sketch_id: u32,
            height_mm: f64,
            fillets: Vec<(usize, f64)>,
            as_chamfer: bool,
            holes: Vec<ThroughHoleSpec>,
        }
        let mut parts: Vec<PartState> = Vec::new();

        for op in &self.op_log[..self.cursor] {
            match op {
                CadOp::CreatePolygonSketch { sketch_id, sketch, profile_loop } => {
                    let mut solved = sketch.clone();
                    let _ = solved.solve(80);
                    let pts: Vec<Vec2> = profile_loop.iter().map(|&i| solved.points[i]).collect();
                    sketches.insert(*sketch_id, pts);
                }
                CadOp::Extrude { feature_id, sketch_id, height_mm } => {
                    parts.push(PartState {
                        feature_id: *feature_id,
                        sketch_id: *sketch_id,
                        height_mm: *height_mm,
                        fillets: Vec::new(),
                        as_chamfer: false,
                        holes: Vec::new(),
                    });
                }
                CadOp::DirectPushFace { target_face, delta_height_mm } => {
                    if let Some(p) = parts.iter_mut().find(|p| p.feature_id == target_face.feature_id) {
                        match target_face.origin {
                            OriginTag::CapTop => p.height_mm = (p.height_mm + delta_height_mm).max(1.0),
                            OriginTag::CapBottom => p.height_mm = (p.height_mm - delta_height_mm).max(1.0),
                            _ => {}
                        }
                    }
                }
                CadOp::FilletCorners { feature_id, corner_radii, as_chamfer } => {
                    if let Some(p) = parts.iter_mut().find(|p| p.feature_id == *feature_id) {
                        p.fillets = corner_radii.clone();
                        p.as_chamfer = *as_chamfer;
                    }
                }
                CadOp::AddThroughHole { feature_id, hole } => {
                    if let Some(p) = parts.iter_mut().find(|p| p.feature_id == *feature_id) {
                        p.holes.push(hole.clone());
                    }
                }
            }
        }

        let mut solids = Vec::with_capacity(parts.len());
        let mut meshes = Vec::with_capacity(parts.len());

        for part in parts {
            if self.generation.load(Ordering::Acquire) != my_gen {
                return Ok(self.latest_snapshot());
            }
            let poly = sketches
                .get(&part.sketch_id)
                .ok_or_else(|| format!("Missing sketch {}", part.sketch_id))?;
            let segs = fillet_polygon_corners(poly, &part.fillets, part.as_chamfer)?;
            let solid = self.kernel.build_extruded_part(
                part.feature_id,
                &segs,
                &part.holes,
                part.height_mm,
            )?;
            let mesh = self.kernel.tessellate(&solid, chord_tol_mm);
            solids.push(solid);
            meshes.push(mesh);
        }

        let snap = Arc::new(SceneSnapshot { generation: my_gen, chord_tol_mm, solids, meshes });
        if self.generation.load(Ordering::Acquire) == my_gen {
            *self.published.write().unwrap() = Arc::clone(&snap);
        }
        Ok(snap)
    }

    pub fn export_primary_step(&self, part_name: &str) -> Option<String> {
        let snap = self.latest_snapshot();
        snap.solids.first().map(|s| self.kernel.export_step_ap242(s, part_name))
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use cad_brep::{AnalyticRustKernel, TopoKind};
    use cad_solver::Constraint;

    #[test]
    fn test_end_to_end_parametric_direct_edit_fillet_hole_and_undo() {
        let mut sk = Sketch2D::new();
        let p0 = sk.add_point(0.2, -0.1);
        let p1 = sk.add_point(49.0, 0.5);
        let p2 = sk.add_point(51.0, 29.0);
        let p3 = sk.add_point(-0.5, 31.0);
        sk.add_constraint(Constraint::Fixed(p0, 0.0, 0.0));
        sk.add_constraint(Constraint::Horizontal(p0, p1));
        sk.add_constraint(Constraint::Distance(p0, p1, 50.0));
        sk.add_constraint(Constraint::Vertical(p1, p2));
        sk.add_constraint(Constraint::Distance(p1, p2, 30.0));
        sk.add_constraint(Constraint::Horizontal(p2, p3));
        sk.add_constraint(Constraint::Vertical(p3, p0));

        let mut engine = DocumentEngine::new(AnalyticRustKernel);
        engine
            .push_op(
                CadOp::CreatePolygonSketch { sketch_id: 1, sketch: sk, profile_loop: vec![0, 1, 2, 3] },
                0.05,
            )
            .unwrap();
        let s1 = engine
            .push_op(CadOp::Extrude { feature_id: 1, sketch_id: 1, height_mm: 10.0 }, 0.05)
            .unwrap();
        assert!((s1.solids[0].exact_volume_mm3() - 15000.0).abs() < 1e-6);

        // Push CapTop +5mm via persistent TopoKey
        let top_key = TopoKey { feature_id: 1, kind: TopoKind::Face, origin: OriginTag::CapTop };
        let s2 = engine
            .push_op(CadOp::DirectPushFace { target_face: top_key, delta_height_mm: 5.0 }, 0.05)
            .unwrap();
        assert!((s2.solids[0].exact_volume_mm3() - 22500.0).abs() < 1e-6);

        // Add R=5mm corner fillets + R=4mm through-hole
        engine
            .push_op(
                CadOp::FilletCorners {
                    feature_id: 1,
                    corner_radii: vec![(0, 5.0), (1, 5.0), (2, 5.0), (3, 5.0)],
                    as_chamfer: false,
                },
                0.05,
            )
            .unwrap();
        let s3 = engine
            .push_op(
                CadOp::AddThroughHole {
                    feature_id: 1,
                    hole: ThroughHoleSpec { id: 1, center: Vec2::new(25.0, 15.0), radius: 4.0 },
                },
                0.05,
            )
            .unwrap();
        let expected_area = 1500.0 - (4.0 - std::f64::consts::PI) * 25.0 - std::f64::consts::PI * 16.0;
        assert!((s3.solids[0].exact_volume_mm3() - expected_area * 15.0).abs() < 1e-5);
        assert!(s3.solids[0].is_topologically_valid_manifold());

        // Undo removes hole cleanly
        let s_undo = engine.undo(0.05).unwrap();
        let no_hole_area = 1500.0 - (4.0 - std::f64::consts::PI) * 25.0;
        assert!((s_undo.solids[0].exact_volume_mm3() - no_hole_area * 15.0).abs() < 1e-5);
    }
}
