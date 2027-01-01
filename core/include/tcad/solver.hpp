#pragma once

#include "tcad/math.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <utility>
#include <vector>

namespace tcad {

using PointId = std::size_t;
using CircleId = std::size_t;

struct Circle2D {
    PointId center{0};
    double radius{1.0};
};

enum class ConstraintKind {
    Fixed,
    Coincident,
    Horizontal,
    Vertical,
    Distance,
    PointOnLine,
    PointOnCircle,
    Radius,
    Concentric,
    Parallel,
    Perpendicular,
    EqualLength,
    EqualRadius,
    TangentLineCircle,
    TangentCircleCircleExternal,
    TangentCircleCircleInternal,
    Midpoint,
    SymmetricLine,
    Angle,
};

struct Constraint2D {
    ConstraintKind kind;
    PointId p0{0}, p1{0}, p2{0}, p3{0};
    CircleId c0{0}, c1{0};
    double v0{0.0}, v1{0.0};

    static Constraint2D fixed(PointId p, double x, double y) { return {ConstraintKind::Fixed, p, 0, 0, 0, 0, 0, x, y}; }
    static Constraint2D coincident(PointId a, PointId b) { return {ConstraintKind::Coincident, a, b, 0, 0, 0, 0, 0.0, 0.0}; }
    static Constraint2D horizontal(PointId a, PointId b) { return {ConstraintKind::Horizontal, a, b, 0, 0, 0, 0, 0.0, 0.0}; }
    static Constraint2D vertical(PointId a, PointId b) { return {ConstraintKind::Vertical, a, b, 0, 0, 0, 0, 0.0, 0.0}; }
    static Constraint2D distance(PointId a, PointId b, double d) { return {ConstraintKind::Distance, a, b, 0, 0, 0, 0, d, 0.0}; }
    static Constraint2D point_on_line(PointId p, PointId a, PointId b) { return {ConstraintKind::PointOnLine, p, a, b, 0, 0, 0, 0.0, 0.0}; }
    static Constraint2D point_on_circle(PointId p, CircleId c) { return {ConstraintKind::PointOnCircle, p, 0, 0, 0, c, 0, 0.0, 0.0}; }
    static Constraint2D radius(CircleId c, double r) { return {ConstraintKind::Radius, 0, 0, 0, 0, c, 0, r, 0.0}; }
    static Constraint2D concentric(CircleId c1, CircleId c2) { return {ConstraintKind::Concentric, 0, 0, 0, 0, c1, c2, 0.0, 0.0}; }
    static Constraint2D parallel(PointId a1, PointId a2, PointId b1, PointId b2) { return {ConstraintKind::Parallel, a1, a2, b1, b2, 0, 0, 0.0, 0.0}; }
    static Constraint2D perpendicular(PointId a1, PointId a2, PointId b1, PointId b2) { return {ConstraintKind::Perpendicular, a1, a2, b1, b2, 0, 0, 0.0, 0.0}; }
    static Constraint2D equal_length(PointId a1, PointId a2, PointId b1, PointId b2) { return {ConstraintKind::EqualLength, a1, a2, b1, b2, 0, 0, 0.0, 0.0}; }
    static Constraint2D equal_radius(CircleId c1, CircleId c2) { return {ConstraintKind::EqualRadius, 0, 0, 0, 0, c1, c2, 0.0, 0.0}; }
    static Constraint2D tangent_line_circle(PointId a, PointId b, CircleId c) { return {ConstraintKind::TangentLineCircle, a, b, 0, 0, c, 0, 0.0, 0.0}; }
    static Constraint2D tangent_circle_circle_ext(CircleId c1, CircleId c2) { return {ConstraintKind::TangentCircleCircleExternal, 0, 0, 0, 0, c1, c2, 0.0, 0.0}; }
    static Constraint2D tangent_circle_circle_int(CircleId c1, CircleId c2) { return {ConstraintKind::TangentCircleCircleInternal, 0, 0, 0, 0, c1, c2, 0.0, 0.0}; }
    static Constraint2D midpoint(PointId m, PointId a, PointId b) { return {ConstraintKind::Midpoint, m, a, b, 0, 0, 0, 0.0, 0.0}; }
    static Constraint2D symmetric_line(PointId a, PointId b, PointId l1, PointId l2) { return {ConstraintKind::SymmetricLine, a, b, l1, l2, 0, 0, 0.0, 0.0}; }
    static Constraint2D angle(PointId a1, PointId a2, PointId b1, PointId b2, double rad) { return {ConstraintKind::Angle, a1, a2, b1, b2, 0, 0, rad, 0.0}; }
};

enum class ConstraintStatus {
    FullyConstrained,
    UnderConstrained,
    OverConstrained,
    Unsolvable,
};

struct SolveReport {
    ConstraintStatus status{ConstraintStatus::FullyConstrained};
    std::size_t iterations{0};
    double max_residual{0.0};
    std::size_t rank{0};
    std::size_t dof{0};
    std::size_t redundant_count{0};
    std::vector<std::size_t> redundant_constraints;
    std::vector<std::size_t> conflicting_constraints;
};

struct SparseRow {
    std::size_t constraint_idx{0};
    std::vector<std::pair<std::size_t, double>> entries;
};

class Sketch2D {
public:
    std::vector<Vec2> points;
    std::vector<Circle2D> circles;
    std::vector<Constraint2D> constraints;

