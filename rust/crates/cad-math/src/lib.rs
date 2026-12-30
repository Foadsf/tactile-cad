use std::ops::{Add, Div, Mul, Neg, Sub};

pub const EPS: f64 = 1e-12;

#[derive(Debug, Clone, Copy, PartialEq, Default)]
pub struct Vec2 {
    pub x: f64,
    pub y: f64,
}

impl Vec2 {
    pub const ZERO: Self = Self { x: 0.0, y: 0.0 };

    pub const fn new(x: f64, y: f64) -> Self {
        Self { x, y }
    }

    pub fn dot(self, rhs: Self) -> f64 {
        self.x * rhs.x + self.y * rhs.y
    }

    pub fn cross(self, rhs: Self) -> f64 {
        self.x * rhs.y - self.y * rhs.x
    }

    pub fn len_sq(self) -> f64 {
        self.dot(self)
    }

    pub fn len(self) -> f64 {
        self.x.hypot(self.y)
    }

    pub fn dist(self, rhs: Self) -> f64 {
        (self - rhs).len()
    }

    pub fn norm(self) -> Self {
        let l = self.len();
        if l < EPS { Self::ZERO } else { self * (1.0 / l) }
    }

    pub fn perp_ccw(self) -> Self {
        Self::new(-self.y, self.x)
    }
}

impl Add for Vec2 {
    type Output = Self;
    fn add(self, rhs: Self) -> Self { Self::new(self.x + rhs.x, self.y + rhs.y) }
}
impl Sub for Vec2 {
    type Output = Self;
    fn sub(self, rhs: Self) -> Self { Self::new(self.x - rhs.x, self.y - rhs.y) }
}
impl Mul<f64> for Vec2 {
    type Output = Self;
    fn mul(self, s: f64) -> Self { Self::new(self.x * s, self.y * s) }
}
impl Div<f64> for Vec2 {
    type Output = Self;
    fn div(self, s: f64) -> Self { Self::new(self.x / s, self.y / s) }
}
impl Neg for Vec2 {
    type Output = Self;
    fn neg(self) -> Self { Self::new(-self.x, -self.y) }
}

#[derive(Debug, Clone, Copy, PartialEq, Default)]
pub struct Vec3 {
    pub x: f64,
    pub y: f64,
    pub z: f64,
}

impl Vec3 {
    pub const ZERO: Self = Self { x: 0.0, y: 0.0, z: 0.0 };
    pub const X: Self = Self { x: 1.0, y: 0.0, z: 0.0 };
    pub const Y: Self = Self { x: 0.0, y: 1.0, z: 0.0 };
    pub const Z: Self = Self { x: 0.0, y: 0.0, z: 1.0 };

    pub const fn new(x: f64, y: f64, z: f64) -> Self {
        Self { x, y, z }
    }

    pub fn dot(self, rhs: Self) -> f64 {
        self.x * rhs.x + self.y * rhs.y + self.z * rhs.z
    }

    pub fn cross(self, rhs: Self) -> Self {
        Self::new(
            self.y * rhs.z - self.z * rhs.y,
            self.z * rhs.x - self.x * rhs.z,
            self.x * rhs.y - self.y * rhs.x,
        )
    }

    pub fn len_sq(self) -> f64 {
        self.dot(self)
    }

    pub fn len(self) -> f64 {
        self.len_sq().sqrt()
    }

    pub fn dist(self, rhs: Self) -> f64 {
        (self - rhs).len()
    }

    pub fn norm(self) -> Self {
        let l = self.len();
        if l < EPS { Self::ZERO } else { self * (1.0 / l) }
    }

    pub fn to_f32(self) -> [f32; 3] {
        [self.x as f32, self.y as f32, self.z as f32]
    }
}

impl Add for Vec3 {
    type Output = Self;
    fn add(self, rhs: Self) -> Self { Self::new(self.x + rhs.x, self.y + rhs.y, self.z + rhs.z) }
}
impl Sub for Vec3 {
    type Output = Self;
    fn sub(self, rhs: Self) -> Self { Self::new(self.x - rhs.x, self.y - rhs.y, self.z - rhs.z) }
}
impl Mul<f64> for Vec3 {
    type Output = Self;
    fn mul(self, s: f64) -> Self { Self::new(self.x * s, self.y * s, self.z * s) }
}
impl Neg for Vec3 {
    type Output = Self;
    fn neg(self) -> Self { Self::new(-self.x, -self.y, -self.z) }
}

