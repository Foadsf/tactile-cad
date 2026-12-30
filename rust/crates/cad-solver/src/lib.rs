use cad_math::{matrix_rank_qr, solve_cholesky, solve_linear_system, vec_dot, vec_norm, Vec2};

pub type PointId = usize;
pub type CircleId = usize;

#[derive(Debug, Clone, Copy, PartialEq)]
pub struct Circle2D {
    pub center: PointId,
    pub radius: f64,
}

#[derive(Debug, Clone, Copy, PartialEq)]
pub enum Constraint {
    Fixed(PointId, f64, f64),
    Coincident(PointId, PointId),
    Horizontal(PointId, PointId),
    Vertical(PointId, PointId),
    Distance(PointId, PointId, f64),
    PointOnLine(PointId, PointId, PointId),
    PointOnCircle(PointId, CircleId),
    Radius(CircleId, f64),
    Concentric(CircleId, CircleId),
    Parallel(PointId, PointId, PointId, PointId),
    Perpendicular(PointId, PointId, PointId, PointId),
    EqualLength(PointId, PointId, PointId, PointId),
    TangentLineCircle(PointId, PointId, CircleId),
    TangentCircleCircleExternal(CircleId, CircleId),
    Midpoint(PointId, PointId, PointId),
    SymmetricX(PointId, PointId, f64),
    Angle(PointId, PointId, PointId, PointId, f64),
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum ConstraintStatus {
    FullyConstrained,
    UnderConstrained { dof: usize },
    OverConstrained { redundant: usize },
    Unsolvable,
}

#[derive(Debug, Clone)]
pub struct SolveReport {
    pub status: ConstraintStatus,
    pub iterations: usize,
    pub max_residual: f64,
    pub dof: usize,
    pub redundant: usize,
}

#[derive(Debug, Clone, Default)]
pub struct Sketch2D {
    pub points: Vec<Vec2>,
    pub circles: Vec<Circle2D>,
    pub constraints: Vec<Constraint>,
}

impl Sketch2D {
    pub fn new() -> Self {
        Self::default()
    }

    pub fn add_point(&mut self, x: f64, y: f64) -> PointId {
        let id = self.points.len();
        self.points.push(Vec2::new(x, y));
        id
    }

    pub fn add_circle(&mut self, center: PointId, radius: f64) -> CircleId {
        let id = self.circles.len();
        self.circles.push(Circle2D { center, radius });
        id
    }

    pub fn add_constraint(&mut self, c: Constraint) {
        self.constraints.push(c);
    }

    fn var_count(&self) -> usize {
        self.points.len() * 2 + self.circles.len()
    }

    fn radius_var(&self, cid: CircleId) -> usize {
        self.points.len() * 2 + cid
    }

    fn pack_vars(&self) -> Vec<f64> {
        let mut x = Vec::with_capacity(self.var_count());
        for p in &self.points {
            x.push(p.x);
            x.push(p.y);
        }
        for c in &self.circles {
            x.push(c.radius);
        }
        x
    }

    fn unpack_vars(&mut self, x: &[f64]) {
        for (i, p) in self.points.iter_mut().enumerate() {
            p.x = x[2 * i];
            p.y = x[2 * i + 1];
        }
        let base = self.points.len() * 2;
        for (i, c) in self.circles.iter_mut().enumerate() {
            c.radius = x[base + i].abs().max(1e-6);
        }
    }

