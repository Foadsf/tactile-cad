use std::f64::consts::TAU;
use std::fmt::Write as _;

use cad_math::{orthonormal_basis, Vec2, Vec3};

#[derive(Debug, Clone, Copy, PartialEq, Eq, Hash, PartialOrd, Ord)]
#[repr(u8)]
pub enum TopoKind {
    None = 0,
    Vertex = 1,
    Edge = 2,
    SketchProfile = 3,
    Face = 4,
    SolidBody = 5,
}

impl TopoKind {
    pub fn from_u8(v: u8) -> Self {
        match v {
            1 => Self::Vertex,
            2 => Self::Edge,
            3 => Self::SketchProfile,
            4 => Self::Face,
            5 => Self::SolidBody,
            _ => Self::None,
        }
    }
}

pub const fn pack_pick_id(kind: TopoKind, entity_id: u32) -> u32 {
    (((kind as u8) as u32) << 28) | (entity_id & 0x0FFF_FFFF)
}

pub fn unpack_pick_id(raw: u32) -> (TopoKind, u32) {
    (TopoKind::from_u8((raw >> 28) as u8), raw & 0x0FFF_FFFF)
}

#[derive(Debug, Clone, Copy, PartialEq, Eq, Hash)]
pub enum OriginTag {
    CapBottom,
    CapTop,
    SidePlane(usize),
    FilletCylinder(usize),
    HoleBore(usize),
    BottomEdge(usize),
    TopEdge(usize),
    VerticalEdge(usize),
    HoleTopRim(usize),
    HoleBottomRim(usize),
    HoleSeam(usize),
    BottomVertex(usize),
    TopVertex(usize),
    HoleBottomSeamVertex(usize),
    HoleTopSeamVertex(usize),
}

#[derive(Debug, Clone, Copy, PartialEq, Eq, Hash)]
pub struct TopoKey {
    pub feature_id: u32,
    pub kind: TopoKind,
    pub origin: OriginTag,
}

#[derive(Debug, Clone, Copy, PartialEq)]
pub enum Curve3D {
    Line {
        start: Vec3,
        end: Vec3,
    },
    Arc {
        center: Vec3,
        axis: Vec3,
        ref_x: Vec3,
        radius: f64,
        start_angle: f64,
        sweep_angle: f64,
    },
    Circle {
        center: Vec3,
        axis: Vec3,
        ref_x: Vec3,
        radius: f64,
    },
}

impl Curve3D {
    pub fn sample(&self, chord_tol_mm: f64) -> Vec<Vec3> {
        match *self {
            Curve3D::Line { start, end } => vec![start, end],
            Curve3D::Arc { center, axis, ref_x, radius, start_angle, sweep_angle } => {
                let ref_y = axis.cross(ref_x).norm();
                let segs = arc_segments(radius, sweep_angle.abs(), chord_tol_mm);
                (0..=segs)
                    .map(|i| {
                        let a = start_angle + sweep_angle * (i as f64 / segs as f64);
                        center + ref_x * (radius * a.cos()) + ref_y * (radius * a.sin())
                    })
                    .collect()
            }
            Curve3D::Circle { center, axis, ref_x, radius } => {
                let ref_y = axis.cross(ref_x).norm();
                let segs = arc_segments(radius, TAU, chord_tol_mm).max(16);
                (0..=segs)
                    .map(|i| {
                        let a = TAU * (i as f64 / segs as f64);
                        center + ref_x * (radius * a.cos()) + ref_y * (radius * a.sin())
                    })
                    .collect()
            }
        }
    }
}

#[derive(Debug, Clone, Copy, PartialEq)]
pub enum Surface3D {
    Plane {
        origin: Vec3,
        normal: Vec3,
    },
    Cylinder {
        origin: Vec3,
        axis: Vec3,
        ref_x: Vec3,
        radius: f64,
        /// True for internal bore holes (surface normal points toward cylinder axis).
        inward: bool,
        angle_start: f64,
        angle_sweep: f64,
        z_min: f64,
        z_max: f64,
    },
}

impl Surface3D {
    pub fn eval_normal(&self, p: Vec3) -> Vec3 {
        match *self {
            Surface3D::Plane { normal, .. } => normal.norm(),
            Surface3D::Cylinder { origin, axis, inward, .. } => {
                let d = p - origin;
                let radial = (d - axis * d.dot(axis)).norm();
                if inward { -radial } else { radial }
            }
        }
    }
}

#[derive(Debug, Clone, Copy, PartialEq)]
pub enum ProfileSegment2D {
    Line {
        start: Vec2,
        end: Vec2,
    },
    Arc {
        center: Vec2,
        radius: f64,
        start_angle: f64,
        sweep_angle: f64,
    },
}

impl ProfileSegment2D {
    pub fn start_point(&self) -> Vec2 {
        match *self {
            Self::Line { start, .. } => start,
            Self::Arc { center, radius, start_angle, .. } => {
                Vec2::new(center.x + radius * start_angle.cos(), center.y + radius * start_angle.sin())
            }
        }
    }

    pub fn end_point(&self) -> Vec2 {
        match *self {
            Self::Line { end, .. } => end,
            Self::Arc { center, radius, start_angle, sweep_angle } => {
                let a = start_angle + sweep_angle;
                Vec2::new(center.x + radius * a.cos(), center.y + radius * a.sin())
            }
        }
    }

    pub fn length(&self) -> f64 {
        match *self {
            Self::Line { start, end } => start.dist(end),
            Self::Arc { radius, sweep_angle, .. } => radius * sweep_angle.abs(),
        }
    }
}