/// Right-handed orthonormal basis (u, v) orthogonal to unit normal `n` with u x v = n.
pub fn orthonormal_basis(n: Vec3) -> (Vec3, Vec3) {
    let n = n.norm();
    let ref_axis = if n.x.abs() < 0.9 { Vec3::X } else { Vec3::Y };
    let u = ref_axis.cross(n).norm();
    let v = n.cross(u).norm();
    (u, v)
}

#[derive(Debug, Clone, Copy, PartialEq)]
pub struct Quat {
    pub x: f64,
    pub y: f64,
    pub z: f64,
    pub w: f64,
}

impl Quat {
    pub const fn identity() -> Self {
        Self { x: 0.0, y: 0.0, z: 0.0, w: 1.0 }
    }

    pub fn from_axis_angle(axis: Vec3, angle_rad: f64) -> Self {
        let a = axis.norm();
        let half = 0.5 * angle_rad;
        let s = half.sin();
        Self { x: a.x * s, y: a.y * s, z: a.z * s, w: half.cos() }
    }

    pub fn norm(self) -> Self {
        let l = (self.x * self.x + self.y * self.y + self.z * self.z + self.w * self.w).sqrt();
        if l < EPS {
            Self::identity()
        } else {
            Self { x: self.x / l, y: self.y / l, z: self.z / l, w: self.w / l }
        }
    }

    pub fn slerp(self, mut target: Self, t: f64) -> Self {
        let mut dot = self.x * target.x + self.y * target.y + self.z * target.z + self.w * target.w;
        if dot < 0.0 {
            target = Self { x: -target.x, y: -target.y, z: -target.z, w: -target.w };
            dot = -dot;
        }
        let dot = dot.min(1.0);
        if dot > 0.9995 {
            return Self {
                x: self.x + t * (target.x - self.x),
                y: self.y + t * (target.y - self.y),
                z: self.z + t * (target.z - self.z),
                w: self.w + t * (target.w - self.w),
            }
            .norm();
        }
        let theta_0 = dot.acos();
        let theta = theta_0 * t;
        let sin_theta = theta.sin();
        let sin_theta_0 = theta_0.sin();
        let s0 = theta.cos() - dot * sin_theta / sin_theta_0;
        let s1 = sin_theta / sin_theta_0;
        Self {
            x: s0 * self.x + s1 * target.x,
            y: s0 * self.y + s1 * target.y,
            z: s0 * self.z + s1 * target.z,
            w: s0 * self.w + s1 * target.w,
        }
        .norm()
    }
}

/// Column-major 4x4 f32 matrix compatible with WGSL `mat4x4<f32>`.
#[derive(Debug, Clone, Copy, PartialEq)]
pub struct Mat4(pub [[f32; 4]; 4]);

impl Mat4 {
    pub fn perspective_rh_wgpu(fov_y_rad: f64, aspect: f64, near: f64, far: f64) -> Self {
        let f = 1.0 / (0.5 * fov_y_rad).tan();
        let nf = 1.0 / (near - far);
        Self([
            [(f / aspect) as f32, 0.0, 0.0, 0.0],
            [0.0, f as f32, 0.0, 0.0],
            [0.0, 0.0, (far * nf) as f32, -1.0],
            [0.0, 0.0, (far * near * nf) as f32, 0.0],
        ])
    }

    pub fn look_at_rh(eye: Vec3, target: Vec3, up: Vec3) -> Self {
        let f = (target - eye).norm();
        let s = f.cross(up).norm();
        let u = s.cross(f);
        Self([
            [s.x as f32, u.x as f32, -f.x as f32, 0.0],
            [s.y as f32, u.y as f32, -f.y as f32, 0.0],
            [s.z as f32, u.z as f32, -f.z as f32, 0.0],
            [-s.dot(eye) as f32, -u.dot(eye) as f32, f.dot(eye) as f32, 1.0],
        ])
    }