    /// Evaluates residual vector r(x) and exact analytic sparse-row Jacobian J(x).
    fn eval_system(&self, x: &[f64]) -> (Vec<f64>, Vec<Vec<(usize, f64)>>) {
        let mut r = Vec::with_capacity(self.constraints.len() * 2);
        let mut j = Vec::with_capacity(self.constraints.len() * 2);

        let pt = |pid: PointId| (x[2 * pid], x[2 * pid + 1]);
        let rad = |cid: CircleId| x[self.radius_var(cid)];

        for &c in &self.constraints {
            match c {
                Constraint::Fixed(p, tx, ty) => {
                    let (px, py) = pt(p);
                    r.push(px - tx);
                    j.push(vec![(2 * p, 1.0)]);
                    r.push(py - ty);
                    j.push(vec![(2 * p + 1, 1.0)]);
                }
                Constraint::Coincident(a, b) => {
                    let (ax, ay) = pt(a);
                    let (bx, by) = pt(b);
                    r.push(ax - bx);
                    j.push(vec![(2 * a, 1.0), (2 * b, -1.0)]);
                    r.push(ay - by);
                    j.push(vec![(2 * a + 1, 1.0), (2 * b + 1, -1.0)]);
                }
                Constraint::Horizontal(a, b) => {
                    let (_, ay) = pt(a);
                    let (_, by) = pt(b);
                    r.push(ay - by);
                    j.push(vec![(2 * a + 1, 1.0), (2 * b + 1, -1.0)]);
                }
                Constraint::Vertical(a, b) => {
                    let (ax, _) = pt(a);
                    let (bx, _) = pt(b);
                    r.push(ax - bx);
                    j.push(vec![(2 * a, 1.0), (2 * b, -1.0)]);
                }
                Constraint::Distance(a, b, d) => {
                    let (ax, ay) = pt(a);
                    let (bx, by) = pt(b);
                    let dx = ax - bx;
                    let dy = ay - by;
                    let dist = dx.hypot(dy).max(1e-12);
                    r.push(dist - d);
                    j.push(vec![
                        (2 * a, dx / dist),
                        (2 * a + 1, dy / dist),
                        (2 * b, -dx / dist),
                        (2 * b + 1, -dy / dist),
                    ]);
                }
                Constraint::PointOnLine(p, a, b) => {
                    let (px, py) = pt(p);
                    let (ax, ay) = pt(a);
                    let (bx, by) = pt(b);
                    let vx = bx - ax;
                    let vy = by - ay;
                    let l = vx.hypot(vy).max(1e-12);
                    let cross = vx * (py - ay) - vy * (px - ax);
                    r.push(cross / l);
                    // Exact derivatives of cross / l
                    let inv_l = 1.0 / l;
                    let inv_l3 = inv_l / (l * l);
                    let d_px = -vy * inv_l;
                    let d_py = vx * inv_l;
                    let dc_ax = -(py - ay) + vy;
                    let dc_ay = (px - ax) - vx;
                    let dc_bx = py - ay;
                    let dc_by = -(px - ax);
                    let d_ax = dc_ax * inv_l + cross * vx * inv_l3;
                    let d_ay = dc_ay * inv_l + cross * vy * inv_l3;
                    let d_bx = dc_bx * inv_l - cross * vx * inv_l3;
                    let d_by = dc_by * inv_l - cross * vy * inv_l3;
                    j.push(vec![
                        (2 * p, d_px),
                        (2 * p + 1, d_py),
                        (2 * a, d_ax),
                        (2 * a + 1, d_ay),
                        (2 * b, d_bx),
                        (2 * b + 1, d_by),
                    ]);
                }
                Constraint::PointOnCircle(p, cid) => {
                    let c = self.circles[cid];
                    let (px, py) = pt(p);
                    let (cx, cy) = pt(c.center);
                    let dx = px - cx;
                    let dy = py - cy;
                    let dist = dx.hypot(dy).max(1e-12);
                    r.push(dist - rad(cid));
                    j.push(vec![
                        (2 * p, dx / dist),
                        (2 * p + 1, dy / dist),
                        (2 * c.center, -dx / dist),
                        (2 * c.center + 1, -dy / dist),
                        (self.radius_var(cid), -1.0),
                    ]);
                }
                Constraint::Radius(cid, target_r) => {
                    r.push(rad(cid) - target_r);
                    j.push(vec![(self.radius_var(cid), 1.0)]);
                }
                Constraint::Concentric(c1, c2) => {
                    let a = self.circles[c1].center;
                    let b = self.circles[c2].center;
                    let (ax, ay) = pt(a);
                    let (bx, by) = pt(b);
                    r.push(ax - bx);
                    j.push(vec![(2 * a, 1.0), (2 * b, -1.0)]);
                    r.push(ay - by);
                    j.push(vec![(2 * a + 1, 1.0), (2 * b + 1, -1.0)]);
                }
                Constraint::Parallel(a1, a2, b1, b2) => {
                    let (a1x, a1y) = pt(a1);
                    let (a2x, a2y) = pt(a2);
                    let (b1x, b1y) = pt(b1);
                    let (b2x, b2y) = pt(b2);
                    let ux = a2x - a1x;
                    let uy = a2y - a1y;
                    let vx = b2x - b1x;
                    let vy = b2y - b1y;
                    r.push(ux * vy - uy * vx);
                    j.push(vec![
                        (2 * a1, -vy),
                        (2 * a1 + 1, vx),
                        (2 * a2, vy),
                        (2 * a2 + 1, -vx),
                        (2 * b1, uy),
                        (2 * b1 + 1, -ux),
                        (2 * b2, -uy),
                        (2 * b2 + 1, ux),
                    ]);
                }
                Constraint::Perpendicular(a1, a2, b1, b2) => {
                    let (a1x, a1y) = pt(a1);
                    let (a2x, a2y) = pt(a2);
                    let (b1x, b1y) = pt(b1);
                    let (b2x, b2y) = pt(b2);
                    let ux = a2x - a1x;
                    let uy = a2y - a1y;
                    let vx = b2x - b1x;
                    let vy = b2y - b1y;
                    r.push(ux * vx + uy * vy);
                    j.push(vec![
                        (2 * a1, -vx),
                        (2 * a1 + 1, -vy),
                        (2 * a2, vx),
                        (2 * a2 + 1, vy),
                        (2 * b1, -ux),
                        (2 * b1 + 1, -uy),
                        (2 * b2, ux),
                        (2 * b2 + 1, uy),
                    ]);
                }
                Constraint::EqualLength(a1, a2, b1, b2) => {
                    let (a1x, a1y) = pt(a1);
                    let (a2x, a2y) = pt(a2);
                    let (b1x, b1y) = pt(b1);
                    let (b2x, b2y) = pt(b2);
                    let ux = a2x - a1x;
                    let uy = a2y - a1y;
                    let vx = b2x - b1x;
                    let vy = b2y - b1y;
                    let la = ux.hypot(uy).max(1e-12);
                    let lb = vx.hypot(vy).max(1e-12);
                    r.push(la - lb);
                    j.push(vec![
                        (2 * a1, -ux / la),
                        (2 * a1 + 1, -uy / la),
                        (2 * a2, ux / la),
                        (2 * a2 + 1, uy / la),
                        (2 * b1, vx / lb),
                        (2 * b1 + 1, vy / lb),
                        (2 * b2, -vx / lb),
                        (2 * b2 + 1, -vy / lb),
                    ]);
                }
                Constraint::TangentLineCircle(a, b, cid) => {
                    // Signed perpendicular distance from circle center to line AB == +/- R
                    let c = self.circles[cid];
                    let (ax, ay) = pt(a);
                    let (bx, by) = pt(b);
                    let (cx, cy) = pt(c.center);
                    let vx = bx - ax;
                    let vy = by - ay;
                    let l = vx.hypot(vy).max(1e-12);
                    let cross = vx * (cy - ay) - vy * (cx - ax);
                    let sign = if cross >= 0.0 { 1.0 } else { -1.0 };
                    let dist = cross.abs() / l;
                    r.push(dist - rad(cid));
                    let inv_l = sign / l;
                    let inv_l3 = sign / (l * l * l);
                    let d_cx = -vy * inv_l;
                    let d_cy = vx * inv_l;
                    let dc_ax = -(cy - ay) + vy;
                    let dc_ay = (cx - ax) - vx;
                    let dc_bx = cy - ay;
                    let dc_by = -(cx - ax);
                    j.push(vec![
                        (2 * c.center, d_cx),
                        (2 * c.center + 1, d_cy),
                        (2 * a, dc_ax * inv_l + cross * vx * inv_l3),
                        (2 * a + 1, dc_ay * inv_l + cross * vy * inv_l3),
                        (2 * b, dc_bx * inv_l - cross * vx * inv_l3),
                        (2 * b + 1, dc_by * inv_l - cross * vy * inv_l3),
                        (self.radius_var(cid), -1.0),
                    ]);
                }
                Constraint::TangentCircleCircleExternal(c1, c2) => {
                    let p1 = self.circles[c1].center;
                    let p2 = self.circles[c2].center;
                    let (x1, y1) = pt(p1);
                    let (x2, y2) = pt(p2);
                    let dx = x1 - x2;
                    let dy = y1 - y2;
                    let d = dx.hypot(dy).max(1e-12);
                    r.push(d - (rad(c1) + rad(c2)));
                    j.push(vec![
                        (2 * p1, dx / d),
                        (2 * p1 + 1, dy / d),
                        (2 * p2, -dx / d),
                        (2 * p2 + 1, -dy / d),
                        (self.radius_var(c1), -1.0),
                        (self.radius_var(c2), -1.0),
                    ]);
                }
                Constraint::Midpoint(m, a, b) => {
                    let (mx, my) = pt(m);
                    let (ax, ay) = pt(a);
                    let (bx, by) = pt(b);
                    r.push(mx - 0.5 * (ax + bx));
                    j.push(vec![(2 * m, 1.0), (2 * a, -0.5), (2 * b, -0.5)]);
                    r.push(my - 0.5 * (ay + by));
                    j.push(vec![(2 * m + 1, 1.0), (2 * a + 1, -0.5), (2 * b + 1, -0.5)]);
                }
                Constraint::SymmetricX(a, b, axis_x) => {
                    let (ax, ay) = pt(a);
                    let (bx, by) = pt(b);
                    r.push(0.5 * (ax + bx) - axis_x);
                    j.push(vec![(2 * a, 0.5), (2 * b, 0.5)]);
                    r.push(ay - by);
                    j.push(vec![(2 * a + 1, 1.0), (2 * b + 1, -1.0)]);
                }
                Constraint::Angle(a1, a2, b1, b2, angle_rad) => {
                    let (a1x, a1y) = pt(a1);
                    let (a2x, a2y) = pt(a2);
                    let (b1x, b1y) = pt(b1);
                    let (b2x, b2y) = pt(b2);
                    let ux = a2x - a1x;
                    let uy = a2y - a1y;
                    let vx = b2x - b1x;
                    let vy = b2y - b1y;
                    let ca = angle_rad.cos();
                    let sa = angle_rad.sin();
                    // Rotate u by angle_rad: u' = (ux*ca - uy*sa, ux*sa + uy*ca); require u' x v == 0
                    let rux = ux * ca - uy * sa;
                    let ruy = ux * sa + uy * ca;
                    let la = ux.hypot(uy).max(1e-12);
                    let lb = vx.hypot(vy).max(1e-12);
                    let scale = 1.0 / (la * lb);
                    r.push((rux * vy - ruy * vx) * scale);
                    // Analytic derivatives of rotated cross (normalized)
                    let num = rux * vy - ruy * vx;
                    let d_ux = (ca * vy - sa * vx) * scale - num * (ux / (la * la)) * scale;
                    let d_uy = (-sa * vy - ca * vx) * scale - num * (uy / (la * la)) * scale;
                    let d_vx = (-ruy) * scale - num * (vx / (lb * lb)) * scale;
                    let d_vy = rux * scale - num * (vy / (lb * lb)) * scale;
                    j.push(vec![
                        (2 * a1, -d_ux),
                        (2 * a1 + 1, -d_uy),
                        (2 * a2, d_ux),
                        (2 * a2 + 1, d_uy),
                        (2 * b1, -d_vx),
                        (2 * b1 + 1, -d_vy),
                        (2 * b2, d_vx),
                        (2 * b2 + 1, d_vy),
                    ]);
                }
            }
        }
        (r, j)
    }