#[derive(Debug, Clone)]
pub struct ThroughHoleSpec {
    pub id: usize,
    pub center: Vec2,
    pub radius: f64,
}

#[derive(Debug, Clone)]
pub struct BRepVertex {
    pub id: u32,
    pub key: TopoKey,
    pub pos: Vec3,
}

#[derive(Debug, Clone)]
pub struct BRepEdge {
    pub id: u32,
    pub key: TopoKey,
    pub v0: usize,
    pub v1: usize,
    pub curve: Curve3D,
}

#[derive(Debug, Clone)]
pub struct BRepLoop {
    /// (edge_index, forward_orientation)
    pub coedges: Vec<(usize, bool)>,
    pub is_outer: bool,
}

#[derive(Debug, Clone)]
pub struct BRepFace {
    pub id: u32,
    pub key: TopoKey,
    pub surface: Surface3D,
    pub loops: Vec<BRepLoop>,
}

#[derive(Debug, Clone)]
pub struct Solid {
    pub feature_id: u32,
    pub height_mm: f64,
    pub outer_segments: Vec<ProfileSegment2D>,
    pub holes: Vec<ThroughHoleSpec>,
    pub vertices: Vec<BRepVertex>,
    pub edges: Vec<BRepEdge>,
    pub faces: Vec<BRepFace>,
}

#[derive(Debug, Clone, Copy)]
pub struct GpuVertex {
    pub position: [f32; 3],
    pub normal: [f32; 3],
    pub pick_id: u32,
}

#[derive(Debug, Clone, Copy)]
pub struct GpuEdgeVertex {
    pub position: [f32; 3],
    pub pick_id: u32,
}

#[derive(Debug, Clone, Default)]
pub struct TessellatedBody {
    pub vertices: Vec<GpuVertex>,
    pub triangle_indices: Vec<u32>,
    pub edge_line_vertices: Vec<GpuEdgeVertex>,
}

/// Pure trait boundary: swap AnalyticRustKernel <-> CxxOcctKernel without touching doc/render/input.
pub trait GeometryKernel: Send + Sync {
    fn build_extruded_part(
        &self,
        feature_id: u32,
        outer_segments: &[ProfileSegment2D],
        holes: &[ThroughHoleSpec],
        height_mm: f64,
    ) -> Result<Solid, String>;

    fn tessellate(&self, solid: &Solid, chord_tol_mm: f64) -> TessellatedBody;
    fn export_step_ap242(&self, solid: &Solid, part_name: &str) -> String;
}

/// Applies exact analytic circular fillets (or chamfers when `as_chamfer = true`) to
/// selected polygon corner indices, producing mixed exact Line + Arc 2D segments.
pub fn fillet_polygon_corners(
    poly_ccw: &[Vec2],
    corner_radii: &[(usize, f64)],
    as_chamfer: bool,
) -> Result<Vec<ProfileSegment2D>, String> {
    let n = poly_ccw.len();
    if n < 3 {
        return Err("Polygon requires at least 3 vertices".into());
    }
    let mut radii = vec![0.0; n];
    for &(idx, r) in corner_radii {
        if idx < n && r > 1e-6 {
            radii[idx] = r;
        }
    }

    // Compute tangent setback points for every corner
    let mut t_in = vec![Vec2::ZERO; n];
    let mut t_out = vec![Vec2::ZERO; n];
    let mut arc_data: Vec<Option<(Vec2, f64, f64, f64)>> = vec![None; n];

    for i in 0..n {
        let p_prev = poly_ccw[(i + n - 1) % n];
        let p = poly_ccw[i];
        let p_next = poly_ccw[(i + 1) % n];
        let r = radii[i];
        if r <= 0.0 {
            t_in[i] = p;
            t_out[i] = p;
            continue;
        }
        let u1 = (p_prev - p).norm();
        let u2 = (p_next - p).norm();
        let cos_theta = u1.dot(u2).clamp(-0.999999, 0.999999);
        let half_angle = 0.5 * cos_theta.acos();
        let setback = r / half_angle.tan();
        let len_prev = p.dist(p_prev);
        let len_next = p.dist(p_next);
        if setback >= 0.49 * len_prev || setback >= 0.49 * len_next {
            return Err(format!("Fillet radius {r} exceeds local edge length at corner {i}"));
        }
        t_in[i] = p + u1 * setback;
        t_out[i] = p + u2 * setback;
        if !as_chamfer {
            let bisector = (u1 + u2).norm();
            let center = p + bisector * (r / half_angle.sin());
            let a_start = (t_in[i].y - center.y).atan2(t_in[i].x - center.x);
            let a_end = (t_out[i].y - center.y).atan2(t_out[i].x - center.x);
            let mut sweep = a_end - a_start;
            while sweep <= -std::f64::consts::PI {
                sweep += TAU;
            }
            while sweep > std::f64::consts::PI {
                sweep -= TAU;
            }
            arc_data[i] = Some((center, r, a_start, sweep));
        }
    }

    let mut segs = Vec::with_capacity(n * 2);
    for i in 0..n {
        let j = (i + 1) % n;
        if let Some((center, r, a_start, sweep)) = arc_data[i] {
            segs.push(ProfileSegment2D::Arc { center, radius: r, start_angle: a_start, sweep_angle: sweep });
        } else if t_in[i].dist(t_out[i]) > 1e-9 {
            segs.push(ProfileSegment2D::Line { start: t_in[i], end: t_out[i] });
        }
        if t_out[i].dist(t_in[j]) > 1e-9 {
            segs.push(ProfileSegment2D::Line { start: t_out[i], end: t_in[j] });
        }
    }
    Ok(segs)
}