    pub fn mul(self, rhs: Self) -> Self {
        let mut out = [[0.0f32; 4]; 4];
        for c in 0..4 {
            for r in 0..4 {
                out[c][r] = self.0[0][r] * rhs.0[c][0]
                    + self.0[1][r] * rhs.0[c][1]
                    + self.0[2][r] * rhs.0[c][2]
                    + self.0[3][r] * rhs.0[c][3];
            }
        }
        Self(out)
    }

    pub fn invert(self) -> Option<Self> {
        let mut m = [[0.0f64; 8]; 4];
        for r in 0..4 {
            for c in 0..4 {
                m[r][c] = self.0[c][r] as f64;
            }
            m[r][4 + r] = 1.0;
        }
        for col in 0..4 {
            let mut pivot = col;
            let mut max_v = m[col][col].abs();
            for (r, row) in m.iter().enumerate().skip(col + 1) {
                if row[col].abs() > max_v {
                    max_v = row[col].abs();
                    pivot = r;
                }
            }
            if max_v < 1e-12 {
                return None;
            }
            m.swap(col, pivot);
            let diag = m[col][col];
            for v in &mut m[col] {
                *v /= diag;
            }
            for r in 0..4 {
                if r == col {
                    continue;
                }
                let f = m[r][col];
                for c in 0..8 {
                    let pv = m[col][c];
                    m[r][c] -= f * pv;
                }
            }
        }
        let mut out = [[0.0f32; 4]; 4];
        for r in 0..4 {
            for c in 0..4 {
                out[c][r] = m[r][4 + c] as f32;
            }
        }
        Some(Self(out))
    }
}

/// Gaussian elimination with partial pivoting for dense n x n systems Ax = b.
pub fn solve_linear_system(mut a: Vec<Vec<f64>>, mut b: Vec<f64>) -> Option<Vec<f64>> {
    let n = b.len();
    if n == 0 {
        return Some(Vec::new());
    }
    for col in 0..n {
        let mut pivot = col;
        let mut max_val = a[col][col].abs();
        for (row, rvec) in a.iter().enumerate().skip(col + 1) {
            let v = rvec[col].abs();
            if v > max_val {
                max_val = v;
                pivot = row;
            }
        }
        if max_val < 1e-14 {
            return None;
        }
        if pivot != col {
            a.swap(col, pivot);
            b.swap(col, pivot);
        }
        let diag = a[col][col];
        for row in (col + 1)..n {
            let factor = a[row][col] / diag;
            if factor != 0.0 {
                for k in col..n {
                    let pv = a[col][k];
                    a[row][k] -= factor * pv;
                }
                let pb = b[col];
                b[row] -= factor * pb;
            }
        }
    }
    let mut x = vec![0.0; n];
    for i in (0..n).rev() {
        let mut sum = b[i];
        for k in (i + 1)..n {
            sum -= a[i][k] * x[k];
        }
        x[i] = sum / a[i][i];
    }
    Some(x)
}

/// Cholesky solver for SPD matrix A x = b (returns None if not positive-definite).
pub fn solve_cholesky(a: &[Vec<f64>], b: &[f64]) -> Option<Vec<f64>> {
    let n = b.len();
    if n == 0 {
        return Some(Vec::new());
    }
    let mut l = vec![vec![0.0; n]; n];
    for i in 0..n {
        for j in 0..=i {
            let mut sum = a[i][j];
            for k in 0..j {
                sum -= l[i][k] * l[j][k];
            }
            if i == j {
                if sum <= 1e-15 {
                    return None;
                }
                l[i][j] = sum.sqrt();
            } else {
                l[i][j] = sum / l[j][j];
            }
        }
    }
    let mut y = vec![0.0; n];
    for i in 0..n {
        let mut sum = b[i];
        for k in 0..i {
            sum -= l[i][k] * y[k];
        }
        y[i] = sum / l[i][i];
    }
    let mut x = vec![0.0; n];
    for i in (0..n).rev() {
        let mut sum = y[i];
        for k in (i + 1)..n {
            sum -= l[k][i] * x[k];
        }
        x[i] = sum / l[i][i];
    }
    Some(x)
}