    /// Powell's DogLeg trust-region solver using exact analytic Jacobians and
    /// adaptive trust-region radius `delta`, with LM fallback for rank-deficient states.
    pub fn solve(&mut self, max_iters: usize) -> SolveReport {
        let n = self.var_count();
        if n == 0 {
            return SolveReport {
                status: ConstraintStatus::FullyConstrained,
                iterations: 0,
                max_residual: 0.0,
                dof: 0,
                redundant: 0,
            };
        }

        let mut x = self.pack_vars();
        let (r0, _) = self.eval_system(&x);
        let m = r0.len();
        if m == 0 {
            return SolveReport {
                status: ConstraintStatus::UnderConstrained { dof: n },
                iterations: 0,
                max_residual: 0.0,
                dof: n,
                redundant: 0,
            };
        }

        let mut delta = 10.0_f64;
        let mut converged = false;
        let mut iters = 0;

        for iter in 0..max_iters {
            iters = iter;
            let (r, j_sparse) = self.eval_system(&x);
            let max_res = r.iter().fold(0.0_f64, |acc, v| acc.max(v.abs()));
            if max_res < 1e-10 {
                converged = true;
                break;
            }
            let cost = 0.5 * vec_dot(&r, &r);

            // Accumulate g = J^T r and H = J^T J
            let mut g = vec![0.0; n];
            let mut h = vec![vec![0.0; n]; n];
            for (row_idx, row) in j_sparse.iter().enumerate() {
                let ri = r[row_idx];
                for &(c1, v1) in row {
                    g[c1] += v1 * ri;
                    for &(c2, v2) in row {
                        h[c1][c2] += v1 * v2;
                    }
                }
            }

            let g_norm = vec_norm(&g);
            if g_norm < 1e-14 {
                break;
            }

            // Cauchy (steepest descent) step: h_sd = -alpha * g
            let jg_sq = quad_form(&j_sparse, &g);
            let alpha = if jg_sq > 1e-24 { (g_norm * g_norm) / jg_sq } else { 1.0 };
            let h_sd: Vec<f64> = g.iter().map(|&gi| -alpha * gi).collect();

            // Gauss-Newton step (with tiny ridge regularization for under-constrained systems)
            let neg_g: Vec<f64> = g.iter().map(|&v| -v).collect();
            let mut h_reg = h.clone();
            let mut ridge = 1e-9;
            let mut h_gn = None;
            for _ in 0..6 {
                for (i, row) in h_reg.iter_mut().enumerate() {
                    row[i] = h[i][i] + ridge;
                }
                if let Some(sol) = solve_cholesky(&h_reg, &neg_g)
                    .or_else(|| solve_linear_system(h_reg.clone(), neg_g.clone()))
                {
                    h_gn = Some(sol);
                    break;
                }
                ridge *= 100.0;
            }

            let step = match h_gn {
                Some(gn) => dogleg_step(&h_sd, &gn, delta),
                None => {
                    let s_norm = vec_norm(&h_sd);
                    if s_norm > delta {
                        h_sd.iter().map(|&v| v * (delta / s_norm)).collect()
                    } else {
                        h_sd
                    }
                }
            };

            let step_norm = vec_norm(&step);
            if step_norm < 1e-13 {
                break;
            }

            // Predicted reduction L(0) - L(step) = -g^T step - 0.5 * ||J step||^2
            let j_step_sq = quad_form(&j_sparse, &step);
            let pred_red = -vec_dot(&g, &step) - 0.5 * j_step_sq;

            let x_try: Vec<f64> = x.iter().zip(step.iter()).map(|(a, b)| a + b).collect();
            let (r_try, _) = self.eval_system(&x_try);
            let cost_try = 0.5 * vec_dot(&r_try, &r_try);
            let actual_red = cost - cost_try;

            let rho = if pred_red > 1e-24 { actual_red / pred_red } else { 0.0 };

            if actual_red > 0.0 {
                x = x_try;
                if rho > 0.75 {
                    delta = (delta * 2.0).max(3.0 * step_norm).min(1e4);
                } else if rho < 0.25 {
                    delta = (0.5 * delta).max(1e-9);
                }
            } else {
                delta = (0.25 * step_norm).max(1e-10);
            }
        }

        let (final_r, final_j_sparse) = self.eval_system(&x);
        let max_residual = final_r.iter().fold(0.0_f64, |acc, v| acc.max(v.abs()));
        if max_residual < 1e-8 {
            converged = true;
        }

        // Convert sparse Jacobian to dense for exact rank check
        let mut dense_j = vec![vec![0.0; n]; m];
        for (row_idx, row) in final_j_sparse.iter().enumerate() {
            for &(col, val) in row {
                dense_j[row_idx][col] += val;
            }
        }
        let rank = matrix_rank_qr(dense_j, 1e-7);
        let dof = n.saturating_sub(rank);
        let redundant = m.saturating_sub(rank);

        self.unpack_vars(&x);

        let status = if !converged {
            ConstraintStatus::Unsolvable
        } else if redundant > 0 {
            ConstraintStatus::OverConstrained { redundant }
        } else if dof > 0 {
            ConstraintStatus::UnderConstrained { dof }
        } else {
            ConstraintStatus::FullyConstrained
        };

        SolveReport { status, iterations: iters, max_residual, dof, redundant }
    }
}

fn quad_form(j_sparse: &[Vec<(usize, f64)>], v: &[f64]) -> f64 {
    let mut sum = 0.0;
    for row in j_sparse {
        let mut dot = 0.0;
        for &(col, val) in row {
            dot += val * v[col];
        }
        sum += dot * dot;
    }
    sum
}

/// Powell DogLeg interpolation between Cauchy step `a` and Gauss-Newton step `b` inside radius `delta`.
fn dogleg_step(a: &[f64], b: &[f64], delta: f64) -> Vec<f64> {
    let nb = vec_norm(b);
    if nb <= delta {
        return b.to_vec();
    }
    let na = vec_norm(a);
    if na >= delta {
        let s = delta / na.max(1e-15);
        return a.iter().map(|&v| v * s).collect();
    }
    // Solve ||a + beta*(b - a)||^2 = delta^2 for beta in [0, 1]
    let d: Vec<f64> = b.iter().zip(a.iter()).map(|(bi, ai)| bi - ai).collect();
    let c = vec_dot(a, &d);
    let d2 = vec_dot(&d, &d).max(1e-24);
    let disc = (c * c + d2 * (delta * delta - na * na)).max(0.0).sqrt();
    let beta = if c <= 0.0 {
        (-c + disc) / d2
    } else {
        (delta * delta - na * na) / (c + disc)
    }
    .clamp(0.0, 1.0);
    a.iter().zip(d.iter()).map(|(ai, di)| ai + beta * di).collect()
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn test_dogleg_rectangle_with_tangent_circle_and_dof() {
        let mut sk = Sketch2D::new();
        let p0 = sk.add_point(0.1, -0.2);
        let p1 = sk.add_point(38.0, 1.5);
        let p2 = sk.add_point(41.0, 21.0);
        let p3 = sk.add_point(-1.0, 19.0);
        let pc = sk.add_point(20.0, 11.0);
        let c0 = sk.add_circle(pc, 4.2);

        sk.add_constraint(Constraint::Fixed(p0, 0.0, 0.0));
        sk.add_constraint(Constraint::Horizontal(p0, p1));
        sk.add_constraint(Constraint::Distance(p0, p1, 40.0));
        sk.add_constraint(Constraint::Vertical(p1, p2));
        sk.add_constraint(Constraint::Distance(p1, p2, 20.0));
        sk.add_constraint(Constraint::Horizontal(p2, p3));
        sk.add_constraint(Constraint::Vertical(p3, p0));

        // Circle centered horizontally at x=20, tangent to top edge (p2-p3) with radius 5.0 -> center = (20, 15)
        sk.add_constraint(Constraint::Radius(c0, 5.0));
        sk.add_constraint(Constraint::TangentLineCircle(p2, p3, c0));
        sk.add_constraint(Constraint::Distance(p0, pc, 25.0)); // sqrt(20^2 + 15^2) = 25!

        let rep = sk.solve(80);
        assert_eq!(rep.status, ConstraintStatus::FullyConstrained);
        assert!(rep.max_residual < 1e-9, "res={}", rep.max_residual);
        assert!((sk.points[pc].x - 20.0).abs() < 1e-7);
        assert!((sk.points[pc].y - 15.0).abs() < 1e-7);
        assert!((sk.circles[c0].radius - 5.0).abs() < 1e-9);
    }

    #[test]
    fn test_overconstrained_and_unsolvable_diagnostics() {
        let mut sk = Sketch2D::new();
        let a = sk.add_point(0.0, 0.0);
        let b = sk.add_point(10.0, 0.0);
        sk.add_constraint(Constraint::Fixed(a, 0.0, 0.0));
        sk.add_constraint(Constraint::Horizontal(a, b));
        sk.add_constraint(Constraint::Distance(a, b, 10.0));
        assert_eq!(sk.solve(30).status, ConstraintStatus::FullyConstrained);

        // Redundant consistent constraint
        sk.add_constraint(Constraint::Fixed(b, 10.0, 0.0));
        assert!(matches!(sk.solve(30).status, ConstraintStatus::OverConstrained { .. }));

        // Contradictory constraint -> Unsolvable
        sk.add_constraint(Constraint::Distance(a, b, 25.0));
        assert_eq!(sk.solve(40).status, ConstraintStatus::Unsolvable);
    }
}