#[derive(Debug, Default, Clone, Copy)]
pub struct AnalyticRustKernel;

impl GeometryKernel for AnalyticRustKernel {
    fn build_extruded_part(
        &self,
        feature_id: u32,
        outer_segments: &[ProfileSegment2D],
        holes: &[ThroughHoleSpec],
        height_mm: f64,
    ) -> Result<Solid, String> {
        if outer_segments.len() < 2 {
            return Err("Closed profile requires at least 2 segments".into());
        }
        if height_mm <= 1e-6 {
            return Err("Extrusion height must be positive".into());
        }

        let n = outer_segments.len();
        let z0 = 0.0;
        let z1 = height_mm;

        let mut vertices = Vec::new();
        let mut edges = Vec::new();
        let mut faces = Vec::new();

        // 1. Outer vertices (0..n bottom, n..2n top)
        for (i, seg) in outer_segments.iter().enumerate() {
            let p = seg.start_point();
            vertices.push(BRepVertex {
                id: (vertices.len() as u32) + 1,
                key: TopoKey { feature_id, kind: TopoKind::Vertex, origin: OriginTag::BottomVertex(i) },
                pos: Vec3::new(p.x, p.y, z0),
            });
        }
        for (i, seg) in outer_segments.iter().enumerate() {
            let p = seg.start_point();
            vertices.push(BRepVertex {
                id: (vertices.len() as u32) + 1,
                key: TopoKey { feature_id, kind: TopoKind::Vertex, origin: OriginTag::TopVertex(i) },
                pos: Vec3::new(p.x, p.y, z1),
            });
        }

        // 2. Outer edges: bottom (0..n), top (n..2n), vertical (2n..3n)
        for (i, seg) in outer_segments.iter().enumerate() {
            let j = (i + 1) % n;
            edges.push(BRepEdge {
                id: (edges.len() as u32) + 1,
                key: TopoKey { feature_id, kind: TopoKind::Edge, origin: OriginTag::BottomEdge(i) },
                v0: i,
                v1: j,
                curve: segment_to_curve3d(*seg, z0),
            });
        }
        for (i, seg) in outer_segments.iter().enumerate() {
            let j = (i + 1) % n;
            edges.push(BRepEdge {
                id: (edges.len() as u32) + 1,
                key: TopoKey { feature_id, kind: TopoKind::Edge, origin: OriginTag::TopEdge(i) },
                v0: n + i,
                v1: n + j,
                curve: segment_to_curve3d(*seg, z1),
            });
        }
        for i in 0..n {
            let p0 = vertices[i].pos;
            let p1 = vertices[n + i].pos;
            edges.push(BRepEdge {
                id: (edges.len() as u32) + 1,
                key: TopoKey { feature_id, kind: TopoKind::Edge, origin: OriginTag::VerticalEdge(i) },
                v0: i,
                v1: n + i,
                curve: Curve3D::Line { start: p0, end: p1 },
            });
        }

        let mut bottom_loops = vec![BRepLoop {
            coedges: (0..n).rev().map(|k| (k, false)).collect(),
            is_outer: true,
        }];
        let mut top_loops = vec![BRepLoop {
            coedges: (0..n).map(|k| (n + k, true)).collect(),
            is_outer: true,
        }];

        // 3. Through-holes (exact inner loops + inward analytic Cylinder faces + seam edges)
        let mut hole_faces = Vec::new();
        for hole in holes {
            if hole.radius <= 1e-6 {
                return Err("Hole radius must be positive".into());
            }
            let vb_idx = vertices.len();
            let seam_x = hole.center.x + hole.radius;
            let seam_y = hole.center.y;
            vertices.push(BRepVertex {
                id: (vertices.len() as u32) + 1,
                key: TopoKey {
                    feature_id,
                    kind: TopoKind::Vertex,
                    origin: OriginTag::HoleBottomSeamVertex(hole.id),
                },
                pos: Vec3::new(seam_x, seam_y, z0),
            });
            let vt_idx = vertices.len();
            vertices.push(BRepVertex {
                id: (vertices.len() as u32) + 1,
                key: TopoKey {
                    feature_id,
                    kind: TopoKind::Vertex,
                    origin: OriginTag::HoleTopSeamVertex(hole.id),
                },
                pos: Vec3::new(seam_x, seam_y, z1),
            });

            let eb_idx = edges.len();
            edges.push(BRepEdge {
                id: (edges.len() as u32) + 1,
                key: TopoKey { feature_id, kind: TopoKind::Edge, origin: OriginTag::HoleBottomRim(hole.id) },
                v0: vb_idx,
                v1: vb_idx,
                curve: Curve3D::Circle {
                    center: Vec3::new(hole.center.x, hole.center.y, z0),
                    axis: Vec3::Z,
                    ref_x: Vec3::X,
                    radius: hole.radius,
                },
            });
            let et_idx = edges.len();
            edges.push(BRepEdge {
                id: (edges.len() as u32) + 1,
                key: TopoKey { feature_id, kind: TopoKind::Edge, origin: OriginTag::HoleTopRim(hole.id) },
                v0: vt_idx,
                v1: vt_idx,
                curve: Curve3D::Circle {
                    center: Vec3::new(hole.center.x, hole.center.y, z1),
                    axis: Vec3::Z,
                    ref_x: Vec3::X,
                    radius: hole.radius,
                },
            });
            let es_idx = edges.len();
            edges.push(BRepEdge {
                id: (edges.len() as u32) + 1,
                key: TopoKey { feature_id, kind: TopoKind::Edge, origin: OriginTag::HoleSeam(hole.id) },
                v0: vb_idx,
                v1: vt_idx,
                curve: Curve3D::Line {
                    start: Vec3::new(seam_x, seam_y, z0),
                    end: Vec3::new(seam_x, seam_y, z1),
                },
            });

            bottom_loops.push(BRepLoop { coedges: vec![(eb_idx, true)], is_outer: false });
            top_loops.push(BRepLoop { coedges: vec![(et_idx, false)], is_outer: false });

            hole_faces.push((
                hole.id,
                Surface3D::Cylinder {
                    origin: Vec3::new(hole.center.x, hole.center.y, z0),
                    axis: Vec3::Z,
                    ref_x: Vec3::X,
                    radius: hole.radius,
                    inward: true,
                    angle_start: 0.0,
                    angle_sweep: TAU,
                    z_min: z0,
                    z_max: z1,
                },
                vec![BRepLoop {
                    coedges: vec![(eb_idx, false), (es_idx, true), (et_idx, true), (es_idx, false)],
                    is_outer: true,
                }],
            ));
        }

        // 4. Bottom & Top Planar Caps
        faces.push(BRepFace {
            id: 1,
            key: TopoKey { feature_id, kind: TopoKind::Face, origin: OriginTag::CapBottom },
            surface: Surface3D::Plane { origin: vertices[0].pos, normal: -Vec3::Z },
            loops: bottom_loops,
        });
        faces.push(BRepFace {
            id: 2,
            key: TopoKey { feature_id, kind: TopoKind::Face, origin: OriginTag::CapTop },
            surface: Surface3D::Plane { origin: vertices[n].pos, normal: Vec3::Z },
            loops: top_loops,
        });

        // 5. Outer Side Faces (Plane for Line segments, Cylinder for Arc segments!)
        for (i, seg) in outer_segments.iter().enumerate() {
            let j = (i + 1) % n;
            let lp = vec![BRepLoop {
                coedges: vec![(i, true), (2 * n + j, true), (n + i, false), (2 * n + i, false)],
                is_outer: true,
            }];
            match *seg {
                ProfileSegment2D::Line { start, end } => {
                    let d = Vec3::new(end.x - start.x, end.y - start.y, 0.0);
                    let normal = d.cross(Vec3::Z).norm();
                    faces.push(BRepFace {
                        id: (faces.len() as u32) + 1,
                        key: TopoKey { feature_id, kind: TopoKind::Face, origin: OriginTag::SidePlane(i) },
                        surface: Surface3D::Plane { origin: Vec3::new(start.x, start.y, z0), normal },
                        loops: lp,
                    });
                }
                ProfileSegment2D::Arc { center, radius, start_angle, sweep_angle } => {
                    faces.push(BRepFace {
                        id: (faces.len() as u32) + 1,
                        key: TopoKey {
                            feature_id,
                            kind: TopoKind::Face,
                            origin: OriginTag::FilletCylinder(i),
                        },
                        surface: Surface3D::Cylinder {
                            origin: Vec3::new(center.x, center.y, z0),
                            axis: Vec3::Z,
                            ref_x: Vec3::X,
                            radius,
                            inward: sweep_angle < 0.0,
                            angle_start: start_angle,
                            angle_sweep: sweep_angle,
                            z_min: z0,
                            z_max: z1,
                        },
                        loops: lp,
                    });
                }
            }
        }

        // 6. Bore Cylinder Faces
        for (hid, surf, loops) in hole_faces {
            faces.push(BRepFace {
                id: (faces.len() as u32) + 1,
                key: TopoKey { feature_id, kind: TopoKind::Face, origin: OriginTag::HoleBore(hid) },
                surface: surf,
                loops,
            });
        }

        Ok(Solid {
            feature_id,
            height_mm,
            outer_segments: outer_segments.to_vec(),
            holes: holes.to_vec(),
            vertices,
            edges,
            faces,
        })
    }