/// Genuine Householder QR decomposition with column pivoting (QRCP) for stable rank & DOF diagnostics.
pub fn matrix_rank_qr(mut a: Vec<Vec<f64>>, tol: f64) -> usize {
    let m = a.len();
    if m == 0 {
        return 0;
    }
    let n = a[0].len();
    if n == 0 {
        return 0;
    }
    let k_max = m.min(n);
    let mut col_norms_sq = vec![0.0; n];
    for c in 0..n {
        let mut s = 0.0;
        for row in &a {
            s += row[c] * row[c];
        }
        col_norms_sq[c] = s;
    }

    let mut rank = 0usize;
    let mut r0_abs = 0.0f64;

    for k in 0..k_max {
        // Select column with largest remaining 2-norm
        let mut piv = k;
        let mut max_sq = col_norms_sq[k];
        for c in (k + 1)..n {
            if col_norms_sq[c] > max_sq {
                max_sq = col_norms_sq[c];
                piv = c;
            }
        }
        if max_sq <= tol * tol {
            break;
        }
        if piv != k {
            for row in &mut a {
                row.swap(k, piv);
            }
            col_norms_sq.swap(k, piv);
        }

        // Compute Householder vector v for column k, rows k..m
        let mut norm_sq = 0.0;
        for r in k..m {
            norm_sq += a[r][k] * a[r][k];
        }
        let norm = norm_sq.sqrt();
        if k == 0 {
            r0_abs = norm;
        }
        let threshold = tol.max(tol * r0_abs);
        if norm <= threshold {
            break;
        }

        let sign = if a[k][k] >= 0.0 { 1.0 } else { -1.0 };
        let alpha = -sign * norm;
        let mut v = vec![0.0; m - k];
        v[0] = a[k][k] - alpha;
        for r in (k + 1)..m {
            v[r - k] = a[r][k];
        }
        let v_norm_sq: f64 = v.iter().map(|x| x * x).sum();
        if v_norm_sq > 1e-30 {
            let beta = 2.0 / v_norm_sq;
            for c in k..n {
                let mut dot = 0.0;
                for r in k..m {
                    dot += v[r - k] * a[r][c];
                }
                let scale = beta * dot;
                for r in k..m {
                    a[r][c] -= scale * v[r - k];
                }
            }
        }
        a[k][k] = alpha;
        for r in (k + 1)..m {
            a[r][k] = 0.0;
        }
        // Recompute remaining column norms cleanly (avoids catastrophic cancellation)
        for c in (k + 1)..n {
            let mut s = 0.0;
            for r in (k + 1)..m {
                s += a[r][c] * a[r][c];
            }
            col_norms_sq[c] = s;
        }
        rank += 1;
    }
    rank
}

pub fn vec_norm(v: &[f64]) -> f64 {
    v.iter().map(|x| x * x).sum::<f64>().sqrt()
}

pub fn vec_dot(a: &[f64], b: &[f64]) -> f64 {
    a.iter().zip(b.iter()).map(|(x, y)| x * y).sum()
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn test_mat4_invert_identity() {
        let m = Mat4::look_at_rh(Vec3::new(30.0, -40.0, 25.0), Vec3::ZERO, Vec3::Z);
        let inv = m.invert().expect("invertible");
        let prod = m.mul(inv);
        for i in 0..4 {
            for j in 0..4 {
                let expected = if i == j { 1.0 } else { 0.0 };
                assert!((prod.0[i][j] - expected).abs() < 1e-4);
            }
        }
    }

    #[test]
    fn test_cholesky() {
        let a = vec![vec![4.0, 2.0], vec![2.0, 3.0]];
        let b = vec![8.0, 7.0];
        let x = solve_cholesky(&a, &b).unwrap();
        assert!((x[0] - 1.25).abs() < 1e-12);
        assert!((x[1] - 1.5).abs() < 1e-12);
    }

    #[test]
    fn test_householder_qrcp_rank() {
        // Rank-2 3x3 matrix (row 3 = row 1 + 2*row 2)
        let m = vec![
            vec![1.0, 2.0, 3.0],
            vec![0.0, 1.0, 4.0],
            vec![1.0, 4.0, 11.0],
        ];
        assert_eq!(matrix_rank_qr(m, 1e-9), 2);
        // Full-rank 3x3
        let eye = vec![
            vec![1.0, 0.0, 0.0],
            vec![0.0, 2.0, 0.0],
            vec![0.0, 0.0, 3.0],
        ];
        assert_eq!(matrix_rank_qr(eye, 1e-9), 3);
    }
}
