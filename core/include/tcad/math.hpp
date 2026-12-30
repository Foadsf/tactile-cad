#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numeric>
#include <optional>
#include <utility>
#include <vector>

namespace tcad {

inline constexpr double kEps = 1e-12;
inline constexpr double kPi  = 3.14159265358979323846264338327950288;
inline constexpr double kTau = 2.0 * kPi;

struct Vec2 {
    double x{0.0};
    double y{0.0};

    constexpr Vec2() = default;
    constexpr Vec2(double x_, double y_) : x(x_), y(y_) {}

    constexpr Vec2 operator+(const Vec2& r) const { return {x + r.x, y + r.y}; }
    constexpr Vec2 operator-(const Vec2& r) const { return {x - r.x, y - r.y}; }
    constexpr Vec2 operator*(double s) const { return {x * s, y * s}; }
    constexpr Vec2 operator/(double s) const { return {x / s, y / s}; }
    constexpr Vec2 operator-() const { return {-x, -y}; }

    constexpr double dot(const Vec2& r) const { return x * r.x + y * r.y; }
    constexpr double cross(const Vec2& r) const { return x * r.y - y * r.x; }
    constexpr double len_sq() const { return x * x + y * y; }
    double len() const { return std::hypot(x, y); }
    double dist(const Vec2& r) const { return (*this - r).len(); }
    Vec2 norm() const {
        const double l = len();
        return l < kEps ? Vec2{0.0, 0.0} : (*this) * (1.0 / l);
    }
    constexpr Vec2 perp_ccw() const { return {-y, x}; }
};

struct Vec3 {
    double x{0.0};
    double y{0.0};
    double z{0.0};

    constexpr Vec3() = default;
    constexpr Vec3(double x_, double y_, double z_) : x(x_), y(y_), z(z_) {}

    constexpr Vec3 operator+(const Vec3& r) const { return {x + r.x, y + r.y, z + r.z}; }
    constexpr Vec3 operator-(const Vec3& r) const { return {x - r.x, y - r.y, z - r.z}; }
    constexpr Vec3 operator*(double s) const { return {x * s, y * s, z * s}; }
    constexpr Vec3 operator/(double s) const { return {x / s, y / s, z / s}; }
    constexpr Vec3 operator-() const { return {-x, -y, -z}; }

    constexpr double dot(const Vec3& r) const { return x * r.x + y * r.y + z * r.z; }
    constexpr Vec3 cross(const Vec3& r) const {
        return {
            y * r.z - z * r.y,
            z * r.x - x * r.z,
            x * r.y - y * r.x
        };
    }
    constexpr double len_sq() const { return dot(*this); }
    double len() const { return std::sqrt(len_sq()); }
    double dist(const Vec3& r) const { return (*this - r).len(); }
    Vec3 norm() const {
        const double l = len();
        return l < kEps ? Vec3{0.0, 0.0, 0.0} : (*this) * (1.0 / l);
    }
    std::array<float, 3> to_f32() const {
        return {static_cast<float>(x), static_cast<float>(y), static_cast<float>(z)};
    }
};

inline std::pair<Vec3, Vec3> orthonormal_basis(const Vec3& normal) {
    const Vec3 n = normal.norm();
    if (std::abs(n.z) > 0.999999) {
        return {Vec3{1.0, 0.0, 0.0}, (n.z >= 0.0) ? Vec3{0.0, 1.0, 0.0} : Vec3{0.0, -1.0, 0.0}};
    }
    const Vec3 ref = (std::abs(n.x) < 0.9) ? Vec3{1.0, 0.0, 0.0} : Vec3{0.0, 1.0, 0.0};
    const Vec3 u = ref.cross(n).norm();
    const Vec3 v = n.cross(u).norm();
    return {u, v};
}

/// Arbitrary 3D right-handed workplane frame (origin, u, v, normal) with u x v == normal.
struct Workplane3D {
    Vec3 origin{0.0, 0.0, 0.0};
    Vec3 u{1.0, 0.0, 0.0};
    Vec3 v{0.0, 1.0, 0.0};
    Vec3 normal{0.0, 0.0, 1.0};

    static Workplane3D xy() { return {}; }

    static Workplane3D from_origin_normal(const Vec3& orig, const Vec3& n) {
        const Vec3 nn = n.norm();
        auto [uu, vv] = orthonormal_basis(nn);
        return Workplane3D{orig, uu, vv, nn};
    }

    Vec3 to_world(double lx, double ly, double lz = 0.0) const {
        return origin + u * lx + v * ly + normal * lz;
    }