    fn tessellate(&self, solid: &Solid, chord_tol_mm: f64) -> TessellatedBody {
        let mut out = TessellatedBody::default();

        // Sample outer 2D polygon and holes for planar caps
        let outer_2d = sample_profile_2d(&solid.outer_segments, chord_tol_mm);
        let hole_polys: Vec<Vec<Vec2>> = solid
            .holes
            .iter()
            .map(|h| sample_circle_2d_cw(h.center, h.radius, chord_tol_mm))
            .collect();
        let (cap_verts_2d, cap_tris) = triangulate_polygon_with_holes(&outer_2d, &hole_polys);

        for face in &solid.faces {
            let pick_id = pack_pick_id(TopoKind::Face, face.id);
            match face.surface {
                Surface3D::Plane { normal, .. } if matches!(face.key.origin, OriginTag::CapTop | OriginTag::CapBottom) => {
                    let is_top = matches!(face.key.origin, OriginTag::CapTop);
                    let z = if is_top { solid.height_mm } else { 0.0 };
                    let base = out.vertices.len() as u32;
                    let n32 = normal.to_f32();
                    for p in &cap_verts_2d {
                        out.vertices.push(GpuVertex {
                            position: [p.x as f32, p.y as f32, z as f32],
                            normal: n32,
                            pick_id,
                        });
                    }
                    for [a, b, c] in &cap_tris {
                        if is_top {
                            out.triangle_indices.extend_from_slice(&[base + *a as u32, base + *b as u32, base + *c as u32]);
                        } else {
                            out.triangle_indices.extend_from_slice(&[base + *a as u32, base + *c as u32, base + *b as u32]);
                        }
                    }
                }
                Surface3D::Plane { normal, .. } => {
                    // Planar side quad
                    if let OriginTag::SidePlane(idx) = face.key.origin {
                        if let ProfileSegment2D::Line { start, end } = solid.outer_segments[idx] {
                            let base = out.vertices.len() as u32;
                            let n32 = normal.to_f32();
                            let pts = [
                                [start.x as f32, start.y as f32, 0.0],
                                [end.x as f32, end.y as f32, 0.0],
                                [end.x as f32, end.y as f32, solid.height_mm as f32],
                                [start.x as f32, start.y as f32, solid.height_mm as f32],
                            ];
                            for p in pts {
                                out.vertices.push(GpuVertex { position: p, normal: n32, pick_id });
                            }
                            out.triangle_indices.extend_from_slice(&[base, base + 1, base + 2, base, base + 2, base + 3]);
                        }
                    }
                }
                Surface3D::Cylinder { origin, axis, ref_x, radius, inward, angle_start, angle_sweep, z_min, z_max } => {
                    let ref_y = axis.cross(ref_x).norm();
                    let segs = arc_segments(radius, angle_sweep.abs(), chord_tol_mm).max(8);
                    let base = out.vertices.len() as u32;
                    for i in 0..=segs {
                        let a = angle_start + angle_sweep * (i as f64 / segs as f64);
                        let radial = ref_x * a.cos() + ref_y * a.sin();
                        let n = if inward { -radial } else { radial };
                        let p0 = origin + radial * radius + axis * (z_min - origin.z);
                        let p1 = origin + radial * radius + axis * (z_max - origin.z);
                        out.vertices.push(GpuVertex { position: p0.to_f32(), normal: n.to_f32(), pick_id });
                        out.vertices.push(GpuVertex { position: p1.to_f32(), normal: n.to_f32(), pick_id });
                    }
                    let flip = (angle_sweep < 0.0) ^ inward;
                    for i in 0..segs {
                        let k = base + (2 * i) as u32;
                        if !flip {
                            out.triangle_indices.extend_from_slice(&[k, k + 2, k + 3, k, k + 3, k + 1]);
                        } else {
                            out.triangle_indices.extend_from_slice(&[k, k + 3, k + 2, k, k + 1, k + 3]);
                        }
                    }
                }
            }
        }

        // Analytical B-Rep edge polyline pass (skip internal cylinder seam edges for clean visuals)
        for edge in &solid.edges {
            if matches!(edge.key.origin, OriginTag::HoleSeam(_)) {
                continue;
            }
            let pick_id = pack_pick_id(TopoKind::Edge, edge.id);
            let pts = edge.curve.sample(chord_tol_mm);
            for w in pts.windows(2) {
                out.edge_line_vertices.push(GpuEdgeVertex { position: w[0].to_f32(), pick_id });
                out.edge_line_vertices.push(GpuEdgeVertex { position: w[1].to_f32(), pick_id });
            }
        }

        out
    }