    PointId add_point(double x, double y) {
        const PointId id = points.size();
        points.emplace_back(x, y);
        return id;
    }

    CircleId add_circle(PointId center, double radius) {
        const CircleId id = circles.size();
        circles.push_back(Circle2D{center, radius});
        return id;
    }

    std::size_t add_constraint(const Constraint2D& c) {
        const std::size_t idx = constraints.size();
        constraints.push_back(c);
        return idx;
    }

    std::size_t var_count() const { return points.size() * 2 + circles.size(); }
    std::size_t radius_var(CircleId cid) const { return points.size() * 2 + cid; }

    std::vector<double> pack_vars() const {
        std::vector<double> x;
        x.reserve(var_count());
        for (const auto& p : points) { x.push_back(p.x); x.push_back(p.y); }
        for (const auto& c : circles) x.push_back(c.radius);
        return x;
    }

    void unpack_vars(const std::vector<double>& x) {
        for (std::size_t i = 0; i < points.size(); ++i) {
            points[i].x = x[2 * i];
            points[i].y = x[2 * i + 1];
        }
        const std::size_t base = points.size() * 2;
        for (std::size_t i = 0; i < circles.size(); ++i) {
            circles[i].radius = std::max(1e-6, std::abs(x[base + i]));
        }
    }