    Vec3 to_world(const Vec2& p2, double lz = 0.0) const {
        return to_world(p2.x, p2.y, lz);
    }

    Vec3 to_local(const Vec3& p) const {
        const Vec3 d = p - origin;
        return {d.dot(u), d.dot(v), d.dot(normal)};
    }

    Vec3 dir_to_world(const Vec2& d2) const {
        return u * d2.x + v * d2.y;
    }
};

struct Quat {
    double x{0.0}, y{0.0}, z{0.0}, w{1.0};

    static constexpr Quat identity() { return {0.0, 0.0, 0.0, 1.0}; }

    static Quat from_axis_angle(const Vec3& axis, double angle_rad) {
        const Vec3 a = axis.norm();
        const double half = 0.5 * angle_rad;
        const double s = std::sin(half);
        return {a.x * s, a.y * s, a.z * s, std::cos(half)};
    }

    Quat norm() const {
        const double l = std::sqrt(x * x + y * y + z * z + w * w);
        if (l < kEps) return identity();
        return {x / l, y / l, z / l, w / l};
    }

    Quat slerp(Quat target, double t) const {
        double dot = x * target.x + y * target.y + z * target.z + w * target.w;
        if (dot < 0.0) {
            target = {-target.x, -target.y, -target.z, -target.w};
            dot = -dot;
        }
        dot = std::min(1.0, dot);
        if (dot > 0.9995) {
            return Quat{
                x + t * (target.x - x),
                y + t * (target.y - y),
                z + t * (target.z - z),
                w + t * (target.w - w)
            }.norm();
        }
        const double theta0 = std::acos(dot);
        const double theta = theta0 * t;
        const double sin_t = std::sin(theta);
        const double sin_t0 = std::sin(theta0);
        const double s0 = std::cos(theta) - dot * sin_t / sin_t0;
        const double s1 = sin_t / sin_t0;
        return Quat{
            s0 * x + s1 * target.x,
            s0 * y + s1 * target.y,
            s0 * z + s1 * target.z,
            s0 * w + s1 * target.w
        }.norm();
    }
};

struct Matrix {
    std::size_t rows{0};
    std::size_t cols{0};
    std::vector<double> data;

    Matrix() = default;
    Matrix(std::size_t r, std::size_t c, double val = 0.0) : rows(r), cols(c), data(r * c, val) {}