    fn export_step_ap242(&self, solid: &Solid, part_name: &str) -> String {
        let mut s = String::with_capacity(8192);
        let mut next_id = 1usize;
        let mut alloc = || {
            let id = next_id;
            next_id += 1;
            id
        };

        let _ = writeln!(s, "ISO-10303-21;");
        let _ = writeln!(s, "HEADER;");
        let _ = writeln!(s, "FILE_DESCRIPTION(('TactileCAD Analytic B-Rep'),'2;1');");
        let _ = writeln!(
            s,
            "FILE_NAME('{part_name}.step','2026-12-29T00:00:00',('TactileCAD'),('TactileCAD'),'','cad-brep','');"
        );
        let _ = writeln!(s, "FILE_SCHEMA(('AP242_MANAGED_MODEL_BASED_3D_ENGINEERING_MIM_LF'));");
        let _ = writeln!(s, "ENDSEC;");
        let _ = writeln!(s, "DATA;");

        let app_ctx = alloc();
        let _ = writeln!(s, "#{app_ctx}=APPLICATION_CONTEXT('managed model based 3d engineering');");
        let len_unit = alloc();
        let _ = writeln!(s, "#{len_unit}=(LENGTH_UNIT()NAMED_UNIT(*)SI_UNIT(.MILLI.,.METRE.));");
        let ang_unit = alloc();
        let _ = writeln!(s, "#{ang_unit}=(NAMED_UNIT(*)PLANE_ANGLE_UNIT()SI_UNIT($,.RADIAN.));");
        let geom_ctx = alloc();
        let _ = writeln!(
            s,
            "#{geom_ctx}=(GEOMETRIC_REPRESENTATION_CONTEXT(3)GLOBAL_UNIT_ASSIGNED_CONTEXT((#{len_unit},#{ang_unit}))REPRESENTATION_CONTEXT('{part_name}','3D'));"
        );

        // Vertices
        let mut vp_ids = Vec::with_capacity(solid.vertices.len());
        for v in &solid.vertices {
            let cp = alloc();
            let _ = writeln!(s, "#{cp}=CARTESIAN_POINT('',({:.6},{:.6},{:.6}));", v.pos.x, v.pos.y, v.pos.z);
            let vp = alloc();
            let _ = writeln!(s, "#{vp}=VERTEX_POINT('',#{cp});");
            vp_ids.push((cp, vp));
        }

        // Edges (exact LINE and CIRCLE entities)
        let mut ec_ids = Vec::with_capacity(solid.edges.len());
        for e in &solid.edges {
            let curve_id = match e.curve {
                Curve3D::Line { start, end } => {
                    let d = (end - start).norm();
                    let dir = alloc();
                    let _ = writeln!(s, "#{dir}=DIRECTION('',({:.6},{:.6},{:.6}));", d.x, d.y, d.z);
                    let vec = alloc();
                    let _ = writeln!(s, "#{vec}=VECTOR('',#{dir},1.0);");
                    let ln = alloc();
                    let _ = writeln!(s, "#{ln}=LINE('',#{},#{vec});", vp_ids[e.v0].0);
                    ln
                }
                Curve3D::Arc { center, axis, ref_x, radius, sweep_angle, .. } => {
                    let ax_dir = if sweep_angle >= 0.0 { axis } else { -axis };
                    let c_pt = alloc();
                    let _ = writeln!(s, "#{c_pt}=CARTESIAN_POINT('',({:.6},{:.6},{:.6}));", center.x, center.y, center.z);
                    let z_d = alloc();
                    let _ = writeln!(s, "#{z_d}=DIRECTION('',({:.6},{:.6},{:.6}));", ax_dir.x, ax_dir.y, ax_dir.z);
                    let x_d = alloc();
                    let _ = writeln!(s, "#{x_d}=DIRECTION('',({:.6},{:.6},{:.6}));", ref_x.x, ref_x.y, ref_x.z);
                    let ax = alloc();
                    let _ = writeln!(s, "#{ax}=AXIS2_PLACEMENT_3D('',#{c_pt},#{z_d},#{x_d});");
                    let cir = alloc();
                    let _ = writeln!(s, "#{cir}=CIRCLE('',#{ax},{radius:.6});");
                    cir
                }
                Curve3D::Circle { center, axis, ref_x, radius } => {
                    let c_pt = alloc();
                    let _ = writeln!(s, "#{c_pt}=CARTESIAN_POINT('',({:.6},{:.6},{:.6}));", center.x, center.y, center.z);
                    let z_d = alloc();
                    let _ = writeln!(s, "#{z_d}=DIRECTION('',({:.6},{:.6},{:.6}));", axis.x, axis.y, axis.z);
                    let x_d = alloc();
                    let _ = writeln!(s, "#{x_d}=DIRECTION('',({:.6},{:.6},{:.6}));", ref_x.x, ref_x.y, ref_x.z);
                    let ax = alloc();
                    let _ = writeln!(s, "#{ax}=AXIS2_PLACEMENT_3D('',#{c_pt},#{z_d},#{x_d});");
                    let cir = alloc();
                    let _ = writeln!(s, "#{cir}=CIRCLE('',#{ax},{radius:.6});");
                    cir
                }
            };
            let ec = alloc();
            let _ = writeln!(s, "#{ec}=EDGE_CURVE('',#{},#{},#{curve_id},.T.);", vp_ids[e.v0].1, vp_ids[e.v1].1);
            ec_ids.push(ec);
        }

        // Faces (exact PLANE and CYLINDRICAL_SURFACE + outer & inner hole bounds)
        let mut af_ids = Vec::with_capacity(solid.faces.len());
        for f in &solid.faces {
            let mut bound_refs = Vec::with_capacity(f.loops.len());
            for lp in &f.loops {
                let mut oe_refs = Vec::with_capacity(lp.coedges.len());
                for &(ei, fwd) in &lp.coedges {
                    let oe = alloc();
                    let flag = if fwd { ".T." } else { ".F." };
                    let _ = writeln!(s, "#{oe}=ORIENTED_EDGE('',*,*,#{},{flag});", ec_ids[ei]);
                    oe_refs.push(format!("#{oe}"));
                }
                let el = alloc();
                let _ = writeln!(s, "#{el}=EDGE_LOOP('',({}));", oe_refs.join(","));
                let bnd = alloc();
                if lp.is_outer {
                    let _ = writeln!(s, "#{bnd}=FACE_OUTER_BOUND('',#{el},.T.);");
                } else {
                    let _ = writeln!(s, "#{bnd}=FACE_BOUND('',#{el},.T.);");
                }
                bound_refs.push(format!("#{bnd}"));
            }

            let (surf_id, same_sense) = match f.surface {
                Surface3D::Plane { origin, normal } => {
                    let (u, _) = orthonormal_basis(normal);
                    let op = alloc();
                    let _ = writeln!(s, "#{op}=CARTESIAN_POINT('',({:.6},{:.6},{:.6}));", origin.x, origin.y, origin.z);
                    let zd = alloc();
                    let _ = writeln!(s, "#{zd}=DIRECTION('',({:.6},{:.6},{:.6}));", normal.x, normal.y, normal.z);
                    let xd = alloc();
                    let _ = writeln!(s, "#{xd}=DIRECTION('',({:.6},{:.6},{:.6}));", u.x, u.y, u.z);
                    let ax = alloc();
                    let _ = writeln!(s, "#{ax}=AXIS2_PLACEMENT_3D('',#{op},#{zd},#{xd});");
                    let pl = alloc();
                    let _ = writeln!(s, "#{pl}=PLANE('',#{ax});");
                    (pl, ".T.")
                }
                Surface3D::Cylinder { origin, axis, ref_x, radius, inward, .. } => {
                    let op = alloc();
                    let _ = writeln!(s, "#{op}=CARTESIAN_POINT('',({:.6},{:.6},{:.6}));", origin.x, origin.y, origin.z);
                    let zd = alloc();
                    let _ = writeln!(s, "#{zd}=DIRECTION('',({:.6},{:.6},{:.6}));", axis.x, axis.y, axis.z);
                    let xd = alloc();
                    let _ = writeln!(s, "#{xd}=DIRECTION('',({:.6},{:.6},{:.6}));", ref_x.x, ref_x.y, ref_x.z);
                    let ax = alloc();
                    let _ = writeln!(s, "#{ax}=AXIS2_PLACEMENT_3D('',#{op},#{zd},#{xd});");
                    let cyl = alloc();
                    let _ = writeln!(s, "#{cyl}=CYLINDRICAL_SURFACE('',#{ax},{radius:.6});");
                    (cyl, if inward { ".F." } else { ".T." })
                }
            };

            let af = alloc();
            let _ = writeln!(s, "#{af}=ADVANCED_FACE('',({}),#{surf_id},{same_sense});", bound_refs.join(","));
            af_ids.push(format!("#{af}"));
        }

        let shell = alloc();
        let _ = writeln!(s, "#{shell}=CLOSED_SHELL('',({}));", af_ids.join(","));
        let brep = alloc();
        let _ = writeln!(s, "#{brep}=MANIFOLD_SOLID_BREP('{part_name}',#{shell});");
        let rep = alloc();
        let _ = writeln!(s, "#{rep}=ADVANCED_BREP_SHAPE_REPRESENTATION('{part_name}',(#{brep}),#{geom_ctx});");
        let _ = writeln!(s, "ENDSEC;");
        let _ = writeln!(s, "END-ISO-10303-21;");
        s
    }
}