    std::pair<std::vector<double>, std::vector<SparseRow>> eval_system(const std::vector<double>& x) const {
        std::vector<double> r;
        std::vector<SparseRow> j;
        r.reserve(constraints.size() * 2);
        j.reserve(constraints.size() * 2);

        auto px = [&](PointId id) { return x[2 * id]; };
        auto py = [&](PointId id) { return x[2 * id + 1]; };
        auto rad = [&](CircleId id) { return x[radius_var(id)]; };

        for (std::size_t ci = 0; ci < constraints.size(); ++ci) {
            const auto& c = constraints[ci];
            switch (c.kind) {
                case ConstraintKind::Fixed:
                    r.push_back(px(c.p0) - c.v0);
                    j.push_back({ci, {{2 * c.p0, 1.0}}});
                    r.push_back(py(c.p0) - c.v1);
                    j.push_back({ci, {{2 * c.p0 + 1, 1.0}}});
                    break;
                case ConstraintKind::Coincident:
                    r.push_back(px(c.p0) - px(c.p1));
                    j.push_back({ci, {{2 * c.p0, 1.0}, {2 * c.p1, -1.0}}});
                    r.push_back(py(c.p0) - py(c.p1));
                    j.push_back({ci, {{2 * c.p0 + 1, 1.0}, {2 * c.p1 + 1, -1.0}}});
                    break;
                case ConstraintKind::Horizontal:
                    r.push_back(py(c.p0) - py(c.p1));
                    j.push_back({ci, {{2 * c.p0 + 1, 1.0}, {2 * c.p1 + 1, -1.0}}});
                    break;
                case ConstraintKind::Vertical:
                    r.push_back(px(c.p0) - px(c.p1));
                    j.push_back({ci, {{2 * c.p0, 1.0}, {2 * c.p1, -1.0}}});
                    break;
                case ConstraintKind::Distance: {
                    const double dx = px(c.p0) - px(c.p1), dy = py(c.p0) - py(c.p1);
                    const double d = std::max(1e-12, std::hypot(dx, dy));
                    r.push_back(d - c.v0);
                    j.push_back({ci, {{2 * c.p0, dx / d}, {2 * c.p0 + 1, dy / d}, {2 * c.p1, -dx / d}, {2 * c.p1 + 1, -dy / d}}});
                    break;
                }
                case ConstraintKind::PointOnLine: {
                    const double p_x = px(c.p0), p_y = py(c.p0);
                    const double a_x = px(c.p1), a_y = py(c.p1);
                    const double b_x = px(c.p2), b_y = py(c.p2);
                    const double vx = b_x - a_x, vy = b_y - a_y;
                    const double l = std::max(1e-12, std::hypot(vx, vy));
                    const double cross = vx * (p_y - a_y) - vy * (p_x - a_x);
                    const double inv_l = 1.0 / l, inv_l3 = inv_l / (l * l);
                    r.push_back(cross * inv_l);
                    j.push_back({ci, {
                        {2 * c.p0, -vy * inv_l}, {2 * c.p0 + 1, vx * inv_l},
                        {2 * c.p1, (-(p_y - a_y) + vy) * inv_l + cross * vx * inv_l3},
                        {2 * c.p1 + 1, ((p_x - a_x) - vx) * inv_l + cross * vy * inv_l3},
                        {2 * c.p2, (p_y - a_y) * inv_l - cross * vx * inv_l3},
                        {2 * c.p2 + 1, (-(p_x - a_x)) * inv_l - cross * vy * inv_l3}
                    }});
                    break;
                }
                case ConstraintKind::PointOnCircle: {
                    const PointId cc = circles[c.c0].center;
                    const double dx = px(c.p0) - px(cc), dy = py(c.p0) - py(cc);
                    const double d = std::max(1e-12, std::hypot(dx, dy));
                    r.push_back(d - rad(c.c0));
                    j.push_back({ci, {
                        {2 * c.p0, dx / d}, {2 * c.p0 + 1, dy / d},
                        {2 * cc, -dx / d}, {2 * cc + 1, -dy / d},
                        {radius_var(c.c0), -1.0}
                    }});
                    break;
                }
                case ConstraintKind::Radius:
                    r.push_back(rad(c.c0) - c.v0);
                    j.push_back({ci, {{radius_var(c.c0), 1.0}}});
                    break;
                case ConstraintKind::Concentric: {
                    const PointId a = circles[c.c0].center, b = circles[c.c1].center;
                    r.push_back(px(a) - px(b));
                    j.push_back({ci, {{2 * a, 1.0}, {2 * b, -1.0}}});
                    r.push_back(py(a) - py(b));
                    j.push_back({ci, {{2 * a + 1, 1.0}, {2 * b + 1, -1.0}}});
                    break;
                }
                case ConstraintKind::Parallel: {
                    const double ux = px(c.p1) - px(c.p0), uy = py(c.p1) - py(c.p0);
                    const double vx = px(c.p3) - px(c.p2), vy = py(c.p3) - py(c.p2);
                    r.push_back(ux * vy - uy * vx);
                    j.push_back({ci, {
                        {2 * c.p0, -vy}, {2 * c.p0 + 1, vx}, {2 * c.p1, vy}, {2 * c.p1 + 1, -vx},
                        {2 * c.p2, uy}, {2 * c.p2 + 1, -ux}, {2 * c.p3, -uy}, {2 * c.p3 + 1, ux}
                    }});
                    break;
                }
                case ConstraintKind::Perpendicular: {
                    const double ux = px(c.p1) - px(c.p0), uy = py(c.p1) - py(c.p0);
                    const double vx = px(c.p3) - px(c.p2), vy = py(c.p3) - py(c.p2);
                    r.push_back(ux * vx + uy * vy);
                    j.push_back({ci, {
                        {2 * c.p0, -vx}, {2 * c.p0 + 1, -vy}, {2 * c.p1, vx}, {2 * c.p1 + 1, vy},
                        {2 * c.p2, -ux}, {2 * c.p2 + 1, -uy}, {2 * c.p3, ux}, {2 * c.p3 + 1, uy}
                    }});
                    break;
                }
                case ConstraintKind::EqualLength: {
                    const double ux = px(c.p1) - px(c.p0), uy = py(c.p1) - py(c.p0);
                    const double vx = px(c.p3) - px(c.p2), vy = py(c.p3) - py(c.p2);
                    const double la = std::max(1e-12, std::hypot(ux, uy));
                    const double lb = std::max(1e-12, std::hypot(vx, vy));
                    r.push_back(la - lb);
                    j.push_back({ci, {
                        {2 * c.p0, -ux / la}, {2 * c.p0 + 1, -uy / la}, {2 * c.p1, ux / la}, {2 * c.p1 + 1, uy / la},
                        {2 * c.p2, vx / lb}, {2 * c.p2 + 1, vy / lb}, {2 * c.p3, -vx / lb}, {2 * c.p3 + 1, -vy / lb}
                    }});
                    break;
                }
                case ConstraintKind::EqualRadius:
                    r.push_back(rad(c.c0) - rad(c.c1));
                    j.push_back({ci, {{radius_var(c.c0), 1.0}, {radius_var(c.c1), -1.0}}});
                    break;
                case ConstraintKind::TangentLineCircle: {
                    const PointId cc = circles[c.c0].center;
                    const double a_x = px(c.p0), a_y = py(c.p0);
                    const double b_x = px(c.p1), b_y = py(c.p1);
                    const double c_x = px(cc), c_y = py(cc);
                    const double vx = b_x - a_x, vy = b_y - a_y;
                    const double l = std::max(1e-12, std::hypot(vx, vy));
                    const double cross = vx * (c_y - a_y) - vy * (c_x - a_x);
                    const double sign = (cross >= 0.0) ? 1.0 : -1.0;
                    const double inv_l = sign / l, inv_l3 = sign / (l * l * l);
                    r.push_back(std::abs(cross) / l - rad(c.c0));
                    j.push_back({ci, {
                        {2 * cc, -vy * inv_l}, {2 * cc + 1, vx * inv_l},
                        {2 * c.p0, (-(c_y - a_y) + vy) * inv_l + cross * vx * inv_l3},
                        {2 * c.p0 + 1, ((c_x - a_x) - vx) * inv_l + cross * vy * inv_l3},
                        {2 * c.p1, (c_y - a_y) * inv_l - cross * vx * inv_l3},
                        {2 * c.p1 + 1, (-(c_x - a_x)) * inv_l - cross * vy * inv_l3},
                        {radius_var(c.c0), -1.0}
                    }});
                    break;
                }
                case ConstraintKind::TangentCircleCircleExternal: {
                    const PointId p1 = circles[c.c0].center, p2 = circles[c.c1].center;
                    const double dx = px(p1) - px(p2), dy = py(p1) - py(p2);
                    const double d = std::max(1e-12, std::hypot(dx, dy));
                    r.push_back(d - (rad(c.c0) + rad(c.c1)));
                    j.push_back({ci, {
                        {2 * p1, dx / d}, {2 * p1 + 1, dy / d}, {2 * p2, -dx / d}, {2 * p2 + 1, -dy / d},
                        {radius_var(c.c0), -1.0}, {radius_var(c.c1), -1.0}
                    }});
                    break;
                }
                case ConstraintKind::TangentCircleCircleInternal: {
                    const PointId p1 = circles[c.c0].center, p2 = circles[c.c1].center;
                    const double dx = px(p1) - px(p2), dy = py(p1) - py(p2);
                    const double d = std::max(1e-12, std::hypot(dx, dy));
                    const double rdiff = rad(c.c0) - rad(c.c1);
                    const double sgn = (rdiff >= 0.0) ? 1.0 : -1.0;
                    r.push_back(d - std::abs(rdiff));
                    j.push_back({ci, {
                        {2 * p1, dx / d}, {2 * p1 + 1, dy / d}, {2 * p2, -dx / d}, {2 * p2 + 1, -dy / d},
                        {radius_var(c.c0), -sgn}, {radius_var(c.c1), sgn}
                    }});
                    break;
                }
                case ConstraintKind::Midpoint:
                    r.push_back(px(c.p0) - 0.5 * (px(c.p1) + px(c.p2)));
                    j.push_back({ci, {{2 * c.p0, 1.0}, {2 * c.p1, -0.5}, {2 * c.p2, -0.5}}});
                    r.push_back(py(c.p0) - 0.5 * (py(c.p1) + py(c.p2)));
                    j.push_back({ci, {{2 * c.p0 + 1, 1.0}, {2 * c.p1 + 1, -0.5}, {2 * c.p2 + 1, -0.5}}});
                    break;
                case ConstraintKind::SymmetricLine: {
                    const double mx = 0.5 * (px(c.p0) + px(c.p1)), my = 0.5 * (py(c.p0) + py(c.p1));
                    const double a_x = px(c.p2), a_y = py(c.p2), b_x = px(c.p3), b_y = py(c.p3);
                    const double vx = b_x - a_x, vy = b_y - a_y;
                    const double l = std::max(1e-12, std::hypot(vx, vy));
                    const double cross = vx * (my - a_y) - vy * (mx - a_x);
                    const double inv_l = 1.0 / l, inv_l3 = inv_l / (l * l);
                    r.push_back(cross * inv_l);
                    j.push_back({ci, {
                        {2 * c.p0, -0.5 * vy * inv_l}, {2 * c.p0 + 1, 0.5 * vx * inv_l},
                        {2 * c.p1, -0.5 * vy * inv_l}, {2 * c.p1 + 1, 0.5 * vx * inv_l},
                        {2 * c.p2, (-(my - a_y) + vy) * inv_l + cross * vx * inv_l3},
                        {2 * c.p2 + 1, ((mx - a_x) - vx) * inv_l + cross * vy * inv_l3},
                        {2 * c.p3, (my - a_y) * inv_l - cross * vx * inv_l3},
                        {2 * c.p3 + 1, (-(mx - a_x)) * inv_l - cross * vy * inv_l3}
                    }});
                    const double dx = px(c.p1) - px(c.p0), dy = py(c.p1) - py(c.p0);
                    const double dot = dx * vx + dy * vy;
                    r.push_back(dot * inv_l);
                    j.push_back({ci, {
                        {2 * c.p0, -vx * inv_l}, {2 * c.p0 + 1, -vy * inv_l},
                        {2 * c.p1, vx * inv_l}, {2 * c.p1 + 1, vy * inv_l},
                        {2 * c.p2, -dx * inv_l + dot * vx * inv_l3},
                        {2 * c.p2 + 1, -dy * inv_l + dot * vy * inv_l3},
                        {2 * c.p3, dx * inv_l - dot * vx * inv_l3},
                        {2 * c.p3 + 1, dy * inv_l - dot * vy * inv_l3}
                    }});
                    break;
                }
                case ConstraintKind::Angle: {
                    const double ux = px(c.p1) - px(c.p0), uy = py(c.p1) - py(c.p0);
                    const double vx = px(c.p3) - px(c.p2), vy = py(c.p3) - py(c.p2);
                    const double ca = std::cos(c.v0), sa = std::sin(c.v0);
                    const double rux = ux * ca - uy * sa, ruy = ux * sa + uy * ca;
                    const double la = std::max(1e-12, std::hypot(ux, uy));
                    const double lb = std::max(1e-12, std::hypot(vx, vy));
                    const double scale = 1.0 / (la * lb);
                    const double num = rux * vy - ruy * vx;
                    r.push_back(num * scale);
                    const double d_ux = (ca * vy - sa * vx) * scale - num * (ux / (la * la)) * scale;
                    const double d_uy = (-sa * vy - ca * vx) * scale - num * (uy / (la * la)) * scale;
                    const double d_vx = (-ruy) * scale - num * (vx / (lb * lb)) * scale;
                    const double d_vy = rux * scale - num * (vy / (lb * lb)) * scale;
                    j.push_back({ci, {
                        {2 * c.p0, -d_ux}, {2 * c.p0 + 1, -d_uy}, {2 * c.p1, d_ux}, {2 * c.p1 + 1, d_uy},
                        {2 * c.p2, -d_vx}, {2 * c.p2 + 1, -d_vy}, {2 * c.p3, d_vx}, {2 * c.p3 + 1, d_vy}
                    }});
                    break;
                }
            }
        }
        return {r, j};
    }