    double& operator()(std::size_t r, std::size_t c) { return data[r * cols + c]; }
    double operator()(std::size_t r, std::size_t c) const { return data[r * cols + c]; }
};

inline double vec_dot(const std::vector<double>& a, const std::vector<double>& b) {
    double s = 0.0;
    for (std::size_t i = 0; i < a.size(); ++i) s += a[i] * b[i];
    return s;
}

inline double vec_norm(const std::vector<double>& v) {
    return std::sqrt(vec_dot(v, v));
}

inline std::optional<std::vector<double>> solve_cholesky(const Matrix& a, const std::vector<double>& b) {
    const std::size_t n = b.size();
    if (n == 0) return std::vector<double>{};
    Matrix l(n, n, 0.0);
    for (std::size_t i = 0; i < n; ++i) {
        for (std::size_t j = 0; j <= i; ++j) {
            double sum = a(i, j);
            for (std::size_t k = 0; k < j; ++k) sum -= l(i, k) * l(j, k);
            if (i == j) {
                if (sum <= 1e-15) return std::nullopt;
                l(i, j) = std::sqrt(sum);
            } else {
                l(i, j) = sum / l(j, j);
            }
        }
    }
    std::vector<double> y(n, 0.0);
    for (std::size_t i = 0; i < n; ++i) {
        double sum = b[i];
        for (std::size_t k = 0; k < i; ++k) sum -= l(i, k) * y[k];
        y[i] = sum / l(i, i);
    }
    std::vector<double> x(n, 0.0);
    for (std::size_t i = n; i-- > 0;) {
        double sum = y[i];
        for (std::size_t k = i + 1; k < n; ++k) sum -= l(k, i) * x[k];
        x[i] = sum / l(i, i);
    }
    return x;
}

inline std::optional<std::vector<double>> solve_lu(Matrix a, std::vector<double> b) {
    const std::size_t n = b.size();
    if (n == 0) return std::vector<double>{};
    for (std::size_t col = 0; col < n; ++col) {
        std::size_t pivot = col;
        double max_v = std::abs(a(col, col));
        for (std::size_t row = col + 1; row < n; ++row) {
            const double v = std::abs(a(row, col));
            if (v > max_v) { max_v = v; pivot = row; }
        }
        if (max_v < 1e-14) return std::nullopt;
        if (pivot != col) {
            for (std::size_t k = col; k < n; ++k) std::swap(a(col, k), a(pivot, k));
            std::swap(b[col], b[pivot]);
        }
        const double diag = a(col, col);
        for (std::size_t row = col + 1; row < n; ++row) {
            const double f = a(row, col) / diag;
            if (f != 0.0) {
                for (std::size_t k = col; k < n; ++k) a(row, k) -= f * a(col, k);
                b[row] -= f * b[col];
            }
        }
    }
    std::vector<double> x(n, 0.0);
    for (std::size_t i = n; i-- > 0;) {
        double sum = b[i];
        for (std::size_t k = i + 1; k < n; ++k) sum -= a(i, k) * x[k];
        x[i] = sum / a(i, i);
    }
    return x;
}

struct HouseholderQRCP {
    Matrix r;
    std::vector<std::size_t> perm;
    std::size_t rank{0};
    double max_diag{0.0};
};

/// Genuine Householder QR with Column Pivoting (Golub & Van Loan Algorithm 5.4.1).
inline HouseholderQRCP householder_qr_cp(Matrix a, double rel_tol = 1e-9) {
    const std::size_t m = a.rows;
    const std::size_t n = a.cols;
    HouseholderQRCP res;
    res.perm.resize(n);
    std::iota(res.perm.begin(), res.perm.end(), 0);
    if (m == 0 || n == 0) {
        res.r = std::move(a);
        return res;
    }

    std::vector<double> col_norm_sq(n, 0.0);
    for (std::size_t c = 0; c < n; ++c) {
        double s = 0.0;
        for (std::size_t r = 0; r < m; ++r) s += a(r, c) * a(r, c);
        col_norm_sq[c] = s;
    }

    const std::size_t k_max = std::min(m, n);
    std::vector<double> v(m, 0.0);

    for (std::size_t k = 0; k < k_max; ++k) {
        std::size_t p_col = k;
        double max_nsq = col_norm_sq[k];
        for (std::size_t c = k + 1; c < n; ++c) {
            if (col_norm_sq[c] > max_nsq) { max_nsq = col_norm_sq[c]; p_col = c; }
        }
        if (max_nsq <= 1e-28) break;

        if (p_col != k) {
            for (std::size_t r = 0; r < m; ++r) std::swap(a(r, k), a(r, p_col));
            std::swap(res.perm[k], res.perm[p_col]);
            std::swap(col_norm_sq[k], col_norm_sq[p_col]);
        }

        double norm_x = 0.0;
        for (std::size_t r = k; r < m; ++r) norm_x += a(r, k) * a(r, k);
        norm_x = std::sqrt(norm_x);
        if (norm_x < 1e-15) break;

        const double alpha = (a(k, k) >= 0.0) ? -norm_x : norm_x;
        double v_norm_sq = 0.0;
        v[k] = a(k, k) - alpha;
        v_norm_sq += v[k] * v[k];
        for (std::size_t r = k + 1; r < m; ++r) {
            v[r] = a(r, k);
            v_norm_sq += v[r] * v[r];
        }
        if (v_norm_sq < 1e-30) {
            a(k, k) = alpha;
            for (std::size_t r = k + 1; r < m; ++r) a(r, k) = 0.0;
            continue;
        }
        const double beta = 2.0 / v_norm_sq;

        a(k, k) = alpha;
        for (std::size_t r = k + 1; r < m; ++r) a(r, k) = 0.0;

        for (std::size_t c = k + 1; c < n; ++c) {
            double dot = 0.0;
            for (std::size_t r = k; r < m; ++r) dot += v[r] * a(r, c);
            const double scale = beta * dot;
            for (std::size_t r = k; r < m; ++r) a(r, c) -= scale * v[r];

            double rem = 0.0;
            for (std::size_t r = k + 1; r < m; ++r) rem += a(r, c) * a(r, c);
            col_norm_sq[c] = rem;
        }
    }

    res.max_diag = std::abs(a(0, 0));
    const double cutoff = std::max(1e-12, rel_tol * std::max(static_cast<double>(std::max(m, n)), 1.0) * res.max_diag);
    std::size_t rank = 0;
    for (std::size_t k = 0; k < k_max; ++k) {
        if (std::abs(a(k, k)) > cutoff) ++rank;
        else break;
    }
    res.rank = rank;
    res.r = std::move(a);
    return res;
}

} // namespace tcad