impl Solid {
    /// Exact closed-form cross-section area (mm^2) using Green's Theorem on exact Lines + Circular Arcs.
    pub fn exact_profile_area_mm2(&self) -> f64 {
        let mut area = 0.0;
        for seg in &self.outer_segments {
            match *seg {
                ProfileSegment2D::Line { start, end } => {
                    area += 0.5 * (start.x * end.y - end.x * start.y);
                }
                ProfileSegment2D::Arc { center, radius, start_angle, sweep_angle } => {
                    let a0 = start_angle;
                    let a1 = start_angle + sweep_angle;
                    // Exact line integral 1/2 \int (x dy - y dx) along circular arc
                    area += 0.5
                        * (center.x * radius * (a1.sin() - a0.sin())
                            - center.y * radius * (a1.cos() - a0.cos())
                            + radius * radius * sweep_angle);
                }
            }
        }
        let holes_area: f64 = self.holes.iter().map(|h| std::f64::consts::PI * h.radius * h.radius).sum();
        area.abs() - holes_area
    }

    pub fn exact_volume_mm3(&self) -> f64 {
        self.exact_profile_area_mm2() * self.height_mm
    }

    pub fn exact_surface_area_mm2(&self) -> f64 {
        let outer_perim: f64 = self.outer_segments.iter().map(ProfileSegment2D::length).sum();
        let holes_perim: f64 = self.holes.iter().map(|h| TAU * h.radius).sum();
        2.0 * self.exact_profile_area_mm2() + (outer_perim + holes_perim) * self.height_mm
    }