    SolveReport solve(std::size_t max_iters = 100) {
        const std::size_t n = var_count();
        if (n == 0) return {};

        std::vector<double> x = pack_vars();
        auto [r0, j0] = eval_system(x);
        const std::size_t m = r0.size();
        if (m == 0) return {ConstraintStatus::UnderConstrained, 0, 0.0, 0, n, 0, {}, {}};

        double delta = 10.0;
        bool converged = false;
        std::size_t iters = 0;

        auto quad_form = [](const std::vector<SparseRow>& js, const std::vector<double>& v) {
            double sum = 0.0;
            for (const auto& row : js) {
                double d = 0.0;
                for (const auto& [col, val] : row.entries) d += val * v[col];
                sum += d * d;
            }
            return sum;
        };

        auto dogleg = [](const std::vector<double>& a, const std::vector<double>& b, double rad) {
            const double nb = vec_norm(b);
            if (nb <= rad) return b;
            const double na = vec_norm(a);
            if (na >= rad) {
                std::vector<double> out(a.size());
                const double s = rad / std::max(1e-15, na);
                for (std::size_t i = 0; i < a.size(); ++i) out[i] = a[i] * s;
                return out;
            }
            std::vector<double> d(a.size());
            for (std::size_t i = 0; i < a.size(); ++i) d[i] = b[i] - a[i];
            const double c = vec_dot(a, d);
            const double d2 = std::max(1e-24, vec_dot(d, d));
            const double disc = std::sqrt(std::max(0.0, c * c + d2 * (rad * rad - na * na)));
            const double beta = std::clamp((c <= 0.0) ? (-c + disc) / d2 : (rad * rad - na * na) / (c + disc), 0.0, 1.0);
            std::vector<double> out(a.size());
            for (std::size_t i = 0; i < a.size(); ++i) out[i] = a[i] + beta * d[i];
            return out;
        };

        for (std::size_t iter = 0; iter < max_iters; ++iter) {
            iters = iter;
            auto [r, js] = eval_system(x);
            double max_res = 0.0;
            for (double v : r) max_res = std::max(max_res, std::abs(v));
            if (max_res < 1e-10) { converged = true; break; }
            const double cost = 0.5 * vec_dot(r, r);

            std::vector<double> g(n, 0.0);
            Matrix h(n, n, 0.0);
            for (std::size_t row = 0; row < js.size(); ++row) {
                const double ri = r[row];
                for (const auto& [c1, v1] : js[row].entries) {
                    g[c1] += v1 * ri;
                    for (const auto& [c2, v2] : js[row].entries) h(c1, c2) += v1 * v2;
                }
            }

            const double g_norm = vec_norm(g);
            if (g_norm < 1e-14) break;

            const double jg_sq = quad_form(js, g);
            const double alpha = (jg_sq > 1e-24) ? (g_norm * g_norm) / jg_sq : 1.0;
            std::vector<double> h_sd(n), neg_g(n);
            for (std::size_t i = 0; i < n; ++i) { h_sd[i] = -alpha * g[i]; neg_g[i] = -g[i]; }

            std::optional<std::vector<double>> h_gn;
            double ridge = 1e-9;
            for (int tries = 0; tries < 7; ++tries) {
                Matrix h_reg = h;
                for (std::size_t i = 0; i < n; ++i) h_reg(i, i) += ridge;
                h_gn = solve_cholesky(h_reg, neg_g);
                if (!h_gn) h_gn = solve_lu(h_reg, neg_g);
                if (h_gn) break;
                ridge *= 100.0;
            }

            std::vector<double> step = h_gn ? dogleg(h_sd, *h_gn, delta) : h_sd;
            if (!h_gn) {
                const double sn = vec_norm(step);
                if (sn > delta) for (double& v : step) v *= (delta / sn);
            }
            const double step_norm = vec_norm(step);
            if (step_norm < 1e-13) break;

            const double pred_red = -vec_dot(g, step) - 0.5 * quad_form(js, step);
            std::vector<double> x_try(n);
            for (std::size_t i = 0; i < n; ++i) x_try[i] = x[i] + step[i];
            auto [r_try, _u] = eval_system(x_try);
            const double cost_try = 0.5 * vec_dot(r_try, r_try);
            const double actual_red = cost - cost_try;
            const double rho = (pred_red > 1e-24) ? (actual_red / pred_red) : 0.0;

            if (actual_red > 0.0) {
                x = std::move(x_try);
                if (rho > 0.75) delta = std::min(1e4, std::max(delta * 2.0, 3.0 * step_norm));
                else if (rho < 0.25) delta = std::max(1e-9, 0.5 * delta);
            } else {
                delta = std::max(1e-10, 0.25 * step_norm);
            }
        }

        auto [final_r, final_js] = eval_system(x);
        double max_residual = 0.0;
        for (double v : final_r) max_residual = std::max(max_residual, std::abs(v));
        if (max_residual < 1e-8) converged = true;

        Matrix jt(n, m, 0.0);
        for (std::size_t row = 0; row < m; ++row) {
            for (const auto& [col, val] : final_js[row].entries) jt(col, row) += val;
        }
        const auto qr_rows = householder_qr_cp(jt, 1e-7);
        const std::size_t rank = qr_rows.rank;
        const std::size_t dof = (n > rank) ? (n - rank) : 0;
        const std::size_t redundant_rows = (m > rank) ? (m - rank) : 0;

        std::vector<std::size_t> redundant_constraints;
        for (std::size_t k = rank; k < m; ++k) {
            const std::size_t c_idx = final_js[qr_rows.perm[k]].constraint_idx;
            if (std::find(redundant_constraints.begin(), redundant_constraints.end(), c_idx) == redundant_constraints.end()) {
                redundant_constraints.push_back(c_idx);
            }
        }
        std::sort(redundant_constraints.begin(), redundant_constraints.end());

        std::vector<std::size_t> conflicting_constraints;
        if (!converged) {
            for (std::size_t row = 0; row < m; ++row) {
                if (std::abs(final_r[row]) > 1e-6) {
                    const std::size_t c_idx = final_js[row].constraint_idx;
                    if (std::find(conflicting_constraints.begin(), conflicting_constraints.end(), c_idx) == conflicting_constraints.end()) {
                        conflicting_constraints.push_back(c_idx);
                    }
                }
            }
            std::sort(conflicting_constraints.begin(), conflicting_constraints.end());
        }

        unpack_vars(x);

        ConstraintStatus status = ConstraintStatus::FullyConstrained;
        if (!converged) status = ConstraintStatus::Unsolvable;
        else if (redundant_rows > 0) status = ConstraintStatus::OverConstrained;
        else if (dof > 0) status = ConstraintStatus::UnderConstrained;

        return {status, iters, max_residual, rank, dof, redundant_rows, std::move(redundant_constraints), std::move(conflicting_constraints)};
    }
};

} // namespace tcad