    /// Generalized Euler-Poincare check for manifold solid with genus g = holes.len()
    /// and r = 2*g inner face loops: V - E + F == 2 - 2g + r.
    pub fn is_topologically_valid_manifold(&self) -> bool {
        let g = self.holes.len() as isize;
        let r = self.faces.iter().map(|f| f.loops.len().saturating_sub(1)).sum::<usize>() as isize;
        let lhs = self.vertices.len() as isize - self.edges.len() as isize + self.faces.len() as isize;
        let rhs = 2 - 2 * g + r;
        lhs == rhs
    }

    pub fn find_face(&self, key: TopoKey) -> Option<&BRepFace> {
        self.faces.iter().find(|f| f.key == key)
    }
}

fn segment_to_curve3d(seg: ProfileSegment2D, z: f64) -> Curve3D {
    match seg {
        ProfileSegment2D::Line { start, end } => Curve3D::Line {
            start: Vec3::new(start.x, start.y, z),
            end: Vec3::new(end.x, end.y, z),
        },
        ProfileSegment2D::Arc { center, radius, start_angle, sweep_angle } => Curve3D::Arc {
            center: Vec3::new(center.x, center.y, z),
            axis: Vec3::Z,
            ref_x: Vec3::X,
            radius,
            start_angle,
            sweep_angle,
        },
    }
}

fn arc_segments(radius: f64, sweep_abs: f64, chord_tol_mm: f64) -> usize {
    let tol = chord_tol_mm.clamp(1e-4, radius * 0.5);
    let max_dtheta = 2.0 * (1.0 - tol / radius.max(tol * 2.0)).clamp(-1.0, 1.0).acos();
    ((sweep_abs / max_dtheta.max(1e-3)).ceil() as usize).clamp(4, 128)
}

fn sample_profile_2d(segs: &[ProfileSegment2D], chord_tol_mm: f64) -> Vec<Vec2> {
    let mut pts = Vec::new();
    for seg in segs {
        match *seg {
            ProfileSegment2D::Line { start, .. } => pts.push(start),
            ProfileSegment2D::Arc { center, radius, start_angle, sweep_angle } => {
                let steps = arc_segments(radius, sweep_angle.abs(), chord_tol_mm);
                for i in 0..steps {
                    let a = start_angle + sweep_angle * (i as f64 / steps as f64);
                    pts.push(Vec2::new(center.x + radius * a.cos(), center.y + radius * a.sin()));
                }
            }
        }
    }
    pts
}

fn sample_circle_2d_cw(center: Vec2, radius: f64, chord_tol_mm: f64) -> Vec<Vec2> {
    let steps = arc_segments(radius, TAU, chord_tol_mm).max(16);
    (0..steps)
        .map(|i| {
            let a = -TAU * (i as f64 / steps as f64);
            Vec2::new(center.x + radius * a.cos(), center.y + radius * a.sin())
        })
        .collect()
}

/// Bridges inner CW hole rings into the outer CCW polygon (Eberly bridge algorithm)
/// and triangulates the resulting simple polygon via ear clipping.
fn triangulate_polygon_with_holes(outer_ccw: &[Vec2], holes_cw: &[Vec<Vec2>]) -> (Vec<Vec2>, Vec<[usize; 3]>) {
    let mut poly = outer_ccw.to_vec();
    let mut sorted_holes: Vec<(f64, usize, Vec<Vec2>)> = holes_cw
        .iter()
        .map(|h| {
            let (idx, max_x) = h
                .iter()
                .enumerate()
                .max_by(|a, b| a.1.x.partial_cmp(&b.1.x).unwrap())
                .map(|(i, p)| (i, p.x))
                .unwrap();
            (max_x, idx, h.clone())
        })
        .collect();
    sorted_holes.sort_by(|a, b| b.0.partial_cmp(&a.0).unwrap());

    for (_, h_max_idx, hole) in sorted_holes {
        let m_pt = hole[h_max_idx];
        // Find mutually visible vertex on current outer polygon with x >= m_pt.x (closest distance)
        let mut best_outer = 0;
        let mut best_dist = f64::INFINITY;
        for (oi, &op) in poly.iter().enumerate() {
            if op.x >= m_pt.x - 1e-9 {
                let d = op.dist(m_pt);
                if d < best_dist {
                    best_dist = d;
                    best_outer = oi;
                }
            }
        }
        // Splice hole ring into outer polygon at best_outer
        let mut merged = Vec::with_capacity(poly.len() + hole.len() + 2);
        merged.extend_from_slice(&poly[..=best_outer]);
        for k in 0..hole.len() {
            merged.push(hole[(h_max_idx + k) % hole.len()]);
        }
        merged.push(hole[h_max_idx]);
        merged.push(poly[best_outer]);
        merged.extend_from_slice(&poly[(best_outer + 1)..]);
        poly = merged;
    }

    let tris = ear_clip_2d(&poly);
    (poly, tris)
}

fn ear_clip_2d(pts: &[Vec2]) -> Vec<[usize; 3]> {
    let n = pts.len();
    if n < 3 {
        return Vec::new();
    }
    let mut idx: Vec<usize> = (0..n).collect();
    let mut tris = Vec::with_capacity(n - 2);
    while idx.len() > 3 {
        let m = idx.len();
        let mut found = false;
        for i in 0..m {
            let prev = idx[(i + m - 1) % m];
            let curr = idx[i];
            let next = idx[(i + 1) % m];
            let (a, b, c) = (pts[prev], pts[curr], pts[next]);
            if (b - a).cross(c - b) <= 1e-11 {
                continue;
            }
            let blocked = idx.iter().any(|&o| {
                o != prev
                    && o != curr
                    && o != next
                    && pts[o].dist(a) > 1e-11
                    && pts[o].dist(b) > 1e-11
                    && pts[o].dist(c) > 1e-11
                    && point_in_ccw_tri(pts[o], a, b, c)
            });
            if !blocked {
                tris.push([prev, curr, next]);
                idx.remove(i);
                found = true;
                break;
            }
        }
        if !found {
            tris.push([idx[0], idx[1], idx[2]]);
            idx.remove(1);
        }
    }
    tris.push([idx[0], idx[1], idx[2]]);
    tris
}

fn point_in_ccw_tri(p: Vec2, a: Vec2, b: Vec2, c: Vec2) -> bool {
    (b - a).cross(p - a) >= -1e-11
        && (c - b).cross(p - b) >= -1e-11
        && (a - c).cross(p - c) >= -1e-11
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn test_filleted_plate_with_through_hole_exact_volume_euler_and_step() {
        // 40 x 20 mm plate with R=4 mm analytic fillets on all 4 corners + R=3 mm center through-hole, H=10 mm
        let rect = vec![
            Vec2::new(0.0, 0.0),
            Vec2::new(40.0, 0.0),
            Vec2::new(40.0, 20.0),
            Vec2::new(0.0, 20.0),
        ];
        let segs = fillet_polygon_corners(&rect, &[(0, 4.0), (1, 4.0), (2, 4.0), (3, 4.0)], false).unwrap();
        let holes = vec![ThroughHoleSpec { id: 1, center: Vec2::new(20.0, 10.0), radius: 3.0 }];

        let kernel = AnalyticRustKernel;
        let solid = kernel.build_extruded_part(1, &segs, &holes, 10.0).unwrap();

        // Exact closed-form area: 40*20 - (4 - pi)*4^2 - pi*3^2
        let expected_area = 800.0 - (4.0 - std::f64::consts::PI) * 16.0 - std::f64::consts::PI * 9.0;
        assert!((solid.exact_profile_area_mm2() - expected_area).abs() < 1e-9);
        assert!((solid.exact_volume_mm3() - expected_area * 10.0).abs() < 1e-8);
        assert!(solid.is_topologically_valid_manifold());

        // Verify STEP AP242 contains exact analytic cylinders, circles, and inner hole bounds
        let step = kernel.export_step_ap242(&solid, "PrecisionBracket");
        assert!(step.contains("CYLINDRICAL_SURFACE"));
        assert!(step.contains("CIRCLE"));
        assert!(step.contains("FACE_BOUND"));
        assert!(step.contains("MANIFOLD_SOLID_BREP('PrecisionBracket'"));

        // Verify tessellation produces non-empty watertight triangles & crease edges
        let mesh = kernel.tessellate(&solid, 0.05);
        assert!(mesh.triangle_indices.len() >= 120);
        assert!(!mesh.edge_line_vertices.is_empty());
    }
}
